#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname -- "$0")/.."
w=$(realpath -e "${1:?L020 build directory}")
s=${L002_UEFI_SOURCE:-$HOME/.cache/g0345d-uefi-source-snapshot-L002-20261211}
l=$PWD/experiments/L020-probe
# Install Unicorn 2.1.4 in the active Python environment.
inc=$s/Common/edk2/MdePkg/Include
clang --target=aarch64-windows-msvc -ffreestanding -fno-stack-protector -mgeneral-regs-only -fshort-wchar -O2 -I"$inc" -I"$inc/AArch64" -c "$l/src/Vm.c" -o "$w/vm.obj"
lld-link /machine:arm64 /subsystem:efi_application /entry:VmMain /nodefaultlib /timestamp:0 /out:"$w/BOOTAA64.EFI" "$w/vm.obj"
python3 scripts/test-l020-chain.py "$w" > "$w/tests.log"
cmp "$w/blockio-fat.img" experiments/L020-probe/out/ramdisk-fat.img
python3 scripts/test-l020-bds.py "$w" > "$w/bds.log"
run=$(mktemp -d "$w/vm.XXXXXXXX")
echo "$run"
python3 scripts/qemu-l020.py --screen-only --build "${LINUX_WORK:?set LINUX_WORK}" --image "$w/l020-probe-ram.img" --bios "${QEMU_BIOS:?set QEMU_BIOS}" --out "$run/qemu"
