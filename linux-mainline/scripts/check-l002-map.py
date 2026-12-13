#!/usr/bin/env python3
"""Check the PrePi table in a *built* G0345D FD against its Android FAT slot."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

# ARM_MEMORY_REGION_DESCRIPTOR_EX in the pinned AArch64 RELEASE build.
ROW = struct.Struct("<32sQQ5I4x")
# Exact ranges expected to be withheld from conventional memory.
# (base, end, EFI resource type, EFI memory type)
HELD = {
    "DT pointer": (0x83300000, 0x83301000, 0, 4),
    "DFPS scratch": (0x83400000, 0x83401000, 5, 0),
    "UEFI FD": (0x91700000, 0x91D00000, 0, 4),
    "L002 FAT": (0xA0000000, 0xA1800000, 0, 4),
}


def require(test, message):
    if not test:
        raise SystemExit(message)


def rows(fd):
    tag = b"RAM Low\0"
    require(fd.count(tag) == 1, "Expected one PrePi memory table")
    start = fd.index(tag)
    entries = {}
    for i in range(128):
        raw, base, size, hob, resource, attr, kind, arm = ROW.unpack_from(fd, start + i * ROW.size)
        name = raw.rstrip(b"\0").decode("ascii")
        if name == "Terminator" and not size:
            return entries
        require(name and name not in entries and size and (base | size) % 4096 == 0,
                f"Malformed or unaligned row {i}: {name}")
        entries[name] = (base, base + size, hob, resource, attr, kind, arm)
    raise SystemExit("No platform map terminator")


def audit(boot):
    require(boot[:8] == b"ANDROID!", "Expected Android v0")
    kernel_bytes, _, size, base, _, _, _, page, version = struct.unpack_from("<9I", boot, 8)
    require((page, version) == (4096, 0), "Unexpected boot format")
    offset = page + (kernel_bytes + page - 1) // page * page
    require((base, base + size) == HELD["L002 FAT"][:2] and offset + size == len(boot),
            "FAT header extent does not match the L002 reservation")
    decoder = zlib.decompressobj(wbits=31)
    fd = decoder.decompress(boot[page:page + kernel_bytes], 0x600001)
    require(decoder.eof and len(fd) == 0x600000, "Invalid RELEASE FD")
    table = rows(fd)
    problems = []
    for name, (lo, hi, resource, kind) in HELD.items():
        row = table.get(name)
        if not row or (row[0], row[1], row[2], row[3], row[5]) != (lo, hi, 1, resource, kind):
            problems.append(f"{name}: missing or incorrect allocation HOB input")
        for other, (a, b, _, _, _, mtype, _) in table.items():
            if mtype == 7 and a < hi and b > lo:
                problems.append(f"{name}: {other} conventional overlap [{max(lo,a):#x}, {min(hi,b):#x})")

    windows = [("RAM Low", "DT pointer", "RAM Low tail", "DFPS scratch", "Splash Buffer"),
               ("UEFI FD", "RAM Main 0", "L002 FAT", "RAM Main 0 tail")]
    for names, start, end in zip(windows, (0x80000000, 0x91700000), (0x85800000, 0xC0000000)):
        cursor = start
        for name in names:
            if name in table:
                if table[name][0] != cursor:
                    problems.append(f"{name}: non-contiguous split at {cursor:#x}")
                cursor = table[name][1]
        if cursor != end:
            problems.append(f"{names[0]}: wrong end {cursor:#x}")
    return {
        "image_sha256": hashlib.sha256(boot).hexdigest(),
        "fd_sha256": hashlib.sha256(fd).hexdigest(),
        "ramdisk_sha256": hashlib.sha256(boot[offset:]).hexdigest(),
        "dram_descriptors": [
            {"name": n, "start": hex(a), "end_exclusive": hex(b), "hob": h,
             "resource": t, "efi_memory_type": m}
            for n, (a, b, h, t, _, m, _) in table.items() if a >= 0x80000000
        ],
        "selected_range_errors": problems,
        "device_boot_ready": False, "runtime_memory_map_proven": False,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot_image", type=Path)
    result = audit(parser.parse_args().boot_image.read_bytes())
    print(json.dumps(result, indent=2))
    raise SystemExit(1 if result["selected_range_errors"] else 0)
