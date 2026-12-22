set -eu
f=experiments/L075-wifi
r=$(cat experiments/L070-session/work.path)
out=$(cat "$f/work.path")
k=$r/linux-7.3.8
cp experiments/L076-power/v2/kernel.config "$out/.config"

src=$k/drivers/clk/qcom/mmcc-msm8996.c
backup=$(mktemp)
cp "$src" "$backup"
trap 'cp "$backup" "$src"; rm -f "$backup"' EXIT
sed -i '/^static int mmcc_msm8996_probe/i #include "monitor.h"' "$src"
cp "$f/monitor.h" "$k/drivers/clk/qcom/"
sed -i '/^\s*return qcom_cc_really_probe/i if (devm_device_add_group(\&pdev->dev, \&handoff_group)) return -EINVAL;' "$src"
grep -q devm_device_add_group "$src"
pci=$k/drivers/pci/controller/dwc/pcie-qcom.c
save=$(mktemp)
cp "$pci" "$save"
trap 'cp "$backup" "$src"; cp "$save" "$pci"; rm -f "$backup" "$save"' EXIT
python3 "$f/instrument.py" "$pci"
phy=$k/drivers/phy/qualcomm/phy-qcom-qmp-pcie-msm8996.c
gcc=$k/drivers/clk/qcom/gcc-msm8996.c
pm=$k/drivers/pinctrl/qcom/pinctrl-spmi-gpio.c
tlmm=$k/drivers/pinctrl/qcom/pinctrl-msm.c
idle=$k/drivers/cpuidle/cpuidle-psci.c
power=$k/drivers/spmi/g0345d-power.c
serial=$k/drivers/usb/gadget/legacy/serial.c
mkdir -p experiments/L123-torch
keep=$(mktemp -d)
codec="$k/sound/soc/codecs/wcd9335.c"
machine="$k/sound/soc/qcom/apq8096.c"
cp "$codec" "$keep/orig_codec"
cp "$machine" "$keep/orig_machine"
cp "$phy" "$gcc" "$pm" "$tlmm" "$idle" "$power" "$serial" "$k/drivers/ufs/core/ufshcd.c" "$k/drivers/scsi/sd.c" "$k/block/partitions/core.c" "$k/drivers/gpu/drm/g0345d.c" "$k/drivers/gpu/drm/msm/msm_gpu_devfreq.c" "$k/drivers/gpu/drm/msm/msm_gpu.h" "$k/drivers/gpu/drm/msm/msm_gpu.c" "$keep/"
restore_sources(){
 cp "$backup" "$src"; cp "$save" "$pci"
 cp "$keep/orig_codec" "$codec"; cp "$keep/orig_machine" "$machine"
 for file in "$phy" "$gcc" "$pm" "$tlmm" "$idle" "$power" "$serial" "$k/drivers/ufs/core/ufshcd.c" "$k/drivers/scsi/sd.c" "$k/block/partitions/core.c" "$k/drivers/gpu/drm/g0345d.c" "$k/drivers/gpu/drm/msm/msm_gpu_devfreq.c" "$k/drivers/gpu/drm/msm/msm_gpu.h" "$k/drivers/gpu/drm/msm/msm_gpu.c";do cp "$keep/${file##*/}" "$file";done
}
trap restore_sources EXIT
python3 experiments/L102-audio/clock.py "$machine"
patch --fuzz=0 -p1 -d "$k" < experiments/L102-audio/efuse-guard.patch
python3 experiments/L086-power/meter.py "$k"
sed -e 's/else schedule_delayed_work(\&h->rescue,msecs_to_jiffies(60000))/else schedule_delayed_work(\&h->rescue,msecs_to_jiffies(300000))/' -e '/if(rc || h->hits<=2/i\ if(!rc)cancel_delayed_work(\&h->rescue);' "experiments/L093-wake/g0345d.c" > "$k/drivers/gpu/drm/g0345d.c"
cp experiments/L123-torch/g0345d.c "$k/drivers/gpu/drm/g0345d.c"
python3 experiments/L093-wake/inject.py "$k"
python3 experiments/L081-persist/inject.py "$k"
# Preserve handoff state across noirq in this RAM diagnostic only.
sed -i '/^static struct gdsc mdss_gdsc = {$/a\\ .flags = ALWAYS_ON,' "$src"
sed -i '/^static struct gdsc pcie0_gdsc = {$/a\\ .flags = ALWAYS_ON,' "$gcc"
sed -i '/^static struct gdsc ufs_gdsc = {$/a\\ .flags = ALWAYS_ON,' "$gcc"
grep -A1 '^static struct gdsc mdss_gdsc =' "$src" | grep -q ALWAYS_ON
grep -A1 '^static struct gdsc pcie0_gdsc =' "$gcc" | grep -q ALWAYS_ON
grep -A1 '^static struct gdsc ufs_gdsc =' "$gcc" | grep -q ALWAYS_ON
python3 "$f/measure10.py" "$pci" "$phy" "$gcc" "$pm" "$tlmm"
python3 - "$idle" <<'PY'
import sys
from pathlib import Path
p=Path(sys.argv[1])
m='ret = cpuidle_register(drv, NULL);'
s=p.read_text()
assert s.count(m)==1
p.write_text(s.replace(m,"for (int j=1;j<drv->state_count;j++) drv->states[j].flags |= CPUIDLE_FLAG_OFF;\n\t"+m))
PY
python3 - "$power" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text()
m='#undef SAMPLE'
assert s.count(m)==1
p.write_text(s.replace(m,m+r"""
 {
  unsigned int cmd=0,cfg=0,rt=0,chg=0,icl=0,r07=0,r08=0,r0a=0,r0b=0,r10=0,f2=0,f6=0;
  if(!regmap_read(p->map,0x1340,&cmd) && !regmap_read(p->map,0x13f4,&cfg))
   dev_info(&s->dev,"L076 USB n=%u cmd=%02x cfg=%02x\n",p->samples+1,cmd,cfg);
  regmap_read(p->map,0x1010,&rt);
  regmap_read(p->map,0x100e,&chg);
  regmap_read(p->map,0x1309,&icl);
  regmap_read(p->map,0x1307,&r07);
  regmap_read(p->map,0x1308,&r08);
  regmap_read(p->map,0x130a,&r0a);
  regmap_read(p->map,0x130b,&r0b);
  regmap_read(p->map,0x1310,&r10);
  regmap_read(p->map,0x13f2,&f2);
  regmap_read(p->map,0x13f6,&f6);
  dev_info(&s->dev,"L108 CHG n=%u cmd=%02x cfg=%02x rt=%02x chg=%02x icl=%02x r07=%02x r08=%02x r0a=%02x r0b=%02x r10=%02x f2=%02x f6=%02x\n",
   p->samples+1,cmd,cfg,rt,chg,icl,r07,r08,r0a,r0b,r10,f2,f6);
 }
"""))
PY
python3 - "$power" "$serial" <<'PY'
from pathlib import Path
import sys
p,q=map(Path,sys.argv[1:])
s=p.read_text().replace('Fixed read list only, no PMIC writes or IRQ requests.', 'One-shot 500 mA USB2 configured test, masked bit only.')
s='#include <linux/suspend.h>\n'+s
s=s.replace('bool valid;', 'bool valid,changed,used,eligible,retry,dropped,resumed,waiting; bool unplugged,plug_pending; unsigned long plug_after,settle,wait_end; unsigned int rearms; u64 deadline_ns;\n struct delayed_work guard;\n unsigned long until;\n int budget; struct notifier_block pm_nb;')
# Retry only mismatched BCL duplicates. No retries on bus error,
# disabled monitoring, out-of-window voltage, or failures of SDP checks.
read='SAMPLE(0x4254, bcl, 4);'
assert s.count(read)==1
s=s.replace(read,read+'''
 if(bcl_en==0x80 && (bcl[0]!=bcl[2] || bcl[1]!=bcl[3])){
  dev_info(&s->dev,"L087 BCL torn pair, verifying again\\n");
  SAMPLE(0x4246, &bcl_en, 1);
  SAMPLE(0x4254, bcl, 4);
 }
''')
assert s.count('publish(p, bcl_en, bcl);')==1
s=s.replace('static void power_sample(', 'static void sdp_auto(struct probe_state *p);\nstatic void power_sample(').replace('publish(p, bcl_en, bcl);','publish(p, bcl_en, bcl);\n sdp_auto(p);')
s=s.replace('static int power_probe(',Path('experiments/L123-torch/usb.inc').read_text()+'\n'+Path('experiments/L123-torch/pmic3.inc').read_text()+'\nstatic int power_probe(')
s=s.replace('schedule_delayed_work(&p->work, 5 * HZ);','''INIT_DELAYED_WORK(&p->guard,sdp_guard);
 if(id[1]==0x13){
  struct power_supply *usb=devm_power_supply_register(&s->dev,&sdp_desc,&cfg);
  if(IS_ERR(usb))return PTR_ERR(usb);
  p->pm_nb.notifier_call=sdp_pm;
  rc=register_pm_notifier(&p->pm_nb);
  if(rc)return rc;
  rc=devm_add_action_or_reset(&s->dev,sdp_unregister,p);
  if(rc)return rc;
  p->eligible=true;
  rc=device_create_file(&s->dev,&dev_attr_pulse);
  if(rc)return rc;
 }
 schedule_delayed_work(&p->work, 5 * HZ);''')
