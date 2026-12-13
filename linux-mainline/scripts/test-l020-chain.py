#!/usr/bin/env python3
"""Execute linked SEC and the actual RAM disk PE in one simulated address space."""
from pathlib import Path
import hashlib, json, lzma, struct, subprocess, sys, tempfile, uuid, zlib
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_PROT_READ, UC_PROT_EXEC, UC_PROT_WRITE
from unicorn.arm64_const import UC_ARM64_REG_PC, UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X30, UC_ARM64_REG_TPIDR_EL0

if not __debug__:
    sys.exit("Tests require assertions")
out = Path(sys.argv[1]).resolve()
boot = (out / "l020-probe-ram.img").read_bytes()
report = json.loads((out / "verification.json").read_text())
sha = lambda b: hashlib.sha256(b).hexdigest()
assert sha(boot) == report["outer"]["sha256"]
fat = boot[-0x1800000:]
decoder = zlib.decompressobj(31)
fd = decoder.decompress(boot[4096:4096+report["outer"]["kernel_bytes"]])
bundle = decoder.unused_data
stock = bundle[0x16494bf:0x16494bf+407889]
assert sha(stock) == "396e95b0e0e7c578166265060f0dabf08f7db8ff3c1d050d234bd0fa42a38255"
i = fd.index(uuid.UUID("9e21fd93-9c72-4c15-8c4b-e77f1db2d792").bytes_le) + 24
fv = lzma.decompress(fd[i+24:i+int.from_bytes(fd[i:i+3],"little")], format=lzma.FORMAT_ALONE)
pe = (out/"workspace/Build/g0345d/RELEASE_GCC5/AARCH64/UniXNURamDiskDxe.efi").read_bytes()
assert fv.count(pe) == 1
# EDK2's page-aligned PE is loaded at its preferred base, no relocation.
nt = struct.unpack_from("<I",pe,60)[0]
entry, base = struct.unpack_from("<I4xQ",pe,nt+40)
assert pe[nt:nt+4] == b"PE\0\0" and base == 0 and 0x1000 <= entry < len(pe)
assert struct.unpack_from("<II",pe,nt+24+240+12)[0] == 0x1000
old, direct, dt = 0x82200000, 0xa0000000, 0x82000000
ret, crc, install = 0x70000, 0x70100, 0x70200
st, bs, cfg, hob = 0x50000, 0x51000, 0x52000, 0x53000
buffer = 0x50000000
linked, record = 0x91800000, 0x91801000
alloc, free = 0x70300, 0x70400
# Pin the offsets to this build's SEC code. Stop only after the BL returns.
assert fd[0xf540:0xf544] == bytes.fromhex("ee031faa"), fd[0xf540:0xf544].hex()
error = 1 << 63
results = {}


def fixture(case):
    with tempfile.TemporaryDirectory() as td:
        path = Path(td)/"test.dtb"
        path.write_bytes(stock)
        if case != "unfixed":
            subprocess.run(["fdtput","-t","u",path,"/memory","reg","0","2147483648","0","2147483648","1","0","0",str(0x7e3c0000)],check=True)
            addr = direct if case.startswith("direct") else old
            for suffix, value in (("start",addr),("end",addr+len(fat))):
                if case == "short" and suffix == "end":
                    value -= 1
                cells = [str(value)] if case == "legacy32" or (case == "mixed" and suffix == "start") else ["0",str(value)]
                subprocess.run(["fdtput","-t","u",path,"/chosen","linux,initrd-"+suffix,*cells],check=True)
        return path.read_bytes()


def build_hobs(u, case):
    # Set up a synthetic handoff header and empty list for the real PrePi
    # MemoryPeim descriptor loop. Stop immediately before MMU configuration.
    limit = hob+0x4000
    u.mem_write(hob,struct.pack("<HHIII5Q",1,56,0,9,0,limit,hob,limit,hob+64,hob+56))
    u.mem_write(hob+56,struct.pack("<HHI",0xffff,8,0))
    u.reg_write(UC_ARM64_REG_TPIDR_EL0,hob)
    u.reg_write(UC_ARM64_REG_SP,0x60000)
    code = linked+0x9000
    assert u.mem_read(code+0x4394,4)==bytes.fromhex("fd7bbaa9")
    assert u.mem_read(code+0x4418,4)==bytes.fromhex("c9060094")
    u.emu_start(code+0x4394,code+0x4418,count=100000)
    assert u.reg_read(UC_ARM64_REG_PC)==code+0x4418
    pos = hob+56
    end, = struct.unpack("<Q",u.mem_read(hob+48,8))
    assert pos<end<limit
    resources, allocations = [], []
    while pos<end:
        kind, size = struct.unpack("<HH",u.mem_read(pos,4))
        assert kind in (2,3) and size==48
        if kind==2:
            base, length, typ = struct.unpack("<QQI",u.mem_read(pos+24,20))
            allocations.append((base,base+length,typ))
        else:
            typ, attr, base, length = struct.unpack("<IIQQ",u.mem_read(pos+24,24))
            resources.append((base,base+length,typ))
        pos += size
    assert pos==end and u.mem_read(end,4)==bytes.fromhex("ffff0800")
    evidence = {}
    for label,(lo,hi,kind) in report["checked_ranges"].items():
        a,b = int(lo,16),int(hi,16)
        matching = [t for start,stop,t in resources if (start,stop)==(a,b)]
        held = [row for row in allocations if row[0]<b and a<row[1]]
        assert len(matching)==1 and matching[0]==(5 if kind == 0 else 0),label
        assert held==([] if kind==7 else [(a,b,kind)]), (label,held)
        evidence[label] = dict(start=lo,end=hi,resource_type=matching[0],
                               allocation_type=kind if held else None)
    if case=="legacy64":
        (out/"hobs.json").write_text(json.dumps(dict(resources=len(resources),
            allocations=len(allocations),checked=evidence,synthetic_header=True,
            mmu_executed=False),indent=2)+chr(10))


