#!/bin/bash
# Content-addressed Debian package cache for disposable G3 images.
# Never replace existing data. Only consume a checked copy in tmpfs.
set -eu
base=/var/cache/g0345d-mobile
digest=49c7c7b3ebeaabf660a1a7e8f0f1c2715ddcbb156ab37281953d69ef9456dceb
file=$base/$digest.tar
payload=/run/p2/payload
verify(){
 [[ -f $1 && ! -L $1 && $(stat -c %s -- "$1") == 64317440 ]] || return 1
 printf '%s  %s\n' "$digest" "$1" | sha256sum -c - >/dev/null
}
safe(){
 [[ -d "$base" && ! -L "$base" && $(stat -c %u:%a "$base") == 0:700 ]] &&
 [[ $(realpath -e "$base") == "$base" ]]
}
case $1 in
 load)
  safe && [[ -f $file && ! -L $file && $(stat -c %s "$file") == 64317440 ]] || exit 1
  [[ ! -e /run/p2/accept && ! -e /run/p2/ready ]] || exit 1
  cp -- "$file" "$payload" && verify "$payload" || exit 1
  touch /run/p2/from-cache /run/p2/ready
  ;;
 save)
  [[ $(realpath -e /var/cache) == /var/cache ]] || exit 1
  if [[ ! -e "$base" ]];then mkdir -m700 "$base";fi
  safe || exit 1
  [[ ! -e $file && ! -L $file && $(df -Pk "$base" | awk 'END{print $4}') -gt 262144 ]] || exit 1
  scratch=$(mktemp "$base/.bundle.XXXXXXXX")
  trap 'rm -f -- "$scratch"' EXIT
  cp -- "$payload" "$scratch"
  chmod 600 "$scratch"
  verify "$scratch"
  sync "$scratch"
  ln -T -- "$scratch" "$file"
  sync -d "$base" || :
  ;;
 *) exit 2;;
esac
