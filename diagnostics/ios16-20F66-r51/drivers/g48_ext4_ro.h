#ifndef G48_EXT4_RO_H
#define G48_EXT4_RO_H

/*
 * Stage B4a / R48 — Freestanding Strictly Read-Only Ext4 Extent Resolver &
 * In-RAM Synthetic GPT Wrapper for Raw 4K-Aligned APFS Containers.
 *
 * ZERO write paths. Every block read goes through caller's read-only callback
 * and is bounds-checked against the partition's 4K block count.
 * Compiles cleanly in both XNU kernel (C++17, -fno-exceptions -fno-rtti)
 * and host unit tests under -Wall -Wextra -Werror -fsanitize=address,undefined.
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

static constexpr uint32_t G48_BLK_SIZE         = 4096U;
static constexpr uint32_t G48_MAX_EXTENTS      = 2048U;
static constexpr uint32_t G48_MAX_EXTENT_DEPTH = 5U;
static constexpr uint32_t G48_GPT_PREFIX_BLKS  = 8U;   /* LBA 0 MBR, 1 PriHdr, 2..5 PriEnt(128), 6..7 pad */
static constexpr uint32_t G48_GPT_SUFFIX_BLKS  = 5U;   /* N+8..N+11 BakEnt(128), N+12 BakHdr */

/* Ext4 constants */
static constexpr uint16_t G48_EXT4_SUPER_MAGIC       = 0xEF53U;
static constexpr uint16_t G48_EXT4_EXTENT_MAGIC      = 0xF30AU;
static constexpr uint32_t G48_EXT4_ROOT_INO          = 2U;
static constexpr uint32_t G48_EXT4_INCOMPAT_META_BG  = 0x0010U;
static constexpr uint32_t G48_EXT4_INCOMPAT_64BIT    = 0x0080U;
static constexpr uint32_t G48_EXT4_EXTENTS_FL        = 0x00080000U;
static constexpr uint32_t G48_EXT4_ENCRYPT_FL        = 0x00000800U;
static constexpr uint32_t G48_EXT4_INLINE_DATA_FL    = 0x10000000U;
static constexpr uint16_t G48_S_IFMT                 = 0xF000U;
static constexpr uint16_t G48_S_IFDIR                = 0x4000U;
static constexpr uint16_t G48_S_IFREG                = 0x8000U;

/* Error codes returned by g48_ext4_resolve_apfs_file */
enum G48Ext4Status : uint32_t {
    G48_OK                 = 0U,
    G48_ERR_ARG            = 1U,
    G48_ERR_IO             = 2U,
    G48_ERR_BAD_SUPER      = 3U,
    G48_ERR_NOT_4K         = 4U,
    G48_ERR_BAD_INO        = 5U,
    G48_ERR_NOT_FOUND      = 6U,
    G48_ERR_NOT_DIR        = 7U,
    G48_ERR_NOT_REG        = 8U,
    G48_ERR_ENCRYPTED      = 9U,
    G48_ERR_INLINE_DATA    = 10U,
    G48_ERR_BAD_EXTENT     = 11U,
    G48_ERR_TOO_MANY_EXT   = 12U,
    G48_ERR_OOB_BLOCK      = 13U,
    G48_ERR_BAD_APFS_MAGIC = 14U,
    G48_ERR_UNALIGNED_SIZE = 15U,
};

typedef bool (*G48ReadBlockFn)(void *ctx, uint64_t rel_blk4k, uint8_t out_4k[G48_BLK_SIZE]);

static inline uint16_t g48_le16(const uint8_t *p, size_t off) {
    return (uint16_t)((uint16_t)p[off] | ((uint16_t)p[off + 1U] << 8));
}
static inline uint32_t g48_le32(const uint8_t *p, size_t off) {
    return (uint32_t)p[off] |
           ((uint32_t)p[off + 1U] << 8) |
           ((uint32_t)p[off + 2U] << 16) |
           ((uint32_t)p[off + 3U] << 24);
}
static inline uint64_t g48_le64(const uint8_t *p, size_t off) {
    return (uint64_t)g48_le32(p, off) | ((uint64_t)g48_le32(p, off + 4U) << 32);
}
static inline void g48_put_le16(uint8_t *p, size_t off, uint16_t v) {
    p[off + 0U] = (uint8_t)(v & 0xFFU);
    p[off + 1U] = (uint8_t)((v >> 8) & 0xFFU);
}
static inline void g48_put_le32(uint8_t *p, size_t off, uint32_t v) {
    p[off + 0U] = (uint8_t)(v & 0xFFU);
    p[off + 1U] = (uint8_t)((v >> 8) & 0xFFU);
    p[off + 2U] = (uint8_t)((v >> 16) & 0xFFU);
    p[off + 3U] = (uint8_t)((v >> 24) & 0xFFU);
}
static inline void g48_put_le64(uint8_t *p, size_t off, uint64_t v) {
    g48_put_le32(p, off, (uint32_t)(v & 0xFFFFFFFFULL));
    g48_put_le32(p, off + 4U, (uint32_t)(v >> 32));
}

