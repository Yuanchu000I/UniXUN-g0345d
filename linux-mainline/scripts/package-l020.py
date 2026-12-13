#!/usr/bin/env python3
"""Rewrap the locked L020 FAT with the preservation FD. Local experiments only."""
from pathlib import Path
import hashlib, json, runpy, struct, sys

root = Path(__file__).resolve().parents[1]
build = Path(sys.argv[1]).resolve()
fd = build / "workspace/Build/g0345d/RELEASE_GCC5/FV/MSM8996PKG_UEFI.fd"
import gzip, zlib
read_map=runpy.run_path(str(root/"scripts/check-l002-map.py"))
original=(root/"experiments/L006-entry/out/l006-entry-ram.img").read_bytes()
sha=lambda b:hashlib.sha256(b).hexdigest()
if not __debug__ or sha(original)!="5c98f8f4f138d089ed91cdce8a834f65856db651b630fce9b519a598202cb708":
    sys.exit("Expected frozen L006 device image and enabled assertions")
raw=fd.read_bytes()
assert len(raw)==0x600000 and raw[:64]==gzip.decompress(original[4096:4096+3444607])[:64]
# Keep the loader geometry. Insert stored DEFLATE blocks in the FD erase fill.
start=0x100000
assert raw[start:]==bytes([255])*(len(raw)-start)
z=zlib.compressobj(9,zlib.DEFLATED,-15)
prefix=original[4096:4106]+z.compress(raw[:start])+z.flush(zlib.Z_SYNC_FLUSH)
target=3444607
n=target-len(prefix)-1024
for _ in range(20):
    assert 0<n<len(raw)-start
    z=zlib.compressobj(9,zlib.DEFLATED,-15)
    suffix=z.compress(raw[start+n:])+z.flush()+struct.pack("<II",zlib.crc32(raw),len(raw))
    delta=target-len(prefix)-len(suffix)-n-5*((n+65534)//65535)
    if not delta: break
    n+=delta
else: sys.exit("Cannot match compressed length")
member=bytearray(prefix)
for i in range(0,n,65535):
    count=min(n-i,65535)
    member.extend(struct.pack("<BHH",0,count,65535-count)+raw[start+i:start+i+count])
member.extend(suffix)
assert len(member)==target and gzip.decompress(member)==raw
data=bytearray(original)
data[4096:4096+target]=member
kn=struct.unpack_from("<I",data,8)[0]
fat=(root/"experiments/L020-probe/out/ramdisk-fat.img").read_bytes()
assert len(fat)==0x1800000 and sha(fat)=="3be40034c350c90924e2bf0238882fd09fa4a8ca7c659b16240007cab15fe6d6"
data[49659904:]=fat
data[576:608]=hashlib.sha1(data[4096:4096+kn]+struct.pack("<I",kn)+fat+struct.pack("<II",len(fat),0)).digest()+bytes(12)
image=build/"l020-probe-ram.img"
outer=dict(sha256=sha(data),kernel_bytes=kn,bytes=len(data),fd_sha256=sha(raw),gzip_bytes=target,
           header_load_ranges_overlap=False,boot_id=data[576:596].hex())
assert 0x80008000+((kn+4095)&~4095)<=0xa0000000
table=read_map["rows"](raw)
expected = {
    "RAM Low": (0x80000000, 0x80800000, 4),
    "RAM Low free": (0x80800000, 0x82000000, 7),
    "Incoming FDT": (0x82000000, 0x82200000, 4),
    "Old FAT prefix": (0x82200000, 0x83400000, 4),
    "DFPS scratch": (0x83400000, 0x83401000, 0),
    "Splash Buffer": (0x83401000, 0x85800000, 0),
    "ABL guard": (0x91700000,0x91800000,0),
    "UEFI FD": (0x91800000, 0x91e00000, 4),
    "RAM Main 0": (0x91e00000, 0xa0000000, 7),
    "L002 FAT": (0xa0000000, 0xa1800000, 4),
    "RAM Main 0 tail": (0xa1800000, 0xb1c00000, 7),
    "HDMI guard": (0xb1c00000,0xb4000000,0),
    "RAM after HDMI": (0xb4000000,0xc0000000,7),
    "RAM High": (0x100000000,0x178c00000,7),
}
for name, (lo, hi, kind) in expected.items():
    row = table[name]
    if (row[0], row[1], row[2], row[5]) != (lo, hi, 4 if name=="RAM High" else 1, kind):
        sys.exit("Incorrect descriptor: " + name)
    for other, item in table.items():
        if other != name and item[0] < hi and lo < item[1]:
            sys.exit(f"{name} overlaps {other}")
if outer["header_load_ranges_overlap"] or len(fd.read_bytes()) != 0x600000:
    sys.exit("Invalid FD or header ranges")
with image.open("xb") as f: f.write(data)
data = fd.read_bytes()
if (struct.unpack_from("<Q", data, 16)[0] != len(data) or
        data[0x1000:0x1020] != b"\xff"*32 or data[0x8028:0x802c] != b"_FVH"):
    sys.exit("Unexpected ARM64 Image size, handoff slot padding or FV placement")
report = dict(outer=outer, image_size=len(data), slot="0x91801000", fat_sha256=hashlib.sha256(fat).hexdigest(),
              checked_ranges={k:[hex(a),hex(b),t] for k,(a,b,t) in expected.items()},
              linux_boot_ready=False, device_boot_performed=False, runtime_memory_map_proven=False)
(build / "verification.json").write_text(json.dumps(report, indent=2)+"\n")
print(outer["sha256"])