s=s.replace('cancel_delayed_work_sync(&p->work);','device_remove_file(&s->dev,&dev_attr_pulse);\n sdp_shutdown(s);\n cancel_delayed_work_sync(&p->guard);\n cancel_delayed_work_sync(&p->work);').replace('.remove = power_remove,','.remove = power_remove,\n .shutdown = sdp_shutdown,')
assert 'struct power_supply *usb=' in s and '.shutdown = sdp_shutdown' in s
s=s.replace("bool valid,changed","int percent; bool valid,changed")
s=s.replace("POWER_SUPPLY_PROP_VOLTAGE_NOW,","POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW,")
s=s.replace("case POWER_SUPPLY_PROP_VOLTAGE_NOW:", "case POWER_SUPPLY_PROP_CAPACITY: if (p->percent < 0) rc=-ENODATA; else v->intval=p->percent; break; case POWER_SUPPLY_PROP_VOLTAGE_NOW:")
s=s.replace("publish(p, bcl_en, bcl);","mutex_lock(&p->lock); p->percent = soc[0]==soc[1] ? DIV_ROUND_CLOSEST((int)soc[0]*100,255) : -1; mutex_unlock(&p->lock); publish(p, bcl_en, bcl);")
s=s.replace('{ .compatible = "gree,g0345d-power-ro" }, {}', '{ .compatible = "gree,g0345d-power-ro" }, { .compatible = "gree,g0345d-pmic3-ro" }, {}')
s=s.replace('if (!of_machine_is_compatible("gree,g0345d") || !dev_get_regmap(s->dev.parent, NULL) || !of_device_is_compatible(s->dev.parent->of_node, "qcom,spmi-pmic"))',
'''if (!of_machine_is_compatible("gree,g0345d") || !dev_get_regmap(s->dev.parent, NULL) || !of_device_is_compatible(s->dev.parent->of_node, "qcom,spmi-pmic"))
		return -ENODEV;
	if (of_device_is_compatible(s->dev.of_node, "gree,g0345d-pmic3-ro")) {
		struct regmap *pm = dev_get_regmap(s->dev.parent, NULL);
		return g3_pmic3_probe(s, pm);
	}
	if (0)''')
