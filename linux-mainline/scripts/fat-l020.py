#!/usr/bin/env python3
"""Build and independently read back a L020 diagnostic FAT."""
import hashlib
import json
import lzma
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tomllib

root = Path(__file__).resolve().parents[1]
l2 = root / "experiments/L002-debian"
firmware = l2 / "out/host-validation-20261212"
source = Path(sys.argv[1]).resolve(strict=True)
out = Path(sys.argv[2]).resolve()
validator = runpy.run_path(str(root / "scripts/verify-debian-candidate.py"))
check_map = runpy.run_path(str(root / "scripts/check-l002-map.py"))["audit"]
boot_id = runpy.run_path(str(root / "scripts/package-debian-boot-image.py"))["boot_id"]
fat_size = 24 * 1024 * 1024


def digest(data):
    return hashlib.sha256(data).hexdigest()


def require(condition, msg):
    if not condition:
        sys.exit(msg)


def mtools(tool, *args, read=False):
    return subprocess.run([tool, "-i", fat, *args], check=True,
                          env={**os.environ, "TZ": "UTC", "SOURCE_DATE_EPOCH": "1796860800"},
                          stdout=subprocess.PIPE if read else None).stdout


files = {
    "unixnu.toml": root / "configs/l003-boot.toml",
    "Image": source / "Image",
    "msm8996-gree-g0345d.dtb": source / "l003.dtb",
    "debian-initrd.cpio.xz": source / "debian-initrd.cpio.xz",
    "provenance/kernel.config": source / "kernel.config",
    "provenance/initramfs.json": source / "initramfs.json",
    "provenance/debian-sources.lock": root / "debian/sources.lock",
    "provenance/linux-board.patch": root / "patches/0001-arm64-dts-qcom-add-gree-g0345d.patch",
    "provenance/l003-simplefb.dtso": root / "configs/l003-simplefb.dtso",
    "provenance/init-l020.c": root / "debian/init-l020.c",
}
pins = json.loads((root / "experiments/L003-fbcon/inputs.json").read_text())
for name, path in files.items():
    if name in ('Image','provenance/kernel.config','provenance/init-l020.c','provenance/initramfs.json','debian-initrd.cpio.xz'):
        pins["sha256"][name]=digest(path.read_bytes())
        continue
    require(digest(path.read_bytes()) == pins["sha256"][name], f"L003 input drift: {name}")
menu = tomllib.loads(files["unixnu.toml"].read_text())
entry = menu["entry"][0]
require(menu["boot"]["default"] == "exit" and entry["confirm"] and entry["type"] == "linux"
        and entry["args"].startswith("console=tty0 ") and menu["entry"][1]["action"] == "exit",
        "Unexpected menu or console")
config = files["provenance/kernel.config"].read_text().splitlines()
require({"CONFIG_HOTPLUG_CPU=y","CONFIG_FB_SIMPLE=y", "CONFIG_FRAMEBUFFER_CONSOLE=y", "CONFIG_VT_CONSOLE=y",
         "CONFIG_RD_XZ=y", "CONFIG_EFI_STUB=y", "# CONFIG_BLOCK is not set",
         "# CONFIG_NET is not set"}.issubset(config), "Wrong diagnostic config")
initrd = files[entry["initrd"]].read_bytes()
init = validator["inspect_newc"](lzma.decompress(initrd))
init_record = json.loads(files["provenance/initramfs.json"].read_bytes())
require(all(init_record[k] == v for k, v in init.items()) and init_record["xz_sha256"] == digest(initrd),
        "Initramfs readback failed")
dtb = validator["validate_dtb"](files[entry["dtb"]].read_bytes())
out.mkdir(parents=True, exist_ok=False)
raw_config=files.pop("provenance/kernel.config").read_bytes()
packed_config=out/"kernel.config.xz"
packed_config.write_bytes(lzma.compress(raw_config))
require(lzma.decompress(packed_config.read_bytes())==raw_config,"Config readback failed")
files["provenance/kernel.config.xz"]=packed_config
fat = out / "ramdisk-fat.img"
with fat.open("xb") as stream:
    stream.truncate(fat_size)
mtools("mformat", "-N", "0x0345D003", "-v", "G0345D_L3", "::")
for folder in ("EFI", "EFI/UniXNU", "EFI/UniXNU/provenance"):
    mtools("mmd", "::/" + folder)
for name, path in files.items():
    mtools("mcopy", path, "::/EFI/UniXNU/" + name)
import zlib
report=dict(sha256={k:digest(v.read_bytes()) for k,v in files.items()},xz_size=len(initrd),
            xz_crc="%08x"%zlib.crc32(initrd),simplefb=pins["sha256"]["simplefb.dtbo"])
(out/"inputs.json").write_text(json.dumps(report,indent=2)+"\n")
mtools("mcopy",out/"inputs.json","::/EFI/UniXNU/provenance/inputs.json")
files["provenance/inputs.json"]=out/"inputs.json"
payload = fat.read_bytes()
validator["validate_fat16"](payload)
for name, path in files.items():
    require(mtools("mtype", "::/EFI/UniXNU/" + name, read=True) == path.read_bytes(), "FAT mismatch: " + name)

report.update(fat_sha256=digest(payload),fat_crc="%08x"%zlib.crc32(payload))
(out/"fat.json").write_text(json.dumps(report,indent=2)+"\n")
print(report["xz_size"],report["xz_crc"],report["fat_crc"])
