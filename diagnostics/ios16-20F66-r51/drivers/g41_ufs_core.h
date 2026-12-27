#ifndef G41_UFS_CORE_H
#define G41_UFS_CORE_H

/*
 * Stage B1 / R41 — Pure Freestanding MSM8996 UFS 2.0 (UFSHCI v1.1) Core Logic
 * STRICTLY READ-ONLY BY CONSTRUCTION:
 *   - No SCSI write/erase/format/unmap opcodes exist anywhere in this module.
 *   - Explicit runtime opcode allowlist + DD != 1 (never Host->Device) check.
 *   - Dual-target: compiles identically under host g++ (ASan/UBSan tests) and
 *     arm64 XNU kernel clang++ (-Weverything -fno-vectorize -fno-slp-vectorize).
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* ---- MSM8996 UFSHCI v1.1 Hardware Constants (verified on G0345D silicon in r39) ---- */
static constexpr uint64_t G41_UFS_MMIO_PHYS     = 0x00624000ULL;
static constexpr uint64_t G41_UFS_MMIO_SIZE     = 0x00002500ULL;

static constexpr uint32_t G41_REG_CAP           = 0x00U;
static constexpr uint32_t G41_REG_VER           = 0x08U;
static constexpr uint32_t G41_REG_HCPID         = 0x10U;
static constexpr uint32_t G41_REG_HCMID         = 0x14U;
static constexpr uint32_t G41_REG_AHIT          = 0x18U;
static constexpr uint32_t G41_REG_IS            = 0x20U;
static constexpr uint32_t G41_REG_IE            = 0x24U;
static constexpr uint32_t G41_REG_HCS           = 0x30U;
static constexpr uint32_t G41_REG_HCE           = 0x34U;
static constexpr uint32_t G41_REG_UECPA         = 0x38U;
static constexpr uint32_t G41_REG_UECDL         = 0x3CU;
static constexpr uint32_t G41_REG_UECN          = 0x40U;
static constexpr uint32_t G41_REG_UECT          = 0x44U;
static constexpr uint32_t G41_REG_UECDME        = 0x48U;
static constexpr uint32_t G41_REG_UTRLBA        = 0x50U;
static constexpr uint32_t G41_REG_UTRLBAU       = 0x54U;
static constexpr uint32_t G41_REG_UTRLDBR       = 0x58U;
static constexpr uint32_t G41_REG_UTRLCLR       = 0x5CU;
static constexpr uint32_t G41_REG_UTRLRSR       = 0x60U;
static constexpr uint32_t G41_REG_UTMRLBA       = 0x70U;
static constexpr uint32_t G41_REG_UTMRLBAU      = 0x74U;
static constexpr uint32_t G41_REG_UTMRLDBR      = 0x78U;
static constexpr uint32_t G41_REG_UTMRLRSR      = 0x80U;
static constexpr uint32_t G41_REG_UICCMD        = 0x90U;
static constexpr uint32_t G41_REG_UICCMDARG1    = 0x94U;
static constexpr uint32_t G41_REG_UICCMDARG2    = 0x98U;
static constexpr uint32_t G41_REG_UICCMDARG3    = 0x9CU;
static constexpr uint32_t G41_REG_SYS1CLK_1US   = 0xC0U;
static constexpr uint32_t G41_REG_CFG1          = 0xDCU;
static constexpr uint32_t G41_REG_CFG2          = 0xE0U;
static constexpr uint32_t G41_REG_HWVER         = 0x100U;

/* Strictly READ-ONLY UIC DME_GET command & UniPro PA MIB attributes (verified vs MSM8996 unipro.h) */
static constexpr uint32_t G41_UIC_DME_GET       = 0x01U; /* NEVER DME_SET! */
static constexpr uint32_t G41_HCS_UCRDY         = (1U << 3);
static constexpr uint32_t G41_IS_UCCS           = (1U << 10);
static constexpr uint32_t G41_MIB_PA_ACTIVE_TX  = 0x1560U;
static constexpr uint32_t G41_MIB_PA_TXGEAR     = 0x1568U;
static constexpr uint32_t G41_MIB_PA_HSSERIES   = 0x156AU;
static constexpr uint32_t G41_MIB_PA_PWRMODE    = 0x1571U;
static constexpr uint32_t G41_MIB_PA_ACTIVE_RX  = 0x1580U;
static constexpr uint32_t G41_MIB_PA_RXGEAR     = 0x1583U;