def run(case):
    saved = 0x112000000 if case=="legacy_high" else 0xb5000000
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    origin = {"legacy64":0x80080000,"legacy32":0x80080000, "legacy_low":0x80000000,
              "legacy_high":0x80200000, "legacy_inplace":linked, "direct_inplace":linked,"direct_inplace_bad":linked,
              "unaligned":0x80008004, "outside":0x80201000}.get(case,0x80008000)
    for addr, n in [(0x1000,0x80000),(0x9830000,4096),(dt,0x2000000),
                    (linked,len(fd)),(direct,len(fat)),(buffer,len(fat))]:
        u.mem_map(addr,n)
    if origin != linked:
        u.mem_map(origin & ~4095,len(fd) + (4096 if origin & 4095 else 0))
    tree = fixture(case)
    u.mem_write(origin,fd)
    u.mem_write(dt,tree)
    src = direct if case.startswith("direct") else old
    u.mem_write(src,fat)
    if case == "direct_stale":
        u.mem_write(old,fat)
        u.mem_write(old+0x1200000,b"X")
    if case == "bad_signature":
        u.mem_write(old+510,bytes(2))
    if case == "short_fdt":
        u.mem_write(dt+4,struct.pack(">I",39))
    if case in ("oversize","direct_inplace_bad"):
        u.mem_write(dt+4,struct.pack(">I",0x200001))
    if case == "bad_magic":
        u.mem_write(dt,bytes(4))
    x0 = 0x81000000 if case=="wrong_x0" else dt
    u.reg_write(UC_ARM64_REG_X0,x0)
    # Neither input nor the executing image may be written during relocation.
    u.mem_protect(dt,0x2000000,UC_PROT_READ)
    u.mem_protect(direct,len(fat),UC_PROT_READ)
    if origin != linked:
        u.mem_protect(origin & ~4095,len(fd),UC_PROT_READ | UC_PROT_EXEC)
        u.emu_start(origin,linked+0xf540,count=2000000)
        if case in ("unaligned","outside"):
            assert u.reg_read(UC_ARM64_REG_PC)==origin+0xf53c
            assert u.mem_read(linked,len(fd))==bytes(len(fd))
            results[case] = dict(origin=hex(origin),stopped_before_relocation=True)
            return
        assert u.reg_read(UC_ARM64_REG_PC)==linked+0xf540
        assert u.mem_read(linked,len(fd))==fd
        # No execute permission in the old image from this point on.
        u.mem_protect(origin,len(fd),UC_PROT_READ | UC_PROT_WRITE)
    resume = origin if origin==linked else linked+0xf540
    u.emu_start(resume,linked+0xed24,count=2000000)
    assert u.reg_read(UC_ARM64_REG_PC)==linked+0xed24
    assert u.reg_read(UC_ARM64_REG_X0)==x0
    staged = (origin!=linked and (src==old or case=="direct_stale") and
              case not in ("bad_signature","oversize","bad_magic","wrong_x0","short_fdt"))
    expected = bytearray(fd)
    valid_tree = case not in ("bad_magic","oversize","wrong_x0","direct_inplace_bad","short_fdt")
    struct.pack_into("<QQ",expected,0x1000,x0 if valid_tree else 0,origin if staged else 0)
    assert u.mem_read(linked,len(fd))==expected,case
    if origin!=linked:
        assert u.mem_read(origin,len(fd))==(u.mem_read(0x83400000,len(fd)) if staged else fd)
    # Destroy DFPS plus the complete screen surface before entering DXE.
    u.mem_write(0x83400000,bytes([0x55])*(4096+3240*2160))
    u.mem_unmap(0x83400000,0xc00000)
    if case == "corrupt_tail":
        u.mem_write(origin+1234,bytes([fat[0x1200000+1234]^1]))
    if case == "corrupt_prefix":
        u.mem_write(old+0x1100000,bytes([fat[0x1100000]^1]))
    if case == "direct_corrupt":
        u.mem_write(direct+1234,bytes([fat[1234]^1]))
    if case in ("bad_record","misaligned_record"):
        u.mem_write(record+8,struct.pack("<Q",0x80201000 if case=="bad_record" else origin+8))
    build_hobs(u,case)
    # Pass the resulting list to DXE. Skip the MMU and firmware dispatch.
    # Supply the EFI system table and boot services this module calls.
    u.mem_write(0x1000,pe[0x1000:])
    u.mem_write(st+96,struct.pack("<3Q",bs,1,cfg))
    u.mem_write(cfg,uuid.UUID("7739f24c-93d7-11d4-9a3a-0090273fc14d").bytes_le+struct.pack("<Q",hob))
    u.mem_write(bs+328,struct.pack("<QQQ",install,0,crc))
    u.mem_write(bs+40,struct.pack("<QQ",alloc,free))
    drives, checked, services = [], [], []
    def service(vm, pc, size, user):
        args = [vm.reg_read(UC_ARM64_REG_X0+j) for j in range(6)]
        status = 0
        if pc == alloc:
            services.append("allocate")
            assert args[:3] == [0,4,len(fat)//4096]
            if case=="no_memory":
                status = error+9
            else:
                vm.mem_map(saved,len(fat))
                vm.mem_write(args[3],struct.pack("<Q",saved))
        elif pc == free:
            services.append("free")
            assert args[:2] == [saved,len(fat)//4096]
            vm.mem_unmap(saved,len(fat))
        elif pc == crc:
            services.append("crc")
            if case=="crc_failed":
                status = error+7
            addr,n,target = args[:3]
            assert addr in (direct,saved) and n==len(fat)
            checked.append(hex(addr))
            vm.mem_write(target,struct.pack("<I",zlib.crc32(vm.mem_read(addr,n))))
        else:
            assert pc == install and args[5]==0
            assert vm.mem_read(args[3],16)==uuid.UUID("964e5b21-6459-11d2-8e39-00a0c969723b").bytes_le
            services.append("install")
            if case=="install_failed":
                status = error+7
            else:
                vm.mem_write(args[0],struct.pack("<Q",0xabcdef00))
                drives.append(args[4])
        vm.reg_write(UC_ARM64_REG_X0,status)
    for addr in (crc,install,alloc,free):
        u.mem_write(addr,bytes.fromhex("c0035fd6"))
        u.hook_add(UC_HOOK_CODE,service,begin=addr,end=addr)
    def call(pc,*args):
        u.reg_write(UC_ARM64_REG_SP,0x60000)
        u.reg_write(UC_ARM64_REG_X30,ret)
        for j,value in enumerate(args):
            u.reg_write(UC_ARM64_REG_X0+j,value)
        u.emu_start(pc,ret,count=100000000)
        assert u.reg_read(UC_ARM64_REG_PC)==ret,hex(u.reg_read(UC_ARM64_REG_PC))
        return u.reg_read(UC_ARM64_REG_X0)

    assert call(entry,1,st)==0
    valid = case in ("legacy32","legacy64","legacy_low","legacy_high","direct","direct_stale","direct_inplace")
    expected_calls = []
    if valid:
        expected_calls = (["allocate"] if src==old else []) + ["crc","install"]
    elif case in ("corrupt_tail","corrupt_prefix","crc_failed","install_failed"):
        expected_calls = ["allocate","crc"] + (["install"] if case=="install_failed" else []) + ["free"]
    elif case=="direct_corrupt":
        expected_calls = ["crc"]
    elif case=="no_memory":
        expected_calls = ["allocate"]
    disk,fs=struct.unpack("<QQ",u.mem_read(record+16,16))
    assert (disk,fs)==(((saved if src==old else direct),0xabcdef00) if valid else (0,0))
    assert services==expected_calls,(case,services)
    assert len(drives)==int(valid),(case,drives,checked)
    result = dict(origin=hex(origin),tail_saved=staged,services=services,fdt_sha256=sha(u.mem_read(dt,len(tree))),checked_addresses=checked,published=bool(drives))
    if valid:
        assert checked == [hex(saved if src==old else direct)]
        handle = drives[0]
        media,reset,read,write = struct.unpack("<4Q",u.mem_read(handle+8,32))
        assert u.mem_read(media+7,1)==b"\x01"
        assert call(read,handle,1,0,len(fat),buffer)==0
        data = bytes(u.mem_read(buffer,len(fat)))
        assert data==fat
        result["readback_sha256"]=sha(data)
        assert call(read,handle,1,len(fat)//512,512,buffer)==error+2
        assert call(read,handle,1,0,511,buffer)==error+4
        assert call(write,handle,1,0,512,buffer)==error+8
        if case=="legacy64":
            (out/"blockio-fat.img").write_bytes(data)
    print(case,result,flush=True)
    results[case]=result


for name in ("legacy64","legacy32","legacy_low","legacy_high","direct","direct_stale",
             "direct_inplace","direct_inplace_bad","legacy_inplace","short_fdt","unfixed","short","mixed","bad_record",
             "misaligned_record","bad_signature","oversize","bad_magic","wrong_x0",
             "corrupt_prefix","corrupt_tail","direct_corrupt","no_memory","crc_failed",
             "install_failed","unaligned","outside"):
    run(name)
(out/"chain.json").write_text(json.dumps(dict(image_sha256=sha(boot),driver_sha256=sha(pe),
    cases=results,hardware=False,synthetic_chosen=True,dispatch_emulated=False),indent=2)+"\n")
