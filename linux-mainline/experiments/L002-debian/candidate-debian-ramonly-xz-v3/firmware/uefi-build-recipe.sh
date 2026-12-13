set -eo pipefail
repo=/src
root="$HOME/.cache/g0345d-uefi-build-L002-debian-retry-20261211"
mkdir -p "$root/workspace/Conf" "$root/out"
cd "$repo"
export WORKSPACE="$root/workspace"
export EDK_TOOLS_PATH="$repo/Common/edk2/BaseTools"
source "$repo/Common/edk2/edksetup.sh"
export WORKSPACE="$root/workspace"
export CROSS_COMPILE="aarch64-linux-gnu-"
export GCC5_AARCH64_PREFIX="$CROSS_COMPILE"
export CLANG38_AARCH64_PREFIX="$CROSS_COMPILE"
export PACKAGES_PATH="$repo/Common/edk2:$repo/Common/edk2-platforms:$repo/GPLDrivers/Library/simple-init:$repo:$repo/DarwinBootPkg"
GITCOMMIT="$(git describe --tags --always 2>/dev/null || echo unknown)"
export GITCOMMIT
build -s -n 8 -a AARCH64 -t GCC5 -p "$repo/Platforms/Msm8996Pkg/Device/gree/g0345d/g0345d.dsc" -b RELEASE