/* Multi-slot queue & per-slot UCD/PRDT layout */
static constexpr uint32_t G41_UFS_MAX_SLOTS      = 16U;      /* 16 concurrent slots in one 4 KiB WC UTRL page */
static constexpr uint32_t G41_UFS_UTRD_BYTES     = 32U;      /* 8 x uint32_t per UTRD */
static constexpr uint32_t G41_UFS_UCD_STRIDE     = 4096U;    /* 1 page per slot: 512 CMD + 512 RSP + 3072 PRDT */
static constexpr uint32_t G41_UFS_RSP_OFFSET     = 512U;
static constexpr uint32_t G41_UFS_PRDT_OFFSET    = 1024U;
static constexpr uint32_t G41_UFS_MAX_PRDT       = 192U;     /* (4096 - 1024) / 16 = 192 entries */
static constexpr uint32_t G41_UFS_PRDT_MAX_SEG   = 262144U;  /* UFSHCI 18-bit Data Byte Count max = 256 KiB */
static constexpr uint32_t G41_UFS_MAX_XFER_BYTES = 524288U;  /* 512 KiB per zero-copy READ command */
static constexpr uint32_t G41_UFS_BOUNCE_BYTES   = 65536U;   /* 64 KiB per-slot bounce fallback */
static constexpr uint32_t G41_UFS_MAX_LUNS       = 6U;

/* Allowed STRICTLY READ-ONLY SCSI opcodes */
static constexpr uint8_t  G41_SCSI_TEST_UNIT_READY = 0x00U;
static constexpr uint8_t  G41_SCSI_INQUIRY         = 0x12U;
static constexpr uint8_t  G41_SCSI_READ_CAP_10     = 0x25U;
static constexpr uint8_t  G41_SCSI_READ_10         = 0x28U;
static constexpr uint8_t  G41_SCSI_READ_16         = 0x88U;
static constexpr uint8_t  G41_SCSI_SERVICE_ACT_IN  = 0x9EU;  /* READ CAPACITY(16), SA=0x10 */

struct G41PrdtEntry {
    uint32_t base_lo;
    uint32_t base_hi;
    uint32_t reserved;
    uint32_t size_minus_1;
};

struct G41UfsLunInfo {
    bool     present;
    uint8_t  lun;
    uint32_t block_size;
    uint64_t num_blocks;     /* last_lba + 1 */
    char     vendor[12];
    char     product[20];
    char     revision[8];
};

struct G41GptPartInfo {
    bool     valid;
    uint64_t first_lba;
    uint64_t last_lba;
    uint32_t size_mib;
    char     name[36];
};

enum G41FsKind : uint32_t {
    G41_FS_UNKNOWN = 0U,
    G41_FS_EXT4    = 1U,
    G41_FS_F2FS    = 2U,
    G41_FS_APFS    = 3U,
    G41_FS_ZEROED  = 4U
};

struct G41FsInfo {
    uint32_t kind;
    uint32_t magic;
    uint32_t block_size;
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint32_t total_mib;
    uint32_t free_mib;
    uint32_t feature_incompat;
    bool     has_fbe_encrypt;
    bool     has_fde_footer;
    char     label[20];
};