/* Standard IEEE 802.3 CRC32 (matches UEFI GPT and Apple IOGUIDPartitionScheme) */
static inline uint32_t g48_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    uint32_t c = crc;
    for (size_t i = 0U; i < len; ++i) {
        c ^= (uint32_t)data[i];
        for (uint32_t b = 0U; b < 8U; ++b) {
            c = (c & 1U) ? ((c >> 1) ^ 0xEDB88320U) : (c >> 1);
        }
    }
    return c;
}
static inline uint32_t g48_crc32_zeros(uint32_t crc, size_t count) {
    uint32_t c = crc;
    for (size_t i = 0U; i < count; ++i) {
        for (uint32_t b = 0U; b < 8U; ++b) {
            c = (c & 1U) ? ((c >> 1) ^ 0xEDB88320U) : (c >> 1);
        }
    }
    return c;
}
static inline uint32_t g48_crc32(const uint8_t *data, size_t len) {
    return ~g48_crc32_update(0xFFFFFFFFU, data, len);
}

struct G48Ext4Super {
    bool     valid;
    uint32_t inodes_count;
    uint64_t blocks_count;
    uint32_t blocks_per_group;
    uint32_t inodes_per_group;
    uint32_t inode_size;
    uint32_t desc_size;
    uint32_t feature_incompat;
    uint32_t first_meta_bg;
    uint64_t part_blocks_4k;
};

struct G48Ext4Inode {
    uint32_t ino;
    uint16_t mode;
    uint32_t flags;
    uint64_t size;
    uint8_t  i_block[60];
};

struct G48ExtentEntry {
    uint64_t logical_blk; /* 4K block offset within the file */
    uint64_t phys_blk;    /* 4K block offset within the ext4 partition */
    uint32_t len_blks;    /* number of contiguous 4K blocks */
    uint32_t _reserved;
};

/* Synthetic GPT descriptor (no large buffers; generates LBA 0/1/2/bak on the fly) */
struct G48SynthGpt {
    uint64_t img_blocks;       /* N: APFS container blocks (4K each) */
    uint64_t total_blocks;     /* N + 13 */
    uint64_t first_usable;     /* 8 */
    uint64_t last_usable;      /* N + 7 */
    uint64_t bak_entries_lba;  /* N + 8 */
    uint64_t bak_hdr_lba;      /* N + 12 */
    uint8_t  disk_guid[16];
    uint8_t  part_guid[16];
    char     part_name[24];
    uint32_t entries_crc32;
    uint32_t pri_hdr_crc32;
    uint32_t bak_hdr_crc32;
};

struct G48ExtentMap {
    bool           valid;
    uint8_t        lun;
    uint32_t       status;
    uint32_t       inode_num;
    uint32_t       raw_leaf_extents;
    uint32_t       extent_count;
    uint64_t       part_first_lba;  /* LUN LBA of ext4 partition start */
    uint64_t       part_blocks_4k;
    uint64_t       file_bytes;
    uint64_t       apfs_blocks;
    uint8_t        nx_uuid[16];     /* APFS container UUID from NXSB */
    G48SynthGpt    gpt;
    G48ExtentEntry extents[G48_MAX_EXTENTS];
};

struct G48TranslateResult {
    bool     is_hole;
    uint64_t phys_lba; /* absolute LUN0 4K LBA when !is_hole */
    uint64_t run_blks; /* contiguous blocks available from this query */
};

/* Caller-supplied scratch workspace (keeps kernel stack usage tiny) */
struct G48Ext4Scratch {
    uint8_t blk[G48_BLK_SIZE];
    uint8_t depth_blk[G48_MAX_EXTENT_DEPTH + 1U][G48_BLK_SIZE];
};

