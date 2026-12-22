#!/bin/bash
set -eu
export LC_ALL=C
bt(){ busctl --system --timeout=3 get-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered; }
b=/sys/class/backlight/g0345d-dcs
case $1 in
wifi-status) timeout 3 nmcli radio wifi;;
bt-status) bt|cut -d' ' -f2;;
wifi) case $(nmcli radio wifi) in enabled) nmcli radio wifi off;;disabled) nmcli radio wifi on;;esac;;
bt) case $(bt) in 'b true') v=false;;'b false') v=true;;*) exit 1;;esac
 busctl --system --timeout=4 set-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered b "$v";;
up|down) v=$(cat "$b/brightness");m=$(cat "$b/max_brightness");step=$((m/12+1));[[ $1 == up ]] || step=$((-step));v=$((v+step));echo "$((v<4?4:v>m?m:v))" >"$b/brightness";;
files) exec bash /run/svc/apps.sh files;;
esac
