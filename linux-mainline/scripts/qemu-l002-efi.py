#!/usr/bin/env python3
"""Boot the v3 UniXNU EFI application and Debian payload on QEMU virt only."""
import argparse
import gzip
import hashlib
import json
import lzma
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import tempfile
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
V3 = ROOT / "experiments/L002-debian/candidate-debian-ramonly-xz-v3"
BOOT = "bdf8ecb54e75ae4d675e692e576c2a9d7056149fe671c5314346a3ad87060fa0"
FD = "f40b921bc6e8d86fd4c253767e0db9f45a6e02d6fedd59c3417be81ca95a01ec"
LOADER = "43d15d311c2529a02c17ba3099b4209a3f10be2c69132989e0054f06bb6f8bd5"
BIOS = "6d5ecca67c69259edcca216312edba4526b4a24b63348275e858fc7647110fd5"
MODEL = "L002-QEMU-virt-explicit-FDT"
MACHINE = "virt,gic-version=3,acpi=off"
KERNEL = "7.3.8-g0345d-l002-debian-xz"
ARGS = "console=ttyAMA0,115200n8 rdinit=/init loglevel=7"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def extract_v3(work):
    # Fixed, hash-locked v3 layout, not a general Android or FFS parser.
    boot = (V3 / "boot-debian-l002.img").read_bytes()
    check(digest(boot) == BOOT, "Unexpected v3 Android image")
    size, _, fat_size = struct.unpack_from("<III", boot, 8)
    fat = boot[4096 + (size + 4095) // 4096 * 4096:]
    manifest = json.loads((V3 / "ramdisk-manifest.json").read_text())
    check(len(fat) == fat_size and digest(fat) == manifest["fat_image_sha256"], "Wrong v3 FAT")
    (work / "test.img").write_bytes(fat)
    fd = gzip.decompress(boot[4096:4096 + 3444170])
    check(digest(fd) == FD, "Unexpected compressed firmware")

    # The GUID also occurs in PrePi code. Match the FV_IMAGE file, then its
    # GUID-defined LZMA section. The UI section precedes the PE32 section.
    file_guid = uuid.UUID("9e21fd93-9c72-4c15-8c4b-e77f1db2d792").bytes_le
    section = fd.index(file_guid) + 24
    length = int.from_bytes(fd[section:section + 3], "little")
    codec = uuid.UUID("ee4e5898-3914-4259-9d6e-dc7bd79403cf").bytes_le
    check(fd[section + 3:section + 20] == b"\x02" + codec, "Missing FVMAIN LZMA section")
    start = section + struct.unpack_from("<H", fd, section + 20)[0]
    fv = lzma.decompress(fd[start:section + length], format=lzma.FORMAT_ALONE)
    guid = uuid.UUID("9b665204-a133-47a2-9396-9e2b370a4e25").bytes_le
    pe = fv.index(guid) + 24
    check(fv[pe + 3] == 0x15, "Missing application UI section")
    pe += (int.from_bytes(fv[pe:pe + 3], "little") + 3) & ~3
    check(fv[pe + 3] == 0x10, "Missing application PE32 section")
    loader = fv[pe + 4:pe + int.from_bytes(fv[pe:pe + 3], "little")]
    check(digest(loader) == LOADER, "UniXNU.efi differs from the clean RELEASE build")
    (work / "BOOTAA64.EFI").write_bytes(loader)
    return manifest


def prepare(work, base):
    manifest = extract_v3(work)
    hashes = {r["path"]: r["sha256"] for r in manifest["payload_files"]}

    def run(*command):
        subprocess.run(command, cwd=work, check=True)

    def read_fat(name):
        path = "EFI/UniXNU/" + name
        data = subprocess.check_output(["mtype", "-i", "test.img", "::/" + path], cwd=work)
        check(digest(data) == hashes[path], f"FAT readback failed for {name}")
        return data

    # Generate a matching virtual DT with a marker absent from the firmware DT.
    run(*base, "-machine", MACHINE + ",dtb-randomness=off,dumpdtb=virt.dtb")
    run("fdtput", "-t", "s", "virt.dtb", "/", "model", MODEL)
    config = read_fat("unixnu.toml")
    check(config.count(b"ttyMSM0") == 1, "Missing board console setting")
    (work / "test.toml").write_bytes(config.replace(b"ttyMSM0", b"ttyAMA0"))
    run("mmd", "-i", "test.img", "::/EFI/BOOT")
    for src, dst in (("BOOTAA64.EFI", "BOOT/BOOTAA64.EFI"),
                     ("test.toml", "UniXNU/unixnu.toml"),
                     ("virt.dtb", "UniXNU/msm8996-gree-g0345d.dtb")):
        run("mcopy", "-o", "-i", "test.img", src, "::/EFI/" + dst)
    return {"v3_android": BOOT, "v3_fat": manifest["fat_image_sha256"], "v3_fd": FD,
            "UniXNU.efi": LOADER, "QEMU_EFI.fd": BIOS, "Image": digest(read_fat("Image")),
            "debian-initrd.cpio.xz": digest(read_fat("debian-initrd.cpio.xz")),
            "virt_dtb": digest((work / "virt.dtb").read_bytes()),
            "virt_config": digest((work / "test.toml").read_bytes())}


def exercise(work, command, log_path):
    data = bytearray()
    deadline = time.monotonic() + 90
    with log_path.open("xb") as log, subprocess.Popen(
        command, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, bufsize=0
    ) as proc:
        def expect(marker):
            until = marker.encode()
            while until not in data:
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not select.select([proc.stdout], [], [], remaining)[0]:
                    raise SystemExit(f"Timeout waiting for {marker!r}, see {log_path}")
                chunk = os.read(proc.stdout.fileno(), 16384)
                check(chunk, f"QEMU exited before {marker!r}, see {log_path}")
                data.extend(chunk)
                log.write(chunk)
                log.flush()

        try:
            # Only the serial pipe of this disposable VM receives these keys.
            expect("UNIXNU: menu: shown")
            proc.stdin.write(b"1")
            expect("Start Debian RAM-only trial?")
            time.sleep(1)  # Menu.c drains buffered input for the first 500 ms.
            proc.stdin.write(b"\r")
            expect("13.8\r\n")
            expect("/# ")
            proc.stdin.write(b"printf 'L002-RUN %s %s %s %s\\n' \"$(uname -r)\" "
                             b"\"$(dpkg --print-architecture)\" \"$(cat /proc/1/comm)\" "
                             b"\"$(cat /sys/firmware/efi/fw_platform_size)\"\n")
            expect(f"L002-RUN {KERNEL} arm64 bash 64")
            proc.stdin.write(b"cat /proc/mounts; printf 'L002-%s\\n' MOUNTS-END\n")
            expect("\nL002-MOUNTS-END")
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
    return bytes(data)


def validate(data):
    # Bash toggles bracketed paste before printing a command's result.
    text = re.sub(r"\x1b\[[0-9;=?]*[a-zA-Z]", "", data.decode(errors="replace")).replace("\r", "")
    markers = [r"UNIXNU: menu: confirmed 'linux-debian'", r"UNIXNU: dt: installed \d+ bytes",
               r"16742056 bytes on LoadFile2 initrd media", r"UNIXNU: boot: starting \\EFI\\UniXNU\\Image",
               "Linux version " + re.escape(KERNEL), "Machine model: " + MODEL, r"efi: EFI v\d",
               r"efi: .*\bINITRD=0x", "Kernel command line: " + re.escape(ARGS) + "$",
               "Run /init as init process", "G0345D L002 Debian init entering userspace",
               "G0345D Debian arm64 minbase userspace", r"^13\.8$",
               "^L002-RUN " + re.escape(KERNEL) + " arm64 bash 64$", "^L002-MOUNTS-END$"]
    pos = 0
    for pattern in markers:
        match = re.search(pattern, text[pos:], re.MULTILINE)
        check(match, "Missing or out-of-order VM evidence: " + pattern)
        pos += match.end()
    check(not re.search(r"Kernel panic|Oops:|mount .* failed|exec .* failed|Initramfs unpacking failed",
                        text), "Guest error in boot log")
    mounts = re.findall(r"^(\S+) (/\S*) (\S+) \S+ \d+ \d+$", text, re.MULTILINE)
    check({(p, fs) for _, p, fs in mounts} >= {("/proc", "proc"), ("/sys", "sysfs"), ("/dev", "devtmpfs")}
          and all(fs in {"rootfs", "ramfs", "tmpfs", "devtmpfs", "proc", "sysfs"} for _, _, fs in mounts),
          f"Unexpected guest mounts: {mounts}")
    return {"mounts": mounts, "bash_job_control_warning": "no job control" in text}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bios", type=Path, required=True, help="Ubuntu QEMU_EFI.fd, see the experiment README")
    parser.add_argument("--out", type=Path, required=True, help="new directory for serial.log and result.json")
    args = parser.parse_args()
    bios = args.bios.resolve(strict=True)
    check(digest(bios.read_bytes()) == BIOS, "Unexpected QEMU firmware")
    args.out.mkdir(parents=True, exist_ok=False)
    base = ["qemu-system-aarch64", "-cpu", "cortex-a57", "-smp", "4", "-m", "1G", "-display", "none",
            "-monitor", "none", "-nic", "none", "-no-reboot", "-bios", str(bios)]
    with tempfile.TemporaryDirectory(prefix="l002-virt-") as directory:
        work = Path(directory)
        inputs = prepare(work, base)
        command = base + ["-machine", MACHINE, "-serial", "stdio", "-drive",
                          "if=none,id=esp,file=test.img,format=raw,readonly=on",
                          "-device", "virtio-blk-pci,drive=esp"]
        data = exercise(work, command, args.out / "serial.log")
    result = {**validate(data), "sha256": inputs, "serial_sha256": digest(data),
              "qemu_version": subprocess.check_output([base[0], "--version"], text=True).splitlines()[0],
              "machine": MACHINE, "cpu": "cortex-a57", "cpus": 4, "memory_mib": 1024,
              "kernel": KERNEL, "debian": "13.8 arm64", "pid1_after_exec": "bash",
              "explicit_dtb_model": MODEL, "efi_initrd": "UniXNU LoadFile2",
              "media": "temporary read-only virtio FAT", "network": False,
              "g0345d_firmware_booted": False, "device_boot_performed": False,
              "runtime_memory_map_proven": False, "device_boot_ready": False}
    (args.out / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print("L002 QEMU EFI: UniXNU, explicit virtual FDT, LoadFile2, Debian arm64 and mounts verified")


if __name__ == "__main__":
    main()