static inline G48Ext4Status g48_ext4_parse_super(G48ReadBlockFn read_fn, void *ctx,
                                                 uint64_t part_blocks_4k,
                                                 uint8_t blk0[G48_BLK_SIZE],
                                                 G48Ext4Super *out) {
    if (!read_fn || !out || part_blocks_4k < 16ULL) return G48_ERR_ARG;
    memset(out, 0, sizeof(*out));
    if (!read_fn(ctx, 0ULL, blk0)) return G48_ERR_IO;

    const uint8_t *sb = blk0 + 1024U;
    if (g48_le16(sb, 0x38U) != G48_EXT4_SUPER_MAGIC) return G48_ERR_BAD_SUPER;

    uint32_t log_bsz = g48_le32(sb, 0x18U);
    uint32_t first_data = g48_le32(sb, 0x14U);
    if (log_bsz != 2U || first_data != 0U) return G48_ERR_NOT_4K;

    uint32_t incompat = g48_le32(sb, 0x60U);
    uint64_t blocks_cnt = (uint64_t)g48_le32(sb, 0x04U);
    if ((incompat & G48_EXT4_INCOMPAT_64BIT) != 0U) {
        blocks_cnt |= ((uint64_t)g48_le32(sb, 0x150U) << 32);
    }
    uint32_t inodes_cnt = g48_le32(sb, 0x00U);
    uint32_t bpg = g48_le32(sb, 0x20U);
    uint32_t ipg = g48_le32(sb, 0x28U);
    uint32_t rev = g48_le32(sb, 0x4CU);
    uint32_t isz = (rev == 0U) ? 128U : (uint32_t)g48_le16(sb, 0x58U);
    uint32_t dsz = 32U;
    if ((incompat & G48_EXT4_INCOMPAT_64BIT) != 0U) {
        uint16_t raw_dsz = g48_le16(sb, 0xFEU);
        if (raw_dsz >= 64U && raw_dsz <= 1024U && (raw_dsz & (raw_dsz - 1U)) == 0U) {
            dsz = (uint32_t)raw_dsz;
        }
    }
    if (inodes_cnt == 0U || bpg == 0U || ipg == 0U ||
        isz < 128U || isz > G48_BLK_SIZE || (isz & (isz - 1U)) != 0U ||
        blocks_cnt == 0ULL || blocks_cnt > part_blocks_4k) {
        return G48_ERR_BAD_SUPER;
    }

    out->valid            = true;
    out->inodes_count     = inodes_cnt;
    out->blocks_count     = blocks_cnt;
    out->blocks_per_group = bpg;
    out->inodes_per_group = ipg;
    out->inode_size       = isz;
    out->desc_size        = dsz;
    out->feature_incompat = incompat;
    out->first_meta_bg    = g48_le32(sb, 0x104U);
    out->part_blocks_4k   = part_blocks_4k;
    return G48_OK;
}

static inline G48Ext4Status g48_ext4_read_inode(G48ReadBlockFn read_fn, void *ctx,
                                                const G48Ext4Super *sb,
                                                uint32_t ino,
                                                uint8_t blk_buf[G48_BLK_SIZE],
                                                G48Ext4Inode *out) {
    if (!sb || !sb->valid || !out) return G48_ERR_ARG;
    if (ino == 0U || ino > sb->inodes_count) return G48_ERR_BAD_INO;

    uint32_t group = (ino - 1U) / sb->inodes_per_group;
    uint32_t index = (ino - 1U) % sb->inodes_per_group;
    uint32_t desc_per_blk = G48_BLK_SIZE / sb->desc_size;
    uint32_t gdt_blk_idx = group / desc_per_blk;
    uint32_t gdt_off = (group % desc_per_blk) * sb->desc_size;

    uint64_t gdt_phys_blk = 1ULL + (uint64_t)gdt_blk_idx;
    if ((sb->feature_incompat & G48_EXT4_INCOMPAT_META_BG) != 0U &&
        gdt_blk_idx >= sb->first_meta_bg) {
        uint64_t meta_group_first = (uint64_t)gdt_blk_idx * (uint64_t)desc_per_blk;
        gdt_phys_blk = meta_group_first * (uint64_t)sb->blocks_per_group + 1ULL;
    }
    if (gdt_phys_blk >= sb->part_blocks_4k) return G48_ERR_OOB_BLOCK;
    if (!read_fn(ctx, gdt_phys_blk, blk_buf)) return G48_ERR_IO;

    const uint8_t *gd = blk_buf + gdt_off;
    uint64_t inode_table_blk = (uint64_t)g48_le32(gd, 0x08U);
    if ((sb->feature_incompat & G48_EXT4_INCOMPAT_64BIT) != 0U && sb->desc_size >= 64U) {
        inode_table_blk |= ((uint64_t)g48_le32(gd, 0x28U) << 32);
    }

    uint64_t ino_byte_off = (uint64_t)index * (uint64_t)sb->inode_size;
    uint64_t ino_blk = inode_table_blk + (ino_byte_off / G48_BLK_SIZE);
    uint32_t ino_off = (uint32_t)(ino_byte_off % G48_BLK_SIZE);
    if (ino_blk >= sb->part_blocks_4k || ino_off + 128U > G48_BLK_SIZE) return G48_ERR_OOB_BLOCK;
    if (!read_fn(ctx, ino_blk, blk_buf)) return G48_ERR_IO;

    const uint8_t *raw = blk_buf + ino_off;
    memset(out, 0, sizeof(*out));
    out->ino   = ino;
    out->mode  = g48_le16(raw, 0x00U);
    out->flags = g48_le32(raw, 0x20U);
    out->size  = (uint64_t)g48_le32(raw, 0x04U);
    if ((out->mode & G48_S_IFMT) == G48_S_IFREG) {
        out->size |= ((uint64_t)g48_le32(raw, 0x6CU) << 32);
    }
    memcpy(out->i_block, raw + 0x28U, 60U);
    return G48_OK;
}

