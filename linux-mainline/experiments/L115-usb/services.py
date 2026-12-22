from pathlib import Path
import re,subprocess,tarfile
c=Path.home()/'.cache'
base=c/'g0345d-L080/root/usr'
src=c/'g0345d-L092/services/usr'
lib='lib/aarch64-linux-gnu'
dirs=[lib,lib+'/pulseaudio','lib/pulse-17.0+dfsg1/modules']
files={}
def add(path,name):
 if name in files:return
 files[name]=path
 for dep in re.findall(r'Shared library: \[(.*?)\]',subprocess.check_output(['readelf','-d',path],text=True)):
  if any((base/x/dep).is_file() for x in dirs):continue
  match=next((src/x/dep for x in dirs if (src/x/dep).is_file()),None)
  if not match: raise ValueError((name,dep))
  add(match,'libs/'+dep)
for n in ['bin/fc-match','bin/fc-list','bin/pulseaudio','bin/pactl','libexec/upowerd','bin/upower','bin/bluetoothctl']:
 add(src/n,'bin/'+Path(n).name)
for m in 'native-protocol-unix null-sink'.split():
 n='module-'+m+'.so'
 add(src/dirs[2]/n,'mods/'+n)
files['UPower.conf']=src/'share/dbus-1/system.d/org.freedesktop.UPower.conf'
font=c/'g0345d-L098/font/usr/share'
files['fonts/wqy-microhei.ttc']=font/'fonts/truetype/wqy/wqy-microhei.ttc'
files['fonts/copyright']=font/'doc/fonts-wqy-microhei/copyright'
for n in ('check.sh','font.conf','info.sh','info.desktop','panel','controls.sh','offline-check.sh','repo.sh','g3login','power-ui.sh','g3-power.desktop','file.sh','cache.sh','clock.sh','apps.sh','quick.sh','g3-quick.desktop','g3-files.desktop','g3-pinyin.desktop'):files[n]=Path(__file__).with_name(n)
with tarfile.open(Path(__file__).with_name('services.tar'),'w',dereference=True) as t:
 for n,f in sorted(files.items()):
  info=t.gettarinfo(str(f),arcname=n)
  info.uid=info.gid=info.mtime=0
  info.uname=info.gname=''
  with f.open('rb') as stream:t.addfile(info,stream)
print(len(files),sum(f.stat().st_size for f in files.values()))
