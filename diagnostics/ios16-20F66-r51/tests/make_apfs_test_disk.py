#!/usr/bin/env python3
"""Generate a minimal 100% 20F66-matched GPT + APFS container image (8.06 MiB, ~28 non-zero 4K blocks)
and verify it on host using libfsapfs (fsapfsinfo + ctypes file readback), then emit a compact sparse C header
for pure-RAM read-only IOBlockStorageDevice testing on G0345D iOS 16.5 XNU."""
import ctypes
import os
import struct
import subprocess
import uuid
import zlib
from pathlib import Path

BLK = 4096
# 8.06 MiB GPT disk (4096-byte logical blocks):
#   LBA 0:       Protective MBR
#   LBA 1:       Primary GPT Header
#   LBA 2..5:    Primary GPT Partition Entries
#   LBA 8..2055: Partition 1 (Apple_APFS, 2048 blocks = 8 MiB)
#   LBA 2059..2062: Backup GPT Partition Entries
#   LBA 2063:    Backup GPT Header
DISK_BLOCKS = 2064
PART_FIRST_LBA = 8
PART_BLOCKS = 2048         # 8 MiB APFS container (matches real newfs_apfs minimum cleanly)
PART_LAST_LBA = PART_FIRST_LBA + PART_BLOCKS - 1  # 2055

NX_UUID  = uuid.UUID("6a45d001-1650-4a50-4653-000000000001")
VOL_UUID = uuid.UUID("6a45d001-1650-4a50-4653-000000000002")
DISK_GUID = uuid.UUID("6a45d001-1650-4a50-4653-000000000000")
PART_GUID = uuid.UUID("6a45d001-1650-4a50-4653-000000000010")
APFS_TYPE_GUID = uuid.UUID("7C3457EF-0000-11AA-AA11-00306543ECAC")

TEST_FILENAME = "unixnu-apfs-ok.txt"
TEST_PAYLOAD  = b"UniXNU G0345D iOS 16.5 APFS LIVE MOUNT VERIFIED!\n"
TS_NS = 1735132800_000000000


def fletcher64(data: bytes) -> int:
    s1 = 0
    s2 = 0
    for (w,) in struct.iter_unpack("<I", data):
        s1 = (s1 + w) % 0xFFFFFFFF
        s2 = (s2 + s1) % 0xFFFFFFFF
    c1 = 0xFFFFFFFF - ((s1 + s2) % 0xFFFFFFFF)
    c2 = 0xFFFFFFFF - ((s1 + c1) % 0xFFFFFFFF)
    return (c2 << 32) | c1


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0x82F63B78
            else:
                crc >>= 1
    return crc & 0xFFFFFFFF


def seal_obj(buf: bytearray, oid: int, xid: int, otype: int, osub: int = 0) -> bytes:
    assert len(buf) == BLK
    struct.pack_into("<QQII", buf, 8, oid, xid, otype, osub)
    ck = fletcher64(bytes(buf[8:]))
    struct.pack_into("<Q", buf, 0, ck)
    return bytes(buf)