static inline G48Ext4Status g48_ext4_append_extent(G48ExtentEntry *arr, uint32_t max_entries,
                                                   uint32_t *count, uint32_t *raw_leaves,
                                                   uint64_t logical_blk, uint64_t phys_blk,
                                                   uint32_t len_blks, uint64_t part_blocks_4k) {
    if (len_blks == 0U) return G48_OK;
    if (phys_blk >= part_blocks_4k || (uint64_t)len_blks > part_blocks_4k - phys_blk) {
        return G48_ERR_OOB_BLOCK;
    }
    if (raw_leaves) (*raw_leaves)++;
    if (*count > 0U) {
        G48ExtentEntry &prev = arr[*count - 1U];
        if (logical_blk < prev.logical_blk + (uint64_t)prev.len_blks) {
            return G48_ERR_BAD_EXTENT; /* non-monotonic / overlapping extent */
        }
        if (logical_blk == prev.logical_blk + (uint64_t)prev.len_blks &&
            phys_blk == prev.phys_blk + (uint64_t)prev.len_blks &&
            (uint64_t)prev.len_blks + (uint64_t)len_blks <= 0xFFFFFFFFULL) {
            prev.len_blks += len_blks;
            return G48_OK;
        }
    }
    if (*count >= max_entries) return G48_ERR_TOO_MANY_EXT;
    arr[*count].logical_blk = logical_blk;
    arr[*count].phys_blk    = phys_blk;
    arr[*count].len_blks    = len_blks;
    arr[*count]._reserved   = 0U;
    (*count)++;
    return G48_OK;
}

static inline G48Ext4Status g48_ext4_walk_extent_node(G48ReadBlockFn read_fn, void *ctx,
                                                      const G48Ext4Super *sb,
                                                      const uint8_t *node_bytes,
                                                      size_t node_cap,
                                                      int expected_depth,
                                                      G48Ext4Scratch *scratch,
                                                      G48ExtentEntry *arr,
                                                      uint32_t max_entries,
                                                      uint32_t *count,
                                                      uint32_t *raw_leaves) {
    if (node_cap < 12U) return G48_ERR_BAD_EXTENT;
    uint16_t magic   = g48_le16(node_bytes, 0U);
    uint16_t entries = g48_le16(node_bytes, 2U);
    uint16_t eh_max  = g48_le16(node_bytes, 4U);
    uint16_t depth   = g48_le16(node_bytes, 6U);
    if (magic != G48_EXT4_EXTENT_MAGIC || depth > G48_MAX_EXTENT_DEPTH || entries > eh_max) {
        return G48_ERR_BAD_EXTENT;
    }
    if (expected_depth >= 0 && (int)depth != expected_depth) {
        return G48_ERR_BAD_EXTENT;
    }
    if ((size_t)12U + (size_t)entries * 12U > node_cap) {
        return G48_ERR_BAD_EXTENT;
    }

    if (depth == 0U) {
        for (uint16_t i = 0U; i < entries; ++i) {
            const uint8_t *ee = node_bytes + 12U + (size_t)i * 12U;
            uint32_t ee_block    = g48_le32(ee, 0U);
            uint16_t ee_len_raw  = g48_le16(ee, 4U);
            uint16_t ee_start_hi = g48_le16(ee, 6U);
            uint32_t ee_start_lo = g48_le32(ee, 8U);
            if (ee_len_raw == 0U) continue;
            if (ee_len_raw > 32768U) {
                /* Unwritten/preallocated extent reads as zeros per ext4 spec; treat as hole. */
                continue;
            }
            uint64_t phys_blk = ((uint64_t)ee_start_hi << 32) | (uint64_t)ee_start_lo;
            G48Ext4Status st = g48_ext4_append_extent(arr, max_entries, count, raw_leaves,
                                                      (uint64_t)ee_block, phys_blk,
                                                      (uint32_t)ee_len_raw, sb->part_blocks_4k);
            if (st != G48_OK) return st;
        }
        return G48_OK;
    }

    /* Internal index node: descend into each leaf/index block */
    uint8_t *child_buf = scratch->depth_blk[depth - 1U];
    for (uint16_t i = 0U; i < entries; ++i) {
        const uint8_t *ei = node_bytes + 12U + (size_t)i * 12U;
        uint32_t ei_leaf_lo = g48_le32(ei, 4U);
        uint16_t ei_leaf_hi = g48_le16(ei, 8U);
        uint64_t leaf_blk   = ((uint64_t)ei_leaf_hi << 32) | (uint64_t)ei_leaf_lo;
        if (leaf_blk >= sb->part_blocks_4k) return G48_ERR_OOB_BLOCK;
        if (!read_fn(ctx, leaf_blk, child_buf)) return G48_ERR_IO;
        G48Ext4Status st = g48_ext4_walk_extent_node(read_fn, ctx, sb, child_buf, G48_BLK_SIZE,
                                                     (int)depth - 1, scratch, arr, max_entries,
                                                     count, raw_leaves);
        if (st != G48_OK) return st;
    }
    return G48_OK;
}

