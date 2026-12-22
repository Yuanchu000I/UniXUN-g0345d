set -eu
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
stage(){ printf '%s' "$*" >/run/stage; }
power=/run/g3-power
mkdir -p "$power"
chmod 700 "$power"
touch "$power/runtime"
pw(){ printf 'P2 power %s\n' "$*" >> /run/charge.tsv; }
dmesg | grep -E 'L11(0|1|6) (HAP|FLASH|pmic3|vibe|torch|SLPI)' >> /run/charge.tsv || :
mkdir -p /run/mro /lib/firmware/qcom/msm8996
if mount -t vfat -o ro /dev/sde11 /run/mro 2>/dev/null; then
 cp /run/mro/image/slpi* /lib/firmware/qcom/msm8996/ 2>/dev/null && echo "L116 SLPI fw_copied=$(ls /lib/firmware/qcom/msm8996/slpi* 2>/dev/null | wc -l)" >> /run/charge.tsv || echo 'L116 SLPI fw_copy_failed' >> /run/charge.tsv
 umount /run/mro || :
fi
rmdir /run/mro 2>/dev/null || :
for rp in /sys/class/remoteproc/remoteproc*; do
 [[ -d $rp ]] || continue
 rname=$(cat "$rp/name" 2>/dev/null || echo unknown)
 rdev=$(basename "$(readlink -f "$rp/device" 2>/dev/null || echo none)")
 rstate=$(cat "$rp/state" 2>/dev/null || echo unknown)
 printf 'L116 RPROC %s name=%s dev=%s state=%s\n' "$(basename "$rp")" "$rname" "$rdev" "$rstate" >> /run/charge.tsv
 if [[ $rdev == 1c00000.remoteproc && $rstate != running ]]; then
  echo start > "$rp/state" 2>/run/slpi-start.log || :
  sleep 1
  printf 'L116 SLPI after=%s err=%s\n' "$(cat "$rp/state" 2>/dev/null || echo err)" "$(tr '\n' ' ' < /run/slpi-start.log 2>/dev/null || :)" >> /run/charge.tsv
 fi
