#!/bin/bash
export LC_ALL=C
event(){ printf 'P2 %s\n' "$*" >>/run/svc/events; }
ok(){ if "$@" >/dev/null 2>&1;then printf 1;else printf 0;fi; }
event "boot=$(cat /run/boot-time) now=$(date +%s)"
for i in {1..45};do
 for s in "$XDG_RUNTIME_DIR"/wayland-*;do [[ -S $s ]] && export WAYLAND_DISPLAY=$(basename "$s");done
 [[ -n $WAYLAND_DISPLAY ]] && break
 sleep 1
done
n=org.freedesktop.Notifications
for i in {1..15};do
 notify=$(ok busctl --user --timeout=3 call "$n" /org/freedesktop/Notifications "$n" GetServerInformation)$(ok busctl --user --timeout=3 call "$n" /org/freedesktop/Notifications "$n" GetCapabilities)
 [[ $notify == 11 ]] && break
 sleep 1
done
caps=$(busctl --user --timeout=3 call "$n" /org/freedesktop/Notifications "$n" GetCapabilities 2>/dev/null)
event "caps=$caps"
event "notify=$notify wl=$(ok test -n "$WAYLAND_DISPLAY")"
event "nm=$(ok nmcli radio wifi) bt=$(ok busctl --system get-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered) light=$(ok test -w /sys/class/backlight/g0345d-dcs/brightness)"
bash /run/svc/offline-check.sh &
[[ ! -f /run/p2/updated ]] || exit 0
for i in {1..45};do
 if [[ $(cat /sys/class/net/wlan0/operstate 2>/dev/null) == up ]] &&
   timeout 4 getent ahostsv4 deb.debian.org >/dev/null;then break;fi
 if ((i==45));then event "repo offline; preserving signed cache";exit 0;fi
 sleep 2
done
# Allow cold launch and optional app preparation to finish first. Only
# maintenance jobs get a lower priority, and network failure never blocks UI.
for t in {1..35};do [[ -e /run/p2/base ]] && break;sleep 1;done
slow=(nice -n 12)
if taskset -c 0,1 /usr/bin/true 2>/dev/null;then slow=(taskset -c 0,1 nice -n 12);fi
"${slow[@]}" bash /run/svc/clock.sh
for t in {1..45};do [[ -e /run/ready || ! -e /run/p2/ready ]] && break;sleep 1;done
"${slow[@]}" bash /run/svc/repo.sh
event "repo_rc=$?"
