"""Optional first-boot USB bundle. A phone with a verified cache needs no host archive."""
from pathlib import Path
import hashlib, time, serial
d=Path(__file__).resolve().parent
size=64317440
digest="49c7c7b3ebeaabf660a1a7e8f0f1c2715ddcbb156ab37281953d69ef9456dceb"
def payload():
    for archive in (d/'payload.tar',d.parent/'L099-night6'/'payload.tar'):
        if not archive.is_file():continue
        if archive.stat().st_size!=size:raise ValueError("bundle size")
        data=archive.read_bytes()
        if hashlib.sha256(data).hexdigest()!=digest:raise ValueError("bundle hash")
        return data
    raise FileNotFoundError("Missing payload.tar. Rebuild it from packages.lock using payload.py")
def send(p):
    p.reset_input_buffer()
    p.write(b'STATUS\n')
    if p.readline().strip()!=b'L028 Linux 7.3.8-g0345d-key1 aarch64':raise RuntimeError('wrong kernel')
    p.write(b'BUNDLE99\n')
    line=p.readline().strip()
    if line==b'P2 cached':
        print('verified cached payload, no transfer')
        return
    if line!=b'P2 ready %d'%size:raise RuntimeError(line)
    data=payload()
    t=time.monotonic()
    for i in range(0,size,65536):
        block=data[i:i+65536]
        if p.write(block)!=len(block):raise IOError('short transfer')
    line=p.readline().strip()
    print(line,size,time.monotonic()-t)
    if line!=b'P2 complete':raise RuntimeError(line)
if __name__=='__main__':
    with serial.Serial('COM31',115200,timeout=10,write_timeout=15) as port:
        time.sleep(.6)
        send(port)
