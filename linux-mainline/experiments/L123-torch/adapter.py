# QEMU-only entry. Confirm the original compiles identically before changing the read length.
from pathlib import Path
import subprocess, hashlib, sys
w=Path(sys.argv[1])
src=w/'experiments/L028-probe/src'
vm=src/'Vm.c'
orig=Path(__file__).resolve().parents[1]/'L028-probe/src/Vm.c'
inc=Path.home()/'.cache/g0345d-uefi-source-snapshot-L002-20261211/Common/edk2/MdePkg/Include'
def compile_vm():
    subprocess.run(['clang','--target=aarch64-windows-msvc','-ffreestanding','-fno-stack-protector','-mgeneral-regs-only','-fshort-wchar','-O2','-I',inc,'-I',inc/'AArch64','-c',vm,'-o',w/'vm.obj'],check=True)
    subprocess.run(['lld-link','/machine:arm64','/subsystem:efi_application','/entry:VmMain','/nodefaultlib','/timestamp:0','/out:'+str(w/'vm.efi'),w/'vm.obj'],check=True)
    return (w/'vm.efi').read_bytes()
if vm.samefile(orig) or (w/'inputs/Image').stat().st_size!=15555072:
    sys.exit('unexpected input')
vm.write_bytes(orig.read_bytes())
before=compile_vm()
single=before.replace('maxcpus=4'.encode('utf-16le'),'maxcpus=1'.encode('utf-16le'))
if before!=(w/'BOOTAA64.EFI').read_bytes() or single==before or hashlib.sha256(single).hexdigest()!='e9a3634942e9c341801f80e9a304feb678cecd5f0800ce8e05f2d3ff61f37495':
    sys.exit('adapter baseline mismatch')
vm.write_bytes(orig.read_bytes().replace(b'{9000000,',b'{15555072,'))
after=compile_vm()
print(hashlib.sha256(after).hexdigest(),flush=True)
(w/'BOOTAA64.EFI').write_bytes(after)
