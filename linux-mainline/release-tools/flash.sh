#!/usr/bin/env bash
set -euo pipefail

PKG="$(cd "$(dirname "$0")" && pwd)"
FB="${FASTBOOT:-$(command -v fastboot || true)}"
[[ -n "$FB" ]] || { echo "[ERROR] fastboot not found in PATH."; exit 1; }

for f in boot.img system-swap-3g.sparse userdata.sparse; do
  [[ -f "$PKG/$f" ]] || { echo "[ERROR] Missing $f"; exit 1; }
done

echo "=== Gree G0345D Mainline Linux (Denial 0.7.6) Flasher ==="
"$FB" devices
echo
echo "WARNING: This will overwrite boot, system (3 GiB swap), and userdata."
echo "Untouched: recovery, modem, persist, dsp, fsg, GPT."
echo "Only flash on Gree G0345D (Snapdragon 820 / MSM8996)!"
read -r -p "Type YES to start flashing: " confirm
[[ "${confirm^^}" == "YES" ]] || { echo "Cancelled."; exit 0; }

"$FB" flash boot "$PKG/boot.img"
"$FB" flash system "$PKG/system-swap-3g.sparse"
"$FB" flash userdata "$PKG/userdata.sparse"
"$FB" reboot

echo "Flashing complete! First boot takes ~60s and opens the First-Boot Setup wizard."
