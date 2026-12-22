import os,hashlib,subprocess,shlex,urllib.parse,concurrent.futures as cf
from pathlib import Path
out=Path(__file__).resolve().parent
os.chdir(Path.home()/'.cache/g0345d-L077')
urls={urllib.parse.unquote(shlex.split(l)[0]):shlex.split(l)[1] for l in Path('plan99.log').read_text().splitlines() if l.startswith("'https://")}
jobs=[]
for f in Path('lists').glob('*_Packages'):
 base='https://deb.debian.org/debian/' if f.name.startswith('deb.') else 'https://packages.denialwm.org/apt/'
 for para in f.read_text().split('\n\n'):
  d=dict(x.split(': ',1) for x in para.splitlines() if ': ' in x and not x.startswith(' '))
  u=base+d.get('Filename','')
  if u in urls:
   assert d['Architecture'] in ('arm64','all')
   jobs.append((u,d['SHA256'],d['Size']))
assert len(jobs)==len(urls)>0, (len(jobs),len(urls),set(urls)-{x[0] for x in jobs})
(out/'packages.lock').write_text(''.join(f'{sha} {size} {u}\n' for u,sha,size in sorted(jobs)))
def get(job):
 u,sha,size=job
 p=Path('debs')/u.split('/')[-1]
 def good(p):return p.exists() and p.stat().st_size==int(size) and hashlib.sha256(p.read_bytes()).hexdigest()==sha
 if good(p):return True
 tmp=p.with_suffix('.partial')
 for url in dict.fromkeys([u,u.replace('deb.debian.org','ftp.debian.org'),u.replace('deb.debian.org','mirrors.tuna.tsinghua.edu.cn')]):
  if not subprocess.call(['curl','-fsSL','--proto','=https','--max-time','120','--retry','1','-o',str(tmp),url]) and good(tmp):
   tmp.replace(p);return True
 print('FAILED',u,flush=True)
 return False
with cf.ThreadPoolExecutor(10) as pool:ok=sum(pool.map(get,sorted(jobs,key=lambda j:-int(j[2]))))
print('verified',ok,len(jobs))
assert ok==len(jobs)
