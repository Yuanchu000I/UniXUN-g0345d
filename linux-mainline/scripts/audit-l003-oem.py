#!/usr/bin/env python3
"""Identify a static OEM FDT and compare its panel profiles with the saved MDSS dump."""
from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
probe = root.parent.parent / "probe"
bundle = (root / "experiments/L002-debian/candidate-debian-ramonly-xz-v3/firmware/Android-g0345d.dtb").read_bytes()
panel = (probe / "panel-runtime.txt").read_bytes()
live = (probe / "g0345d-live.dts").read_bytes()
expected = ["f6 30001", "8 0", "20009 10013 0 0"]
fields = {
    "xres": "panel-width", "yres": "panel-height", "mipi/frame_rate": "panel-framerate",
    "lcdc/h_front_porch": "h-front-porch", "lcdc/h_back_porch": "h-back-porch",
    "lcdc/h_pulse_width": "h-pulse-width", "lcdc/v_front_porch": "v-front-porch",
    "lcdc/v_back_porch": "v-back-porch", "lcdc/v_pulse_width": "v-pulse-width",
    "mipi/t_clk_pre": "t-clk-pre", "mipi/t_clk_post": "t-clk-post",
    "bl_min": "bl-min-level", "bl_max": "bl-max-level",
}
arrays = {"dsi_phy_ctrl/timing": "panel-timings", "dsi_ctrl_pdata/dsi_on_cmd": "on-command",
          "dsi_ctrl_pdata/dsi_off_cmd": "off-command"}
values = dict(line.split("/intf0/", 1)[1].split("=", 1) for line in panel.decode().splitlines() if "/intf0/" in line)


def require(ok, reason):
    if not ok:
        raise SystemExit(reason)


def read(*args):
    return subprocess.check_output(["fdtget", *args], text=True).strip()


def compare(tree, name):
    node = "/soc/qcom,mdss_mdp@900000/" + name
    differences = {}
    for key, prop in fields.items():
        dt = int(read("-t", "u", tree, node, "qcom,mdss-dsi-" + prop))
        if dt != int(values[key]):
            differences[key] = dt
    for key, prop in arrays.items():
        raw = read("-t", "bx", tree, node, "qcom,mdss-dsi-" + prop)
        data = bytes(int(x, 16) for x in raw.split())
        if data != bytes.fromhex(values[key].replace("0x", "")):
            differences[key] = sha256(data).hexdigest()
    return {"node": node, "different_oem_values": differences,
            "matching_fields": len(fields) + len(arrays) - len(differences)}


def main():
    require(sha256(bundle).hexdigest() == "5258b29a07339237e05f0f58cbbff2e86d38d3a3cbe5a6bf348f0183452ecec7",
            "Different OEM bundle")
    offset = count = 0
    matches = []
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp) / "member.dtb"
        while offset < len(bundle):
            magic, size = struct.unpack_from(">II", bundle, offset)
            require(magic == 0xd00dfeed and 40 <= size <= len(bundle) - offset, "Malformed FDT sequence")
            member = bundle[offset:offset + size]
            tree.write_bytes(member)
            ids = read("-t", "x", tree, "/", "qcom,msm-id", "/", "qcom,board-id", "/", "qcom,pmic-id").splitlines()
            if ids == expected:
                matches.append({"zero_based_index": count, "offset": hex(offset), "size": size,
                                "sha256": sha256(member).hexdigest(), "ids": ids})
            count += 1
            offset += size
        require(count == 124 and len(matches) == 1, "OEM selection is ambiguous")
        selected = matches[0]
        start = int(selected["offset"], 16)
        tree.write_bytes(bundle[start:start + selected["size"]])
        rendered = subprocess.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", tree])
        require(rendered == live, "Saved DTS differs from the OEM member")
        profiles = [compare(tree, "qcom,mdss_dsi_" + variant + "_8080p_video") for variant in ("ft8716", "xinli")]
        require(not profiles[0]["different_oem_values"] and profiles[1]["different_oem_values"],
                "Saved MDSS values no longer distinguish the two profiles")
        data = {"bundle_sha256": sha256(bundle).hexdigest(), "members": count, "member": selected,
                "dtc": subprocess.check_output(["dtc", "--version"], text=True).strip(),
                "live_dts_sha256": sha256(live).hexdigest(), "decompiled_dts_byte_identical": True,
                "memory_reg": read("-t", "x", tree, "/memory", "reg"),
                "chosen_properties": read("-p", tree, "/chosen").splitlines(),
                "splash_reg": read("-t", "x", tree, "/reserved-memory/cont_splash_mem@83401000", "reg"),
                "mdss_dump_sha256": sha256(panel).hexdigest(),
                "mdss_values": {key: int(values[key]) for key in fields},
                "mdss_array_sha256": {key: sha256(bytes.fromhex(values[key].replace("0x", ""))).hexdigest()
                                      for key in arrays},
                "profiles": profiles, "runtime_dt_selection_proven": False,
                "physical_panel_identity_proven": False, "mainline_scanout_proven": False}
        print(json.dumps(data, indent=2))


if __name__ == "__main__":
    main()