def build_btree_root(oid: int, xid: int, otype: int, osub: int,
                     fixed_kv: bool, key_size: int, val_size: int,
                     bt_info_flags: int, entries: list[tuple[bytes, bytes]]) -> bytes:
    """Build a single-block root+leaf APFS B-tree node (exact 24B header: flags, level, nkeys, toc, free, kfree, vfree)."""
    buf = bytearray(BLK)
    bt_flags = 0x1 | 0x2 | (0x4 if fixed_kv else 0x0)  # BTNODE_ROOT | BTNODE_LEAF | [BTNODE_FIXED_KV_SIZE]
    toc_len = 448 if fixed_kv else 256
    k_area_start = 56 + toc_len
    v_area_end = BLK - 40  # btree_info_t is last 40 bytes of root node

    k_cursor = 0
    v_cursor = 0
    longest_k = key_size if fixed_kv else 0
    longest_v = val_size if fixed_kv else 0

    for idx, (k, v) in enumerate(entries):
        if fixed_kv:
            assert len(k) == key_size and len(v) == val_size
            k_off = k_cursor
            v_cursor += len(v)
            v_off = v_cursor
            buf[k_area_start + k_off : k_area_start + k_off + len(k)] = k
            buf[v_area_end - v_off : v_area_end - v_off + len(v)] = v
            struct.pack_into("<HH", buf, 56 + idx * 4, k_off, v_off)
            k_cursor += len(k)
        else:
            k_off = k_cursor
            v_cursor += (len(v) + 7) & ~7  # 20F66 btree_node_val_range_validate:972 requires 8B-aligned val slots
            v_off = v_cursor
            buf[k_area_start + k_off : k_area_start + k_off + len(k)] = k
            buf[v_area_end - v_off : v_area_end - v_off + len(v)] = v
            struct.pack_into("<HHHH", buf, 56 + idx * 8, k_off, len(k), v_off, len(v))
            k_cursor += (len(k) + 7) & ~7
            longest_k = max(longest_k, len(k))
            longest_v = max(longest_v, len(v))

    free_off = k_cursor
    free_len = (v_area_end - v_cursor) - (k_area_start + k_cursor)
    assert free_len >= 0

    # btree_node_phys_t (24 bytes at offsets 32..55):
    #   btn_flags(2), btn_level(2), btn_nkeys(4),
    #   btn_table_space(off:2, len:2), btn_free_space(off:2, len:2),
    #   btn_key_free_list(off:2=0xFFFF, len:2=0), btn_val_free_list(off:2=0xFFFF, len:2=0)
    struct.pack_into("<HHIHHHHHHHH", buf, 32,
                     bt_flags, 0, len(entries),
                     0, toc_len,
                     free_off, free_len,
                     0xFFFF, 0,
                     0xFFFF, 0)
    # btree_info_t at BLK - 40
    struct.pack_into("<IIIIIIQQ", buf, BLK - 40,
                     bt_info_flags, BLK, key_size, val_size,
                     longest_k, longest_v, len(entries), 1)
    return seal_obj(buf, oid, xid, otype, osub)


