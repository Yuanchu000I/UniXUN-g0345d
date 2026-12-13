#!/usr/bin/env python3
"""Compare independently built L020 outputs and verify the two VM screens."""
import sys,hashlib,json,re
from pathlib import Path

if not __debug__: sys.exit("Assertions required")
root=Path(__file__).resolve().parents[1]
d=root/"experiments/L020-probe"
a,b,r1,r2,q1,q2=map(lambda x:Path(x).resolve(),sys.argv[1:])
assert a!=b and r1!=r2 and q1!=q2
def sha(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()
baseline=root/'experiments/L019-probe'
original=(baseline/'src/Launch.c').read_bytes()
assert original.count(b'maxcpus=1')==1
assert original.replace(b"panic_sys_info=all_bt",b"panic_sys_info=all_bt pd_ignore_unused regulator_ignore_unused")==(d/'src/Launch.c').read_bytes()
assert (d/'src/Vm.c').read_bytes()==(baseline/'src/Vm.c').read_bytes().replace(b'{8000000,',b'{9000000,')
assert sha(r1/'l003.dtb')==json.loads((baseline/'fat.json').read_text())['sha256']['msm8996-gree-g0345d.dtb']
assert sha(r1/'kernel.config')==sha(d/'kernel.config')
assert sha(r1/'Image')==json.loads((d/'fat.json').read_text())['sha256']['Image']
assert sha(d/'kernel.config')==sha(r2/'kernel.config')
same={}
def compare(x,y,files):
    for f in files:
        assert (x/f).read_bytes()==(y/f).read_bytes(),f
        same[f]=sha(x/f)
compare(r1,r2,['Image','kernel.config','l003.dtb','init','debian-initrd.cpio.xz','initramfs.json','fat/fat.json','fat/ramdisk-fat.img'])
img='l020-probe-ram.img'
compare(a,b,[img,'chain.json','bds.json','hobs.json','release.sha256','event.png',
    'verification.json','BOOTAA64.EFI','blockio-fat.img','workspace/Build/g0345d/RELEASE_GCC5/FV/MSM8996PKG_UEFI.fd',
    'workspace/Build/g0345d/RELEASE_GCC5/AARCH64/BdsDxe.efi'])
assert same['blockio-fat.img']==same['fat/ramdisk-fat.img']==sha(d/'out/ramdisk-fat.img')
assert same['init']==json.loads((r1/'initramfs.json').read_text())['init_sha256']
assert len(json.loads((a/'chain.json').read_text())['cases'])==27
assert len(json.loads((a/'bds.json').read_text())['cases'])==15 # includes the separate exit callback
flags=['CONFIG_HOTPLUG_CPU=y','CONFIG_NR_CPUS=4','CONFIG_ARM_PSCI_FW=y','CONFIG_SMP=y','CONFIG_SYSFS=y',
       '# CONFIG_BLOCK is not set','# CONFIG_NET is not set','# CONFIG_USB_SUPPORT is not set',
       '# CONFIG_MODULES is not set','CONFIG_FB_SIMPLE=y']
flags.extend((d/'platform.fragment').read_text().splitlines())
assert all(f in (r1/'kernel.config').read_text().splitlines() for f in flags)
screens=[]
for q in [q1,q2]:
    meta=json.loads((q/'result.json').read_text())
    assert meta['inputs_sha256']['image']==same[img]
    assert meta['inputs_sha256']['launch_source']==sha(d/'src/Launch.c')
    assert meta['inputs_sha256']['debian-initrd.cpio.xz']==same['debian-initrd.cpio.xz']
    assert (q/'serial.log').read_bytes().endswith(b'12345')
    text=(q/'screen.txt').read_text()
    assert all(s in text for s in meta['markers_from_pixels'])
    assert 'UP REQUEST' not in text and 'DOWN REQUEST' not in text
    assert set(re.findall(r'(?m)^L020 ONLINE ([0-9-]+) *$',text))=={'0'}
    beats=re.findall(r'L020 HEARTBEAT \+(\d+)s uptime (\d+)s cpu (\d+)',text)
    assert [int(x[0]) for x in beats[:18]]==list(range(5,91,5))
    assert all(cpu=='0' for _,_,cpu in beats)
    assert sha(root/'debian/init-l020.c')==json.loads((r1/'initramfs.json').read_text())['init_source_sha256']
    scans=re.findall('L020 INVENTORY BEGIN(.*?)L020 INVENTORY END',text,re.S)
    assert len(scans)==2
    for scan in scans:
        for tag in ('RPMSG','REG'):
            assert re.search(r'L020 '+tag+r' (count=\d+|unavailable errno=\d+)',scan),tag
        assert 'L020 ONLINE 0' in scan and 'L020 FB' in scan
        for name in ('qcom_apcs_ipc','qcom-rpm-proc','qcom_glink_rpm','qcom_smd_rpm','qcom-clk-smd-rpm','gcc-msm8996','qcom_rpm_smd_regulator'):
            assert re.search(r'L020 '+name+r' (bound=\d+|missing errno=\d+)',scan),name
    assert text.index('INVENTORY END')<text.index('HEARTBEAT +30s')<text.rindex('INVENTORY BEGIN')
    screens.append(dict(heartbeat=beats,screen_sha256=sha(q/'screen.png')))
print(json.dumps(dict(builds=[a.name,b.name],same_host=True,identical=same,config=flags,
    vm_screens=screens,physical_smp_verified=False,device_boot_performed=False,
    trial_candidate=True),indent=2))
