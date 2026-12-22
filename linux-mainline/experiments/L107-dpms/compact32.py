#!/usr/bin/env python3
"""Repack the local G0345D Android v0 container with its exact OEM board tree."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / 'experiments/L028-probe/out/l028-probe-ram.img'
BASE_SHA = '10adcfcb911b7a052d70ff43d8bf4d227cd98af9d1d99135054a3392fb14c780'
BUNDLE_SHA = '5258b29a07339237e05f0f58cbbff2e86d38d3a3cbe5a6bf348f0183452ecec7'
TREE_SHA = '396e95b0e0e7c578166265060f0dabf08f7db8ff3c1d050d234bd0fa42a38255'
PAGE = 4096
CAPACITY = 64 * 1024**2
# Big-endian bytes read from this device's /proc/device-tree under Android.
MATCH = {'qcom,msm-id': '000000f600030001', 'qcom,board-id': '0000000800000000',
         'qcom,pmic-id': '00020009000100130000000000000000'}


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def root_properties(tree):
    magic, size, tok, strings = struct.unpack_from('>4I', tree)
    require(magic == 0xd00dfeed and size == len(tree) and 40 <= tok < strings < size, 'FDT layout')
    require(tree[tok:tok+8] == struct.pack('>II', 1, 0), 'FDT root')
    tok += 8
    props = {}
    while struct.unpack_from('>I', tree, tok)[0] == 3:
        length, name_offset = struct.unpack_from('>II', tree, tok+4)
        name_pos = strings + name_offset
        name = tree[name_pos:tree.index(0, name_pos)].decode('ascii')
        tok += 12
        require(tok + length <= strings and name not in props, 'FDT property')
        props[name] = tree[tok:tok+length]
        tok += (length+3) & ~3
    return props


def select_tree(bundle):
    require(sha(bundle) == BUNDLE_SHA, 'unknown OEM bundle')
    offset = count = 0
    matches = []
    while offset < len(bundle):
        size, = struct.unpack_from('>I', bundle, offset+4)
        require(40 <= size <= len(bundle)-offset, 'truncated tree')
        tree = bundle[offset:offset+size]
        props = root_properties(tree)
        if all(props.get(k) == bytes.fromhex(v) for k,v in MATCH.items()):
            matches.append((count, offset, tree))
        count += 1
        offset += size
    require(count == 124 and len(matches) == 1, 'missing or ambiguous board tree')
    index, pos, tree = matches[0]
    require(sha(tree) == TREE_SHA, 'unexpected board tree')
    return tree, dict(total=count, index_zero_based=index, bundle_offset=pos, ids=MATCH, sha256=sha(tree))


def boot_id(kernel, ramdisk):
    h = hashlib.sha1()
    for part in (kernel, ramdisk, b''):
        h.update(part)
        h.update(struct.pack('<I', len(part)))
    return h.digest() + bytes(12)


def unpack(data):
    require(data[:8] == b'ANDROID!', 'bad magic')
    n, ka, r, ra, second, _, tags, page, version = struct.unpack_from('<9I', data, 8)
    require((ka, r, ra, second, tags, page, version) ==
            (0x80008000, 0x2000000, 0xa0000000, 0, 0x80000100, PAGE, 0), 'unexpected v0 layout')
    pad = -n % page
    start = page + n + pad
    require(ka+n+pad <= ra and start+r == len(data), 'bad load range or file length')
    require(not any(data[page+n:start]), 'nonzero kernel padding')
    kernel = data[page:page+n]
    fat = data[start:]
    require(boot_id(kernel, fat) == data[576:608], 'invalid boot ID')
    dec = zlib.decompressobj(31)
    fd = dec.decompress(kernel, 0x600001)
    require(dec.eof and len(fd) == 0x600000 and fd[0x8028:0x802c] == b'_FVH', 'bad UEFI member')
    end = n - len(dec.unused_data)
    require(end == 3444607, 'unexpected gzip length')
    return data[:page], kernel[:end], fd, dec.unused_data, fat


def build(source, expected_sha):
    require(sha(source) == expected_sha, 'source SHA-256')
    header, member, fd, bundle, fat = unpack(source)
    tree, board = select_tree(bundle)
    kernel = member + tree
    hdr = bytearray(header)
    struct.pack_into('<I', hdr, 8, len(kernel))
    hdr[576:608] = boot_id(kernel, fat)
    image = bytes(hdr) + kernel + bytes(-len(kernel) % PAGE) + fat
    require(len(image) <= CAPACITY, 'too large for boot')
    require(unpack(image) == (bytes(hdr), member, fd, tree, fat), 'payload changed')
    report = dict(source_sha256=expected_sha, board=board, boot_capacity=CAPACITY,
                  spare=CAPACITY-len(image), fat_sha256=sha(fat), ramdisk_offset=len(image)-len(fat),
                  outer=dict(sha256=sha(image), bytes=len(image), fd_sha256=sha(fd),
                             kernel_bytes=len(kernel), gzip_bytes=len(member), boot_id=image[576:596].hex()),
                  device_boot_performed=False, flash_ready=False)
    return image, report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path)
    parser.add_argument('--source', type=Path, default=BASE)
    parser.add_argument('--expected-sha256', default=BASE_SHA)
    args = parser.parse_args()
    image, result = build(args.source.read_bytes(), args.expected_sha256)
    args.out.mkdir(parents=True, exist_ok=True)
    with (args.out/'compact-ram.img').open('xb') as stream:
        stream.write(image)
    with (args.out/'verification.json').open('x', newline='\n') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result, indent=2))