def build_apfs_container() -> dict[int, bytes]:
    """Return {block_index: 4096-byte block} for a 2048-block (8 MiB) 20F66-matched APFS container."""
    blks: dict[int, bytes] = {}
    XID = 1

    # Physical block layout inside the 2048-block (8 MiB) APFS container:
    #   0:       NXSB (primary)
    #   1..32:   xp_desc area (32 blocks):
    #              1: checkpoint_map_phys_t (cpm)
    #              2: NXSB (latest checkpoint copy)
    #   33..96:  xp_data area (64 blocks):
    #              33: spaceman_phys_t (oid 1024)
    #              34: nx_reaper_phys_t (oid 1025)
    #              35: freeq[0] (ip, oid 1027)
    #              36: freeq[1] (main, oid 1028)
    #   97..112: spaceman internal-pool bitmap ring (16 blocks; sm_ip_bm_base=97, sm_ip_bm_block_count=16)
    #   113..128: spaceman internal-pool data blocks (16 blocks; sm_ip_base=113, sm_ip_block_count=16):
    #              113: CIB (chunk_info_block_t, paddr 113)
    #              114: main chunk 0 allocation bitmap (paddr 114)
    #   140:     container omap_phys_t (paddr 140)
    #   141:     container omap B-tree root (paddr 141) -> maps fs_oid 1026 -> paddr 142
    #   142:     APSB volume superblock (virtual oid 1026, paddr 142)
    #   143:     volume omap_phys_t (paddr 143)
    #   144:     volume omap B-tree root (paddr 144) -> maps catalog oid 1030 -> paddr 147
    #   145:     volume extentref B-tree root (paddr 145)
    #   146:     volume snap_meta B-tree root (paddr 146)
    #   147:     volume catalog B-tree root (virtual oid 1030, paddr 147)
    #   148:     file data block for /unixnu-apfs-ok.txt (paddr 148)

    USED_BLOCKS = 160  # mark blocks 0..159 allocated in main chunk bitmap

    # 1. NXSB (block 0 and block 2)
    def make_nxsb() -> bytes:
        b = bytearray(BLK)
        struct.pack_into("<4sIQ", b, 32, b"NXSB", BLK, PART_BLOCKS)
        struct.pack_into("<QQQ", b, 48, 0, 0, 0x2)  # incompat = NX_INCOMPAT_VERSION2
        b[72:88] = NX_UUID.bytes
        struct.pack_into("<QQ", b, 88, 2000, XID + 1)  # next_oid, next_xid
        struct.pack_into("<IIQQ", b, 104, 32, 64, 1, 33)  # xp_desc_blks=32, xp_data_blks=64, desc_base=1, data_base=33
        struct.pack_into("<IIIIII", b, 128, 2, 4, 0, 2, 0, 4)
        struct.pack_into("<QQQ", b, 152, 1024, 140, 1025)  # spaceman_oid, omap_oid, reaper_oid
        struct.pack_into("<II", b, 176, 0, 100)  # test_type=0, max_file_systems=100 (standard Apple value!)
        struct.pack_into("<Q", b, 184, 1026)  # fs_oid[0] = 1026
        # Exact 20F66 nx_ephemeral_info[0] at 0x520 (1312) and nx_newest_mounted_version at 0x568 (1384)
        struct.pack_into("<Q", b, 0x520, 0x0000000800040001)
        struct.pack_into("<Q", b, 0x568, 0x00079C3FA4FEA880)
        return seal_obj(b, 1, XID, 0x80000001, 0)

    nxsb = make_nxsb()
    blks[0] = nxsb
    blks[2] = nxsb

    # 2. Checkpoint map (block 1)
    cpm = bytearray(BLK)
    cpm_entries = [
        (0x80000005, 0x0, BLK, 0, 0, 1024, 33),  # spaceman
        (0x80000011, 0x0, BLK, 0, 0, 1025, 34),  # reaper
        (0x80000002, 0x9, BLK, 0, 0, 1027, 35),  # ip freeq
        (0x80000002, 0x9, BLK, 0, 0, 1028, 36),  # main freeq
    ]
    struct.pack_into("<II", cpm, 32, 0x1, len(cpm_entries))  # CHECKPOINT_MAP_LAST=1
    for i, e in enumerate(cpm_entries):
        struct.pack_into("<IIIIQQQ", cpm, 40 + i * 40, *e)
    blks[1] = seal_obj(cpm, 1, XID, 0x4000000C, 0)

    # 3. Spaceman (block 33) — byte-accurate 20F66 layout (sm_struct_size=0x9d8, 0x9d8/0x9e0/0x9e8/0xa08)!
    sm = bytearray(BLK)
    struct.pack_into("<IIII", sm, 32, BLK, 32768, 126, 507)
    CIB_ADDR_OFF = 0xA08
    # sm_dev[0] (main, 48B @ 48)
    struct.pack_into("<QQIIQIIQ", sm, 48,
                     PART_BLOCKS, 1, 1, 0, PART_BLOCKS - USED_BLOCKS, CIB_ADDR_OFF, 0, 0)
    # sm_dev[1] (tier2, 48B @ 96)
    struct.pack_into("<QQIIQIIQ", sm, 96, 0, 0, 0, 0, 0, 0xA10, 0, 0)
    # sm_flags=1, ip_bm_tx_mult=16, ip_blk_cnt=6 (exact formula: (chunks+cibs+cabs)*3 = (1+1+0)*3),
    # ip_bm_sz=1, ip_bm_blk_cnt=16, ip_bm_base=97, ip_base=113
    struct.pack_into("<IIQIIQQ", sm, 144,
                     0x1, 16, 6, 1, 16, 97, 113)
    # sm_fq[0] (ip) @ 200: sfq_tree_node_limit=1 (exact 20F66 formula for 2048 blocks!)
    # sm_fq[1] (main) @ 240: sfq_tree_node_limit=1 (exact 20F66 formula for 2048 blocks!)
    struct.pack_into("<QQQHHIQ", sm, 200, 0, 1027, 0, 1, 0, 0, 0)
    struct.pack_into("<QQQHHIQ", sm, 240, 0, 1028, 0, 1, 0, 0, 0)
    # sm_ip_bm_free_head=1, free_tail=15, xid_off=0x9d8, bm_off=0x9e0, free_next_off=0x9e8, version=1, struct_size=0x9d8
    struct.pack_into("<HHIIIII", sm, 320, 1, 15, 0x9D8, 0x9E0, 0x9E8, 1, 0x9D8)
    # ip_bm_xid[0] @ 0x9d8 = XID
    struct.pack_into("<Q", sm, 0x9D8, XID)
    # ip_bitmap_offset[0] @ 0x9e0 = 0 (index 0 in ip_bm ring -> block 97)
    struct.pack_into("<Q", sm, 0x9E0, 0)
    # ip_bm_free_next[0..15] @ 0x9e8 (index 0 is in-use -> 0xFFFF; free list: 1->2->...->15->0xFFFF)
    free_next = [0xFFFF] + list(range(2, 16)) + [0xFFFF]
    struct.pack_into("<16H", sm, 0x9E8, *free_next)
    # CIB[0] paddr @ 0xA08 = 113
    struct.pack_into("<Q", sm, CIB_ADDR_OFF, 113)
    blks[33] = seal_obj(sm, 1024, XID, 0x80000005, 0)

    # 4. Reaper (block 34) — exact 20F66 nx_reaper_sanity_check:925 layout:
    #    +32 nr_next_reap_id(Q)=1, +40 nr_completed_id(Q)=0, +48 nr_head(Q)=0, +56 nr_tail(Q)=0,
    #    +64 nr_flags(I)=1, +68 nr_rlcount(I)=0, +108 nr_state_buffer_size(I)=0xF90
    rp = bytearray(BLK)
    struct.pack_into("<QQQQII", rp, 32, 1, 0, 0, 0, 0x1, 0)
    struct.pack_into("<I", rp, 108, (BLK - 0x70) & ~3)
    blks[34] = seal_obj(rp, 1025, XID, 0x80000011, 0)

    # 5. Free queues (blocks 35 & 36)
    blks[35] = build_btree_root(1027, XID, 0x80000002, 0x9, True, 16, 8, 0x0E, [])
    blks[36] = build_btree_root(1028, XID, 0x80000002, 0x9, True, 16, 8, 0x0E, [])

    # 6. IP bitmap block 0 (block 97): bits 0 & 1 set (for CIB@113 and main bitmap@114 inside ip_base=113)
    ip_bm = bytearray(BLK)
    ip_bm[0] = 0x03
    blks[97] = bytes(ip_bm)

    # 7. CIB (block 113) & Main bitmap (block 114)
    cib = bytearray(BLK)
    struct.pack_into("<II", cib, 32, 0, 1)
    struct.pack_into("<QQIIQ", cib, 40, XID, 0, PART_BLOCKS, PART_BLOCKS - USED_BLOCKS, 114)
    blks[113] = seal_obj(cib, 113, XID, 0x40000007, 0)

    bm = bytearray(BLK)
    for bit in range(USED_BLOCKS):
        bm[bit >> 3] |= (1 << (bit & 7))
    blks[114] = bytes(bm)

    # 8. Container OMAP (blocks 140 & 141)
    com = bytearray(BLK)
    struct.pack_into("<IIIIQQ", com, 32, 0x1, 0, 0x40000002, 0x40000002, 141, 0)
    blks[140] = seal_obj(com, 140, XID, 0x4000000B, 0)

    com_entries = [
        (struct.pack("<QQ", 1026, XID), struct.pack("<IIQ", 0, BLK, 142))
    ]
    blks[141] = build_btree_root(141, XID, 0x40000002, 0x0B, True, 16, 16, 0x12, com_entries)

    # 9. Volume APSB (block 142)
    ap = bytearray(BLK)
    struct.pack_into("<4sI", ap, 32, b"APSB", 0)
    struct.pack_into("<QQQ", ap, 40, 0x2, 0x0, 0x8)  # HARDLINK_MAP | NORMALIZATION_INSENSITIVE (unsealed!)
    struct.pack_into("<Q", ap, 64, TS_NS)
    struct.pack_into("<QQQ", ap, 72, 0, 0, 6)
    # wrapped_meta_crypto_state_t (20B @ 96..115) matching 20F66 exactly
    struct.pack_into("<HHIIIHH", ap, 96, 5, 0, 0, 6, 0x1441ADF9, 1, 0)
    struct.pack_into("<III", ap, 116, 0x00000002, 0x40000002, 0x40000002)
    struct.pack_into("<QQQQ", ap, 128, 143, 1030, 145, 146)
    struct.pack_into("<QQQQQQ", ap, 176, 32, 1, 2, 0, 0, 0)
    struct.pack_into("<QQ", ap, 224, 1, 0)  # apfs_total_blocks_alloced (udata=1 -> 1+1+1+1+1+1 == fs_alloc_count 6)
    ap[240:256] = VOL_UUID.bytes
    struct.pack_into("<QQ", ap, 256, TS_NS, 0x1)  # APFS_FS_UNENCRYPTED
    fmt_id = b"newfs_apfs (1677.141.3.101.1)"
    ap[272 : 272 + len(fmt_id)] = fmt_id
    struct.pack_into("<QQ", ap, 272 + 32, TS_NS, XID)
    ap[320 : 320 + len(fmt_id)] = fmt_id
    struct.pack_into("<QQ", ap, 320 + 32, TS_NS, XID)
    volname = b"UniXNU-APFS-RAM"
    ap[704 : 704 + len(volname)] = volname
    struct.pack_into("<IH", ap, 960, 3, 0)
    blks[142] = seal_obj(ap, 1026, XID, 0x0000000D, 0)

    # 10. Volume OMAP (blocks 143 & 144)
    vom = bytearray(BLK)
    struct.pack_into("<IIIIQQ", vom, 32, 0x0, 0, 0x40000002, 0x40000002, 144, 0)
    blks[143] = seal_obj(vom, 143, XID, 0x4000000B, 0)

    vom_entries = [
        (struct.pack("<QQ", 1030, XID), struct.pack("<IIQ", 0, BLK, 147))
    ]
    blks[144] = build_btree_root(144, XID, 0x40000002, 0x0B, True, 16, 16, 0x12, vom_entries)

    # 11. Volume extentref tree (block 145) — variable-KV physical B-tree (flags 0x52 matching 20F66!)
    extref_entries = [
        (struct.pack("<Q", (2 << 60) | 148),
         struct.pack("<QQi", (1 << 60) | 1, 16, 1))
    ]
    blks[145] = build_btree_root(145, XID, 0x40000002, 0x0F, False, 0, 0, 0x52, extref_entries)

    # 12. Volume snap_meta tree (block 146) — variable-KV physical B-tree (flags 0x52 matching 20F66!)
    blks[146] = build_btree_root(146, XID, 0x40000002, 0x10, False, 0, 0, 0x52, [])

    # 13. Catalog B-tree root (block 147)
    def make_xfields(fields: list[tuple[int, int, bytes]]) -> bytes:
        hdr = bytearray()
        vals = bytearray()
        for xtype, xflags, xdata in fields:
            hdr += struct.pack("<BBH", xtype, xflags, len(xdata))
            vals += xdata
            vals += bytes((-len(xdata)) & 7)
        return struct.pack("<HH", len(fields), len(vals)) + bytes(hdr) + bytes(vals)

    def make_inode(parent_id: int, priv_id: int, mode: int, nchildren_or_nlink: int,
                   uncomp_sz: int, name: str, dstream: bool, internal_flags: int = 0) -> bytes:
        base = struct.pack("<QQQQQQQIIIIIIHHQ",
                           parent_id, priv_id,
                           TS_NS, TS_NS, TS_NS, TS_NS,
                           internal_flags, nchildren_or_nlink, 4, 1, 0, 0, 0, mode, 0, uncomp_sz)
        xf = [(4, 0x02, name.encode("utf-8") + b"\x00")]
        if dstream:
            ds = struct.pack("<QQQQQ", uncomp_sz, BLK, 0, uncomp_sz, 0)
            xf.append((8, 0x01, ds))
        return base + make_xfields(xf)

    def make_drec(parent_id: int, name: str, target_ino: int, dt_type: int) -> tuple[bytes, bytes]:
        nb = name.encode("utf-8") + b"\x00"
        u32 = b"".join(struct.pack("<I", ord(ch)) for ch in name)
        nh = crc32c(u32) & 0x003FFFFF
        k = struct.pack("<QI", (9 << 60) | parent_id, (nh << 10) | len(nb)) + nb
        v = struct.pack("<QQH", target_ino, TS_NS, dt_type)
        return (k, v)

    # Parent=1 (ROOT_DIR_PARENT) DRECs required by 20F66 apfs_load_fs_vnodes:
    #   "private-dir" hash=0x2b29a3 < "root" hash=0x2d9c79 (verified bit-exact vs 20F66!)
    drec_priv = make_drec(1, "private-dir", 3, 4)  # DT_DIR = 4
    drec_root = make_drec(1, "root",        2, 4)  # DT_DIR = 4

    k_root_inode = struct.pack("<Q", (3 << 60) | 2)
    v_root_inode = make_inode(1, 2, 0o040755, 1, 0, "root", False)

    drec_file = make_drec(2, TEST_FILENAME, 16, 8)  # DT_REG = 8

    # Private metadata directory (PRIV_DIR_INO_NUM = 3, required by 20F66 apfs_load_fs_vnodes!)
    k_priv_inode = struct.pack("<Q", (3 << 60) | 3)
    v_priv_inode = make_inode(1, 3, 0o040755, 0, 0, "private-dir", False, internal_flags=0x1)

    k_file_inode = struct.pack("<Q", (3 << 60) | 16)
    v_file_inode = make_inode(2, 16, 0o100644, 1, len(TEST_PAYLOAD), TEST_FILENAME, True)

    k_file_ext = struct.pack("<QQ", (8 << 60) | 16, 0)
    v_file_ext = struct.pack("<QQQ", BLK, 148, 0)

    # Unsealed virtual FSTREE catalog B-tree strictly sorted by (oid, type, hash):
    #   (1,9,0x2b29a3), (1,9,0x2d9c79), (2,3), (2,9), (3,3), (16,3), (16,8)
    blks[147] = build_btree_root(1030, XID, 0x00000002, 0x0E, False, 0, 0, 0x02, [
        drec_priv,
        drec_root,
        (k_root_inode, v_root_inode),
        drec_file,
        (k_priv_inode, v_priv_inode),
        (k_file_inode, v_file_inode),
        (k_file_ext,   v_file_ext),
    ])

    # 14. File data block (block 148)
    fdata = bytearray(BLK)
    fdata[: len(TEST_PAYLOAD)] = TEST_PAYLOAD
    blks[148] = bytes(fdata)

    return blks


