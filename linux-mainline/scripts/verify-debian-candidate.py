#!/usr/bin/env python3
"""Independently verify an L002 FAT payload and optional M34 boot wrapper."""
from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import lzma
import math
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import tomllib
import zlib
from pathlib import Path

RAMDISK_BYTES = 24 * 1024 * 1024
PAGE = 4096
TEMPLATE_SHA256 = "56a2c1dca6900c3d4fdfef504608836f5fb3661160f26db1174f69d141317315"
OCI_KEYS = ("oci_tag", "oci_index_digest", "oci_arm64_manifest_digest", "oci_config_digest", "oci_layer_digest", "oci_layer_bytes")
RECORDED_DRAM_RANGE = (0x80000000, 0x180000000)
HISTORICAL_RESERVED_RANGES = (
    ("DFPS scratch", 0x83400000, 0x83401000),
    ("continuous splash/framebuffer", 0x83401000, 0x85800000),
    ("removed/TZ/SMEM", 0x85800000, 0x88800000),
    ("modem", 0x88800000, 0x8EA00000),
    ("peripheral/TZ", 0x8EA00000, 0x91700000),
    ("ABL", 0x91600000, 0x91710000),
    ("UniXNU UEFI FD", 0x91700000, 0x91D00000),
    ("HDMI splash", 0xB1C00000, 0xB4000000),
    ("dynamic DMA pools", 0x178C00000, 0x180000000),
)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def align(value: int, boundary: int) -> int:
    return (value + boundary - 1) // boundary * boundary


def validate_dtb(data: bytes) -> dict:
    if len(data) < 40:
        raise SystemExit("DTB is shorter than an FDT header")
    magic, total, struct_off, strings_off, reserve_off, version, last, _cpu, strings_size, struct_size = struct.unpack(">10I", data[:40])
    if magic != 0xD00DFEED or total != len(data) or version < 16 or version > 17 or last > version:
        raise SystemExit("Invalid or unsupported FDT header")
    blocks = [("structure", struct_off, struct_off + struct_size), ("strings", strings_off, strings_off + strings_size)]
    for name, start, end in blocks:
        if start < 40 or end <= start or end > total:
            raise SystemExit(f"FDT {name} block is out of bounds")
    if struct_off % 4 or struct_size % 4 or struct_off < strings_off + strings_size and strings_off < struct_off + struct_size:
        raise SystemExit("FDT structure block alignment/overlap error")
    if reserve_off < 40 or reserve_off % 8:
        raise SystemExit("Invalid FDT reservation map offset")
    pos = reserve_off
    while pos + 16 <= total:
        address, size = struct.unpack_from(">QQ", data, pos)
        pos += 16
        if address == size == 0:
            break
    else:
        raise SystemExit("Unterminated FDT reservation map")
    ranges = [*blocks, ("reserve map", reserve_off, pos)]
    for i, (left_name, left_start, left_end) in enumerate(ranges):
        for right_name, right_start, right_end in ranges[i + 1:]:
            if left_start < right_end and right_start < left_end:
                raise SystemExit(f"Overlapping FDT blocks: {left_name}, {right_name}")
    return {"totalsize": total, "version": version}


def unpack_initrd(path: Path) -> tuple[str, bytes]:
    with path.open("rb") as stream:
        magic = stream.read(6)
    if magic.startswith(b"\x1f\x8b"):
        with gzip.open(path, "rb") as stream:
            return "gzip", stream.read()
    if magic == b"\xfd7zXZ\x00":
        with lzma.open(path, "rb") as stream:
            return "xz", stream.read()
    raise SystemExit("Initramfs is neither gzip nor XZ")


