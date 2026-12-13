set -eu
t="$(realpath -e "${LINUX_WORK:?Set LINUX_WORK to the parent of linux-7.3.8}")"
r=$(realpath -m "$1")
mkdir -p "$r/build"
cp experiments/L019-probe/kernel.config "$r/build/.config"
while IFS== read -r key val; do "$t/linux-7.3.8/scripts/config" --file "$r/build/.config" -e "$key"; done < experiments/L020-probe/platform.fragment
"$t/linux-7.3.8/scripts/config" --file "$r/build/.config" -e HOTPLUG_CPU --set-str LOCALVERSION -g0345d-l020
while read -r opt; do "$t/linux-7.3.8/scripts/config" --file "$r/build/.config" -d "$opt"; done < experiments/L020-probe/disable.list
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- KBUILD_BUILD_USER=g0345d KBUILD_BUILD_HOST=offline KBUILD_BUILD_TIMESTAMP='2026-12-12 00:00:00 UTC' KBUILD_BUILD_VERSION=1
make -C "$t/linux-7.3.8" O="$r/build" olddefconfig
grep '^CONFIG_HOTPLUG_CPU=y' "$r/build/.config"
make -C "$t/linux-7.3.8" O="$r/build" -j16 Image
cp "$r/build/arch/arm64/boot/Image" "$r/"
cp "$r/build/.config" "$r/kernel.config"
make -C "$t/linux-7.3.8" O="$r/build" qcom/msm8996-gree-g0345d.dtb
dtc -@ -I dts -O dtb -Wno-chosen_node_is_root -Wno-avoid_unnecessary_addr_size -o "$r/simplefb.dtbo" configs/l003-simplefb.dtso
fdtoverlay -i "$r/build/arch/arm64/boot/dts/qcom/msm8996-gree-g0345d.dtb" -o "$r/l003.dtb" "$r/simplefb.dtbo"
