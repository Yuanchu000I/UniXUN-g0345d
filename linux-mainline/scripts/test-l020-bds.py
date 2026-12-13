#!/usr/bin/env python3
"""Execute the packaged BDS check with mock EFI services backed by the recovered FAT."""
import json, hashlib, struct, re, sys, zlib, subprocess, uuid, lzma
from pathlib import Path
from PIL import Image
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm64_const import UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_PC
if not __debug__: sys.exit("Assertions required")
root=Path(__file__).resolve().parents[1]
out=Path(sys.argv[1])
font=(root/"experiments/L006-entry/src/font.h").read_text()
glyphs={tuple(map(int,v.split(","))):ch for v,ch in zip(re.findall(r"\{([0-9,]+)\}",font),"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ ",strict=True)}
assert len(glyphs)==37
def decode(data):
    assert set(data)<={0,255}
    image=Image.frombytes("RGB",(1080,192),data)
    # Every 3x3 block must have a uniform value and all channels must agree.
    grid=image.resize((360,64),Image.Resampling.NEAREST).getchannel(0)
    assert grid.resize(image.size,Image.Resampling.NEAREST).convert("RGB").tobytes()==data
    lines=[]
    for y in range(0,64,8):
        line=""
        for x in range(0,360,6):
            assert all(grid.getpixel((x+5,y+j))==0 for j in range(8))
            bits=tuple(sum(int(grid.getpixel((x+i,y+j))>0)<<j for j in range(8)) for i in range(5))
            line+=glyphs[bits]
        lines.append(line.strip())
    return image,lines

img=(out/'l020-probe-ram.img').read_bytes()
assert img[4096+3444607:49659904]==(root/'experiments/L006-entry/out/l006-entry-ram.img').read_bytes()[4096+3444607:49659904]
assert img[576:596]==hashlib.sha1(img[4096:4096+49653243]+struct.pack('<I',49653243)+img[-0x1800000:]+struct.pack('<II',0x1800000,0)).digest()
disk=out/'blockio-fat.img'
fat=disk.read_bytes()
assert fat==img[-0x1800000:]
raw=zlib.decompress(img[4096:],31)
i=raw.index(uuid.UUID("9e21fd93-9c72-4c15-8c4b-e77f1db2d792").bytes_le)+24
fv=lzma.decompress(raw[i+24:i+int.from_bytes(raw[i:i+3],'little')],format=lzma.FORMAT_ALONE)
release=out/'workspace/Build/g0345d/RELEASE_GCC5/AARCH64'
pe=(release/'BdsDxe.efi').read_bytes()
assert fv.count(pe)==1 and pe[0xc308:0xc30c]==bytes.fromhex("5f2003d5")
for path in ('SimpleInitMain.efi','DarwinBoot.efi','UniXNU.efi'):
    if (release/path).exists(): assert (release/path).read_bytes() not in fv
files={r'\EFI\UniXNU\\'[:-1]+name:subprocess.check_output(['mtype','-i',disk,'::/EFI/UniXNU/'+name])
       for name in ('Image','msm8996-gree-g0345d.dtb','debian-initrd.cpio.xz','unixnu.toml')}
