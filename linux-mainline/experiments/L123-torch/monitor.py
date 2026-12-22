import time,serial,sys
from pathlib import Path
end=time.monotonic()+(960 if '--wait' in sys.argv else 15)
last=''
while time.monotonic()<end:
 try:
  with serial.Serial('COM31',115200,timeout=3,write_timeout=3) as port:
   time.sleep(.7)
   port.reset_input_buffer()
   port.write(b'STATUS\n')
   if port.readline().strip()!=b'L028 Linux 7.3.8-g0345d-key1 aarch64':
    time.sleep(2);continue
   port.write(b'RESCUE\n' if '--exit' in sys.argv else b'STAGE\n')
   stage=port.readline().decode(errors='replace').strip()
   if stage!=last:
    print(time.strftime('%H:%M:%S'),stage,flush=True)
    last=stage
   if '--wait' not in sys.argv or 'display-' in stage or 'rescue' in stage or 'busy' in stage:break
 except serial.SerialException:
  pass
 time.sleep(5)
else:raise TimeoutError(last)
