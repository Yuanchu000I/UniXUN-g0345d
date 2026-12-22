#!/bin/bash
set -eu
export LC_ALL=C
event(){ printf 'P2 %s\n' "$*" >>/run/svc/events; printf '%s' "$*" >/run/svc/report; }
err(){ grep -Ei 'error|failed|unable|not valid|cannot|certificate|^E:|^W:|^  [^ ]' "$1"|sed -E 's/([0-9]{1,3}\.){3}[0-9]{1,3}/IP/g'|tail -7|cut -c1-180|while read -r l;do event "$l";done; }
# Bound HTTPS sources, ordinary list paths. Avoid running cache cleanup hooks.
echo '#clear APT::Update::Post-Invoke;
#clear APT::Update::Post-Invoke-Success;
#clear APT::Update::Pre-Invoke;' >/run/quiet.conf
opts=(-c /run/quiet.conf -o Acquire::Languages=none -o Acquire::Retries=1 -o Acquire::ForceIPv4=true -o Acquire::http::Timeout=12 -o Acquire::http::Pipeline-Depth=0 -o APT::Update::Error-Mode=any)
# A candidate is private until all three signed suites and a dependency
# simulation succeed. Keep the normal Debian keyring and expiry checks.
base=/etc/apt/sources.list.d/debian.sources
[[ $base -ef /run/https.sources && $(grep -c '^URIs: https://deb.debian.org/debian' "$base") -eq 2 ]] || exit 26
offers=(deb.debian.org:deb.debian.org mirrors.tuna.tsinghua.edu.cn:security.debian.org mirrors.ustc.edu.cn:mirrors.ustc.edu.cn mirrors.tuna.tsinghua.edu.cn:mirrors.tuna.tsinghua.edu.cn ftp.debian.org:security.debian.org)
for pair in "${offers[@]}";do
 server=${pair%:*}
 security=${pair#*:}
 src=/run/try.sources
 sed -e "s|^URIs: https://deb.debian.org/debian-security|URIs: https://$security/debian-security|" \
     -e "s|^URIs: https://deb.debian.org/debian\\(\\/*\\)\$|URIs: https://$server/debian\\1|" "$base" >"$src"
 grep -Fqx "URIs: https://$server/debian" "$src" || grep -Fqx "URIs: https://$server/debian/" "$src" || exit 25
 grep -Fq "URIs: https://$security/debian-security" "$src" || exit 25
 event "updating $server security=$security"
 extra=(-o Dir::Etc::sourcelist="$src" -o Dir::Etc::sourceparts=- -o APT::Get::List-Cleanup=false)
 if timeout 120 apt-get "${opts[@]}" "${extra[@]}" update >/run/main.log 2>&1;then
  complete=1
  for suite in trixie trixie-updates trixie-security;do
   host=$server;section=debian
   if [[ $suite == trixie-security ]];then host=$security;section=debian-security;fi
   index=/var/lib/apt/lists/${host}_${section}_dists_${suite}_InRelease
   if [[ ! -s $index ]] || ! grep -qx "Codename: $suite" "$index";then complete=0;break;fi
  done
  if (( !complete ));then event 'missing suite';continue;fi
  if ! apt-get "${extra[@]}" -s --no-remove --no-install-recommends install fcitx5 fcitx5-pinyin pcmanfm libnotify-bin wl-clipboard >/run/plan 2>&1;then
   err /run/plan;continue
  fi
  if ! cmp -s "$src" "$base";then cat "$src" >/run/https.sources;fi
  event "three signed indexes OK $server security=$security"
  event "$(grep 'newly installed' /run/plan|tail -1)"
  touch /run/p2/updated
  exit 0
 fi
 err /run/main.log
 sleep 2
done
exit 22
