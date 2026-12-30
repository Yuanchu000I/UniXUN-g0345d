#!/usr/bin/env python3
"""Reproducible, round-trip verified R52 4-CPU MSM8996 ADT builder.

Reads stage191/kernel.macho.adt.r51.bak (creating it once from the untouched R51 ADT),
adds /cpus/cpu1 (0x0001), /cpus/cpu2 (0x0100), /cpus/cpu3 (0x0101), and /psci (smc),
writes stage191/kernel.macho.adt, and independently re-parses & asserts every node!
"""
import argparse
import shutil
import struct
from pathlib import Path


def parse_node(data: bytes, off: int):
    nprops, nchildren = struct.unpack_from("<II", data, off)
    off += 8
    props = []
    for _ in range(nprops):
        raw_name = data[off : off + 32]
        name = raw_name.split(b"\x00", 1)[0].decode("ascii")
        off += 32
        raw_sz = struct.unpack_from("<I", data, off)[0]
        off += 4
        sz = raw_sz & 0x7FFFFFFF
        val = data[off : off + sz]
        off += (sz + 3) & ~3
        props.append((name, raw_sz, val))
    children = []
    for _ in range(nchildren):
        child, off = parse_node(data, off)
        children.append(child)
    return {"props": props, "children": children}, off


def encode_node(node) -> bytes:
    out = bytearray()
    out += struct.pack("<II", len(node["props"]), len(node["children"]))
    for name, raw_sz, val in node["props"]:
        nb = name.encode("ascii")
        assert len(nb) < 32, f"Prop name too long: {name}"
        out += nb + b"\x00" * (32 - len(nb))
        assert (raw_sz & 0x7FFFFFFF) == len(val)
        out += struct.pack("<I", raw_sz)
        out += val
        pad = (-len(val)) & 3
        if pad:
            out += b"\x00" * pad
    for ch in node["children"]:
        out += encode_node(ch)
    return bytes(out)


def prop_dict(node):
    return {k: v for k, _, v in node["props"]}


def node_name(node):
    return prop_dict(node).get("name", b"").split(b"\x00", 1)[0].decode("ascii")


def make_prop(name: str, val: bytes):
    return (name, len(val), val)


def make_cpu_node(name: str, reg_u32: int, state: str, template_cpu0):
    tmap = prop_dict(template_cpu0)
    return {
        "props": [
            make_prop("name", name.encode("ascii") + b"\x00"),
            make_prop("reg", struct.pack("<I", reg_u32)),
            make_prop("state", state.encode("ascii") + b"\x00"),
            make_prop("device_type", b"cpu\x00"),
            make_prop("compatible", tmap["compatible"]),
            make_prop("timebase-frequency", tmap["timebase-frequency"]),
        ],
        "children": [],
    }


def make_psci_node():
    return {
        "props": [
            make_prop("name", b"psci\x00"),
            make_prop("compatible", b"arm,psci-1.0\x00arm,psci-0.2\x00"),
            make_prop("method", b"smc\x00"),
        ],
        "children": [],
    }


def main():
    ap = argparse.ArgumentParser(description='Build round-trip verified R52 4-CPU MSM8996 ADT')
    ap.add_argument('--in', dest='in_path', required=True, help='Input single-CPU R51 ADT path')
    ap.add_argument('--out', dest='out_path', required=True, help='Output 4-CPU R52 ADT path')
    args = ap.parse_args()
    ADT_PATH = Path(args.out_path)
    BAK_PATH = Path(args.in_path)
    orig = BAK_PATH.read_bytes()
    root, end_off = parse_node(orig, 0)
    assert end_off == len(orig), f"Trailing bytes in original ADT: {end_off} vs {len(orig)}"
    # Verify exact byte-for-byte round-trip of untouched original first!
    assert encode_node(root) == orig, "Original ADT round-trip mismatch!"

    cpus_node = None
    has_psci = False
    for ch in root["children"]:
        nm = node_name(ch)
        if nm == "cpus":
            cpus_node = ch
        elif nm == "psci":
            has_psci = True
    assert cpus_node is not None, "Missing /cpus node!"
    assert len(cpus_node["children"]) == 1 and node_name(cpus_node["children"][0]) == "cpu0"
    cpu0 = cpus_node["children"][0]

    # Add cpu1 (Silver 0x0001), cpu2 (Gold 0x0100), cpu3 (Gold 0x0101)
    cpus_node["children"].append(make_cpu_node("cpu1", 0x0001, "stopped", cpu0))
    cpus_node["children"].append(make_cpu_node("cpu2", 0x0100, "stopped", cpu0))
    cpus_node["children"].append(make_cpu_node("cpu3", 0x0101, "stopped", cpu0))

    if not has_psci:
        root["children"].append(make_psci_node())

    new_blob = encode_node(root)
    ADT_PATH.write_bytes(new_blob)

    # Independent re-parse verification
    vroot, vend = parse_node(ADT_PATH.read_bytes(), 0)
    assert vend == len(new_blob)
    vcpus = [c for c in vroot["children"] if node_name(c) == "cpus"][0]
    vpsci = [c for c in vroot["children"] if node_name(c) == "psci"][0]
    assert len(vcpus["children"]) == 4
    expected = [("cpu0", 0x0000, b"running\x00"), ("cpu1", 0x0001, b"stopped\x00"),
                ("cpu2", 0x0100, b"stopped\x00"), ("cpu3", 0x0101, b"stopped\x00")]
    for node, (enm, ereg, est) in zip(vcpus["children"], expected):
        pm = prop_dict(node)
        assert node_name(node) == enm
        assert struct.unpack("<I", pm["reg"])[0] == ereg
        assert pm["state"] == est
        assert struct.unpack("<I", pm["timebase-frequency"])[0] == 19200000
    assert prop_dict(vpsci)["method"] == b"smc\x00"
    print(f"R52 4-CPU ADT built & verified OK: {len(orig)} B -> {len(new_blob)} B (cpu0..cpu3 + /psci)")


if __name__ == "__main__":
    main()