done
for uev in /sys/class/block/*/uevent; do
 if grep -qE '^PARTNAME=(modem|firmware|persist|fsg|dsp)$' "$uev" 2>/dev/null; then
  printf 'L110 PART %s %s\n' "$(basename "$(dirname "$uev")")" "$(grep '^PARTNAME=' "$uev")" >> /run/charge.tsv
 fi
done
stage preflight
u=/sys/bus/platform/devices/624000.ufshc
echo on > "$u/power/control"
[[ $(cat "$u/power/runtime_status") == active ]]
echo 0 > "$u/spm_lvl"
[[ $(cat "$u/spm_lvl") == 0 ]]
dmesg | grep -q 'L091 HS-B rx=3 tx=3 rc=0' || exit 1
policies=(/sys/devices/system/cpu/cpufreq/policy0 /sys/devices/system/cpu/cpufreq/policy2)
gpu=/sys/class/devfreq/b00000.gpu
ts=/sys/bus/platform/devices/4a9000.thermal-sensor/cpu_tsens
boost=0
cap(){
 for policy in "${policies[@]}";do echo 729600 >"$policy/scaling_max_freq";done
 if [[ -e $gpu/max_freq ]];then echo 214000000 >"$gpu/max_freq";fi
}
cap
for policy in "${policies[@]}";do
 echo schedutil >"$policy/scaling_governor"
done

for d in /sys/class/devfreq/*gpu*;do [[ ! -e $d/gpu_stats ]] || ln -sf "$d/gpu_stats" /run/gpu;done
echo 64 >/sys/class/backlight/g0345d-dcs/brightness
mkdir -p /dev/shm /dev/pts
cd /sys/class/block
[[ $(uname -r) == 7.3.8-g0345d-key1 && $(<sda9/start) == 594496 && $(<sda9/size) == 115649944 && $(<sda/size) == 116244480 && $(<sda/queue/logical_block_size) == 4096 ]]
grep -qx PARTNAME=userdata sda9/uevent
grep -qx PARTUUID=e71d5065-30d4-2867-7256-c336530794fb sda9/uevent
[[ $(blkid -p -s UUID -o value /dev/sda9) == 19a51df4-2014-41d6-846c-e35ed1a67024 ]]
mkdir -p /run/l082/root
cd /run/l082
bash /radio.sh >/run/radio.log 2>&1 &
stage mounting
pid=
mounted=0
cleanup(){
 cap || :
 trap '' HUP INT TERM
 if [[ -n ${keypid:-} ]];then kill -TERM "$keypid" 2>/dev/null || :;wait "$keypid" || :;fi
 if [[ -n $pid ]];then
  stage stopping
  kill -TERM "$pid" 2>/dev/null || :
  for ((j=0;j<10;j++));do kill -0 "$pid" 2>/dev/null || break; sleep 1;done
  if kill -0 "$pid" 2>/dev/null;then kill -KILL "$pid" 2>/dev/null || :;fi
  wait "$pid" || :
 fi
 if ((mounted));then
  stage syncing
  sync || return 1
  for tries in {1..6};do
   if umount root;then break;fi
   if ((tries==6));then stage busy;return 1;fi
   sleep 1
  done
 fi
 for ((j=0;j<30;j++));do
  if [[ ! -e /sys/fs/ext4/sda9 ]] && ! grep -qs ' 8:9 ' /proc/[0-9]*/mountinfo;then
   sync || return 1
   blockdev --setro /dev/sda || return 1
   if [[ -z ${requested_power:-} ]];then stage rescued;else stage unmounted;fi
   return 0
  fi
  sleep 1
 done
 stage busy
 return 1
}
power_exit(){
 local code=$1
 trap - EXIT
 rm -f "$power/online" "$power/can-sleep"
 if ! cleanup;then stage busy;exit 1;fi
 if [[ $code == 101 || $code == 102 ]];then
  [[ $mounted == 1 && ! -e /run/rescue && $(cat /sys/class/block/sda/ro) == 1 ]] || exit 1
  [[ ! -e /sys/fs/ext4/sda9 ]] && ! grep -qs ' 8:9 ' /proc/[0-9]*/mountinfo || exit 1
  sync || exit 1
  : > /run/g3-clean || exit 1
  exit "$code"
 fi
 exit 0
}
trap 'power_exit 0' EXIT
trap 'exit 1' HUP INT TERM
blockdev --setrw /dev/sda
mount -t ext4 -o rw,nodiscard,noatime /dev/sda9 root
mounted=1
grep -qx G0345D-L081 root/.l081-test
stage firmware
mkdir -p /lib/firmware/qcom
cp root/usr/lib/firmware/qcom/a530* /lib/firmware/qcom/
echo 64 >/sys/class/backlight/g0345d-dcs/brightness
stage starting
# L105-native: Let Denial own pm8941_pwrkey natively (no EVIOCGRAB).
keypid=
unshare -m -p -f --kill-child /bin/bash /launch.sh show >ui.log 2>&1 &
pid=$!
service_sleep(){
 set -eu
 local r=/sys/class/rtc/rtc0 p=/sys/power b=/sys/class/backlight/g0345d-dcs
 local start ok now irq
 printf 'service guard' >/run/wake
 [[ -e $power/sleeping && -e $power/online && -e $power/can-sleep && ! -e /run/rescue ]]
 [[ $uv -gt 3600000 && $soc -ge 15 && $alive == 1 && $count == 8 && $peak -ge 5000 && $peak -lt 60000 && $(cat "$b/actual_brightness") == 0 ]]
 [[ $(cat "$u/spm_lvl") == 0 && $(cat "$u/power/runtime_status") == active ]]
 printf 'service preflight' >/run/wake
 grep -Fq '[none]' "$p/pm_test" && grep -qw freeze "$p/state" || return 20
 sync
 printf 'service disk' >/run/wake
 timeout 6 dd if=/dev/sda of=/run/ref bs=4096 count=1 iflag=direct status=none
 start=$(cat "$r/since_epoch")
 ok=$(cat "$p/suspend_stats/success")
 printf 'service freeze' >/run/wake
 pw "s2idle entry dpms=$(grep -c 'powered off KMS output through DRM DPMS' ui.log || :) wake=key"
 echo freeze > "$p/state"
 now=$(cat "$r/since_epoch")
 irq=$(cat "$p/pm_wakeup_irq" || echo unknown)
 printf 'slept=%s irq=%s' "$((now-start))" "$irq" >/run/wake
 : > "$power/blocked"
 timeout 6 dd if=/dev/sda of=/run/post bs=4096 count=1 iflag=direct status=none
 cmp /run/ref /run/post
 [[ $(cat "$p/suspend_stats/success") -gt $ok ]]
 rm -f "$power/blocked"
 printf ' UFS_OK success' >>/run/wake
}
diaglog(){
 {
  printf 'P2 Observe %s %s touch=%s dp=%s light=%s\n' "$1" "$uptime_s" "$touch" "$dp" "$bl"
  grep -E '^(MemAvailable|CmaTotal|CmaFree):' /proc/meminfo|sed 's/^/P2 RAM /'
  dmesg | grep -Ei 'L101 |L100 |dma_alloc|cma_alloc|alloc_contig|L069AT23|g0345d-kms .* (err|fail)|gpu fault|kgsl.*fault|arm-smmu.*fault|msm_gpu.*fault|adreno.*fault|drm.*(timeout|fail|ERROR)|deniald.*(fatal|segfault)|oom-kill' |tail -32 |cut -c1-180 |sed 's/^/P2 K /'
  for f in $(grep -l '^deniald$' /proc/[0-9]*/comm 2>/dev/null);do
    pr=${f%/comm}
    printf 'P2 proc %s %s w=%s fd=%s\n' "$pr" "$(grep -E '^(State|Threads|VmRSS):' "$pr/status" | tr '\n' ' ')" "$(cat "$pr/wchan")" "$(ls "$pr/fd"|wc -l)"
    for task in "$pr"/task/*;do
      name=$(cat "$task/comm" 2>/dev/null || :)
      case "$name" in
        deniald|*render*|*kms*|*raster*|*platform*|*flutter*|*io.flutter*) printf 'P2 task %.16s %s %s\n' "$name" "$(cut -d' ' -f3 "$task/stat")" "$(cat "$task/wchan")";;
      esac
    done
  done
  sed -E 's/\x1B\[[0-9;]*[mK]//g' ui.log |grep -Ei 'drm|kms|framebuffer|presentation|page.flip|vblank|gpu|output|dpms|power-off|power-on|scanout|panic|fatal|^Error: |vulkan|Volition|commit refused|failed to render|immediate recovery|os error [0-9]+|timed out|timeout' |grep -Eiv 'clipboard|passw|ssid|app.id|title=|[[:alnum:]]+://|/root/|notification|token=|secret|address=|passphrase|window=|authentication|logind|^.*could not create .*GLES|created hardware|output-local scanout|created.*raster|frame_scheduler|screen capture|bluetooth|nmClient|wireless|NetworkManager|polkit|screencopy|sensor|keyring|keyboard|cargo/|pointer|input.event|xembed|org.freedesktop|thermal|battery|secret|sound|app_id' |head -c 450000 |awk '/reset KMS state after a recoverable/{if (++i>1)exit} {print}'|tail -55|cut -c1-380|sed 's/^/P2 U /'
 } >> /run/charge.tsv 2>/dev/null || :
}
restarts=0
prev_touch=0
read -r ticks _ </proc/uptime; last_input=${ticks%.*}
handle_power(){
 [[ ! -e /run/rescue ]] || return 0
 if [[ -e $power/reboot || -e $power/poweroff ]];then
  if [[ -f $power/reboot && ! -e $power/poweroff ]];then requested_power=reboot;code=101
  elif [[ -f $power/poweroff && ! -e $power/reboot ]];then requested_power=poweroff;code=102
  else return 0;fi
  [[ -e $power/online && -e /run/p2/base && ! -e $power/sleeping ]] || return 0
  pw "shutdown accepted $requested_power"
  power_exit "$code"
 fi
}
for ((i=0; ;i++));do
 handle_power
 kill -0 "$pid" 2>/dev/null || break
 last=$(dmesg|grep -E 'L069AT23 (enable|flip|restore|watchdog|delivered)|unhandled exception|GPU fault|gpu fault'|tail -1|cut -c1-47)
 alive=$(grep -l '^deniald$' /proc/[0-9]*/comm 2>/dev/null|wc -l)
 touch=$(grep -c 'L080 release' ui.log || :)
 if [[ "$prev_touch" != "$touch" ]]; then read -r ticks _ </proc/uptime; last_input=${ticks%.*}; prev_touch=$touch; fi
 dp=$(grep -ic 'dpms' ui.log || :)
 bl=$(cat /sys/class/backlight/g0345d-dcs/actual_brightness || :)
 printf 'd%s t%s p%s b%s %s %s' "$alive" "$touch" "$dp" "$bl" "$(cat /run/key.state 2>/dev/null || echo none)" "$last" >/run/diag
 b=/sys/class/power_supply/g0345d-battery
 peak=0
 count=0
 for word in $(cat "$ts" 2>/dev/null || :); do
  if [[ $word =~ ^s[0-9]+=([0-9]+)$ ]]; then
   x=${BASH_REMATCH[1]}
   count=$((count+1))
   if ((x>peak));then peak=$x;fi
  fi
 done
 uv=$(cat "$b/voltage_now" || echo 0)
 soc=$(cat "$b/capacity" || echo 0)
 if [[ -r $gpu/max_freq && -r $gpu/available_frequencies ]];then
  if ((boost==0));then echo 214000000 >"$gpu/max_freq";fi
  if ((count!=8 || peak<5000 || peak>=65000 || uv<3650000 || soc<20));then
   if ((boost==1));then cap; boost=2;fi
  elif ((boost==0 && i>=4 && peak<50000 && uv>=3800000 && soc>20));then
   top=0
   for hz in $(cat "$gpu/available_frequencies");do
    [[ $hz =~ ^[0-9]+$ ]] || exit 1
    if ((hz>top));then top=$hz;fi
   done
   ((top>=214000000 && top<=624000000)) || exit 1
   for policy in "${policies[@]}";do
    hz=$(<"$policy/cpuinfo_max_freq")
    ((hz>=729600 && hz<=2150400)) || exit 1
    echo "$hz" >"$policy/scaling_max_freq"
   done
   echo "$top" >"$gpu/max_freq"
   boost=1
  fi
 fi
 limits="$(cat "${policies[0]}/scaling_max_freq")-$(cat "${policies[1]}/scaling_max_freq")-$(cat "$gpu/max_freq" 2>/dev/null || echo NA)"
 # Report actual time in top CPU OPP in USER_HZ ticks, not just the limit.
 for policy in "${policies[@]}"; do
  high=$(<"$policy/cpuinfo_max_freq")
  ticks=NA
  if [[ -r $policy/stats/time_in_state ]];then
   while read -r freq dur;do
    if [[ $freq == "$high" ]];then ticks=$dur;break;fi
   done <"$policy/stats/time_in_state"
  fi
  limits="$limits-$high:$ticks"
 done
 net=$(cat /sys/class/net/wlan0/operstate 2>/dev/null || echo missing)
 nm=$(grep -c '^Name:.*NetworkManager' /proc/[0-9]*/status 2>/dev/null|grep -c ':1$' || :)
 printf '%s %s %s %s %s' "$net" "$nm" "$(cat $b/capacity || echo NA)" "$(cat $b/current_now || echo NA)" "$(cat $b/status || echo NA)" >/run/health.tmp
 charge=$(dmesg | grep -E 'L076 (restored|USB2 configured|rearm attempt)' | tail -1 || :)
 case $charge in *restored*) ch=R;; *configured*) ch=C;; *) ch=?;; esac
 read -r ticks _ </proc/uptime; uptime_s=${ticks%.*}
 printf ' %s/%s/%s i%s' "$peak" "$boost" "$ch"  "$((uptime_s-last_input))" >>/run/health.tmp
 for policy in /sys/devices/system/cpu/cpufreq/policy*; do
  [[ -r $policy/scaling_cur_freq && -r $policy/scaling_governor ]] || continue
  printf ' %s=%s/%s' "${policy##*policy}" "$(<"$policy/scaling_governor")" "$(<"$policy/scaling_cur_freq")" >>/run/health.tmp
 done
 # Host-independent observations every 5 loops, including cable changes.
 udc=$(cat /sys/class/udc/*/state 2>/dev/null || echo absent)
 if ((i%5==0)) || [[ $udc != "${old_udc:-}" ]];then
  old_udc=$udc
  read -r stamp _ </proc/uptime
  budget=$(cat /sys/class/power_supply/g0345d-sdp/input_current_limit || echo NA)
  flags=$(dmesg | grep 'P8POWER n=' | tail -1 | sed 's/.*P8POWER //' || :)
  chgreg=$(dmesg | grep 'L108 CHG n=' | tail -1 | sed 's/.*L108 CHG //' || :)
  if ((i<8000)); then
   printf '%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s\n' "$stamp" "$udc" "$budget" "$uv" "$(cat "$b/current_now" || echo NA)" "$(cat "$b/capacity" || echo NA)" "$peak" "$bl" "$ch" "$touch" "$flags" "$chgreg" >>/run/charge.tsv
  fi
 fi
 hci=0;card=0
 [[ ! -e /sys/class/bluetooth/hci0 ]] || hci=1
 if grep -qs 'b false' /run/btstate;then hci=2;fi
 if grep -qs 'b true' /run/btstate;then hci=3;fi
 [[ ! -e /sys/class/sound/card0 ]] || card=1
 printf ' H%sA%sR%s' "$hci" "$card" "$restarts" >>/run/health.tmp
 cat /run/health.tmp >/run/health
 [[ ! -e /run/rescue ]] || break
 if [[ -e /run/p2/base && $alive == 1 && ! -e "$power/online" ]];then
  : > "$power/online"
  pw "ready online"
 fi
 if [[ -e $power/observe && ! -e $power/sleeping ]];then
  rm -f "$power/observe"
  diaglog after-sleep
  pw "post light=$bl alive=$alive dpms=$dp"
 fi
 if [[ -f "$power/suspend" ]];then
  : > "$power/in-kernel"
  rm -f "$power/suspend"
  set +e
  (service_sleep) > /run/nap.log 2>&1
  result=$?
  set -e
  if ((result==0));then
   pw "resume $(cat /run/wake)"
   : > "$power/finished"
  else
   pw "sleep failed rc=$result step=$(cat /run/wake)"
   : > "$power/failed"
  fi
  : > "$power/observe"
  rm -f "$power/in-kernel"
  continue
 fi
 if [[ ! -f "$power/sleeping" ]];then
  if [[ -e "$power/online" && $bl -gt 0 && $uv -gt 3600000 && $soc -ge 15 && $alive == 1 && $count == 8 && $peak -ge 5000 && $peak -lt 60000 && $last == *"flip "* && ! -e "$power/blocked" ]];then
   [[ -e "$power/can-sleep" ]] || : > "$power/can-sleep"
  else
   rm -f "$power/can-sleep"
  fi
 fi
 if [[ -f "$power/sleeping" ]];then
  stage sleeping
  sleep .25
  continue
 fi
 if [[ $last == *"restore=0 "* && $restarts == 0 ]];then
  if [[ ! -e /run/p2/lost ]];then
   touch /run/p2/lost;diaglog disabled
  elif [[ ! -e /run/p2/later ]];then
   touch /run/p2/later;diaglog later
  fi
 elif [[ $last == *"flip "* && -d /run/p2 && ! -e /run/p2/base ]];then
  touch /run/p2/base;diaglog baseline
 fi
 if [[ $last == *"restore=0 "* && $restarts == 0 ]];then
  if [[ ${previous:-} != "$last" ]];then
   previous=$last
   printf 'P2 restore %s light=%s touch=%s dpms=%s\n' "$last" "$bl" "$touch" "$dp" >> /run/charge.tsv
   grep -Eio 'panic(ked)?|dpms[^[:space:]]{0,18}|out of memory|disabled output|unhandled exception|segmentation fault|failed to (render|present|submit|import)|page flip failed|surface lost|fatal|assertion failed|backtrace' ui.log | tail -16 | sed 's/^/P2 UI /' >>/run/charge.tsv || :
  fi
 fi
 if [[ $last == *"restore=0 "* && $last != *"disable"* && $restarts == 0 ]];then
  printf '%s' "$last" >/run/reason
  restarts=1
  stage restarting
  kill -TERM "$pid" 2>/dev/null || :
  for j in {1..8};do kill -0 "$pid" 2>/dev/null || break;sleep 1;done
  if kill -0 "$pid" 2>/dev/null;then break;fi
  wait "$pid" || :
  unshare -m -p -f --kill-child /bin/bash /launch.sh show >ui.log 2>&1 &
  pid=$!
 fi
 if dmesg|grep -q 'L069AT23 watchdog';then break;fi
 if [[ $last == *"L069AT23 restore="* ]];then stage "restore-$i-$uv"
 elif dmesg|grep -q 'L069AT23 flip .*rc=0';then stage "display-$i-$uv-$limits-S$(cat /run/services 2>/dev/null || :)";elif ((i>420));then break;else v=$(cat /sys/class/power_supply/g0345d-battery/voltage_now || echo 0)
 if [[ $v -gt 0 && $v -lt 3500000 ]];then break;fi
 phase=starting
 if grep -q 'created hardware GLES' ui.log;then phase=gles;fi
 if grep -q 'Impeller rendering' ui.log;then phase=flutter;fi
 if dmesg|grep -q 'L069AT23 enable .*rc=0';then phase=scan;fi
 stage "$phase-$i-$v";fi
 for _ in {1..10};do
  if [[ -e "$power/suspend" || -e "$power/poweroff" || -e "$power/reboot" || -e /run/rescue ]];then break;fi
  sleep .2
 done
done
