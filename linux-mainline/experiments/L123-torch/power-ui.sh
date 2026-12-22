#!/bin/bash
# The hardware key only asks to present a window. A click is always required.
set -eu
cd /run/g3-power
for _ in {1..90};do
 for s in "$XDG_RUNTIME_DIR"/wayland-*;do
  [[ -S $s ]] && export WAYLAND_DISPLAY=$(basename "$s")
 done
 [[ -n ${WAYLAND_DISPLAY:-} ]] && break
 sleep 1
done
[[ -n ${WAYLAND_DISPLAY:-} ]]
event(){ printf 'P2 power %s\n' "$*" >>/run/svc/events; }
ask(){ busctl --system --timeout=3 call org.freedesktop.login1 /org/freedesktop/login1 org.freedesktop.login1.Manager "$@"; }
for _ in {1..80};do [[ -e online && -e can-sleep ]] && break;sleep .5;done
event "caps suspend=$(ask CanSuspend) hibernate=$(ask CanHibernate) reboot=$(ask CanReboot) off=$(ask CanPowerOff) locks=$(ask ListInhibitors|cut -d' ' -f2)"
while :;do
 if [[ -e cancel-menu ]];then rm -f cancel-menu menu;fi
 if [[ -e menu && ! -e sleeping && -e online && -f /run/ready ]];then
  rm -f menu
  event 'key menu'
  bash /run/svc/apps.sh power || event "menu rc=$?"
 fi
 sleep .25
done
