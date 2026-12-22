#!/bin/bash
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=$HOME/g0345d-v37-audit-unicorn-2.1.4
cd "$(dirname -- "$0")/../.."
a=$(realpath -e "$1")
b=$(realpath -e "$2")
[[ $a != "$b" ]]
for f in compact-ram.img verification.json uefi/release.sha256; do
    cmp "$a/$f" "$b/$f"
done
if grep -q '"profile": "p1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L034-p1
elif grep -q '"profile": "p8"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L050-p8
elif grep -q '"profile": "p7"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L049-p7
elif grep -q '"profile": "p6"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L048-p6
elif grep -q '"profile": "p5"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L047-p5
elif grep -q '"profile": "p4"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L046-p4
elif grep -q '"profile": "p3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L045-p3
elif grep -q '"profile": "p2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L042-p2
elif grep -q '"profile": "thermal"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L036-thermal
elif grep -q '"profile": "ufs6"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L040-ufs6
elif grep -q '"profile": "ufs8"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L043-ufs8
elif grep -q '"profile": "ufs9"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L044-ufs9
elif grep -q '"profile": "ufs10"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L051-ufs10
elif grep -q '"profile": "ufs11"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L052-ufs11
elif grep -q '"profile": "input1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L053-input1
elif grep -q '"profile": "key1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L086-key1
elif grep -q '"profile": "step1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L087-step1
elif grep -q '"profile": "step2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L087-step2
elif grep -q '"profile": "step3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L087-step3
elif grep -q '"profile": "max1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L088-max1
elif grep -q '"profile": "chg1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L089-chg1
elif grep -q '"profile": "chg2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L089-chg2
elif grep -q '"profile": "perf1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L090-perf1
elif grep -q '"profile": "mob2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L092-mob2
elif grep -q '"profile": "mob3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L092-mob3
elif grep -q '"profile": "mob4"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L093-mob4
elif grep -q '"profile": "pm1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L094-pm1
elif grep -q '"profile": "pm2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L094-pm2
elif grep -q '"profile": "pwr3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L101-pwr3-img
elif grep -q '"profile": "aud1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L095-aud1
elif grep -q '"profile": "aud2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L095-aud2
elif grep -q '"profile": "aud3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L095-aud3
elif grep -q '"profile": "cold2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L081-cold2
elif grep -q '"profile": "pwm1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L083-pwm1
elif grep -q '"profile": "hs1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L091-hs1
elif grep -q '"profile": "hs3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L091-hs3
elif grep -q '"profile": "wake1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L093-wake1
elif grep -q '"profile": "wake2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L093-wake2
elif grep -q '"profile": "mob1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L080-mob1
elif grep -q '"profile": "idle11"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle11
elif grep -q '"profile": "idle10"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle10
elif grep -q '"profile": "idle9"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle9
elif grep -q '"profile": "idle8"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle8
elif grep -q '"profile": "idle7"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle7
elif grep -q '"profile": "idle6"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle6
elif grep -q '"profile": "idle5"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle5
elif grep -q '"profile": "idle4"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle4
elif grep -q '"profile": "idle3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle3
elif grep -q '"profile": "idle2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle2
elif grep -q '"profile": "idle1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L076-idle1
elif grep -q '"profile": "wifi13"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi13
elif grep -q '"profile": "wifi12"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi12
elif grep -q '"profile": "wifi11"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi11
elif grep -q '"profile": "wifi10"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi10
elif grep -q '"profile": "wifi9"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi9
elif grep -q '"profile": "wifi8"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi8
elif grep -q '"profile": "wifi7"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi7
elif grep -q '"profile": "wifi6"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi6
elif grep -q '"profile": "wifi5"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi5
elif grep -q '"profile": "wifi4"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi4
elif grep -q '"profile": "wifi3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi3
elif grep -q '"profile": "wifi2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi2
elif grep -q '"profile": "wifi1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L075-wifi1
elif grep -q '"profile": "net2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L074-net2
elif grep -q '"profile": "net1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L074-net1
elif grep -q '"profile": "kms24"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms24
elif grep -q '"profile": "kms23"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms23
elif grep -q '"profile": "kms22"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms22
elif grep -q '"profile": "kms21"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms21
elif grep -q '"profile": "kms20"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms20
elif grep -q '"profile": "kms19"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms19
elif grep -q '"profile": "kms18"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms18
elif grep -q '"profile": "kms17"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms17
elif grep -q '"profile": "kms16"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms16
elif grep -q '"profile": "kms15"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms15
elif grep -q '"profile": "kms14"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms14
elif grep -q '"profile": "kms13"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms13
elif grep -q '"profile": "kms12"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms12
elif grep -q '"profile": "kms11"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms11
elif grep -q '"profile": "kms10"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms10
elif grep -q '"profile": "kms9"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms9
elif grep -q '"profile": "kms8"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms8
elif grep -q '"profile": "kms7"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L069-kms7
elif grep -q '"profile": "bl2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L063-bl2
elif grep -q '"profile": "bl1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L063-bl1
elif grep -q '"profile": "float1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L060-charge-audit
elif grep -q '"profile": "battery1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L059-battery1
elif grep -q '"profile": "power1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L058-power1
elif grep -q '"profile": "smp1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L057-smp1
elif grep -q '"profile": "root1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L056-root1
elif grep -q '"profile": "pmic1"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L054-pmic1
elif grep -q '"profile": "ufs7"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L041-ufs7
elif grep -q '"profile": "smp"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L039-smp
elif grep -q '"profile": "ufs5"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L038-ufs5
elif grep -q '"profile": "ufs4"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L037-ufs4
elif grep -q '"profile": "ufs3"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L035-ufs3
elif grep -q '"profile": "ufs2"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L033-ufs2
elif grep -q '"profile": "ufs"' "$a/verification.json"; then
  tag=l028; base=L028; dest=experiments/L031-ufs
