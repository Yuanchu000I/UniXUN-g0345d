from pathlib import Path
import serial,time
with serial.Serial("COM31",115200,timeout=3,write_timeout=4) as p:
 time.sleep(.5)
 p.reset_input_buffer()
 p.write(b"CHARGE\n")
 raw=p.read_until(b"L089 END\n",70000)
 lines=[l for l in raw.decode(errors='replace').splitlines() if l.startswith('P2 ')]
 print('\n'.join(lines[-18:]))
 if lines:Path(__file__).with_name("events.log").write_text('\n'.join(lines)+'\n',encoding='utf8')
