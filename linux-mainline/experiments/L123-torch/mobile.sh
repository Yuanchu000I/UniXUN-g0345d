#!/bin/bash
set -eu
export LD_LIBRARY_PATH=/run/svc/libs:/run/svc/mods:/run:/usr/lib/aarch64-linux-gnu/pulseaudio
export PATH=/run/svc/bin:/usr/sbin:/usr/bin:/sbin:/bin LC_ALL=C HOME=/root
export XDG_RUNTIME_DIR=/run/user/0 LIBSEAT_BACKEND=seatd SEATD_VTBOUND=0 DENIAL_POLKIT_AGENT=1 MESA_SHADER_CACHE_DISABLE=true
mkdir -p /tmp/.X11-unix /run/dbus /run/user/0 /run/udev/data /root /var/cache /var/tmp
chmod 1777 /tmp /tmp/.X11-unix
chmod 700 "$XDG_RUNTIME_DIR"
[[ $(cat /sys/class/input/event2/device/name) == "Synaptics NX608-JDIA" ]]
dev=$(cat /sys/class/input/event2/dev)
udevadm test-builtin input_id /sys/class/input/event2 >/run/input 2>&1 || :
cat /run/input|tail -9
printf 'E:ID_INPUT=1\nE:ID_INPUT_TOUCHSCREEN=1\nE:ID_SEAT=seat0\nG:seat\nQ:seat\nI:1\nV:1\n' > "/run/udev/data/c$dev"
for key in /sys/class/input/event*;do
 case $(cat "$key/device/name") in
  pm8941_pwrkey|pm8941_resin|gpio-keys)
   printf 'E:ID_INPUT=1\nE:ID_INPUT_KEY=1\nE:ID_INPUT_KEYBOARD=1\nE:ID_SEAT=seat0\nG:seat\nQ:seat\nI:1\nV:1\n' >"/run/udev/data/c$(cat "$key/dev")";;
 esac
done
if [[ $1 == check ]];then
 timeout 40 /pool gbm
 denial-session --check
 echo MOBILE_READY
 exit
fi
[[ $1 == show ]]
mkdir -p /run/systemd
date +%s >/run/boot-time
rtc=$(cat /sys/class/rtc/rtc0/since_epoch || echo 0)
printf 'P2 rtc epoch=%s\n' "$rtc" >>/run/svc/events
if (( $(date +%s) < 1797696993 ));then date -s @1797696993 >/dev/null || :;fi
if [[ ! -e /run/p2/ready ]];then
 if bash /run/svc/cache.sh load >/run/cache.log 2>&1;then
  echo 'P2 cache hit' >>/run/svc/events
 else
  touch /run/p2/accept
  echo 'P2 cache USB' >>/run/svc/events
 fi
fi
dbus-daemon --system --fork --nopidfile
# Denial asks this private system bus for power actions. Debian is a
# session in a PID namespace, not the owner of initramfs PID 1.
/run/svc/g3login >/run/login.log 2>&1 &
for _ in {1..20};do
 if busctl --system --timeout=1 --no-pager --acquired list |grep -q '^org.freedesktop.login1 ';then break;fi
 sleep .1
done
if [[ -x /usr/lib/polkit-1/polkitd ]];then
 /usr/lib/polkit-1/polkitd --no-debug >/run/polkit.log 2>&1 &
fi
mkdir -p /run/NetworkManager /run/udev/data
if [[ -e /sys/class/net/wlan0/ifindex ]];then
 printf 'I:1\nE:ID_NET_DRIVER=ath10k_pci\n' >"/run/udev/data/n$(cat /sys/class/net/wlan0/ifindex)"
fi
/usr/sbin/NetworkManager --no-daemon >/run/nm.log 2>&1 &
/touch &
seatd -l info &
sleep 1
export DENIAL_RUST_LOG=denial=info,deniald::dpms=debug,deniald::kms_session=debug,denial_kms=info,smithay=warn,smithay::backend::drm=info
# Keep display and rescue available if an optional daemon fails.
if [[ -x /run/bluetoothd && -e /sys/class/bluetooth/hci0 ]];then
 /run/bluetoothd --nodetach >/run/bluez.log 2>&1 &
 (
 for i in {1..20};do
  if busctl --system --timeout=3 get-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered >/run/power 2>/dev/null;then
   busctl --system --timeout=5 set-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered b true || :
   break
  fi
  sleep 1
 done
 while sleep 4;do
  busctl --system --timeout=3 get-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered >/run/power || :
 done
 ) &