def build_gpt_disk(apfs_blks: dict[int, bytes]) -> dict[int, bytes]:
    disk: dict[int, bytes] = {}
    mbr = bytearray(BLK)
    struct.pack_into("<BBBBBBBBII", mbr, 446,
                     0x00, 0x00, 0x02, 0x00, 0xEE, 0xFF, 0xFF, 0xFF, 1, DISK_BLOCKS - 1)
    mbr[510] = 0x55
    mbr[511] = 0xAA
    disk[0] = bytes(mbr)

    entries = bytearray(128 * 128)
    ent = bytearray(128)
    ent[0:16] = APFS_TYPE_GUID.bytes_le
    ent[16:32] = PART_GUID.bytes_le
    struct.pack_into("<QQQ", ent, 32, PART_FIRST_LBA, PART_LAST_LBA, 0)
    pname = "UniXNU-APFS-Test".encode("utf-16le")
    ent[56 : 56 + len(pname)] = pname
    entries[0:128] = ent
    entries_crc = zlib.crc32(entries) & 0xFFFFFFFF

    backup_part_lba = DISK_BLOCKS - 5
    backup_hdr_lba  = DISK_BLOCKS - 1
    last_usable_lba = backup_part_lba - 1

    for i in range(4):
        chunk = bytes(entries[i * BLK : (i + 1) * BLK])
        if any(chunk):
            disk[2 + i] = chunk
            disk[backup_part_lba + i] = chunk

    def make_gpt_hdr(my_lba: int, alt_lba: int, part_lba: int) -> bytes:
        h = bytearray(BLK)
        struct.pack_into("<8sIIIIQQQQ16sQIII", h, 0,
                         b"EFI PART", 0x00010000, 92, 0, 0,
                         my_lba, alt_lba,
                         PART_FIRST_LBA, last_usable_lba,
                         DISK_GUID.bytes_le,
                         part_lba, 128, 128, entries_crc)
        hcrc = zlib.crc32(h[:92]) & 0xFFFFFFFF
        struct.pack_into("<I", h, 16, hcrc)
        return bytes(h)

    disk[1] = make_gpt_hdr(1, backup_hdr_lba, 2)
    disk[backup_hdr_lba] = make_gpt_hdr(backup_hdr_lba, 1, backup_part_lba)

    for rel_blk, data in apfs_blks.items():
        disk[PART_FIRST_LBA + rel_blk] = data

    return disk