static inline uint16_t g41_le16(const uint8_t *b, size_t off) {
    return (uint16_t)((uint16_t)b[off] | ((uint16_t)b[off + 1U] << 8));
}
static inline uint32_t g41_le32(const uint8_t *b, size_t off) {
    return (uint32_t)b[off] | ((uint32_t)b[off + 1U] << 8) |
           ((uint32_t)b[off + 2U] << 16) | ((uint32_t)b[off + 3U] << 24);
}
static inline uint64_t g41_le64(const uint8_t *b, size_t off) {
    return (uint64_t)g41_le32(b, off) | ((uint64_t)g41_le32(b, off + 4U) << 32);
}
static inline uint32_t g41_be32(const uint8_t *b, size_t off) {
    return ((uint32_t)b[off] << 24) | ((uint32_t)b[off + 1U] << 16) |
           ((uint32_t)b[off + 2U] << 8) | (uint32_t)b[off + 3U];
}
static inline uint64_t g41_be64(const uint8_t *b, size_t off) {
    return ((uint64_t)g41_be32(b, off) << 32) | (uint64_t)g41_be32(b, off + 4U);
}

/* Explicit runtime read-only SCSI CDB validator: rejects ANY write/erase/format/sync opcode. */
static inline bool g41_ufs_cdb_allowed_ro(const uint8_t *cdb, uint32_t cdb_len) {
    if (!cdb || cdb_len < 6U || cdb_len > 16U) return false;
    switch (cdb[0]) {
    case G41_SCSI_TEST_UNIT_READY: return cdb_len == 6U;
    case G41_SCSI_INQUIRY:         return cdb_len == 6U;
    case G41_SCSI_READ_CAP_10:     return cdb_len == 10U;
    case G41_SCSI_READ_10:         return cdb_len == 10U;
    case G41_SCSI_READ_16:         return cdb_len == 16U;
    case G41_SCSI_SERVICE_ACT_IN:  return cdb_len == 16U && (cdb[1] & 0x1FU) == 0x10U; /* READ CAP(16) only */
    default:                       return false;
    }
}

static inline bool g41_ufs_build_cdb_read(uint64_t lba, uint32_t nblks,
                                          uint8_t cdb_out[16], uint32_t *cdb_len_out) {
    if (!cdb_out || !cdb_len_out || nblks == 0U) return false;
    for (uint32_t i = 0U; i < 16U; ++i) cdb_out[i] = 0U;
    if (lba <= 0xFFFFFFFFULL && nblks <= 0xFFFFU && (lba + (uint64_t)nblks) <= 0x100000000ULL) {
        cdb_out[0] = G41_SCSI_READ_10;
        cdb_out[2] = (uint8_t)(lba >> 24);
        cdb_out[3] = (uint8_t)(lba >> 16);
        cdb_out[4] = (uint8_t)(lba >> 8);
        cdb_out[5] = (uint8_t)(lba);
        cdb_out[7] = (uint8_t)(nblks >> 8);
        cdb_out[8] = (uint8_t)(nblks);
        *cdb_len_out = 10U;
        return true;
    }
    cdb_out[0]  = G41_SCSI_READ_16;
    cdb_out[2]  = (uint8_t)(lba >> 56);
    cdb_out[3]  = (uint8_t)(lba >> 48);
    cdb_out[4]  = (uint8_t)(lba >> 40);
    cdb_out[5]  = (uint8_t)(lba >> 32);
    cdb_out[6]  = (uint8_t)(lba >> 24);
    cdb_out[7]  = (uint8_t)(lba >> 16);
    cdb_out[8]  = (uint8_t)(lba >> 8);
    cdb_out[9]  = (uint8_t)(lba);
    cdb_out[10] = (uint8_t)(nblks >> 24);
    cdb_out[11] = (uint8_t)(nblks >> 16);
    cdb_out[12] = (uint8_t)(nblks >> 8);
    cdb_out[13] = (uint8_t)(nblks);
    *cdb_len_out = 16U;
    return true;
}