static inline G48Ext4Status g48_ext4_collect_inode_extents(G48ReadBlockFn read_fn, void *ctx,
                                                           const G48Ext4Super *sb,
                                                           const G48Ext4Inode *inode,
                                                           G48Ext4Scratch *scratch,
                                                           G48ExtentEntry *arr,
                                                           uint32_t max_entries,
                                                           uint32_t *count,
                                                           uint32_t *raw_leaves) {
    *count = 0U;
    if (raw_leaves) *raw_leaves = 0U;
    if ((inode->flags & G48_EXT4_ENCRYPT_FL) != 0U) return G48_ERR_ENCRYPTED;
    if ((inode->flags & G48_EXT4_INLINE_DATA_FL) != 0U) return G48_ERR_INLINE_DATA;

    if ((inode->flags & G48_EXT4_EXTENTS_FL) != 0U) {
        return g48_ext4_walk_extent_node(read_fn, ctx, sb, inode->i_block, 60U, -1,
                                         scratch, arr, max_entries, count, raw_leaves);
    }

    /* Legacy direct block fallback (only needed for tiny non-extent directories) */
    for (uint32_t i = 0U; i < 12U; ++i) {
        uint32_t pblk = g48_le32(inode->i_block, (size_t)i * 4U);
        if (pblk == 0U) continue;
        G48Ext4Status st = g48_ext4_append_extent(arr, max_entries, count, raw_leaves,
                                                  (uint64_t)i, (uint64_t)pblk, 1U,
                                                  sb->part_blocks_4k);
        if (st != G48_OK) return st;
    }
    return G48_OK;
}

static inline G48Ext4Status g48_ext4_lookup_in_dir(G48ReadBlockFn read_fn, void *ctx,
                                                   const G48Ext4Super *sb,
                                                   const G48Ext4Inode *dir_ino,
                                                   const char *name, size_t name_len,
                                                   G48Ext4Scratch *scratch,
                                                   uint32_t *out_child_ino) {
    if ((dir_ino->mode & G48_S_IFMT) != G48_S_IFDIR) return G48_ERR_NOT_DIR;
    if (name_len == 0U || name_len > 255U) return G48_ERR_ARG;

    G48ExtentEntry dir_exts[64];
    uint32_t dir_ext_cnt = 0U;
    G48Ext4Status st = g48_ext4_collect_inode_extents(read_fn, ctx, sb, dir_ino, scratch,
                                                      dir_exts, 64U, &dir_ext_cnt, nullptr);
    if (st != G48_OK) return st;

    uint64_t dir_blks = (dir_ino->size + G48_BLK_SIZE - 1ULL) / G48_BLK_SIZE;
    for (uint32_t e = 0U; e < dir_ext_cnt; ++e) {
        for (uint32_t b = 0U; b < dir_exts[e].len_blks; ++b) {
            if (dir_exts[e].logical_blk + b >= dir_blks) break;
            uint64_t pblk = dir_exts[e].phys_blk + b;
            if (!read_fn(ctx, pblk, scratch->blk)) return G48_ERR_IO;

            uint32_t pos = 0U;
            while (pos + 8U <= G48_BLK_SIZE) {
                uint32_t entry_ino = g48_le32(scratch->blk, pos + 0U);
                uint16_t rec_len   = g48_le16(scratch->blk, pos + 4U);
                uint8_t  nlen      = scratch->blk[pos + 6U];
                if (rec_len < 8U || (rec_len & 3U) != 0U || pos + rec_len > G48_BLK_SIZE) {
                    break;
                }
                if (entry_ino != 0U && nlen == name_len &&
                    pos + 8U + nlen <= G48_BLK_SIZE &&
                    memcmp(scratch->blk + pos + 8U, name, name_len) == 0) {
                    *out_child_ino = entry_ino;
                    return G48_OK;
                }
                pos += rec_len;
            }
        }
    }
    return G48_ERR_NOT_FOUND;
}