dll=release/'MdeModulePkg/Universal/BdsDxe/BdsDxe/DEBUG/BdsDxe.dll'
symbols={n:int(addr,16) for row in subprocess.check_output(['aarch64-linux-gnu-nm','--defined-only',dll],text=True).splitlines() if len(row.split())==3 for addr,kind,n in [row.split()] if n in ('gBS','gImageHandle','L007Check.lto_priv.0')}
assert symbols['L007Check.lto_priv.0']==0xbd9c
results={}
def test(case):
    u=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    bs,fs,rootdir,file,buf=0x40000,0x41000,0x42000,0x43000,0x2000000
    rec,addr=0x91801000,0x1766f9000
    fb=0x83401000+1500*3240
    for a,n in [(0x1000,0x80000),(rec,4096),(buf,0x1000000),(addr,len(fat)),(fb&~4095,0x9a000)]:
        u.mem_map(a,n)
    u.mem_write(0x1000,pe[0x1000:])
    def put(a,v):
        u.mem_write(a,struct.pack('<Q',v))
    put(symbols['gBS'],bs)
    put(symbols['gImageHandle'],0x100)
    u.mem_map(0x5000000,0x10000)
    u.mem_map(0x6000000,0x1000000)
    u.mem_map(0x110000000,0x4000000)
    allocations=[]
    calls=[]
    steps=['pages','tree','media','load','loaded','event','start']
    def stage():
        return decode(bytes(u.mem_read(fb,192*3240)))[1][-1]
    def get(x): return struct.unpack('<Q',u.mem_read(x,8))[0]
    u.mem_write(rec,struct.pack('<4Q',0x82000000,0x80080000,addr,0xabcdef00))
    u.mem_write(addr,fat)
    if case=='fat_corrupt': u.mem_write(addr+123,bytes([fat[123]^1]))
    events=[]
    def service(vm,pc,size,idx):
        nonlocal current
        a,b,c,d,e=[vm.reg_read(UC_ARM64_REG_X0+i) for i in range(5)]
        status=0
        if idx==0 and a==0x123:
            calls.append('loaded')
            put(c,0x45000)
            put(0x45000+64,0x130000000)
        elif idx==9:
            calls.append('pages')
            assert (a,b,c)==(0,9,15)
            put(d,0x5000000)
        elif idx==10:
            calls.append('tree')
            assert u.mem_read(a,16)==uuid.UUID('b1b621d5-f19c-41a5-830b-d9152c69aae0').bytes_le
            assert u.mem_read(b,59236)==list(files.values())[1]
        elif idx==11:
            calls.append('media')
            assert u.mem_read(c+4,16)==uuid.UUID('5568e427-68fc-4f3d-ac74-ca555231cc68').bytes_le
            assert get(e)==0xb1b4
            put(0x48000,e)
            put(0x48008,c+20)
        elif idx==12:
            calls.append('load')
            assert a==0 and b==0x100 and c==0 and e==8090112
            assert u.mem_read(d,e)==list(files.values())[0]
            put(vm.reg_read(UC_ARM64_REG_X0+5),0x123)
        elif idx==13:
            calls.append('event')
            assert (a,b,c)==(0x201,16,0xb0d8)
            put(e,0x3420)
        elif idx==14:
            calls.append('start')
            assert a==0x123 and b==0 and c==0
            args=bytes(vm.mem_read(get(0x45000+56),get(0x45000+48)&0xffffffff)).decode('utf-16-le')
            assert args.startswith("console=tty0 rdinit=/init ") and "maxcpus=1" in args and "panic=0 oops=panic panic_sys_info=all_bt pd_ignore_unused regulator_ignore_unused" in args
            assert "START IMAGE" in stage()
            status=(1<<63)+1
        elif idx==0:
            assert a==0xabcdef00
            put(c,fs)
            if case=='fs_fail': status=(1<<63)+14
        elif idx==1: put(b,rootdir)
        elif idx==2:
            current=bytes(vm.mem_read(c,120)).decode('utf-16-le',errors='ignore').split('\0')[0]
            assert current in files and d==1 and e==0
            events.append(current)
            put(b,file)
        elif idx==3:
            blob=files[current]
            assert struct.unpack('<Q',vm.mem_read(b,8))[0]==len(blob)+1
            if case=='short' and current.endswith('xz'): blob=blob[:-1]
            vm.mem_write(c,blob)
            put(b,len(blob))
        elif idx==4: pass
        elif idx==5:
            assert b<=0x1000000
            allocations.append(0x110000000+len(allocations)*0x1000000)
            put(c,allocations[-1])
            if case=='oom': status=(1<<63)+9
        elif idx==6: assert a in allocations
        elif idx==7: vm.mem_write(c,struct.pack('<I',zlib.crc32(vm.mem_read(a,b))))
        elif idx==8:
            rows=[(4,0x80000000,0x800000),(4,0x82000000,0x1400000),(4,0x91800000,0x600000),
                  (7,0x91e00000,0xe200000),(4,addr,len(fat))]
            if case=='hdmi': rows.insert(4,(7,0xb1c00000,4096))
            if case=='free_disk': rows[-1]=(7,addr,len(fat))
            data=b''.join(struct.pack('<I4xQQQQ8x',kind,start,0,n>>12,8) for kind,start,n in rows)
            vm.mem_write(b,data)
            put(a,len(data)); put(c,1); put(d,48)
            if case=='map_fail': status=(1<<63)+5
        if calls and case==calls[-1]: status=(1<<63)+9
        vm.reg_write(UC_ARM64_REG_X0,status)
    current=''
    for idx,slot in enumerate([bs+152,fs+8,rootdir+8,file+32,file+16,bs+64,bs+72,bs+344,bs+56,bs+40,bs+192,bs+328,bs+200,bs+80,bs+208]):
        pc=0x70000+idx*16
        put(slot,pc)
        if idx==4: put(rootdir+16,pc)
        u.mem_write(pc,bytes.fromhex('c0035fd6'))
        u.hook_add(UC_HOOK_CODE,service,user_data=idx,begin=pc,end=pc)
    u.reg_write(UC_ARM64_REG_SP,0x60000)
    u.emu_start(0xbd9c,0xc308,count=30000000)
    assert u.reg_read(UC_ARM64_REG_PC)==0xc308
    picture,rows=decode(bytes(u.mem_read(fb,192*3240)))
    print(case,rows,flush=True)
    if case in steps or case=='good':
        assert calls==(steps if case=='good' else steps[:steps.index(case)+1])
        assert "RETURN STOP" in rows[7]
    else:
        assert rows[7]=='L020 CHECK   STOP' and not calls
    assert len(events)==(0 if case=='fs_fail' else 4)
    if case=='good':
        def invoke(pc,*args):
            from unicorn.arm64_const import UC_ARM64_REG_X30
            u.reg_write(UC_ARM64_REG_SP,0x60000)
            u.reg_write(UC_ARM64_REG_X30,0x78000)
            for i,v in enumerate(args): u.reg_write(UC_ARM64_REG_X0+i,v)
            u.emu_start(pc,0x78000,count=80000000)
            assert u.reg_read(UC_ARM64_REG_PC)==0x78000
            return u.reg_read(UC_ARM64_REG_X0)
        iface,path=get(0x48000),get(0x48008)
        put(0x49000,0)
        assert invoke(get(iface),iface,path,0,0x49000,0)==(1<<63)+5
        assert get(0x49000)==16758744
        assert invoke(get(iface),iface,path,0,0x49000,0x6000000)==0
        assert u.mem_read(0x6000000,16758744)==list(files.values())[2]
        assert 'INITRD COPY' in stage()
        invoke(0xb0d8,0,0)
        assert 'EBS EVENT' in stage()
        results['mock_event']=stage()
        decode(bytes(u.mem_read(fb,192*3240)))[0].save(out/'event.png')
    if case=='hdmi': assert 'FLAGS 0010' in rows[5]
    if case=='free_disk': assert 'FLAGS 0080' in rows[5]
    results[case]=rows
for case in ('good','fs_fail','short','oom','hdmi','free_disk','map_fail','fat_corrupt','pages','tree','media','load','loaded','event'):
    test(case)
(out/'bds.json').write_text(json.dumps(dict(mock_services=True,cases=results,
    sha256=hashlib.sha256(img).hexdigest()),indent=2)+'\n')
