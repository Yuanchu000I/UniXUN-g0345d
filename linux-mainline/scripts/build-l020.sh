#!/usr/bin/env bash
# Build only the isolated L020 preservation firmware on WSL ext4.
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
v3="$root/experiments/L002-debian/candidate-debian-ramonly-xz-v3"
snapshot="$(realpath -e "${L002_UEFI_SOURCE:-$HOME/.cache/g0345d-uefi-source-snapshot-L002-20261211}")"
variant=uefi
out="$(mktemp -d "$HOME/.cache/g0345d-L020-$variant.XXXXXXXX")"
printf 'New build directory: %s\n' "$out"
cp "$v3/firmware/uefi-build-recipe.sh" "$out/recipe.sh"
cd "$out"
echo 'f9a69fd000ff92e2c30579ad5acccdeb3f0864d16e27904bba4760fda4b82461  recipe.sh' | sha256sum -c -
python3 "$root/scripts/inventory-l002-uefi.py" "$snapshot" > inputs.json
echo 'fe8425e5978086ef3b4394172a3f7ca49468defd31007ebf5763f6925ad38fc6  inputs.json' | sha256sum -c -

# Public namespace paths change build records relative to the lab firmware.
# These are paths inside the mount namespace. The old workspace is never mounted.
repo=/src
dest="/builder/.cache/g0345d-uefi-build-L002-debian-retry-20261211"
map="Silicon/QC/Msm8996/QcomPkg/Library/PlatformMemoryMapLib/PlatformMemoryMapLib.c"
driver="UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.c"
overlays=()

mkdir overlay
for file in "$map" "$driver" "Platforms/Msm8996FamilyPkg/Library/ArmPlatformLib/AArch64/ArmPlatformHelper.S" \
    "Silicon/QC/Msm8996/QcomPkg/QcomPkg.dsc.inc" "Platforms/Msm8996Pkg/Device/gree/g0345d/g0345d.fdf" "Platforms/Msm8996Pkg/Msm8996.dsc" "Platforms/Msm8996FamilyPkg/Library/PlatformBootManagerLib/PlatformBm.c"; do
    mkdir -p "overlay/$(dirname "$file")"
    cp "$snapshot/$file" "overlay/$file"
    overlays+=(--ro-bind "$out/overlay/$file" "$repo/$file")
done
patch --batch --fuzz=0 -d overlay -p1 < "$root/patches/uefi/0001-l002-hold-ramdisk-and-correct-FD-range.patch"
patch --batch --fuzz=0 -d overlay -p1 < "$root/patches/uefi/0002-l004-preserve-input.patch"
patch --batch --fuzz=0 -d overlay -p1 < "$root/patches/uefi/0003-l005-reuse-fd.patch"

patch --batch --fuzz=0 -d overlay -p1 < "$root/patches/uefi/0004-l007-handoff.patch"
sed -i 's/0x2A3E810B/0x66542BF0/' "overlay/$driver"
grep -q '0x66542BF0' "overlay/$driver"
python3 - "$root" "overlay/Platforms/Msm8996FamilyPkg/Library/PlatformBootManagerLib/PlatformBm.c" <<'PYCODE'
from pathlib import Path
import sys
root,bm=map(Path,sys.argv[1:])
src=root/"experiments/L006-entry/src"
common=(src/"report.c").read_text()
text=common[common.index("static void text("):common.index("static U32 crc32")]
check=(root/"experiments/L020-probe/src/Check.c").read_text()
check=check.replace("// L020_LAUNCH",(root/"experiments/L020-probe/src/Launch.c").read_text())
body=(src/"font.h").read_text()+"\ntypedef UINT64 U64; typedef UINT8 Byte;\n#define FIRST (0x83401000UL + 1500 * 3240)\n"+text+check
bm.write_text(bm.read_text().replace("// L007_INSERT_CHECK",body.replace("L020Check","L007Check")))
PYCODE

# GCC interprets SOURCE_DATE_EPOCH as UTC. Reproduce the literal date and time
# in the original PrePi, not the wall clock of the incremental build's last step.
bwrap --unshare-all --die-with-parent --ro-bind /usr /usr \
    --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/bin /bin \
    --dev /dev --proc /proc --tmpfs /tmp --ro-bind "$snapshot" "$repo" \
    --tmpfs "$repo/workspace" "${overlays[@]}" --bind "$out" "$dest" --chdir "$repo" \
    --clearenv --setenv PATH /usr/bin:/bin --setenv HOME /builder \
    --setenv LC_ALL C.UTF-8 --setenv PYTHONDONTWRITEBYTECODE 1 \
    --setenv SOURCE_DATE_EPOCH 1796998602 bash "$dest/recipe.sh" > build.log 2>&1 || {
        tail -40 build.log >&2
        exit 1
    }

release=workspace/Build/g0345d/RELEASE_GCC5
fd="$release/FV/MSM8996PKG_UEFI.fd"
sha256sum "$fd" "$release/AARCH64/BdsDxe.efi" "$release/AARCH64/UniXNURamDiskDxe.efi" "$release/FV/FVMAIN.Fv" | tee release.sha256
echo "L020 firmware built in $out"