static inline G48Ext4Status g48_ext4_lookup_path(G48ReadBlockFn read_fn, void *ctx,
                                                 const G48Ext4Super *sb,
                                                 const char *path,
                                                 G48Ext4Scratch *scratch,
                                                 G48Ext4Inode *out_inode) {
    if (!path || !out_inode) return G48_ERR_ARG;
    G48Ext4Inode cur = {};
    G48Ext4Status st = g48_ext4_read_inode(read_fn, ctx, sb, G48_EXT4_ROOT_INO, scratch->blk, &cur);
    if (st != G48_OK) return st;

    const char *p = path;
    while (*p == '/') ++p;
    if (*p == '\0') {
        *out_inode = cur;
        return G48_OK;
    }

    while (*p != '\0') {
        const char *seg = p;
        while (*p != '\0' && *p != '/') ++p;
        size_t slen = (size_t)(p - seg);
        while (*p == '/') ++p;
        if (slen == 0U) continue;

        uint32_t next_ino = 0U;
        st = g48_ext4_lookup_in_dir(read_fn, ctx, sb, &cur, seg, slen, scratch, &next_ino);
        if (st != G48_OK) return st;
        st = g48_ext4_read_inode(read_fn, ctx, sb, next_ino, scratch->blk, &cur);
        if (st != G48_OK) return st;
    }
    *out_inode = cur;
    return G48_OK;
}

/* ---- In-RAM Synthetic GPT Builder & On-the-Fly Sector Generator ---- */

static inline void g48_synth_gpt_build_entry0(const G48SynthGpt *g, uint8_t ent[128]) {
    memset(ent, 0, 128U);
    /* Apple APFS Partition Type GUID: 7C3457EF-0000-11AA-AA11-00306543ECAC (mixed-endian GPT wire order) */
    static const uint8_t kApfsTypeGuid[16] = {
        0xEF, 0x57, 0x34, 0x7C, 0x00, 0x00, 0xAA, 0x11,
        0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC
    };
    memcpy(ent + 0U, kApfsTypeGuid, 16U);
    memcpy(ent + 16U, g->part_guid, 16U);
    g48_put_le64(ent, 32U, g->first_usable);
    g48_put_le64(ent, 40U, g->last_usable);
    g48_put_le64(ent, 48U, 0ULL); /* attributes */
    for (size_t i = 0U; i < 23U && g->part_name[i] != '\0'; ++i) {
        ent[56U + i * 2U] = (uint8_t)g->part_name[i];
    }
}

static inline void g48_synth_gpt_build_hdr(const G48SynthGpt *g, bool backup, uint8_t hdr[92]) {
    memset(hdr, 0, 92U);
    memcpy(hdr + 0U, "EFI PART", 8U);
    g48_put_le32(hdr, 8U,  0x00010000U); /* revision 1.0 */
    g48_put_le32(hdr, 12U, 92U);         /* header size */
    g48_put_le32(hdr, 16U, 0U);          /* header CRC32 placeholder */
    g48_put_le32(hdr, 20U, 0U);          /* reserved */
    g48_put_le64(hdr, 24U, backup ? g->bak_hdr_lba : 1ULL);
    g48_put_le64(hdr, 32U, backup ? 1ULL : g->bak_hdr_lba);
    g48_put_le64(hdr, 40U, g->first_usable);
    g48_put_le64(hdr, 48U, g->last_usable);
    memcpy(hdr + 56U, g->disk_guid, 16U);
    g48_put_le64(hdr, 72U, backup ? g->bak_entries_lba : 2ULL);
    g48_put_le32(hdr, 80U, 128U);        /* number of partition entries */
    g48_put_le32(hdr, 84U, 128U);        /* size of partition entry */
    g48_put_le32(hdr, 88U, g->entries_crc32);
    uint32_t crc = g48_crc32(hdr, 92U);
    g48_put_le32(hdr, 16U, crc);
}