/* Split a physically contiguous DMA segment into UFSHCI-legal <= 256 KiB 4B-aligned PRDT entries. */
static inline bool g41_ufs_append_prdt(G41PrdtEntry *prdt, uint32_t max_entries,
                                       uint32_t *io_count, uint64_t pa, uint64_t len) {
    if (!prdt || !io_count || len == 0ULL) return false;
    if ((pa & 3ULL) != 0ULL || (len & 3ULL) != 0ULL) return false;
    uint64_t cur_pa = pa;
    uint64_t rem = len;
    while (rem > 0ULL) {
        if (*io_count >= max_entries) return false;
        uint32_t chunk = (rem > (uint64_t)G41_UFS_PRDT_MAX_SEG)
                             ? G41_UFS_PRDT_MAX_SEG
                             : (uint32_t)rem;
        G41PrdtEntry &e = prdt[*io_count];
        e.base_lo      = (uint32_t)(cur_pa & 0xFFFFFFFFULL);
        e.base_hi      = (uint32_t)(cur_pa >> 32);
        e.reserved     = 0U;
        e.size_minus_1 = chunk - 1U;
        (*io_count)++;
        cur_pa += (uint64_t)chunk;
        rem -= (uint64_t)chunk;
    }
    return true;
}

/*
 * Encode a STRICTLY READ-ONLY SCSI COMMAND UPIU + UTRD + PRDT into uncached/WC slot memory.
 * Enforces:
 *   - UFSHCI v1.1 CT = 0 (UTP_CMD_TYPE_SCSI)
 *   - DD = 2 (Device->Host) if dlen > 0 else 0 (NEVER DD = 1 Host->Device!)
 *   - I  = 1 (UTRD DW0 bit 24)
 *   - Explicit read-only SCSI opcode allowlist
 */
static inline bool g41_ufs_encode_scsi_ro(volatile uint32_t *utrd_w,
                                          volatile uint8_t *ucd_b,
                                          uint64_t ucd_pa,
                                          uint8_t lun,
                                          uint8_t tag,
                                          const uint8_t *cdb,
                                          uint32_t cdb_len,
                                          uint32_t dlen,
                                          const G41PrdtEntry *prdt,
                                          uint32_t prdt_count) {
    if (!utrd_w || !ucd_b || (ucd_pa & 127ULL) != 0ULL) return false;
    if (!g41_ufs_cdb_allowed_ro(cdb, cdb_len)) return false;
    if (dlen > 0U && (!prdt || prdt_count == 0U || prdt_count > G41_UFS_MAX_PRDT)) return false;
    if (dlen == 0U && prdt_count != 0U) return false;

    /* Verify PRDT total byte count matches dlen exactly */
    if (dlen > 0U) {
        uint64_t prdt_sum = 0ULL;
        for (uint32_t i = 0U; i < prdt_count; ++i) {
            uint64_t seg = (uint64_t)(prdt[i].size_minus_1 & 0x3FFFFU) + 1ULL;
            if ((prdt[i].base_lo & 3U) != 0U || (seg & 3ULL) != 0ULL) return false;
            prdt_sum += seg;
        }
        if (prdt_sum != (uint64_t)dlen) return false;
    }

    /* Zero UTRD (32 B) and Command+Response UPIU headers (1024 B) */
    for (uint32_t i = 0U; i < 8U; ++i) utrd_w[i] = 0U;
    volatile uint32_t *ucd_w = (volatile uint32_t *)(uintptr_t)ucd_b;
    for (uint32_t i = 0U; i < (G41_UFS_PRDT_OFFSET / 4U); ++i) ucd_w[i] = 0U;

    /* Command UPIU (JESD220) */
    ucd_b[0]  = 0x01U;                   /* Transaction Type = COMMAND UPIU */
    ucd_b[1]  = dlen ? 0x40U : 0x00U;    /* Flags: R (Read, Device->Host) ONLY; W bit 0x20 NEVER set! */
    ucd_b[2]  = lun;
    ucd_b[3]  = tag;
    ucd_b[12] = (uint8_t)(dlen >> 24);
    ucd_b[13] = (uint8_t)(dlen >> 16);
    ucd_b[14] = (uint8_t)(dlen >> 8);
    ucd_b[15] = (uint8_t)(dlen);
    for (uint32_t i = 0U; i < cdb_len; ++i) ucd_b[16U + i] = cdb[i];

    /* Copy PRDT entries at +1024 B */
    if (prdt_count > 0U) {
        volatile uint32_t *dst_p = (volatile uint32_t *)(uintptr_t)(ucd_b + G41_UFS_PRDT_OFFSET);
        for (uint32_t i = 0U; i < prdt_count; ++i) {
            dst_p[i * 4U + 0U] = prdt[i].base_lo;
            dst_p[i * 4U + 1U] = prdt[i].base_hi;
            dst_p[i * 4U + 2U] = 0U;
            dst_p[i * 4U + 3U] = prdt[i].size_minus_1;
        }
    }

    /* UTRD (JESD223B): CT=0 (SCSI, required by MSM8996 UFSHCI v1.1), DD=2 (Dev->Host) or 0, I=1 */
    utrd_w[0] = (0U << 28) | ((dlen ? 2U : 0U) << 25) | (1U << 24);
    utrd_w[2] = 0x0FU; /* Invalid OCS sentinel overwritten by controller on completion */
    utrd_w[4] = (uint32_t)(ucd_pa & 0xFFFFFFFFULL);
    utrd_w[5] = (uint32_t)(ucd_pa >> 32);
    utrd_w[6] = ((G41_UFS_RSP_OFFSET / 4U) << 16) | (G41_UFS_RSP_OFFSET / 4U);
    utrd_w[7] = prdt_count ? (((G41_UFS_PRDT_OFFSET / 4U) << 16) | (prdt_count & 0xFFFFU)) : 0U;
    return true;
}