def main():
    out_dir = Path("/tmp/apfs_test_disk")
    out_dir.mkdir(parents=True, exist_ok=True)
    apfs_blks = build_apfs_container()
    disk_blks = build_gpt_disk(apfs_blks)

    raw_apfs = out_dir / "test_apfs_container.img"
    with raw_apfs.open("wb") as f:
        f.truncate(PART_BLOCKS * BLK)
        for idx, data in sorted(apfs_blks.items()):
            f.seek(idx * BLK)
            f.write(data)

    raw_gpt = out_dir / "test_gpt_apfs.img"
    with raw_gpt.open("wb") as f:
        f.truncate(DISK_BLOCKS * BLK)
        for idx, data in sorted(disk_blks.items()):
            f.seek(idx * BLK)
            f.write(data)

    reader_root = Path.home() / "unixnu-apfs-reader-20261120/root"
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = f"{reader_root}/usr/lib/x86_64-linux-gnu:{reader_root}/lib/x86_64-linux-gnu"
    res = subprocess.run([str(reader_root / "usr/bin/fsapfsinfo"), "-o", str(PART_FIRST_LBA * BLK), str(raw_gpt)],
                         env=env, capture_output=True, text=True)
    print(res.stdout)
    assert res.returncode == 0, res.stderr

    lib = ctypes.CDLL(str(reader_root / "usr/lib/x86_64-linux-gnu/libfsapfs.so.1.0.0"))
    err = ctypes.c_void_p()
    cont = ctypes.c_void_p()
    assert lib.libfsapfs_container_initialize(ctypes.byref(cont), ctypes.byref(err)) == 1
    assert lib.libfsapfs_container_open(cont, str(raw_apfs).encode(), 1, ctypes.byref(err)) == 1
    vol = ctypes.c_void_p()
    assert lib.libfsapfs_container_get_volume_by_index(cont, 0, ctypes.byref(vol), ctypes.byref(err)) == 1
    fentry = ctypes.c_void_p()
    path_b = ("/" + TEST_FILENAME).encode()
    assert lib.libfsapfs_volume_get_file_entry_by_utf8_path(vol, path_b, len(path_b), ctypes.byref(fentry), ctypes.byref(err)) == 1
    fsize = ctypes.c_uint64()
    assert lib.libfsapfs_file_entry_get_size(fentry, ctypes.byref(fsize), ctypes.byref(err)) == 1
    buf = ctypes.create_string_buffer(fsize.value)
    nread = lib.libfsapfs_file_entry_read_buffer_at_offset(fentry, buf, fsize.value, ctypes.c_int64(0), ctypes.byref(err))
    assert nread == len(TEST_PAYLOAD) and buf.raw == TEST_PAYLOAD
    print(f"PASS libfsapfs readback /{TEST_FILENAME} ({nread} B): {buf.raw!r}")
    lib.libfsapfs_file_entry_free(ctypes.byref(fentry), ctypes.byref(err))
    lib.libfsapfs_volume_free(ctypes.byref(vol), ctypes.byref(err))
    lib.libfsapfs_container_close(cont, ctypes.byref(err))
    lib.libfsapfs_container_free(ctypes.byref(cont), ctypes.byref(err))

    hdr_path = Path("g46_apfs_test_img.h")
    lines = [
        "#ifndef G46_APFS_TEST_IMG_H",
        "#define G46_APFS_TEST_IMG_H",
        "/* Auto-generated, 20F66-matched + libfsapfs-verified 8.06 MiB GPT + APFS read-only test disk. */",
        "#include <stdint.h>",
        f"static constexpr uint32_t G46_APFS_DISK_BLK_SIZE = {BLK}U;",
        f"static constexpr uint32_t G46_APFS_DISK_BLOCKS   = {DISK_BLOCKS}U;",
        f'static constexpr char G46_APFS_VOL_UUID[] = "{str(VOL_UUID).upper()}";',
        f'static constexpr char G46_APFS_TEST_FILE[] = "{TEST_FILENAME}";',
        f"static constexpr uint32_t G46_APFS_TEST_LEN = {len(TEST_PAYLOAD)}U;",
        f'static constexpr char G46_APFS_TEST_EXPECT[] = "UniXNU G0345D iOS 16.5 APFS LIVE MOUNT VERIFIED!\\n";',
        "struct G46SparseRun { uint32_t lba; uint16_t off; uint16_t len; uint32_t data_off; };",
    ]
    blob = bytearray()
    runs = []
    for lba, blk in sorted(disk_blks.items()):
        i = 0
        while i < BLK:
            if blk[i] == 0:
                i += 1
                continue
            j = i
            while j < BLK:
                if blk[j] == 0:
                    z = j
                    while z < BLK and blk[z] == 0 and (z - j) < 16:
                        z += 1
                    if z - j >= 16:
                        break
                    j = z
                else:
                    j += 1
            runs.append((lba, i, j - i, len(blob)))
            blob.extend(blk[i:j])
            i = j
    lines.append(f"static constexpr uint32_t G46_APFS_RUN_COUNT = {len(runs)}U;")
    lines.append(f"static constexpr uint32_t G46_APFS_BLOB_SIZE = {len(blob)}U;")
    lines.append("static const G46SparseRun g46_apfs_runs[] = {")
    for r in runs:
        lines.append(f"    {{{r[0]}U, {r[1]}U, {r[2]}U, {r[3]}U}},")
    lines.append("};")
    lines.append("static const uint8_t g46_apfs_blob[] = {")
    for k in range(0, len(blob), 16):
        chunk = blob[k : k + 16]
        lines.append("    " + ", ".join(f"0x{x:02x}" for x in chunk) + ",")
    lines.append("};")
    lines.append("#endif /* G46_APFS_TEST_IMG_H */")
    hdr_path.write_text("\n".join(lines) + "\n")
    print(f"Wrote {hdr_path}: {len(runs)} sparse runs, {len(blob)} bytes total payload!")


if __name__ == "__main__":
    main()
