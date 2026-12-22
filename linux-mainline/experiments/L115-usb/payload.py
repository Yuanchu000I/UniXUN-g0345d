from pathlib import Path
import hashlib,tarfile
d=Path(__file__).resolve().parent
with tarfile.open(d/'payload.tar','w',format=tarfile.GNU_FORMAT) as t:
 for line in (d/'packages.lock').read_text().splitlines():
  h,size,url=line.split()
  f=Path.home()/'.cache/g0345d-L077/debs'/url.split('/')[-1]
  assert f.stat().st_size==int(size) and hashlib.sha256(f.read_bytes()).hexdigest()==h
  info=tarfile.TarInfo(f.name)
  info.size=int(size)
  with f.open('rb') as data:t.addfile(info,data)