static inline bool g41_ufs_encode_nop_out(volatile uint32_t *utrd_w,
                                          volatile uint8_t *ucd_b,
                                          uint64_t ucd_pa,
                                          uint8_t tag) {
    if (!utrd_w || !ucd_b || (ucd_pa & 127ULL) != 0ULL) return false;
    for (uint32_t i = 0U; i < 8U; ++i) utrd_w[i] = 0U;
    volatile uint32_t *ucd_w = (volatile uint32_t *)(uintptr_t)ucd_b;
    for (uint32_t i = 0U; i < (G41_UFS_PRDT_OFFSET / 4U); ++i) ucd_w[i] = 0U;
    ucd_b[0] = 0x00U; /* NOP OUT */
    ucd_b[3] = tag;
    utrd_w[0] = (1U << 28) | (1U << 24); /* CT=1 (UFS Storage), DD=0, I=1 */
    utrd_w[2] = 0x0FU;
    utrd_w[4] = (uint32_t)(ucd_pa & 0xFFFFFFFFULL);
    utrd_w[5] = (uint32_t)(ucd_pa >> 32);
    utrd_w[6] = ((G41_UFS_RSP_OFFSET / 4U) << 16) | (G41_UFS_RSP_OFFSET / 4U);
    utrd_w[7] = 0U;
    return true;
}

/* ---- Pure multi-slot free-mask helper (tested standalone on host + used under IOLock in XNU) ---- */
struct G41SlotPool {
    uint32_t free_mask;
    uint32_t max_slots;
    uint32_t inflight;
    uint32_t max_inflight;

    void init(uint32_t count) {
        max_slots = (count > 0U && count <= G41_UFS_MAX_SLOTS) ? count : G41_UFS_MAX_SLOTS;
        free_mask = (max_slots == 32U) ? 0xFFFFFFFFU : ((1U << max_slots) - 1U);
        inflight = 0U;
        max_inflight = 0U;
    }
    int try_take() {
        if (free_mask == 0U) return -1;
        uint32_t bit = (uint32_t)__builtin_ctz(free_mask);
        free_mask &= ~(1U << bit);
        ++inflight;
        if (inflight > max_inflight) max_inflight = inflight;
        return (int)bit;
    }
    bool give(uint32_t slot) {
        if (slot >= max_slots) return false;
        uint32_t m = 1U << slot;
        if ((free_mask & m) != 0U) return false; /* double free guard */
        free_mask |= m;
        if (inflight > 0U) --inflight;
        return true;
    }
};

