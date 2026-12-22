#!/usr/bin/env python3
"""Verify effective kernel configuration after Kconfig dependency resolution."""
import sys
from pathlib import Path

cfg = Path(sys.argv[1]).read_text().splitlines()
checks = Path(__file__).with_name('ufs-ro.config').read_text().splitlines()
checks += [f'CONFIG_{k}=y' for k in (
    'MSM_GCC_8996', 'QCOM_GDSC', 'QCOM_CLK_SMD_RPM', 'QCOM_SMD_RPM',
    'REGULATOR_QCOM_SMD_RPM', 'QCOM_CLK_APCC_MSM8996', 'USB_G_SERIAL',
    'PHY_QCOM_QUSB2', 'USB_DWC3_QCOM', 'BLK_DEV_INITRD', 'RD_XZ')]
if sys.argv[2:] == ['net1']:
    checks.remove('CONFIG_USB_G_SERIAL=y')
    checks += ['CONFIG_'+x+'=y' for x in ['USB_CONFIGFS','USB_CONFIGFS_ACM','USB_CONFIGFS_NCM','USB_F_ACM','USB_F_NCM','INET']]
    checks += ['# CONFIG_'+x+' is not set' for x in ['USB_G_SERIAL','USB_CONFIGFS_MASS_STORAGE','USB_F_MASS_STORAGE']]
if sys.argv[2:] in (['root1'],['net1']):
    # L056 only: the verified kernel retains the SCSI read-only patch.
    for sym in ('BLK_DEV','SWAP','EXT4_FS'):
        checks.remove(f'# CONFIG_{sym} is not set')
        checks.append(f'CONFIG_{sym}=y')
    checks += ['CONFIG_ZRAM=y', '# CONFIG_ZRAM_WRITEBACK is not set',
               '# CONFIG_BLK_DEV_LOOP is not set']
for want in checks:
    if want.startswith('# CONFIG_'):
        prefix = want.split()[1] + '='
        if any(line.startswith(prefix) for line in cfg):
            raise SystemExit('Unsafe config: ' + prefix)
    elif want.startswith('CONFIG_') and want not in cfg:
        raise SystemExit('Missing dependency: ' + want)
print('Kconfig dependencies and exclusions passed')
