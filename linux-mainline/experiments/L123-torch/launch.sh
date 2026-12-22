set -eu
cd /run/l082
mount --make-rprivate /
for f in sys proc dev;do mount --bind /$f root/$f;done
mount -t tmpfs tmpfs root/run
mount -t tmpfs tmpfs root/dev/shm
mount -t devpts devpts root/dev/pts
# Temporary override in private mount namespace, disappears on exit.
p=root/root/.config/denial/settings.json
[[ -f $p && ! -L $p ]]
# Only override display auto-off inside this session. A changed timeout
# or a different whitespace style must not prevent a usable boot.
sed -E 's/("idleDpmsEnabled"[[:space:]]*:[[:space:]]*)true/\1false/g' "$p" >root/run/idle.json
mount --bind root/run/idle.json "$p"
cp /bluetoothd /libasound.so.2 /libdw.so.1 /bluetooth.conf root/run/
mkdir -p root/run/policy
cp -a root/usr/share/dbus-1/system.d/. root/run/policy/
cp /bluetooth.conf root/run/policy/
mount --bind root/run/policy root/usr/share/dbus-1/system.d
touch /run/btstate root/run/power
mount --bind /run/btstate root/run/power
mkdir -p root/run/svc
tar -xf /services.tar -C root/run/svc
cp root/run/svc/UPower.conf root/run/policy/org.freedesktop.UPower.conf
touch /run/services root/run/svc/status
mount --bind /run/services root/run/svc/status
touch /run/app-report root/run/svc/report
mount --bind /run/app-report root/run/svc/report
a=root/run/activation
mkdir -p "$a"
cp -a root/usr/share/dbus-1/system-services/. "$a/"
for svc in hostname locale timedate;do
 f="$a/org.freedesktop.${svc}1.service"
 if [[ -f "$f" && ! -L "$f" && -x root/usr/lib/systemd/systemd-${svc}d ]];then
  sed -e "s|^Exec=/bin/false$|Exec=/usr/lib/systemd/systemd-${svc}d|" -e '/^SystemdService=/d' "$f" >"$f.tmp"
  cat "$f.tmp" >"$f"
 fi
done
mount --bind "$a" root/usr/share/dbus-1/system-services
mkdir -p root/run/apps
cp -a root/usr/share/applications/. root/run/apps/
rm -f root/run/apps/g3-*.desktop root/run/apps/g3-status.desktop
mount --bind root/run/apps root/usr/share/applications
touch /run/charge.tsv root/run/svc/events
mount --bind /run/charge.tsv root/run/svc/events
src=root/etc/apt/sources.list.d/debian.sources
if [[ -f "$src" && ! -L "$src" ]];then
 sed 's|^URIs: http://deb.debian.org/|URIs: https://deb.debian.org/|' "$src" >root/run/https.sources
 mount --bind root/run/https.sources "$src"
fi
mkdir -p /run/g3-power root/run/g3-power
chmod 700 /run/g3-power
mount --bind /run/g3-power root/run/g3-power
mkdir -p /run/p2 root/run/p2
touch /run/p2/payload
mount --bind /run/p2 root/run/p2
cp /mobile.sh root/run/mobile.sh
exec /usr/sbin/chroot root /bin/bash /run/mobile.sh "$1"
