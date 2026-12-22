#!/bin/bash
# The PMIC counter is not UTC. Do not adjust it or relax certificate checks.
set -eu
export LC_ALL=C
event(){ printf 'P2 synced %s\n' "$*" >>/run/svc/events; }
probe(){
 local host=$1 path=$2 raw line stamp offset
 raw=$(set -o pipefail
   printf 'HEAD %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n' "$path" "$host" |
   timeout 10 openssl s_client -4 -connect "$host:443" -servername "$host" \
    -CAfile /etc/ssl/certs/ca-certificates.crt -verify_return_error -verify_hostname "$host" \
    -quiet -ignore_unexpected_eof 2>/dev/null | head -c 16384) || return 1
 line=$(awk 'NR==1 && !/^HTTP\/1\.[01] 200 / {exit 1}
   /^\r?$/ {exit} tolower($1)=="date:" {sub(/^..... /,"");sub(/\r$/,"");print}' <<<"$raw") || return 1
 [[ $line =~ ^[A-Za-z]{3},\ [0-9]{2}\ [A-Za-z]{3}\ [0-9]{4}\ [0-9]{2}:[0-9]{2}:[0-9]{2}\ GMT$ ]] || return 1
 stamp=$(date -u -d "$line" +%s) || return 1
 offset=$(cut -d. -f1 </proc/uptime)
 echo "$((stamp-offset))"
}
apply_time(){
 local a=$1 b=$2 n diff new
 [[ $a =~ ^[0-9]{9,11}$ && $b =~ ^[0-9]{9,11}$ ]] || return 1
 (( a-b <= 5 && b-a <= 5 )) || return 2
 n=$(cut -d. -f1 </proc/uptime)
 new=$(((a+b)/2+n))
 diff=$((new-$(date +%s)))
 if ((diff >= 2 && diff <= 604800));then
  date -u -s "@$new" >/dev/null || return 3
  event "https-ok forward=$diff"
 elif ((diff>=-5 && diff<=1));then
  event "https-ok delta=$diff"
 else
  return 4
 fi
}
update(){
 local i j host path work value
 local -a sites=(deb.debian.org security.debian.org mirrors.tuna.tsinghua.edu.cn mirrors.ustc.edu.cn)
 local -a pids=() valid=()
 work=$(mktemp -d)
 for host in "${sites[@]}";do
  path=/debian/dists/trixie/InRelease
  if [[ $host == security.debian.org ]];then path=/debian-security/dists/trixie-security/InRelease;fi
  probe "$host" "$path" > "$work/$host" & pids+=("$!")
 done
 for i in "${!sites[@]}";do
  host=${sites[i]}
  if wait "${pids[i]}" && read -r value <"$work/$host" && [[ $value =~ ^[1-9][0-9]{8,10}$ ]];then
   valid+=("$value")
   event "verified $host"
  fi
  rm -f -- "$work/$host"
 done
 rmdir -- "$work"
 for ((i=0;i<${#valid[@]};i++));do
  for ((j=i+1;j<${#valid[@]};j++));do
   if apply_time "${valid[i]}" "${valid[j]}";then return 0;fi
  done
 done
 return 1
}
if ! update;then
 sleep 6
 update || event 'unavailable; keeping session time'
fi
