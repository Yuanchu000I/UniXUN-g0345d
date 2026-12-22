#!/bin/bash
# libfm-gtk and PCManFM use absolute GtkBuilder filenames. Keep all these
# path adjustments in a new, private mount namespace owned by this invocation.
set -eu
[[ $1 == check || $1 == show ]]
here=$(readlink /proc/self/ns/mnt) || exit 31
[[ $here == mnt:* && $2 == mnt:* && $here != "$2" ]] || exit 31
share=/run/addons/usr/share
under=/run/g3-fm-base
mkdir -p "$under"
[[ ! -L $under && $(readlink -f "$under") == "$under" ]]
mount --rbind /usr/share "$under"
mount -t tmpfs -o mode=755,size=1M,nosuid,nodev tmpfs /usr/share
[[ ! /usr/share -ef "$under" && $(stat -f -c %T /usr/share) == tmpfs ]]
# Keep the other Debian share directories and their nested bind mounts visible.
ln -s -- "$under"/* /usr/share/
for pkg in pcmanfm libfm;do
 [[ -d "$share/$pkg/ui" ]]
 ln -sfT -- "$share/$pkg" "/usr/share/$pkg"
done
for ui in libfm/ui/{file-prop,ask-rename,progress,app-chooser,filesearch}.ui pcmanfm/ui/{about,pref}.ui;do
 [[ -s /usr/share/$ui && /usr/share/$ui -ef "$share/$ui" ]]
done
[[ -f /usr/share/applications/g3-files.desktop && -s /usr/share/locale/zh_CN/LC_MESSAGES/pcmanfm.mo ]]
if [[ $1 == check ]];then exit 0;fi
cd "${HOME:-/root}"
exec pcmanfm "$PWD"