/* ---- Read-only GPT + ext4/F2FS/APFS/Crypto-Footer Inspector ---- */
static inline bool g41_gpt_parse_header(const uint8_t *blk, uint32_t blk_sz,
                                        uint64_t *part_lba, uint32_t *num_ent, uint32_t *ent_sz) {
    if (!blk || blk_sz < 512U || !part_lba || !num_ent || !ent_sz) return false;
    if (blk[0] != 'E' || blk[1] != 'F' || blk[2] != 'I' || blk[3] != ' ' ||
        blk[4] != 'P' || blk[5] != 'A' || blk[6] != 'R' || blk[7] != 'T') {
        return false;
    }
    uint64_t pl = g41_le64(blk, 72U);
    uint32_t ne = g41_le32(blk, 80U);
    uint32_t es = g41_le32(blk, 84U);
    if (es < 128U || es > 512U || (es & 7U) != 0U || ne == 0U || ne > 256U || pl < 2ULL) return false;
    *part_lba = pl;
    *num_ent = ne;
    *ent_sz = es;
    return true;
}

static inline bool g41_gpt_parse_entry(const uint8_t *ent, uint32_t block_size, G41GptPartInfo *out) {
    if (!ent || !out || block_size == 0U) return false;
    out->valid = false;
    out->name[0] = '\0';
    /* Check non-zero Type GUID */
    uint64_t g0 = g41_le64(ent, 0U);
    uint64_t g1 = g41_le64(ent, 8U);
    if (g0 == 0ULL && g1 == 0ULL) return false;
    uint64_t first = g41_le64(ent, 32U);
    uint64_t last  = g41_le64(ent, 40U);
    if (first == 0ULL || last < first) return false;
    out->first_lba = first;
    out->last_lba  = last;
    uint64_t total_bytes = (last - first + 1ULL) * (uint64_t)block_size;
    out->size_mib = (uint32_t)(total_bytes >> 20);
    uint32_t nc = 0U;
    for (; nc < 35U; ++nc) {
        uint16_t ch = g41_le16(ent, 56U + (size_t)nc * 2U);
        if (ch == 0U) break;
        out->name[nc] = (ch >= 32U && ch < 127U) ? (char)ch : '?';
    }
    out->name[nc] = '\0';
    out->valid = true;
    return true;
}

/*
 * Inspect first 4 KiB (head_4k) and optional last 16 KiB/4 KiB (footer_4k) of a partition.
 * Detects ext4, F2FS, APFS ('NXSB'), zeroed/blank, and Android FDE crypto footer (0xD0B5B1C4).
 */