elif grep -q '"profile": "wdt"' "$a/verification.json"; then
  tag=l029; base=L029; dest=experiments/L032-wdt
else
  echo 'Unknown compact profile' >&2; exit 1
fi
for w in "$a" "$b"; do
  test -d "$w/experiments/$base-probe/src"
  (cd "$w/uefi" && sha256sum -c release.sha256)
  (python3 "$w/scripts/test-$tag-chain.py" "$w" > "$w/chain.log" &&
   cmp "$w/blockio-fat.img" "$w/experiments/$base-probe/out/ramdisk-fat.img" &&
   python3 "$w/scripts/test-$tag-bds.py" "$w" > "$w/bds.log") &
  tests+=("$!")
done
for n in 1 2 panic; do
   extra=(); w=$a
   if [[ $n == 2 ]]; then w=$b; fi
   if [[ $n == panic ]]; then extra=(--panic-test); fi
   python3 "$w/scripts/qemu-$tag.py" --screen-only --build "$HOME/.cache/g0345d-l003-fbcon.jd9JYkoO" --image "$w/compact-ram.img" --bios "$HOME/.cache/g0345d-L002-qemu.bW88o98V/usr/share/qemu-efi-aarch64/QEMU_EFI.fd" --out "$w/qemu$n" "${extra[@]}" > "$w/qemu$n.log" &
   tests+=("$!")
done
status=0
for pid in "${tests[@]}"; do wait "$pid" || status=1; done
[[ $status == 0 ]]
for f in bds.json chain.json hobs.json event.png; do cmp "$a/$f" "$b/$f"; done
mkdir -p "$dest"
mkdir "$dest/out" "$dest/verified"
cp "$a/compact-ram.img" "$a/verification.json" "$dest/out/"
cp -r "$a/"{qemu1,qemupanic,bds.json,chain.json,hobs.json,event.png} "$b/qemu2" "$dest/verified/"
cp -r "$a/experiments/$base-probe/"{src,fat.json} "$a/inputs/"{kernel.config,initramfs.json} "$a/uefi/release.sha256" "$dest/"
printf '%s\n' "$a" "$b" > "$dest/paths.txt"
echo "$dest OK"