static inline void g48_synth_gpt_init(G48SynthGpt *g, uint64_t img_blocks,
                                      const uint8_t nx_uuid[16], const char *part_name) {
    memset(g, 0, sizeof(*g));
    g->img_blocks      = img_blocks;
    g->first_usable    = (uint64_t)G48_GPT_PREFIX_BLKS;
    g->last_usable     = g->first_usable + img_blocks - 1ULL;
    g->bak_entries_lba = g->last_usable + 1ULL;
    g->bak_hdr_lba     = g->bak_entries_lba + 4ULL;
    g->total_blocks    = g->bak_hdr_lba + 1ULL;

    /* Derive deterministic distinct Disk GUID and Partition GUID from APFS nx_uuid */
    memcpy(g->disk_guid, nx_uuid, 16U);
    g->disk_guid[0] ^= 0xD1U;
    g->disk_guid[15] ^= 0x01U;
    memcpy(g->part_guid, nx_uuid, 16U);
    g->part_guid[0] ^= 0xA5U;
    g->part_guid[15] ^= 0x02U;

    size_t n = 0U;
    if (part_name) {
        while (n < sizeof(g->part_name) - 1U && part_name[n] != '\0') {
            g->part_name[n] = part_name[n];
            n++;
        }
    }
    g->part_name[n] = '\0';

    /* Compute CRC32 over 128 * 128 = 16384 bytes (entry 0 + 16256 zero bytes) */
    uint8_t ent0[128];
    g48_synth_gpt_build_entry0(g, ent0);
    uint32_t c = g48_crc32_update(0xFFFFFFFFU, ent0, 128U);
    c = g48_crc32_zeros(c, 127U * 128U);
    g->entries_crc32 = ~c;

    uint8_t hdr[92];
    g48_synth_gpt_build_hdr(g, false, hdr);
    g->pri_hdr_crc32 = g48_le32(hdr, 16U);
    g48_synth_gpt_build_hdr(g, true, hdr);
    g->bak_hdr_crc32 = g48_le32(hdr, 16U);
}

static inline void g48_synth_gpt_render_lba(const G48SynthGpt *g, uint64_t lba,
                                            uint8_t out_4k[G48_BLK_SIZE]) {
    memset(out_4k, 0, G48_BLK_SIZE);
    if (lba == 0ULL) {
        /* Protective MBR matching silicon-verified R46 layout */
        uint8_t *pe = out_4k + 446U;
        pe[0] = 0x00U;
        pe[1] = 0x00U; pe[2] = 0x02U; pe[3] = 0x00U; /* CHS start */
        pe[4] = 0xEEU;                               /* GPT Protective */
        pe[5] = 0xFFU; pe[6] = 0xFFU; pe[7] = 0xFFU; /* CHS end */
        g48_put_le32(pe, 8U, 1U);                    /* LBA start = 1 */
        uint64_t sz = (g->total_blocks > 1ULL) ? (g->total_blocks - 1ULL) : 1ULL;
        g48_put_le32(pe, 12U, (sz > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (uint32_t)sz);
        out_4k[510U] = 0x55U;
        out_4k[511U] = 0xAAU;
    } else if (lba == 1ULL) {
        g48_synth_gpt_build_hdr(g, false, out_4k);
    } else if (lba == 2ULL || lba == g->bak_entries_lba) {
        g48_synth_gpt_build_entry0(g, out_4k);
    } else if (lba == g->bak_hdr_lba) {
        g48_synth_gpt_build_hdr(g, true, out_4k);
    }
}

/* ---- Extent Map Binary Search Translation ---- */

static inline G48TranslateResult g48_extent_map_translate(const G48ExtentMap *map,
                                                          uint64_t img_blk,
                                                          uint64_t want_blks) {
    G48TranslateResult r = { true, 0ULL, want_blks };
    if (!map || !map->valid || want_blks == 0ULL || img_blk >= map->apfs_blocks) {
        r.run_blks = 0ULL;
        return r;
    }
    if (want_blks > map->apfs_blocks - img_blk) {
        want_blks = map->apfs_blocks - img_blk;
        r.run_blks = want_blks;
    }

    uint32_t lo = 0U, hi = map->extent_count;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        const G48ExtentEntry &e = map->extents[mid];
        uint64_t e_end = e.logical_blk + (uint64_t)e.len_blks;
        if (img_blk < e.logical_blk) {
            hi = mid;
        } else if (img_blk >= e_end) {
            lo = mid + 1U;
        } else {
            uint64_t off = img_blk - e.logical_blk;
            uint64_t avail = e_end - img_blk;
            r.is_hole  = false;
            r.phys_lba = map->part_first_lba + e.phys_blk + off;
            r.run_blks = (want_blks < avail) ? want_blks : avail;
            return r;
        }
    }

    /* Sparse hole up to next extent (or end of APFS image) */
    uint64_t next_start = (lo < map->extent_count) ? map->extents[lo].logical_blk : map->apfs_blocks;
    uint64_t hole_avail = (next_start > img_blk) ? (next_start - img_blk) : 0ULL;
    r.is_hole  = true;
    r.phys_lba = 0ULL;
    r.run_blks = (want_blks < hole_avail) ? want_blks : hole_avail;
    return r;
}