def inspect_newc(cpio: bytes) -> dict:
    pos, entries, seen, init, devices = 0, 0, set(), None, {}
    while True:
        if pos + 110 > len(cpio) or cpio[pos:pos + 6] != b"070701":
            raise SystemExit("Invalid or truncated newc record")
        hdr = cpio[pos:pos + 110]
        pos += 110
        try:
            f = [int(hdr[6 + i * 8:14 + i * 8], 16) for i in range(13)]
        except ValueError as error:
            raise SystemExit("Malformed newc header") from error
        mode, size, namesize = f[1], f[6], f[11]
        if namesize < 1 or pos + namesize > len(cpio):
            raise SystemExit("Malformed newc filename length")
        raw = cpio[pos:pos + namesize]
        pos = (pos + namesize + 3) & ~3
        if raw[-1] or pos + size > len(cpio):
            raise SystemExit("Malformed newc filename or payload range")
        name = raw[:-1].decode("utf-8", errors="strict")
        data = cpio[pos:pos + size]
        pos = (pos + size + 3) & ~3
        if name == "TRAILER!!!":
            if size or len(cpio) - pos > 511 or any(cpio[pos:]):
                raise SystemExit("Invalid bytes after newc trailer")
            break
        if name in seen:
            raise SystemExit(f"Duplicate initramfs path: {name}")
        seen.add(name)
        entries += 1
        if name == "init":
            init = mode, data
        if name in ("dev/console", "dev/kmsg", "dev/null"):
            devices[name] = mode, f[9], f[10]
    if init is None:
        raise SystemExit("Initramfs lacks /init")
    mode, binary = init
    if mode & stat.S_IFMT(mode) != stat.S_IFREG or mode & 0o111 == 0:
        raise SystemExit("/init is not an executable regular file")
    if len(binary) < 64 or binary[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", binary, 18)[0] != 183:
        raise SystemExit("/init is not an AArch64 ELF64 executable")
    phoff = struct.unpack_from("<Q", binary, 32)[0]
    phentsize, phnum = struct.unpack_from("<HH", binary, 54)
    if phentsize < 56 or phoff + phentsize * phnum > len(binary):
        raise SystemExit("Invalid /init program headers")
    if any(struct.unpack_from("<I", binary, phoff + i * phentsize)[0] == 2 for i in range(phnum)):
        raise SystemExit("/init has a PT_DYNAMIC segment")
    expected = {"dev/console": (stat.S_IFCHR | 0o600, 5, 1), "dev/kmsg": (stat.S_IFCHR | 0o600, 1, 11), "dev/null": (stat.S_IFCHR | 0o666, 1, 3)}
    if any(devices.get(name) != value for name, value in expected.items()):
        raise SystemExit("Required /dev/console, /dev/kmsg, or /dev/null node is missing or malformed")
    return {"cpio_bytes": len(cpio), "cpio_sha256": sha256(cpio), "entries": entries,
            "init_bytes": len(binary), "init_sha256": sha256(binary)}


def validate_fat16(image: bytes) -> None:
    if len(image) != RAMDISK_BYTES or image[510:512] != b"\x55\xaa":
        raise SystemExit("FAT image is not an exact 24 MiB boot-sector volume")
    sector = struct.unpack_from("<H", image, 11)[0]
    spc, reserved, fats = image[13], struct.unpack_from("<H", image, 14)[0], image[16]
    roots = struct.unpack_from("<H", image, 17)[0]
    total = struct.unpack_from("<H", image, 19)[0] or struct.unpack_from("<I", image, 32)[0]
    fat_sectors = struct.unpack_from("<H", image, 22)[0]
    if sector != 512 or spc == 0 or spc & (spc - 1) or reserved == 0 or fats != 2 or roots == 0 or fat_sectors == 0:
        raise SystemExit("Unexpected FAT16 BPB geometry")
    if total * sector != len(image):
        raise SystemExit("FAT BPB volume size differs from the image")
    data_offset = (reserved + fats * fat_sectors + math.ceil(roots * 32 / sector)) * sector
    clusters = (len(image) - data_offset) // (sector * spc)
    if not 4085 <= clusters < 65525:
        raise SystemExit("The UEFI ramdisk payload must use FAT16")


def linux_source_pins(text: str) -> tuple[str, str]:
    lock = tomllib.loads(text)
    commit = lock.get("kernel", {}).get("commit")
    archive = lock.get("source_archive", {}).get("sha256")
    if not isinstance(commit, str) or not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise SystemExit("Embedded Linux source lock lacks its pinned commit/archive digest")
    if not isinstance(archive, str) or not re.fullmatch(r"[0-9a-f]{64}", archive):
        raise SystemExit("Embedded Linux source lock lacks a source archive SHA-256")
    return commit, archive


def verify_candidate(candidate: Path, manifest: dict, temp: Path) -> tuple[bytes, dict]:
    image = candidate / "ramdisk-fat.img"
    image_bytes = image.read_bytes()
    if len(image_bytes) != manifest.get("fat_image_bytes") or sha256(image_bytes) != manifest.get("fat_image_sha256"):
        raise SystemExit("FAT image size/hash differs from the candidate manifest")
    if manifest.get("fat_filesystem") != "FAT16":
        raise SystemExit("Candidate manifest does not identify FAT16")
    validate_fat16(image_bytes)
    records = manifest.get("payload_files", [])
    expected = {
        "EFI/UniXNU/unixnu.toml", "EFI/UniXNU/Image", "EFI/UniXNU/msm8996-gree-g0345d.dtb",
        "EFI/UniXNU/debian-initrd.cpio.xz", "EFI/UniXNU/provenance/debian-rootfs-manifest.json",
        "EFI/UniXNU/provenance/debian-sources.lock", "EFI/UniXNU/provenance/linux-sources.lock",
        "EFI/UniXNU/provenance/linux-board.patch", "EFI/UniXNU/provenance/kernel.config",
    }
    if len(records) != len(expected) or {record.get("path") for record in records} != expected:
        raise SystemExit("Candidate FAT file set is incomplete or unexpected")
    recovered, recovered_paths = {}, {}
    for index, record in enumerate(records):
        path = record["path"]
        if not path.startswith("EFI/UniXNU/") or ".." in Path(path).parts:
            raise SystemExit(f"Unsafe path in payload manifest: {path}")
        destination = temp / f"{index:02d}-{Path(path).name}"
        subprocess.run(["mcopy", "-i", str(image), f"::/{path}", str(destination)], check=True)
        data = destination.read_bytes()
        if len(data) != record.get("bytes") or sha256(data) != record.get("sha256"):
            raise SystemExit(f"Independent FAT readback mismatch: {path}")
        recovered[path] = data
        recovered_paths[path] = destination

    config = tomllib.loads(recovered["EFI/UniXNU/unixnu.toml"].decode("utf-8"))
    entries = config.get("entry", [])
    linux = [entry for entry in entries if entry.get("id") == "linux-debian"]
    if config.get("version") != 1 or config.get("boot", {}).get("default") != "exit":
        raise SystemExit("UEFI config version/default is unsafe or unsupported")
    if len(linux) != 1 or linux[0].get("type") != "linux" or not linux[0].get("confirm"):
        raise SystemExit("UEFI Linux entry must be unique and require explicit confirmation")
    if linux[0].get("path") != "Image" or linux[0].get("dtb") != "msm8996-gree-g0345d.dtb" or linux[0].get("initrd") != "debian-initrd.cpio.xz":
        raise SystemExit("UEFI Linux entry paths do not match the candidate files")

    root_manifest = json.loads(recovered["EFI/UniXNU/provenance/debian-rootfs-manifest.json"])
    lock = tomllib.loads(recovered["EFI/UniXNU/provenance/debian-sources.lock"].decode("utf-8"))
    source = lock.get("debian", {})
    if root_manifest.get("schema") != 1 or root_manifest.get("distribution") != "Debian GNU/Linux":
        raise SystemExit("Embedded Debian rootfs manifest is unsupported")
    if (root_manifest.get("architecture"), root_manifest.get("suite"), root_manifest.get("version")) != (source.get("architecture"), source.get("suite"), source.get("version")):
        raise SystemExit("Embedded Debian rootfs manifest differs from its source lock")
    if root_manifest.get("oci") != {key: source[key] for key in OCI_KEYS}:
        raise SystemExit("Embedded Debian OCI digests differ from debian/sources.lock")
    if root_manifest.get("storage_mounts") is not False or root_manifest.get("network_enabled") is not False:
        raise SystemExit("Debian runtime manifest permits storage or networking")
    if sha256(recovered["EFI/UniXNU/provenance/debian-rootfs-manifest.json"]) != manifest.get("debian_rootfs_manifest_sha256"):
        raise SystemExit("Debian rootfs manifest hash differs from candidate manifest")

    linux_lock_bytes = recovered["EFI/UniXNU/provenance/linux-sources.lock"]
    linux_lock_text = linux_lock_bytes.decode("utf-8")
    linux_lock = tomllib.loads(linux_lock_text)
    linux_commit, linux_archive_sha = linux_source_pins(linux_lock_text)
    if linux_commit != manifest.get("kernel_source_commit") or linux_archive_sha != manifest.get("kernel_source_archive_sha256"):
        raise SystemExit("Linux source pin differs from the candidate manifest")
    if sha256(linux_lock_bytes) != manifest.get("linux_source_lock_sha256"):
        raise SystemExit("Linux source lock hash differs from the candidate manifest")
    build_lock = linux_lock.get("l002_build", {})
    if build_lock.get("variant") != manifest.get("linux_build_variant") or build_lock.get("variant") != "L002-debian-xz":
        raise SystemExit("Embedded Linux build lock is not the L002 Debian XZ variant")
    config_bytes = recovered["EFI/UniXNU/provenance/kernel.config"]
    config_lines = config_bytes.decode("utf-8").splitlines()
    if sha256(config_bytes) != manifest.get("kernel_config_sha256") or not {"CONFIG_EFI_STUB=y", "CONFIG_BLK_DEV_INITRD=y", "CONFIG_RD_XZ=y"}.issubset(config_lines):
        raise SystemExit("Packaged kernel config hash or required settings are invalid")
    if build_lock.get("kernel_config_sha256") != sha256(config_bytes):
        raise SystemExit("Embedded L002 source lock does not bind the kernel config")
    board_patch_sha = sha256(recovered["EFI/UniXNU/provenance/linux-board.patch"])
    if board_patch_sha != linux_lock.get("target", {}).get("board_patch_sha256") or board_patch_sha != build_lock.get("linux_board_patch_sha256"):
        raise SystemExit("Embedded Linux board patch differs from the L002 source/build lock")

    kernel = recovered["EFI/UniXNU/Image"]
    if len(kernel) < 64 or kernel[0x38:0x3C] != b"ARM\x64":
        raise SystemExit("UEFI kernel is not an arm64 Linux Image")
    if sha256(kernel) != manifest.get("kernel_image_sha256") or build_lock.get("kernel_image_sha256") != sha256(kernel):
        raise SystemExit("L002 kernel Image hash differs from its manifest/source lock")
    dtb = recovered["EFI/UniXNU/msm8996-gree-g0345d.dtb"]
    if sha256(dtb) != manifest.get("dtb_sha256") or build_lock.get("dtb_sha256") != sha256(dtb):
        raise SystemExit("L002 DTB hash differs from its manifest/source lock")
    dtb_report = validate_dtb(dtb)
    compression, cpio = unpack_initrd(recovered_paths["EFI/UniXNU/debian-initrd.cpio.xz"])
    initrd_report = inspect_newc(cpio)
    rootfs_initrd = root_manifest.get("initramfs", {})
    if compression != "xz" or (len(cpio), sha256(cpio)) != (rootfs_initrd.get("cpio_bytes"), rootfs_initrd.get("cpio_sha256")):
        raise SystemExit("XZ initramfs differs from the Debian rootfs CPIO digest")
    if initrd_report["init_sha256"] != root_manifest.get("init", {}).get("sha256") or initrd_report["init_bytes"] != root_manifest.get("init", {}).get("bytes"):
        raise SystemExit("Embedded /init differs from the Debian source manifest")
    if (initrd_report["cpio_bytes"], initrd_report["cpio_sha256"]) != (manifest.get("initramfs_cpio_bytes"), manifest.get("initramfs_cpio_sha256")):
        raise SystemExit("Initramfs content differs from the candidate manifest")
    if initrd_report["init_sha256"] != manifest.get("init_sha256"):
        raise SystemExit("/init digest differs from the candidate manifest")
    if manifest.get("schema") != 4 or manifest.get("outer_container") is not None:
        raise SystemExit("Inner candidate manifest schema/container status is invalid")
    if manifest.get("device_boot_ready") is not False or manifest.get("device_boot_performed") is not False:
        raise SystemExit("Unsafe device status in inner candidate manifest")
    return image_bytes, {"fat_files_verified": len(records), "dtb": dtb_report, "initramfs": initrd_report}


def deterministic_gzip(data: bytes) -> bytes:
    target = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", compresslevel=9, fileobj=target, mtime=0) as stream:
        stream.write(data)
    return target.getvalue()


def verify_outer(boot_path: Path, template_path: Path, fat: bytes,
                 uefi_fd_path: Path | None, android_dtb_path: Path | None) -> dict:
    template = template_path.read_bytes()
    boot = boot_path.read_bytes()
    if sha256(template) != TEMPLATE_SHA256:
        raise SystemExit("Outer wrapper source is not the pinned M34-v177split image")
    if template[:8] != b"ANDROID!" or boot[:8] != b"ANDROID!" or len(template) != 79_945_728:
        raise SystemExit("Outer container source is not the expected Android-v0 M34 image")
    template_values = struct.unpack_from("<10I", template, 8)
    expected_template = (54_773_873, 0x80008000, RAMDISK_BYTES, 0x81000000, 0, 0x80F00000, 0x80000100, PAGE, 0)
    if template_values[:9] != expected_template:
        raise SystemExit(f"Pinned M34 template header differs from its recorded layout: {template_values[:9]}")

    if (uefi_fd_path is None) != (android_dtb_path is None):
        raise SystemExit("Independent UEFI validation requires both --uefi-fd and --android-dtb")
    if uefi_fd_path is None:
        kernel = template[PAGE:PAGE + template_values[0]]
        kernel_source = "pinned-template"
        firmware_report = None
    else:
        fd = uefi_fd_path.read_bytes()
        android_dtb = android_dtb_path.read_bytes()
        compressed_fd = deterministic_gzip(fd)
        kernel = compressed_fd + android_dtb
        decoder = zlib.decompressobj(16 + zlib.MAX_WBITS)
        expanded = decoder.decompress(kernel)
        if not decoder.eof or decoder.unconsumed_tail or expanded != fd or decoder.unused_data != android_dtb:
            raise SystemExit("Gzip UEFI payload or appended Android multi-DTB failed independent reconstruction")
        kernel_source = "rebuilt-uefi-fd-plus-android-dtb"
        firmware_report = {
            "uefi_fd_bytes": len(fd), "uefi_fd_sha256": sha256(fd),
            "gzip_bytes": len(compressed_fd), "gzip_sha256": sha256(compressed_fd),
            "android_dtb_bytes": len(android_dtb), "android_dtb_sha256": sha256(android_dtb),
            "gzip_expanded_bytes": len(expanded), "gzip_expanded_sha256": sha256(expanded),
        }

    values = struct.unpack_from("<10I", boot, 8)
    if values[0] != len(kernel) or values[1] != template_values[1] or values[2] != len(fat):
        raise SystemExit(f"Android-v0 sizes or kernel load address differ from the reconstructed payload: {values[:4]}")
    if values[4:9] != template_values[4:9]:
        raise SystemExit(f"Android-v0 secondary-stage, tags, page-size or DT fields changed unexpectedly: {values[4:9]}")
    header = bytearray(template[:PAGE])
    struct.pack_into("<I", header, 8, len(kernel))
    struct.pack_into("<I", header, 8 + 2 * 4, len(fat))
    struct.pack_into("<I", header, 8 + 3 * 4, values[3])
    offset = PAGE + align(values[0], PAGE)
    expected_image_bytes = offset + len(fat)
    if len(boot) != expected_image_bytes:
        raise SystemExit("Android-v0 ramdisk file range or total image size is invalid")
    if boot[PAGE:PAGE + values[0]] != kernel:
        raise SystemExit("Android-v0 kernel payload differs from its independently reconstructed source")
    if any(boot[PAGE + values[0]:offset]):
        raise SystemExit("Android-v0 kernel page padding contains unexpected bytes")
    if boot[offset:] != fat:
        raise SystemExit("Android-v0 ramdisk file range is invalid")
    digest = hashlib.sha1()
    for blob in (kernel, fat):
        digest.update(struct.pack("<I", len(blob)))
        digest.update(blob)
    boot_id = digest.digest() + bytes(12)
    if boot[576:608] != boot_id:
        raise SystemExit("Android boot ID does not match kernel and ramdisk contents")
    header[576:608] = boot_id
    if boot[:PAGE] != header:
        raise SystemExit("Android-v0 header contains changes beyond the payload sizes, ramdisk address and boot ID")
    kernel_range = (values[1], values[1] + align(values[0], PAGE))
    ramdisk_range = (values[3], values[3] + align(values[2], PAGE))
    overlap = kernel_range[0] < ramdisk_range[1] and ramdisk_range[0] < kernel_range[1]
    historical_conflicts = [
        {"name": name, "range": [hex(start), hex(end)]}
        for name, start, end in HISTORICAL_RESERVED_RANGES
        if ramdisk_range[0] < end and start < ramdisk_range[1]
    ]
    in_recorded_dram = RECORDED_DRAM_RANGE[0] <= ramdisk_range[0] and ramdisk_range[1] <= RECORDED_DRAM_RANGE[1]
    return {"format": "Android boot image v0", "bytes": len(boot), "sha256": sha256(boot),
            "template_sha256": TEMPLATE_SHA256, "kernel_bytes": values[0], "ramdisk_bytes": values[2],
            "ramdisk_offset": offset, "boot_id_sha1": boot_id[:20].hex(),
            "kernel_source": kernel_source, "firmware_payload": firmware_report,
            "kernel_physical_range": [hex(kernel_range[0]), hex(kernel_range[1])],
            "ramdisk_physical_range": [hex(ramdisk_range[0]), hex(ramdisk_range[1])],
            "historical_memory_map_screen": {
                "recorded_dram_range": [hex(RECORDED_DRAM_RANGE[0]), hex(RECORDED_DRAM_RANGE[1])],
                "ramdisk_within_recorded_dram": in_recorded_dram,
                "ramdisk_intersects_historical_regions": historical_conflicts,
                "interpretation": "Historical-map screening only; an unlisted interval is not proof of runtime availability",
            },
            "header_load_ranges_overlap": overlap, "runtime_memory_map_proven": False}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate_dir", type=Path)
    parser.add_argument("--boot-image", type=Path, help="optional full Android-v0 wrapper")
    parser.add_argument("--template-boot-image", type=Path, help="pinned M34 wrapper used to build --boot-image")
    parser.add_argument("--uefi-fd", type=Path, help="firmware FD used to reconstruct the generated kernel payload")
    parser.add_argument("--android-dtb", type=Path, help="Android multi-DTB appended to the UEFI gzip stream")
    parser.add_argument("--report", type=Path, help="write the independent report as JSON")
    args = parser.parse_args()
    if args.template_boot_image and not args.boot_image:
        parser.error("--template-boot-image requires --boot-image")
    if (args.uefi_fd is None) != (args.android_dtb is None):
        parser.error("--uefi-fd and --android-dtb must be supplied together")
    candidate = args.candidate_dir.resolve(strict=True)
    manifest = json.loads((candidate / "ramdisk-manifest.json").read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory(prefix="g0345d-debian-independent-verify-") as temp_name:
        fat, payload_report = verify_candidate(candidate, manifest, Path(temp_name))
    outer = verify_outer(args.boot_image.resolve(strict=True), args.template_boot_image.resolve(strict=True), fat,
                         args.uefi_fd.resolve(strict=True) if args.uefi_fd else None,
                         args.android_dtb.resolve(strict=True) if args.android_dtb else None) if args.boot_image else None
    report = {"verification": "passed", "fat_image_sha256": sha256(fat), **payload_report,
              "outer_container": outer, "device_boot_ready": False, "device_boot_performed": False,
              "open_host_gates": ["reproducible UEFI source closure"],
              "open_device_gates": ["runtime physical load ranges and memory ownership", "runtime DT selection/fixups", "FDT and LoadFile2 lifetimes", "physical Linux log channel"]}
    if outer and outer["header_load_ranges_overlap"]:
        report["open_device_gates"].append("M34 Android header kernel and ramdisk load ranges overlap")
    rendered = json.dumps(report, indent=2, sort_keys=True) + "\n"
    if args.report:
        report_path = args.report.resolve()
        if report_path.exists():
            raise SystemExit(f"Refusing to overwrite verification report: {report_path}")
        report_path.parent.mkdir(parents=True, exist_ok=True)
        with report_path.open("x", encoding="utf-8") as stream:
            stream.write(rendered)
    print(rendered, end="")


if __name__ == "__main__":
    main()
