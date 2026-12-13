#!/usr/bin/env python3
"""Build an Android-v0 wrapper for the G0345D UEFI and Debian RAM-only payload."""
from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import os
import struct
import tempfile
from pathlib import Path

PAGE = 4096
RAMDISK_SIZE = 24 * 1024 * 1024
IMAGE_SIZE = 79_945_728
TEMPLATE_SHA256 = "56a2c1dca6900c3d4fdfef504608836f5fb3661160f26db1174f69d141317315"
TEMPLATE_KERNEL_SIZE = 54_773_873


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def boot_id(kernel: bytes, ramdisk: bytes) -> bytes:
    digest = hashlib.sha1()
    for component in (kernel, ramdisk):
        digest.update(struct.pack("<I", len(component)))
        digest.update(component)
    return digest.digest() + bytes(12)


def deterministic_gzip(data: bytes) -> bytes:
    target = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", compresslevel=9, fileobj=target, mtime=0) as stream:
        stream.write(data)
    return target.getvalue()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate_dir", type=Path)
    parser.add_argument("--template", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--uefi-fd", type=Path, help="RELEASE firmware FD to gzip before appending the Android DTB")
    parser.add_argument("--android-dtb", type=Path, help="G0345D Android multi-DTB appended to the UEFI gzip stream")
    parser.add_argument("--ramdisk-load-address", type=lambda value: int(value, 0), required=True,
                        help="explicit Android-v0 ramdisk load address; ownership must be established separately")
    args = parser.parse_args()

    if (args.uefi_fd is None) != (args.android_dtb is None):
        parser.error("--uefi-fd and --android-dtb must be supplied together")

    candidate = args.candidate_dir.resolve(strict=True)
    template_path = args.template.resolve(strict=True)
    output = args.output.resolve()
    if output.exists():
        raise SystemExit(f"Refusing to overwrite boot candidate: {output}")
    fat_path = candidate / "ramdisk-fat.img"
    fat = fat_path.read_bytes()
    candidate_manifest = json.loads((candidate / "ramdisk-manifest.json").read_text(encoding="utf-8"))
    if candidate_manifest.get("schema") != 4 or candidate_manifest.get("linux_build_variant") != "L002-debian-xz" or candidate_manifest.get("fat_image_sha256") != sha256(fat):
        raise SystemExit("Candidate FAT does not match its source manifest")
    if len(fat) != RAMDISK_SIZE:
        raise SystemExit("L002 requires an exact 24 MiB FAT16 ramdisk payload")

    template = template_path.read_bytes()
    if sha256(template) != TEMPLATE_SHA256 or len(template) != IMAGE_SIZE or template[:8] != b"ANDROID!":
        raise SystemExit("Template is not the pinned M34-v177split Android-v0 image")
    template_values = struct.unpack_from("<10I", template, 8)
    expected = (TEMPLATE_KERNEL_SIZE, 0x80008000, RAMDISK_SIZE, 0x81000000, 0, 0x80F00000, 0x80000100, PAGE, 0)
    if template_values[:9] != expected:
        raise SystemExit("Pinned template Android-v0 header differs from the recorded M34 layout")
    if PAGE + ((TEMPLATE_KERNEL_SIZE + PAGE - 1) // PAGE) * PAGE != 0x343E000 or 0x343E000 + RAMDISK_SIZE != len(template):
        raise SystemExit("Pinned template has unexpected kernel padding or ramdisk file range")

    if args.uefi_fd:
        fd_path = args.uefi_fd.resolve(strict=True)
        dtb_path = args.android_dtb.resolve(strict=True)
        fd = fd_path.read_bytes()
        android_dtb = dtb_path.read_bytes()
        compressed_fd = deterministic_gzip(fd)
        kernel = compressed_fd + android_dtb
        kernel_source = {
            "format": "deterministic gzip(RELEASE UEFI FD, level 9, mtime 0) + appended Android G0345D multi-DTB",
            "uefi_fd_path": str(fd_path),
            "uefi_fd_bytes": len(fd),
            "uefi_fd_sha256": sha256(fd),
            "gzip_bytes": len(compressed_fd),
            "gzip_sha256": sha256(compressed_fd),
            "android_dtb_path": str(dtb_path),
            "android_dtb_bytes": len(android_dtb),
            "android_dtb_sha256": sha256(android_dtb),
        }
    else:
        kernel = template[PAGE:PAGE + template_values[0]]
        kernel_source = {
            "format": "kernel payload preserved from pinned M34 template",
            "uefi_fd_sha256": None,
            "android_dtb_sha256": None,
        }

    kernel_address = template_values[1]
    ramdisk_address = args.ramdisk_load_address
    kernel_range = [kernel_address, kernel_address + ((len(kernel) + PAGE - 1) // PAGE) * PAGE]
    ramdisk_range = [ramdisk_address, ramdisk_address + ((len(fat) + PAGE - 1) // PAGE) * PAGE]
    overlap = kernel_range[0] < ramdisk_range[1] and ramdisk_range[0] < kernel_range[1]
    if overlap:
        raise SystemExit(f"Android header load ranges overlap: kernel={kernel_range!r}, ramdisk={ramdisk_range!r}")

    ramdisk_offset = PAGE + ((len(kernel) + PAGE - 1) // PAGE) * PAGE
    header = bytearray(template[:PAGE])
    struct.pack_into("<I", header, 8, len(kernel))
    struct.pack_into("<I", header, 8 + 2 * 4, len(fat))
    struct.pack_into("<I", header, 8 + 3 * 4, ramdisk_address)
    header[576:608] = boot_id(kernel, fat)
    result = bytes(header) + kernel + bytes(ramdisk_offset - PAGE - len(kernel)) + fat
    if len(result) != ramdisk_offset + len(fat) or result[PAGE:PAGE + len(kernel)] != kernel or result[ramdisk_offset:] != fat:
        raise SystemExit("Android-v0 wrapper readback invariants failed")
    if header[576:608] != boot_id(result[PAGE:PAGE + len(kernel)], result[ramdisk_offset:]):
        raise SystemExit("Android-v0 boot ID calculation failed")

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(prefix="g0345d-debian-boot-", dir=output.parent, delete=False) as stream:
        temp_path = Path(stream.name)
        stream.write(result)
        stream.flush()
        os.fsync(stream.fileno())
    if output.exists():
        temp_path.unlink()
        raise SystemExit(f"Refusing to overwrite boot candidate: {output}")
    os.rename(temp_path, output)
    if output.read_bytes() != result:
        raise SystemExit("Android-v0 image readback mismatch")

    manifest = {
        "schema": 2,
        "artifact_type": "Android-v0 wrapper around the rebuilt G0345D UEFI payload and L002 Debian FAT initrd",
        "output": str(output),
        "template_sha256": TEMPLATE_SHA256,
        "kernel_payload_bytes": len(kernel),
        "kernel_payload_sha256": sha256(kernel),
        "kernel_source": kernel_source,
        "ramdisk_bytes": len(fat),
        "ramdisk_sha256": sha256(fat),
        "ramdisk_file_offset": ramdisk_offset,
        "image_bytes": len(result),
        "image_sha256": sha256(result),
        "boot_id_sha1": header[576:596].hex(),
        "header_load_addresses": {"kernel": hex(kernel_address), "ramdisk": hex(ramdisk_address)},
        "header_kernel_range": [hex(value) for value in kernel_range],
        "header_ramdisk_range": [hex(value) for value in ramdisk_range],
        "header_ranges_overlap": overlap,
        "runtime_memory_map_proven": False,
        "device_boot_ready": False,
        "device_boot_performed": False,
    }
    manifest_path = output.with_suffix(output.suffix + ".json")
    if manifest_path.exists():
        raise SystemExit(f"Refusing to overwrite outer manifest: {manifest_path}")
    with manifest_path.open("x", encoding="utf-8") as stream:
        json.dump(manifest, stream, indent=2, sort_keys=True)
        stream.write("\n")
    print(json.dumps(manifest, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
