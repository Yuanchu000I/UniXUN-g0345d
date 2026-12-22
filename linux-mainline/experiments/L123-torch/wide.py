def render_wide(name,s):
    def sub(a,b):
        nonlocal s
        assert a in s,(name,a)
        s=s.replace(a,b)
    if name=='build-l028.sh':
        sub("python3 - \"$root\" \"overlay/Platforms", r"""# Extended staging area follows the direct disk and never aliases the old FD.
sed -i '/"L002 FAT"/s/0x01800000/0x02E00000/; /"RAM Main 0 tail"/{s/0xA1800000/0xA2E00000/;s/0x10400000/0x0EE00000/;}' "overlay/$map"
sed -i 's/0x83A00000ULL/0x84200000ULL/;s/0xA1800000ULL/0xA2000000ULL/;s/Disk + 0x01800000/Disk + 0x02000000/;s/(VOID \*)(UINTN)Tail, 0x00600000/(VOID *)(UINTN)0xA2000000ULL, 0x00E00000/' "overlay/$driver"
asm=overlay/Platforms/Msm8996FamilyPkg/Library/ArmPlatformLib/AArch64/ArmPlatformHelper.S
sed -i '/ldr x7, =0x83400000/,/^l005_save:/ {s/mov x8, x4/mov x8, #0xa2000000/;s/ldr x9, =FixedPcdGet64 (PcdFdSize)/mov x9, #0xe00000/;}' "$asm"
grep -q 'mov x9, #0xe00000' "$asm"
grep -q '0xA2000000ULL, 0x00E00000' "overlay/$driver"
python3 - "$root" "overlay/Platforms""")
    if name=='fat-l028.py':sub('24 * 1024 * 1024','32 * 1024 * 1024')
    if name in ['test-l028-chain.py','test-l028-bds.py','package-l028.py','qemu-l028.py']:
        sub('0x1800000','0x2000000')
    if name=='package-l028.py':
        sub('data[49659904:]=fat','data[49659904:]=fat\nstruct.pack_into("<I",data,16,len(fat))')
        sub('0xa1800000','0xa2e00000')
    if name=='qemu-l028.py':sub('24 * 1024 * 1024','32 * 1024 * 1024')
    if name=='test-l028-chain.py':
        sub('(dt,0x2000000)','(dt,0x2200000),(0xa2000000,0xe00000)')
        sub('dt,0x2000000,UC_PROT_READ','dt,0x2200000,UC_PROT_READ')
        sub('count=2000000','count=5000000')
        sub('==(u.mem_read(0x83400000,len(fd)) if staged else fd)','==fd\n    if staged: assert u.mem_read(0xa2000000,0xe00000)==u.mem_read(0x83400000,0xe00000)')
        sub('0x83400000,0xc00000','0x83400000,0xe00000')
        sub('origin+1234','0xa2000000+1234')
    return s