fi
mkdir -p /var/lib/upower
/run/svc/bin/upowerd >/run/upower.log 2>&1 &
export ALSA_CONFIG_PATH=/run/svc/alsa.conf
cat >/run/mobile.pa <<'PA'
.fail
load-module module-native-protocol-unix
load-module module-null-sink sink_name=Night
PA
if [[ -w /sys/class/remoteproc/remoteproc0/state ]];then
 echo start >/sys/class/remoteproc/remoteproc0/state 2>/run/adsp-start.log || :
fi
echo "P2 adsp_state=$(cat /sys/class/remoteproc/remoteproc0/state 2>/dev/null || echo missing)" >>/run/svc/events
for _ in {1..20};do [[ -e /sys/class/sound/card0 ]] && break;sleep 1;done
if [[ -e /sys/class/sound/card0 && -x /run/svc/bin/amixer && -f /run/svc/mods/module-alsa-sink.so ]];then
 if /run/svc/bin/amixer -q -D hw:0 cset 'name=QUAT_MI2S_RX Audio Mixer MultiMedia1' 1 >/run/amixer.log 2>&1;then
  cat >/run/mobile.pa <<'PA'
.fail
load-module module-native-protocol-unix
load-module module-alsa-sink device=hw:0,0 sink_name=Speaker rate=48000 channels=2 format=s16le
set-default-sink Speaker
set-sink-volume Speaker 0x4ccc
PA
  echo 'P2 audio sink=Speaker vol=30%' >>/run/svc/events
 else
  echo 'P2 audio amixer_failed fallback=Night' >>/run/svc/events
 fi
else
 echo 'P2 audio fallback=Night' >>/run/svc/events
fi
if [[ -x /run/svc/denial-upgrade.sh ]];then
 bash /run/svc/denial-upgrade.sh >/run/denial-upgrade.log 2>&1 &
fi
export TZ=Asia/Shanghai LANG=C.UTF-8 LC_ALL=C.UTF-8 FONTCONFIG_FILE=/run/svc/font.conf
mkdir -p /run/locale /run/font-cache
if timeout 25 localedef --no-archive -i zh_CN -f UTF-8 /run/locale/zh_CN.utf8 >/run/locale.log 2>&1;then
 export LOCPATH=/run/locale LANG=zh_CN.UTF-8 LC_ALL=zh_CN.UTF-8 LANGUAGE=zh_CN:zh:en
fi

exec dbus-run-session -- bash -c '
 export PULSE_RUNTIME_PATH=/run/user/0/pulse
 mkdir -p "$PULSE_RUNTIME_PATH"
 pulseaudio -n -F /run/mobile.pa --dl-search-path=/run/svc/mods --daemonize=no --exit-idle-time=-1 --log-target=stderr >/run/pulse.log 2>&1 &
 (
 logged_pa=0
 while sleep 5;do
  names=$(busctl --system --no-pager --acquired list 2>/dev/null || :)
  flags=""
  for svc in org.freedesktop.UPower org.freedesktop.PolicyKit1 org.bluez org.freedesktop.NetworkManager;do
   if [[ $names == *"$svc "* ]];then flags+=1;else flags+=0;fi
  done
  if timeout 3 pactl info >/dev/null 2>&1;then flags+=1;else flags+=0;fi
  if timeout 3 pactl list short sinks 2>/dev/null|grep -qwE "Speaker|Night";then flags+=1;else flags+=0;fi
  if [[ $logged_pa == 0 && $flags == *0* && -s /run/pulse.log ]];then
   logged_pa=1
   tail -6 /run/pulse.log | sed "s/^/P2 pa /" >>/run/svc/events
  fi
  printf "%s" "$flags" >/run/svc/status
 done
 ) &
 # L105-native: Denial handles the physical power key and native power menu directly.
 bash /run/svc/check.sh >/run/check.log 2>&1 &
 exec denial-session
'