/* ---- Top-Level Resolver: Ext4 Path -> Verified APFS G48ExtentMap ---- */

static inline G48Ext4Status g48_ext4_resolve_apfs_file(G48ReadBlockFn read_fn, void *ctx,
                                                       uint8_t lun,
                                                       uint64_t part_first_lba,
                                                       uint64_t part_blocks_4k,
                                                       const char *rel_path,
                                                       const char *part_name,
                                                       G48Ext4Scratch *scratch,
                                                       G48ExtentMap *out_map) {
    if (!read_fn || !rel_path || !scratch || !out_map) return G48_ERR_ARG;
    memset(out_map, 0, sizeof(*out_map));
    out_map->lun            = lun;
    out_map->part_first_lba = part_first_lba;
    out_map->part_blocks_4k = part_blocks_4k;

    G48Ext4Super sb = {};
    G48Ext4Status st = g48_ext4_parse_super(read_fn, ctx, part_blocks_4k, scratch->blk, &sb);
    if (st != G48_OK) { out_map->status = (uint32_t)st; return st; }

    G48Ext4Inode fino = {};
    st = g48_ext4_lookup_path(read_fn, ctx, &sb, rel_path, scratch, &fino);
    if (st != G48_OK) { out_map->status = (uint32_t)st; return st; }
    if ((fino.mode & G48_S_IFMT) != G48_S_IFREG) {
        out_map->status = (uint32_t)G48_ERR_NOT_REG;
        return G48_ERR_NOT_REG;
    }
    if (fino.size < (uint64_t)G48_BLK_SIZE * 64ULL || (fino.size % G48_BLK_SIZE) != 0ULL) {
        out_map->status = (uint32_t)G48_ERR_UNALIGNED_SIZE;
        return G48_ERR_UNALIGNED_SIZE;
    }

    st = g48_ext4_collect_inode_extents(read_fn, ctx, &sb, &fino, scratch,
                                        out_map->extents, G48_MAX_EXTENTS,
                                        &out_map->extent_count, &out_map->raw_leaf_extents);
    if (st != G48_OK) { out_map->status = (uint32_t)st; return st; }

    out_map->inode_num  = fino.ino;
    out_map->file_bytes = fino.size;
    out_map->apfs_blocks = fino.size / G48_BLK_SIZE;
    out_map->valid = true;

    /* Read logical block 0 and verify APFS container superblock ('NXSB', 4096B blocks) */
    G48TranslateResult b0 = g48_extent_map_translate(out_map, 0ULL, 1ULL);
    if (b0.is_hole || b0.run_blks == 0ULL) {
        out_map->valid = false;
        out_map->status = (uint32_t)G48_ERR_BAD_APFS_MAGIC;
        return G48_ERR_BAD_APFS_MAGIC;
    }
    if (!read_fn(ctx, b0.phys_lba - part_first_lba, scratch->blk)) {
        out_map->valid = false;
        out_map->status = (uint32_t)G48_ERR_IO;
        return G48_ERR_IO;
    }
    if (memcmp(scratch->blk + 32U, "NXSB", 4U) != 0) {
        out_map->valid = false;
        out_map->status = (uint32_t)G48_ERR_BAD_APFS_MAGIC;
        return G48_ERR_BAD_APFS_MAGIC;
    }
    uint32_t nx_bsz = g48_le32(scratch->blk, 36U);
    uint64_t nx_cnt = g48_le64(scratch->blk, 40U);
    if (nx_bsz != G48_BLK_SIZE || nx_cnt == 0ULL || nx_cnt > out_map->apfs_blocks) {
        out_map->valid = false;
        out_map->status = (uint32_t)G48_ERR_BAD_APFS_MAGIC;
        return G48_ERR_BAD_APFS_MAGIC;
    }
    out_map->apfs_blocks = nx_cnt;
    memcpy(out_map->nx_uuid, scratch->blk + 72U, 16U);

    g48_synth_gpt_init(&out_map->gpt, out_map->apfs_blocks, out_map->nx_uuid,
                       part_name ? part_name : "UniXNU APFS");
    out_map->status = (uint32_t)G48_OK;
    return G48_OK;
}

#endif /* G48_EXT4_RO_H */
