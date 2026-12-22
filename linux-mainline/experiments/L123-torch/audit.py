"""Offline checks for the night trial, using the exact embedded initrd."""
from pathlib import Path
import hashlib, io, json, lzma, tarfile
d=Path(__file__).resolve().parent
meta=json.loads((d/'initramfs.json').read_text())
buf=lzma.decompress((d/'debian-initrd.cpio.xz').read_bytes())
assert hashlib.sha256(buf).hexdigest()==meta['cpio_sha256']
off=0
entries={}
while True:
    head=buf[off:off+110]
    assert head[:6]==b'070701'
    size=int(head[54:62],16)
    n=int(head[94:102],16)
    name=buf[off+110:off+109+n].decode().lstrip('./')
    start=(off+110+n+3)&~3
    entries[name]=buf[start:start+size]
    off=(start+size+3)&~3
    if name=='TRAILER!!!':break
for name in ['init','key','mobile.sh','launch.sh','services.tar','auto.sh']:
    assert entries[name]==(d/name).read_bytes(),name
pa=[s for s in entries['mobile.sh'].decode().splitlines() if s.startswith('load-module ')]
assert pa==['load-module module-native-protocol-unix','load-module module-null-sink sink_name=Night']
with tarfile.open(fileobj=io.BytesIO(entries['services.tar'])) as t:
    assert not set(t.getnames()).intersection({'windows.sh','actions.sh','reserve','entry','notify','bin/paplay'})
    for n in ('bin/fc-match','fonts/wqy-microhei.ttc','fonts/copyright','mods/module-null-sink.so','check.sh','font.conf'):
        assert t.getmember(n).size>0,n
    for n in ('check.sh','font.conf','info.sh','info.desktop','panel','controls.sh','offline-check.sh','repo.sh','g3login','power-ui.sh','g3-power.desktop','file.sh','cache.sh','clock.sh','apps.sh','quick.sh','g3-quick.desktop','g3-files.desktop','g3-pinyin.desktop'):
        assert t.extractfile(n).read()==(d/n).read_bytes()
assert b'ProcessKeyEvent' not in (d/'panel').read_bytes()
assert b'WAYLAND_DEBUG' not in (d/'apps.sh').read_bytes()
assert 'apps.sh start' in (d/'offline-check.sh').read_text()
assert not any('paplay' in row for row in (d/'mobile.sh').read_text().splitlines())
for name in ('pinyin','quick','files','power'):
    desktop=(d/('g3-'+name+'.desktop')).read_text().splitlines()
    assert 'Exec=/bin/bash /run/svc/apps.sh '+name in desktop
    assert 'Terminal=false' in desktop and any(l.startswith('Name[zh_CN]=') for l in desktop)
assert b'NAP094' not in entries['init'] and b'wakealarm' not in entries['auto.sh']
assert b'/run/arm-key' not in entries['key']
assert not any(v in (d/'power-ui.sh').read_text() for v in ('trial sleep','ask Suspend','ask PowerOff','ask Reboot'))
assert b'power_exit "$code"' in entries['auto.sh'] and b'echo freeze' in entries['auto.sh']
print('L101 mobile power payload OK',meta['xz_bytes'])