s=s.replace('static void sdp_shutdown(struct platform_device *s)\n{\n struct probe_state *p=dev_get_drvdata(&s->dev);', 'static void sdp_shutdown(struct platform_device *s)\n{\n struct probe_state *p=dev_get_drvdata(&s->dev);\n if (!p || of_device_is_compatible(s->dev.of_node, "gree,g0345d-pmic3-ro")) return;')
assert 'g3_pmic3_probe' in s
assert 'p->percent' in s
p.write_text(s)
m='.bmAttributes\t= USB_CONFIG_ATT_SELFPOWER,'
assert q.read_text().count(m)==1
q.write_text(q.read_text().replace(m,'.bmAttributes = USB_CONFIG_ATT_ONE,\n .MaxPower = 500,'))
PY
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- KBUILD_BUILD_USER=g0345d KBUILD_BUILD_HOST=offline KBUILD_BUILD_TIMESTAMP='2026-12-16 00:00:00 UTC' KBUILD_BUILD_VERSION=1


"$k/scripts/config" --file "$out/.config" -d HZ_PERIODIC -e XZ_DEC_ARM64 -e SUSPEND -e PM_DEBUG -e PM_SLEEP_DEBUG -e NO_HZ_IDLE -e HIGH_RES_TIMERS -e CPU_FREQ -e CPUFREQ_DT -e ARM_QCOM_CPUFREQ_NVMEM -e CPU_FREQ_STAT -e CPU_FREQ_GOV_SCHEDUTIL -d CPU_FREQ_DEFAULT_GOV_PERFORMANCE -e CPU_FREQ_DEFAULT_GOV_POWERSAVE -e CPU_FREQ_GOV_PERFORMANCE -e CPU_IDLE -e ARM_PSCI_CPUIDLE -d ARM_PSCI_CPUIDLE_DOMAIN -e ZONE_DMA32 -e REGULATOR_FIXED_VOLTAGE -e FILE_LOCKING -e INOTIFY_USER -e FHANDLE -e CGROUPS -e CGROUP_PIDS -e NAMESPACES -e UTS_NS -e IPC_NS -e PID_NS -e USER_NS -e NET_NS -e SECCOMP -e SECCOMP_FILTER -e TMPFS_POSIX_ACL -e DEVTMPFS_MOUNT -e INPUT_UINPUT -e FANOTIFY -e AUTOFS_FS -e SIGNALFD -e EPOLL -e POSIX_MQUEUE --set-str LOCALVERSION -g0345d-key1
opts="SND_SOC_TFA989X BT BT_BREDR BT_LE BT_RFCOMM BT_BNEP HID_SUPPORT HID HID_GENERIC BT_HIDP SERIAL_DEV_BUS SERIAL_DEV_CTRL_TTYPORT BT_HCIUART BT_HCIUART_SERDEV BT_HCIUART_QCA SOUND SND SND_PCM SND_SOC SND_SOC_QCOM REMOTEPROC QCOM_Q6V5_ADSP RPMSG_QCOM_SMD QCOM_APR SLIMBUS SLIM_QCOM_NGD_CTRL SND_SOC_MSM8996 SND_SOC_WCD9335 RTC_CLASS PM_SLEEP QRTR QRTR_SMD QCOM_Q6V5_PAS RPMSG_QCOM_GLINK_SMEM QCOM_PD_MAPPER USB USB_ANNOUNCE_NEW_DEVICES USB_XHCI_HCD USB_XHCI_PLATFORM USB_STORAGE USB_HID USB_HIDDEV CONFIGFS_FS USB_CONFIGFS USB_CONFIGFS_SERIAL USB_CONFIGFS_ACM USB_CONFIGFS_ECM USB_CONFIGFS_RNDIS USB_CONFIGFS_NCM USB_CONFIGFS_MASS_STORAGE USB_CONFIGFS_F_FS VFAT_FS NLS_CODEPAGE_437 NLS_ISO8859_1 NLS_UTF8"
for opt in $opts;do "$k/scripts/config" --file "$out/.config" -e "$opt";done
make -s -C "$k" O="$out" olddefconfig
grep -qx CONFIG_ZONE_DMA32=y "$out/.config"
grep -qx CONFIG_ARM_PSCI_CPUIDLE=y "$out/.config"
for opt in FILE_LOCKING INOTIFY_USER FHANDLE CGROUPS CGROUP_PIDS NAMESPACES UTS_NS IPC_NS PID_NS USER_NS NET_NS SECCOMP SECCOMP_FILTER TMPFS_POSIX_ACL DEVTMPFS_MOUNT INPUT_UINPUT FANOTIFY AUTOFS_FS SIGNALFD EPOLL POSIX_MQUEUE XZ_DEC_ARM64 SUSPEND PM_SLEEP_DEBUG NO_HZ_IDLE CPUFREQ_DT ARM_QCOM_CPUFREQ_NVMEM CPU_FREQ_DEFAULT_GOV_POWERSAVE CPU_FREQ_GOV_SCHEDUTIL;do grep -qx "CONFIG_$opt=y" "$out/.config" || { echo "missing $opt";exit 1; };done
for opt in $opts;do grep -qx "CONFIG_$opt=y" "$out/.config" || echo "missing $opt";done
for opt in SND_SOC_TFA989X REMOTEPROC QCOM_Q6V5_ADSP QCOM_Q6V5_PAS QRTR QRTR_SMD RPMSG_QCOM_GLINK_SMEM QCOM_PD_MAPPER USB USB_XHCI_HCD USB_STORAGE USB_CONFIGFS USB_CONFIGFS_MASS_STORAGE USB_CONFIGFS_ECM USB_CONFIGFS_RNDIS USB_CONFIGFS_F_FS VFAT_FS;do grep -qx "CONFIG_$opt=y" "$out/.config" || { echo "FATAL missing $opt"; exit 1; };done
make -s -C "$k" O="$out" -j12 Image
cp "$out/.config" "experiments/L123-torch/kernel.config"
cp "$out/arch/arm64/boot/Image" "experiments/L123-torch/Image"
sha256sum "experiments/L123-torch/kernel.config" "experiments/L123-torch/Image"
