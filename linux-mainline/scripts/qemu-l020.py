#!/usr/bin/env python3
"""Test the L020 launch function on QEMU virt, then check tty1 pixels, not serial echoes."""
import argparse
import json
from pathlib import Path
import re
import runpy
import select
import socket
import subprocess
import tempfile
import time

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
L2 = runpy.run_path(str(ROOT / "scripts/qemu-l002-efi.py"))
check = L2["check"]
sha = L2["digest"]
AUDIT = runpy.run_path(str(ROOT / "scripts/check-l002-map.py"))["audit"]
WIDTH, HEIGHT, STRIDE = 1080, 2160, 3240
MODEL = "L020-QEMU-virt-fbcon"
KERNEL = "7.3.8-g0345d-l020"
EXPECTED = ["fb0: simplefb registered!", "Run /init as init process", "G0345D L020 /init PID 1",
            "Linux " + KERNEL + " aarch64", "Debian 13.8 arm64", "L020 / #", "L020 MODEL L020-QEMU-virt-fbcon", "L020 ONLINE 0",
            "L020 MemTotal:", "L020 MemAvailable:", "L020 INVENTORY BEGIN", "L020 HEARTBEAT +5s", "L020 HEARTBEAT +30s", "L020 INVENTORY END", "L020 PANIC 0", "L020 OOPS 1", "L020 HEARTBEAT +90s"]


def read_screen(frame, font):
    """Match each 8x16 cell against the pinned kernel font. Keep unknowns visible."""
    check(len(frame) == STRIDE * HEIGHT, "Short framebuffer read")
    check(sha(font) == "87e0693fb9ae7f342710cf230e76df0ec213988f833a7d82cb01db5de54cf20d",
          "Unexpected VGA8x16 source")
    bitmap = bytes(int(h, 16) for h in re.findall(rb"^\s*(0x[0-9a-fA-F]{2}),", font, re.M))
    check(len(bitmap) == 4096, "Invalid font")
    glyphs = {bytes((b >> i) & 1 for b in bitmap[16*c:16*c+16] for i in range(7, -1, -1)): chr(c)
              for c in range(32, 127)}
    pixels = frame[0::3].translate(bytes([0] + [1] * 255))
    lines = []
    for top in range(0, HEIGHT, 16):
        rows = [pixels[y*WIDTH:(y+1)*WIDTH] for y in range(top, top+16)]
        lines.append("".join(glyphs.get(b"".join(row[x:x+8] for row in rows), "\ufffd")
                             for x in range(0, WIDTH, 8)).rstrip())
    return "\n".join(lines).rstrip() + "\n"


def setup(args, tmp, base):
    pins = json.loads((ROOT / "experiments/L020-probe/fat.json").read_text())["sha256"]
    boot = args.image.read_bytes()
    check(args.screen_only, "Requires --screen-only")
    adapter = args.image.parent/"BOOTAA64.EFI"
    vm=adapter.read_bytes()
    if args.panic_test:
        # Only the transient QEMU ESP gets invalid init paths.
        old="rdinit=/init loglevel=8"
        new="rdinit=/bad init=/bad".ljust(len(old))
        check(vm.count(old.encode("utf-16le"))==1,"Unexpected VM command line")
        vm=vm.replace(old.encode("utf-16le"),new.encode("utf-16le"))
    (tmp/"BOOTAA64.EFI").write_bytes(vm)
    audit = {"ramdisk_sha256":sha(boot[-0x1800000:])}
    check(audit["ramdisk_sha256"]=="3be40034c350c90924e2bf0238882fd09fa4a8ca7c659b16240007cab15fe6d6","Unexpected FAT")
    fat = tmp / "test.img"
    fat.write_bytes(boot[-24 * 1024 * 1024:])
    for name in ("Image", "debian-initrd.cpio.xz", "unixnu.toml", "msm8996-gree-g0345d.dtb"):
        data = subprocess.check_output(["mtype", "-i", fat, "::/EFI/UniXNU/" + name])
        check(sha(data) == pins[name], "FAT file mismatch: " + name)

    def run(*cmd):
        subprocess.run(cmd, cwd=tmp, check=True)

    overlay = args.build / "out/simplefb.dtbo"
    check(sha(overlay.read_bytes()) == json.loads((ROOT / "experiments/L020-probe/fat.json").read_text())["simplefb"], "Unexpected DT overlay")
    run(*base, "-machine", L2["MACHINE"] + ",dtb-randomness=off,dumpdtb=base.dtb")
    run("fdtoverlay", "-i", "base.dtb", "-o", "virt.dtb", overlay)
    run("fdtput", "-t", "s", "virt.dtb", "/", "model", MODEL)
    run("mmd", "-i", "test.img", "::/EFI/BOOT")
    run("mcopy", "-i", "test.img", "BOOTAA64.EFI", "::/EFI/BOOT/BOOTAA64.EFI")
    run("mcopy", "-o", "-i", "test.img", "virt.dtb", "::/EFI/UniXNU/msm8996-gree-g0345d.dtb")
    return {"image": sha(boot), "fat": audit["ramdisk_sha256"], "Image": pins["Image"],
            "debian-initrd.cpio.xz": pins["debian-initrd.cpio.xz"], "vm_adapter": sha(vm),
            "QEMU_EFI.fd": L2["BIOS"], "virtual_dtb": sha((tmp / "virt.dtb").read_bytes()),
            "launch_source": sha((ROOT/"experiments/L020-probe/src/Launch.c").read_bytes())}


