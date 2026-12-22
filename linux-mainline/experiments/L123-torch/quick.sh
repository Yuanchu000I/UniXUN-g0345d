#!/bin/bash
export LC_ALL=C
b=/sys/class/backlight/g0345d-dcs
bt(){ busctl --system --timeout=4 "$@" org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered; }
while :;do
 printf '\033[2J\033[H G3   /   \345\277\253\346\215\267\350\256\276\347\275\256\n\n'
 printf ' 1   Wi-Fi       %s\n 2   Bluetooth   %s\n 3/4 Brightness  %s / %s\n 0   Exit\n' "$(nmcli radio wifi)" "$(bt get-property)" "$(cat "$b/brightness")" "$(cat "$b/max_brightness")"
 read -rsn1 c || exit
 case $c in
 1) case $(nmcli radio wifi) in enabled) nmcli radio wifi off;;disabled) nmcli radio wifi on;;esac;;
 2) case $(bt get-property) in 'b true') v=false;;'b false') v=true;;*) continue;;esac
 busctl --system --timeout=5 set-property org.bluez /org/bluez/hci0 org.bluez.Adapter1 Powered b "$v";;
 3|4) v=$(cat "$b/brightness");m=$(cat "$b/max_brightness");v=$((v+(c==3?-1:1)*(m/12+1)));echo "$((v<4?4:v>m?m:v))" >"$b/brightness";;
 0) exit;;
 esac
 sleep .4
done
