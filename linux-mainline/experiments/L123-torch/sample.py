import serial,time,sys
from pathlib import Path
with serial.Serial('COM31',115200,timeout=2,write_timeout=3) as p,Path(__file__).with_name('samples.log').open('a') as f:
 time.sleep(1)
 def read(c):
  p.write(c+b'\n')
  line=p.readline().strip().decode()
  if not line:line=p.readline().strip().decode()
  return line
 assert 'g0345d-key1' in read(b'STATUS')
 for i in range(int(sys.argv[1])):
  line=f'{time.time():.3f} {read(b"STAGE")} {read(b"GPU")} {read(b"HEALTH")} {read(b"DIAG")}'
  print(line,flush=True);print(line,file=f,flush=True)
  time.sleep(float(sys.argv[2]) if len(sys.argv)>2 else .5)