def capture(tmp, proc, font):
    # Read only the test VM's declared display surface over its private QMP socket.
    with socket.socket(socket.AF_UNIX) as sock:
        sock.settimeout(10)
        sock.connect(str(tmp / "vm.sock"))
        with sock.makefile("rb") as stream:
            check("QMP" in json.loads(stream.readline()), "Missing QMP greeting")

            def call(name, **arguments):
                sock.sendall(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
                while True:
                    msg = json.loads(stream.readline())
                    if "event" not in msg:
                        check("return" in msg, str(msg))
                        break

            call("qmp_capabilities")
            for _ in range(155):
                time.sleep(0.8)
                check(proc.poll() is None, "VM stopped before framebuffer readback")
                call("pmemsave", val=0x83401000, size=STRIDE*HEIGHT, filename="frame.bgr")
                frame = (tmp / "frame.bgr").read_bytes()
                text = read_screen(frame, font)
                if EXPECTED[-1] in text or "L020 shell:" in text:
                    break
            return frame, text


def boot_vm(args, tmp, command):
    font = (args.build / "linux-7.3.8/lib/fonts/font_8x16.c").read_bytes()
    serial = bytearray()
    with (args.out / "serial.log").open("xb") as log, subprocess.Popen(
        command, cwd=tmp, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, bufsize=0
    ) as proc:
        deadline = time.monotonic() + 90

        def wait(marker):
            while marker.encode() not in serial:
                remaining = deadline - time.monotonic()
                check(remaining > 0 and select.select([proc.stdout], [], [], remaining)[0],
                      f"VM timeout waiting for {marker}")
                chunk = proc.stdout.read(16384)
                check(chunk, "VM exited during boot")
                log.write(chunk)
                serial.extend(chunk)

        try:
            wait("123")
            while not re.search(rb"123.*4.*5", serial, re.S):
                remaining = deadline - time.monotonic()
                check(remaining > 0 and select.select([proc.stdout], [], [], remaining)[0], "VM launch stage timeout")
                chunk = proc.stdout.read(16384)
                check(chunk, "VM exited during handoff")
                log.write(chunk)
                serial.extend(chunk)
            frame, text = capture(tmp, proc, font)
            if args.panic_test:
                check("end Kernel panic" in text,"Missing panic")
                time.sleep(5)
                again, repeated = capture(tmp, proc, font)
                check(frame==again and text==repeated,"Panic display changed")
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
    return bytes(serial), frame, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--screen-only", action="store_true",
                        help="Leave the package menu and tty0-only Linux command line unchanged")
    for name in ("bios", "build", "image", "out"):
        parser.add_argument("--" + name, required=True, type=lambda path: Path(path).resolve())
    parser.add_argument("--panic-test",action="store_true")
    args = parser.parse_args()
    if args.panic_test:
        EXPECTED[:]=["Kernel panic - not syncing", "Call trace:", "end Kernel panic"]
    check(sha(args.bios.read_bytes()) == L2["BIOS"], "Unexpected QEMU firmware")
    args.out.mkdir(parents=True, exist_ok=False)
    base = ["qemu-system-aarch64", "-cpu", "cortex-a57", "-smp", "4", "-m", "1536M",
            "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot", "-bios", str(args.bios)]
    with tempfile.TemporaryDirectory(prefix="l003-") as work:
        tmp = Path(work)
        inputs = setup(args, tmp, base)
        command = base + ["-machine", L2["MACHINE"], "-serial", "stdio",
                          "-qmp", "unix:vm.sock,server=on,wait=off",
                          "-drive", "if=none,id=esp,file=test.img,format=raw,readonly=on",
                          "-device", "virtio-blk-pci,drive=esp"]
        serial, frame, text = boot_vm(args, tmp, command)
    # Lossless direct encoding of QEMU's packed BGR display, without redrawing text.
    Image.frombytes("RGB", (WIDTH, HEIGHT), frame, "raw", "BGR", STRIDE).save(args.out / "screen.png")
    (args.out / "screen.txt").write_text(text)
    check(b"123" in serial and b"4" in serial.split(b"123")[-1] and b"5" in serial.split(b"123")[-1],"Missing launch stages")
    for marker in EXPECTED:
        check(marker in text, "Missing pixel evidence: " + marker)
    for failure in (("Rebooting in" if args.panic_test else "Kernel panic"), "Oops:", "no job control", "L020 restarting", "L020 shell:", "cannot reserve video"):
        check(failure not in text and failure.encode() not in serial, failure)
    result = {"vm_only_panic_test":args.panic_test,"inputs_sha256": inputs, "raw_bgr_sha256": sha(frame), "serial_sha256": sha(serial),
              "linux_console_tty0_only": args.screen_only,
              "qemu_version": subprocess.check_output([base[0], "--version"], text=True).splitlines()[0],
              "virtual_screen": [WIDTH, HEIGHT, STRIDE], "markers_from_pixels": EXPECTED,
              "phone_dtb_used": False, "physical_display_verified": False, "device_boot_performed": False,
              "runtime_memory_map_proven": False, "physical_linux_verified": False}
    (args.out / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print("L020 QEMU framebuffer readback passed")
    print("\n".join(text.splitlines()[-8:]))


if __name__ == "__main__":
    main()