static inline void g41_fs_inspect_ro(const uint8_t *head_4k, const uint8_t *footer_4k, G41FsInfo *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (footer_4k) {
        /* Android crypto footer magic 0xD0B5B1C4 (little-endian) at start of last 16 KiB or 4 KiB */
        if (g41_le32(footer_4k, 0U) == 0xD0B5B1C4U) {
            out->has_fde_footer = true;
        }
    }
    if (!head_4k) return;

    /* 1. Check APFS container superblock: 'NXSB' (0x4253584E) at offset 32 of block 0 */
    if (g41_le32(head_4k, 32U) == 0x4253584EU) {
        out->kind = G41_FS_APFS;
        out->magic = 0x4253584EU;
        out->block_size = g41_le32(head_4k, 36U);
        out->total_blocks = g41_le64(head_4k, 40U);
        if (out->block_size >= 512U && out->block_size <= 65536U) {
            out->total_mib = (uint32_t)((out->total_blocks * (uint64_t)out->block_size) >> 20);
        }
        return;
    }

    /* 2. Check ext2/3/4 superblock at byte offset +1024 (magic 0xEF53 at +1024+0x38 = +1080) */
    const uint8_t *sb = head_4k + 1024U;
    if (g41_le16(sb, 0x38U) == 0xEF53U) {
        out->kind = G41_FS_EXT4;
        out->magic = 0xEF53U;
        uint32_t log_bs = g41_le32(sb, 0x18U);
        out->block_size = (log_bs <= 6U) ? (1024U << log_bs) : 4096U;
        uint32_t incompat = g41_le32(sb, 0x60U);
        out->feature_incompat = incompat;
        out->has_fbe_encrypt = (incompat & 0x10000U) != 0U; /* EXT4_FEATURE_INCOMPAT_ENCRYPT */
        uint64_t blks = (uint64_t)g41_le32(sb, 0x04U);
        uint64_t fblks = (uint64_t)g41_le32(sb, 0x0CU);
        if ((incompat & 0x80U) != 0U) { /* 64BIT feature */
            blks  |= ((uint64_t)g41_le32(sb, 0x150U) << 32);
            fblks |= ((uint64_t)g41_le32(sb, 0x158U) << 32);
        }
        out->total_blocks = blks;
        out->free_blocks  = fblks;
        out->total_mib = (uint32_t)((blks * (uint64_t)out->block_size) >> 20);
        out->free_mib  = (uint32_t)((fblks * (uint64_t)out->block_size) >> 20);
        for (uint32_t i = 0U; i < 16U; ++i) {
            uint8_t c = sb[0x78U + i];
            if (c == 0U) break;
            out->label[i] = (c >= 32U && c < 127U) ? (char)c : '?';
        }
        return;
    }

    /* 3. Check F2FS superblock at byte offset +1024 (magic 0xF2F52010 at +1024+0) */
    if (g41_le32(sb, 0x00U) == 0xF2F52010U) {
        out->kind = G41_FS_F2FS;
        out->magic = 0xF2F52010U;
        uint32_t log_bs = g41_le32(sb, 0x0CU);
        out->block_size = (log_bs <= 16U) ? (1U << log_bs) : 4096U;
        out->total_blocks = g41_le64(sb, 0x24U);
        out->total_mib = (uint32_t)((out->total_blocks * (uint64_t)out->block_size) >> 20);
        uint32_t feat = g41_le32(sb, 0x64U); /* F2FS feature flags */
        out->feature_incompat = feat;
        out->has_fbe_encrypt = (feat & 0x0001U) != 0U; /* F2FS_FEATURE_ENCRYPT */
        return;
    }

    /* 4. Check if first 4 KiB is all zeros */
    bool all_zero = true;
    for (uint32_t i = 0U; i < 4096U; ++i) {
        if (head_4k[i] != 0U) { all_zero = false; break; }
    }
    out->kind = all_zero ? G41_FS_ZEROED : G41_FS_UNKNOWN;
    out->magic = g41_le32(head_4k, 0U);
}

/* ---- Standalone SHA-256 + UniXNU SHNGROOT v1/v2 Read-Only Manifest Validator (docs/concepts/userdata.md) ---- */
static inline uint32_t g41_rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32U - n));
}

