#!/usr/bin/env bash
# Prepare a lab-only board DTB separately from the identity DTB built by Kbuild.
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
out="$(realpath -e "${1:?Specify the L003 kernel output directory}")"
base="$out/msm8996-gree-g0345d.dtb"
schema_root="${G0345D_DTSCHEMA_ROOT:-$HOME/.cache/g0345d-python-dtschema}"
schema="${G0345D_SCHEMA_FILE:-$HOME/.cache/g0345d-linux-7.3.8-l001/processed-schema.json}"
export PYTHONPATH="$schema_root${PYTHONPATH:+:$PYTHONPATH}"
# /chosen and its cell counts are relative to the overlay target, not fragment@0.
# The real root in the merged tree is checked below without warning suppression.
dtc -@ -I dts -O dtb -Wno-chosen_node_is_root -Wno-avoid_unnecessary_addr_size \
    -o "$out/simplefb.dtbo" "$root/configs/l003-simplefb.dtso"
fdtoverlay -i "$base" -o "$out/l003.dtb" "$out/simplefb.dtbo"
for name in msm8996-gree-g0345d l003; do
    "$schema_root/bin/dt-validate" -s "$schema" --json-output "$out/$name-schema.json" \
        "$out/$name.dtb" > "$out/$name-schema.log" 2>&1
done
python3 - "$out" <<'PY'
import json, subprocess, sys
from pathlib import Path
out = Path(sys.argv[1])
for name in ("msm8996-gree-g0345d", "l003"):
    issues = json.loads((out / (name + "-schema.json")).read_text())
    if [(r["node"], r["schema"], r["message"]) for r in issues] != [
        ("/soc@0/syscon@9a10000", "http://devicetree.org/schemas/mfd/syscon-common.yaml", "['syscon'] is too short")]:
        sys.exit(f"Unexpected DT diagnostics for {name}: {issues}")
fb = "/chosen/framebuffer@83401000"
mem = "/reserved-memory/framebuffer@83401000"
for node, prop, fmt, expected in [
    ("/", "model", "s", "Gree G0345D"), (fb, "compatible", "s", "simple-framebuffer"),
    (fb, "format", "s", "r8g8b8"), (fb, "width", "u", "1080"), (fb, "height", "u", "2160"),
    (fb, "stride", "u", "3240"), (fb, "reg", "x", "0 83401000 0 6ac980"),
    (mem, "reg", "x", "0 83401000 0 23ff000"), (mem, "no-map", "x", ""),
    ("/chosen", "ranges", "x", ""), (fb, "status", "s", "okay")]:
    actual = subprocess.check_output(["fdtget", "-t", fmt, out / "l003.dtb", node, prop], text=True).strip()
    if actual != expected:
        sys.exit(f"Unexpected {node}:{prop} = {actual!r}")
print("L003 DT readback passed. Only the inherited syscon diagnostic remains.")
PY
sha256sum "$out/l003.dtb" "$out/simplefb.dtbo"
