#!/usr/bin/env python3
"""Replace only /init in the pinned L002 newc archive. No extraction or network."""
from pathlib import Path
import hashlib
import json
import lzma
import runpy
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = Path(sys.argv[1]).resolve()
source = root / "debian/init-l020.c"
base = root / "experiments/L002-debian/build-pid1-v3/debian-initrd.cpio.xz"
output = out / base.name
inspect = runpy.run_path(str(root / "scripts/verify-debian-candidate.py"))["inspect_newc"]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def replace_init(data, binary):
    pos = 0
    matches = []
    while True:
        header = data[pos:pos + 110]
        if header[:6] != b"070701":
            sys.exit("Unexpected newc record")
        size, namesize = int(header[54:62], 16), int(header[94:102], 16)
        name = data[pos + 110:pos + 110 + namesize]
        start = (pos + 110 + namesize + 3) & ~3
        end = (start + size + 3) & ~3
        if name == b"TRAILER!!!\0":
            break
        if name == b"init\0":
            matches.append((pos, start, end))
        pos = end
    if len(matches) != 1 or any(data[end:]):
        sys.exit("Expected one init and zero archive padding")
    offset, first, last = matches[0]
    updated = (data[:offset + 54] + f"{len(binary):08x}".encode() + data[offset + 62:first]
               + binary + bytes(-len(binary) % 4) + data[last:end])
    return updated + bytes(-len(updated) % 512)


out.mkdir(parents=True, exist_ok=True)
if any((out / name).exists() for name in ("init", output.name, "initramfs.json")):
    sys.exit("Choose an output directory without existing initramfs files")
xz = base.read_bytes()
if sha(xz) != "4691c131ca5c18d9d6da85e74073089727a96a5828a15486786f85d431513c6b":
    sys.exit("Unexpected L002 XZ input")
old = lzma.decompress(xz)
subprocess.run(["aarch64-linux-gnu-gcc", "-static", "-Os", "-s", "-Wall", "-Wextra", "-Werror",
                "-fno-ident", "-Wl,--build-id=none", "-o", out / "init", source], check=True)
binary = (out / "init").read_bytes()
cpio = replace_init(old, binary)
packed = lzma.compress(cpio, check=lzma.CHECK_CRC32, preset=9)
output.write_bytes(packed)
result = inspect(lzma.decompress(output.read_bytes()))
if result["init_sha256"] != sha(binary) or result["entries"] != inspect(old)["entries"]:
    sys.exit("New archive failed independent readback")
result.update(base_xz_sha256=sha(xz), init_source_sha256=sha(source.read_bytes()),
              xz_sha256=sha(packed), xz_bytes=len(packed), debian="13.8 arm64",
              storage_mounts=False, network_enabled=False)
(out / "initramfs.json").write_text(json.dumps(result, indent=2) + "\n")
print(json.dumps(result, indent=2))