static inline void g41_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    static const uint32_t K[64] = {
        0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
        0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
        0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
        0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
        0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
        0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
        0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
        0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U
    };
    uint32_t H[8] = {
        0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,
        0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U
    };
    uint64_t total_bits = (uint64_t)len * 8ULL;
    size_t padded_len = ((len + 9U + 63U) / 64U) * 64U;
    uint8_t blk[64];
    for (size_t off = 0U; off < padded_len; off += 64U) {
        for (size_t i = 0U; i < 64U; ++i) {
            size_t pos = off + i;
            if (pos < len) blk[i] = data[pos];
            else if (pos == len) blk[i] = 0x80U;
            else if (pos >= padded_len - 8U) {
                uint32_t shift = (uint32_t)((padded_len - 1U - pos) * 8U);
                blk[i] = (uint8_t)((total_bits >> shift) & 0xFFU);
            } else blk[i] = 0U;
        }
        uint32_t w[64];
        for (uint32_t i = 0U; i < 16U; ++i) w[i] = g41_be32(blk, i * 4U);
        for (uint32_t i = 16U; i < 64U; ++i) {
            uint32_t s0 = g41_rotr32(w[i - 15U], 7U) ^ g41_rotr32(w[i - 15U], 18U) ^ (w[i - 15U] >> 3);
            uint32_t s1 = g41_rotr32(w[i - 2U], 17U) ^ g41_rotr32(w[i - 2U], 19U) ^ (w[i - 2U] >> 10);
            w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
        }
        uint32_t a=H[0], b=H[1], c=H[2], d=H[3], e=H[4], f=H[5], g=H[6], h=H[7];
        for (uint32_t i = 0U; i < 64U; ++i) {
            uint32_t S1 = g41_rotr32(e, 6U) ^ g41_rotr32(e, 11U) ^ g41_rotr32(e, 25U);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = h + S1 + ch + K[i] + w[i];
            uint32_t S0 = g41_rotr32(a, 2U) ^ g41_rotr32(a, 13U) ^ g41_rotr32(a, 22U);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        H[0]+=a; H[1]+=b; H[2]+=c; H[3]+=d; H[4]+=e; H[5]+=f; H[6]+=g; H[7]+=h;
    }
    for (uint32_t i = 0U; i < 8U; ++i) {
        out[i * 4U + 0U] = (uint8_t)(H[i] >> 24);
        out[i * 4U + 1U] = (uint8_t)(H[i] >> 16);
        out[i * 4U + 2U] = (uint8_t)(H[i] >> 8);
        out[i * 4U + 3U] = (uint8_t)(H[i]);
    }
}

struct G41ShngWindow {
    char     name[32];
    uint64_t offset;
    uint64_t size;
    uint32_t block_size;
    uint32_t flags;
    uint8_t  sha256[32];
};

struct G41ShngManifest {
    bool          valid;
    uint32_t      version;
    uint32_t      count;
    uint64_t      image_bytes;
    G41ShngWindow entries[8];
};

static inline bool g41_shngroot_parse_ro(const uint8_t hdr_4k[4096],
                                         uint64_t part_bytes,
                                         G41ShngManifest *out) {
    if (!hdr_4k || !out) return false;
    memset(out, 0, sizeof(*out));
    if (memcmp(hdr_4k, "SHNGROOT", 8U) != 0) return false;
    uint32_t ver   = g41_le32(hdr_4k, 8U);
    uint32_t count = g41_le32(hdr_4k, 12U);
    uint64_t total = g41_le64(hdr_4k, 16U);
    if ((ver != 1U && ver != 2U) || count == 0U || count > 8U) return false;
    if (total < 0x100000ULL || total > part_bytes) return false;

    uint8_t digest[32];
    g41_sha256(hdr_4k, 4064U, digest);
    if (memcmp(digest, hdr_4k + 4064U, 32U) != 0) return false;

    uint64_t prev_end = 0x100000ULL;
    for (uint32_t i = 0U; i < count; ++i) {
        const uint8_t *e = hdr_4k + 24U + (size_t)i * 128U;
        uint64_t off  = g41_le64(e, 32U);
        uint64_t sz   = g41_le64(e, 40U);
        uint32_t bs   = g41_le32(e, 48U);
        uint32_t fl   = g41_le32(e, 52U);
        if (off < prev_end || (off & 0xFFFFFULL) != 0ULL) return false;
        if (sz == 0ULL || off > total || sz > total - off) return false;
        if (bs != 512U && bs != 4096U) return false;
        if ((fl & 1U) == 0U) return false; /* must be read-only (bit 0) */
        G41ShngWindow &w = out->entries[i];
        for (uint32_t c = 0U; c < 31U; ++c) {
            uint8_t ch = e[c];
            if (ch == 0U) break;
            w.name[c] = (ch >= 32U && ch < 127U) ? (char)ch : '?';
        }
        w.name[31] = '\0';
        if (w.name[0] == '\0') return false;
        w.offset     = off;
        w.size       = sz;
        w.block_size = bs;
        w.flags      = fl;
        memcpy(w.sha256, e + 56U, 32U);
        prev_end = off + sz;
    }
    out->valid       = true;
    out->version     = ver;
    out->count       = count;
    out->image_bytes = total;
    return true;
}

#endif /* G41_UFS_CORE_H */
