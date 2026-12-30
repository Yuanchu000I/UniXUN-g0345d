#ifndef G41_NATIVE_UFS8996_H
#define G41_NATIVE_UFS8996_H

/*
 * Stage B1 / R42b — Native MSM8996 (Gree G0345D) UFS 2.0 Read-Only Block Driver
 *
 * Key silicon findings applied:
 *   - Reserved splash carveout [0x85500000, 0x85620000) is outside XNU DRAM, so ml_io_map
 *     maps it as Device-nGnRE (uncached, <4 GiB, contiguous):
 *       * NEVER use bzero()/memcpy() (ARM64 dc zva / unaligned ldp/stp fault on Device memory!).
 *       * ALL accesses to carveout UTRL/UCD/bounce use strict aligned volatile scalar loops.
 *   - Dedicated 4 KiB uncached UTRL (0x85500000) eliminates 64B cacheline clobbering between
 *     adjacent 32B UTRD slots per official UniXNU porting/ufs.md.
 *   - Runtime >4 GiB 64-bit DMA probe (reads LBA 1 "EFI PART" into a >4 GiB XNU page):
 *       * If dma64_ok == true:  up to 512 KiB zero-copy PRDT DMA directly into caller's pages!
 *       * If dma64_ok == false: automatic 16-slot concurrent 64 KiB <4 GiB bounce pool!
 *   - Strictly READ-ONLY at 3 independent layers (IOBlockStorageDevice, doAsyncReadWrite, SCSI CDB/DD).
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOBSD.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSKext.h>
#include <kern/thread_call.h>
#include <stdint.h>
#include <string.h>

#include "g259_dwc3_serial.h"
#include "g282_adreno530_agx.h"
#include "g41_ufs_core.h"
#include "g46_apfs_test_img.h"
#include "g48_ext4_ro.h"

struct g48_apfs_file_req {
    const char *rel_path;
    char       *out_buf;
    uint32_t    out_cap;
    uint32_t    out_bytes;
    int         err;
};
extern "C" int g48_apfs_vfs_mount_and_read(uint32_t bsd_major, uint32_t bsd_minor,
                                           const char *devpath, const char *mntonname,
                                           struct g48_apfs_file_req *reqs, uint32_t nreqs,
                                           uint32_t *out_stage, uint32_t *out_vfs_present);
extern "C" int  g49_apfs_live_kernel_mount(const char *devpath, const char *mntpath, void **out_mp);
extern "C" int  g49_check_devnode_ready(const char *devpath);
extern "C" int  g49_vfs_read_path(const char *abs_path, char *out_buf, uint32_t out_cap, uint32_t *out_bytes);
extern "C" int  mockfs_kernel_add_dir(const char *parent_path, const char *name);
extern "C" int  mockfs_kernel_add_symlink(const char *parent_path, const char *name, const char *target);
extern "C" int  mockfs_kernel_add_file(const char *parent_path, const char *name, const void *data, uint32_t size, uint32_t mode);
extern "C" void mockfs_set_apfs_overlay_mount(void *os_mp);
extern "C" void mockfs_get_overlay_stats(uint32_t *out_mat, uint32_t *out_probes, uint32_t *out_hits, uint32_t *out_misses);
static void g49_log_status_lines(void);

extern "C" int g46_apfs_vfs_probe(uint32_t bsd_major, uint32_t bsd_minor,
                                  const char *devpath, const char *filename,
                                  char *out_buf, uint32_t out_cap,
                                  uint32_t *out_stage, uint32_t *out_bytes,
                                  uint32_t *out_vfs_present);
extern "C" uint32_t g46_dump_msgbuf_tail(char *dst, uint32_t cap);

/* Proven DMA-accessible low splash carveout [0x84060000, 0x84100000) (640 KiB, <4 GiB, contiguous):
 *   0x84000000..0x8400FFFF = g259 DWC3 USB DMA (and r39 proven UFS DMA at 0x84004000)
 *   0x84020000..0x8405FFFF = g281 Adreno 530 DMA
 *   0x84060000..0x840FFFFF = g41 NativeUfs8996 (4K UTRL + 32K UCD + 512K 8x64K bounce = 548 KiB)
 *   0x84100000..0x853FA800 = g27 MDP5 double buffers */
static constexpr uint32_t G41_UFS_ACTIVE_SLOTS = 8U;
static constexpr uint64_t G41_UFS_UTRL_PHYS    = 0x84060000ULL; /*   4 KiB uncached Device */
static constexpr uint64_t G41_UFS_UCD_PHYS     = 0x84070000ULL; /*  32 KiB uncached Device (8 x 4 KiB) */
static constexpr uint64_t G41_UFS_BOUNCE_PHYS  = 0x84080000ULL; /* 512 KiB uncached Device (8 x 64 KiB) */

/* Matches IOStorage.h IOStorageCompletion layout on arm64 iOS 16.5 */
typedef void (*G41StorageCompletionAction)(void *target,
                                           void *parameter,
                                           IOReturn status,
                                           UInt64 actualByteCount);
struct G41StorageCompletion {
    void *target;
    G41StorageCompletionAction action;
    void *parameter;
};

/* Device-nGnRE safe aligned volatile helpers (NEVER emit dc zva or unaligned NEON ldp/stp!) */
__attribute__((noinline))
static void g41_io_zero_u64(volatile uint8_t *dst, size_t bytes) {
    volatile uint64_t *p = (volatile uint64_t *)(uintptr_t)dst;
    size_t n = bytes >> 3;
    for (size_t i = 0U; i < n; ++i) p[i] = 0ULL;
    __asm__ volatile("dsb sy" ::: "memory");
}

__attribute__((noinline))
static void g41_io_read_bytes(uint8_t *dst_ram, const volatile uint8_t *src_io, size_t bytes) {
    size_t i = 0U;
    if ((((uintptr_t)dst_ram | (uintptr_t)src_io) & 7U) == 0U) {
        uint64_t *d64 = (uint64_t *)(uintptr_t)dst_ram;
        const volatile uint64_t *s64 = (const volatile uint64_t *)(uintptr_t)src_io;
        size_t n64 = bytes >> 3;
        for (size_t k = 0U; k < n64; ++k) d64[k] = s64[k];
        i = n64 << 3;
    } else if ((((uintptr_t)dst_ram | (uintptr_t)src_io) & 3U) == 0U) {
        uint32_t *d32 = (uint32_t *)(uintptr_t)dst_ram;
        const volatile uint32_t *s32 = (const volatile uint32_t *)(uintptr_t)src_io;
        size_t n32 = bytes >> 2;
        for (size_t k = 0U; k < n32; ++k) d32[k] = s32[k];
        i = n32 << 2;
    }
    for (; i < bytes; ++i) dst_ram[i] = src_io[i];
}

/* =========================================================================
 * 1. MSM8996 UFS 2.0 Multi-Slot Strictly Read-Only Controller Engine
 * ========================================================================= */
struct G41UfsController {
    volatile uint32_t *mmio;

    volatile uint32_t *utrl_va;      /* uncached ml_io_map (4 KiB @ 0x85500000) */
    uint64_t           utrl_pa;
    volatile uint8_t  *ucd_va;       /* uncached ml_io_map (16 x 4 KiB @ 0x85510000) */
    uint64_t           ucd_pa;
    volatile uint8_t  *bounce_va[G41_UFS_MAX_SLOTS]; /* uncached ml_io_map (16 x 64 KiB @ 0x85520000) */
    uint64_t           bounce_pa[G41_UFS_MAX_SLOTS];
    G41PrdtEntry       slot_prdt[G41_UFS_MAX_SLOTS][G41_UFS_MAX_PRDT]; /* off-stack PRDT scratch */
    alignas(8) uint8_t slot_copy4k[G41_UFS_MAX_SLOTS][4096];           /* normal-RAM 4K transfer stage */

    IOLock            *slot_lock;
    G41SlotPool        pool;
    volatile uint32_t  tag_seq;

    uint32_t           cap;
    uint32_t           ver;
    uint32_t           hwver;
    uint32_t           hcs;
    uint32_t           hce;
    uint32_t           num_slots;
    bool               ready;
    bool               init_tried;

    /* Persistent init & 64-bit DMA probe diagnostics */
    uint32_t           fail_step;
    uint32_t           fail_a;
    uint32_t           fail_b;
    uint32_t           reg_step;
    uint32_t           nop_us;
    bool               dma64_ok;
    uint32_t           dma64_test_rc;
    uint64_t           dma64_test_pa;

    /* Telemetry */
    volatile uint64_t  stat_reads;
    volatile uint64_t  stat_read_bytes;
    volatile uint64_t  stat_zc_ops;
    volatile uint64_t  stat_bounce_ops;
    volatile uint64_t  stat_errors;
    volatile uint64_t  stat_write_rejects;
    volatile uint64_t  stat_total_us;

    /* Discovered LUNs & userdata partition/FS snapshot */
    G41UfsLunInfo      luns[G41_UFS_MAX_LUNS];
    G41GptPartInfo     userdata_part;
    G41FsInfo          userdata_fs;
    G41ShngManifest    shngroot;
    bool               userdata_inspected;

    /* Read-only DME_GET UniPro link state (ufs.md line 106 & bring-up.md Stage 6) */
    bool               link_queried;
    uint32_t           link_tx_gear;
    uint32_t           link_rx_gear;
    uint32_t           link_hs_series;
    uint32_t           link_pwr_mode;
    uint32_t           link_tx_lanes;
    uint32_t           link_rx_lanes;
};

static G41UfsController g41_ufs = {};
static IOService *g41_ufs_block_dev = nullptr;
static IOService *g46_apfs_ram_dev = nullptr;
static IOService *g41_ufs_root_provider = nullptr;
static bool g46_bench_ran = false;
static bool g46_apfs_probe_ran = false;
static uint32_t g46_apfs_last_vfs = 0U, g46_apfs_last_stage = 0U, g46_apfs_last_bytes = 0U, g46_apfs_last_match = 0U;
static int g46_apfs_last_rc = -1;
static char g46_apfs_last_dev[32] = {};
static char g46_apfs_last_text[80] = {};
alignas(8) static uint8_t g41_insp_blk[4096];
alignas(8) static uint8_t g41_insp_foot[4096];

/* Monotonic microsecond telemetry via XNU mach_absolute_time (19.2 MHz on MSM8996).
 * Strictly for telemetry — I/O timeouts use real IOSleep(1) ticks immune to Kryo Erratum 1009. */
static inline uint64_t g41_now_ticks(void) {
    uint64_t t = 0ULL;
    clock_get_uptime(&t);
    return t;
}

static inline uint32_t g41_elapsed_us(uint64_t t0) {
    uint64_t t1 = g41_now_ticks();
    if (t1 <= t0) return 0U;
    uint64_t ns = 0ULL;
    absolutetime_to_nanoseconds(t1 - t0, &ns);
    return (uint32_t)(ns / 1000ULL);
}

static inline uint32_t g41_ufs_r32(uint32_t off) {
    return g41_ufs.mmio[off >> 2];
}
static inline void g41_ufs_w32(uint32_t off, uint32_t val) {
    g41_ufs.mmio[off >> 2] = val;
}

static uint32_t g41_take_slot(void) {
    IOLockLock(g41_ufs.slot_lock);
    int s = -1;
    while ((s = g41_ufs.pool.try_take()) < 0) {
        IOLockSleep(g41_ufs.slot_lock, &g41_ufs.pool, THREAD_UNINT);
    }
    IOLockUnlock(g41_ufs.slot_lock);
    return (uint32_t)s;
}

static void g41_give_slot(uint32_t slot) {
    IOLockLock(g41_ufs.slot_lock);
    (void)g41_ufs.pool.give(slot);
    IOLockWakeup(g41_ufs.slot_lock, &g41_ufs.pool, true);
    IOLockUnlock(g41_ufs.slot_lock);
}

/* Real wall-clock wait immune to MSM8996 Kryo CNTVCT_EL0 Erratum 1009 glitches:
 * fast-spins ~2000 polls for microsecond completions, then uses real IOSleep(1) ms ticks. */
static bool g41_wait_slot_done(uint32_t slot, uint32_t timeout_ms, uint32_t *out_us) {
    const uint32_t bit = 1U << slot;
    const uint64_t t0 = g41_now_ticks();

    for (uint32_t spin = 0U; spin < 4000U; ++spin) {
        if ((g41_ufs_r32(G41_REG_UTRLDBR) & bit) == 0U) {
            if (out_us) *out_us = g41_elapsed_us(t0);
            __asm__ volatile("dsb sy" ::: "memory");
            return true;
        }
        __asm__ volatile("yield" ::: "memory");
    }

    uint32_t ms = (timeout_ms > 0U) ? timeout_ms : 1U;
    for (uint32_t i = 0U; i < ms; ++i) {
        IOSleep(1);
        if ((g41_ufs_r32(G41_REG_UTRLDBR) & bit) == 0U) {
            if (out_us) *out_us = g41_elapsed_us(t0);
            __asm__ volatile("dsb sy" ::: "memory");
            return true;
        }
    }

    g41_ufs_w32(G41_REG_UTRLCLR, ~bit);
    __asm__ volatile("dsb sy" ::: "memory");
    if (out_us) *out_us = ms * 1000U;
    return false;
}

static uint32_t g41_submit_scsi_slot_ro(uint32_t slot,
                                        uint8_t lun,
                                        const uint8_t *cdb,
                                        uint32_t cdb_len,
                                        uint32_t dlen,
                                        const G41PrdtEntry *prdt,
                                        uint32_t prdt_count,
                                        uint32_t timeout_ms,
                                        uint32_t *ocs_out,
                                        uint32_t *scsi_status_out,
                                        uint32_t *elapsed_us_out) {
    volatile uint32_t *utrd_w = g41_ufs.utrl_va + ((size_t)slot * (G41_UFS_UTRD_BYTES / 4U));
    volatile uint8_t  *ucd_b  = g41_ufs.ucd_va  + ((size_t)slot * G41_UFS_UCD_STRIDE);
    const uint64_t     ucd_pa = g41_ufs.ucd_pa  + ((uint64_t)slot * G41_UFS_UCD_STRIDE);
    uint8_t tag = (uint8_t)(__atomic_add_fetch(&g41_ufs.tag_seq, 1U, __ATOMIC_RELAXED) & 0xFFU);

    if (!g41_ufs_encode_scsi_ro(utrd_w, ucd_b, ucd_pa, lun, tag, cdb, cdb_len, dlen, prdt, prdt_count)) {
        if (ocs_out) *ocs_out = 0xFEU;
        if (scsi_status_out) *scsi_status_out = 0xFFU;
        return 5U;
    }

    __asm__ volatile("dsb sy" ::: "memory");
    g41_ufs_w32(G41_REG_UTRLDBR, 1U << slot);
    __asm__ volatile("dsb sy" ::: "memory");

    uint32_t us = 0U;
    if (!g41_wait_slot_done(slot, timeout_ms, &us)) {
        if (elapsed_us_out) *elapsed_us_out = us;
        if (ocs_out) *ocs_out = utrd_w[2] & 0xFFU;
        if (scsi_status_out) *scsi_status_out = g41_ufs_r32(G41_REG_IS);
        return 1U;
    }
    if (elapsed_us_out) *elapsed_us_out = us;

    uint32_t ocs = utrd_w[2] & 0xFFU;
    uint8_t rsp_type = ucd_b[G41_UFS_RSP_OFFSET + 0U];
    uint8_t scsi_st  = ucd_b[G41_UFS_RSP_OFFSET + 7U];
    if (ocs_out) *ocs_out = ocs;
    if (scsi_status_out) *scsi_status_out = scsi_st;
    if (ocs != 0U) return 2U;
    if (rsp_type != 0x21U) return 3U;
    return (scsi_st != 0U) ? 4U : 0U;
}

static uint32_t g41_scsi_bounce_ro(uint8_t lun, const uint8_t *cdb, uint32_t cdb_len,
                                   uint8_t *dst_ram, uint32_t dlen,
                                   uint32_t *ocs_out, uint32_t *st_out) {
    if (!g41_ufs.ready || dlen > G41_UFS_BOUNCE_BYTES) return 6U;
    uint32_t slot = g41_take_slot();
    G41PrdtEntry prdt[1];
    uint32_t nprdt = 0U;
    if (dlen > 0U) {
        if (!g41_ufs_append_prdt(prdt, 1U, &nprdt, g41_ufs.bounce_pa[slot], (uint64_t)dlen)) {
            g41_give_slot(slot);
            return 5U;
        }
    }
    uint32_t us = 0U;
    uint32_t rc = g41_submit_scsi_slot_ro(slot, lun, cdb, cdb_len, dlen,
                                          dlen ? prdt : nullptr, nprdt, 500U,
                                          ocs_out, st_out, &us);
    if (rc == 0U && dlen > 0U && dst_ram) {
        g41_io_read_bytes(dst_ram, g41_ufs.bounce_va[slot], (size_t)dlen);
    }
    g41_give_slot(slot);
    return rc;
}

static IOReturn g41_ufs_read_md_ro(uint8_t lun, IOMemoryDescriptor *md,
                                   uint64_t start_lba, uint64_t total_blks,
                                   uint64_t *actual_bytes_out,
                                   uint64_t base_md_off = 0ULL) {
    if (actual_bytes_out) *actual_bytes_out = 0ULL;
    if (!g41_ufs.ready || lun >= G41_UFS_MAX_LUNS || !g41_ufs.luns[lun].present) {
        return kIOReturnNotReady;
    }
    const G41UfsLunInfo &li = g41_ufs.luns[lun];
    if (!md || total_blks == 0ULL || li.block_size == 0U ||
        start_lba >= li.num_blocks || total_blks > li.num_blocks - start_lba) {
        return kIOReturnBadArgument;
    }
    if (md->getDirection() != kIODirectionIn) {
        __atomic_add_fetch(&g41_ufs.stat_write_rejects, 1ULL, __ATOMIC_RELAXED);
        return kIOReturnNotWritable;
    }
    const uint64_t total_bytes = total_blks * (uint64_t)li.block_size;
    if ((uint64_t)md->getLength() < base_md_off ||
        (uint64_t)md->getLength() - base_md_off < total_bytes) return kIOReturnBadArgument;

    if (md->prepare(kIODirectionIn) != kIOReturnSuccess) {
        __atomic_add_fetch(&g41_ufs.stat_errors, 1ULL, __ATOMIC_RELAXED);
        return kIOReturnVMError;
    }

    const uint32_t max_blks_per_cmd = G41_UFS_MAX_XFER_BYTES / li.block_size;
    const uint32_t bounce_blks = G41_UFS_BOUNCE_BYTES / li.block_size;

    uint64_t done_blks = 0ULL;
    IOReturn ret = kIOReturnSuccess;

    while (done_blks < total_blks) {
        uint64_t cur_lba = start_lba + done_blks;
        uint64_t rem_blks = total_blks - done_blks;
        uint32_t chunk_blks = (rem_blks > (uint64_t)max_blks_per_cmd)
                                  ? max_blks_per_cmd
                                  : (uint32_t)rem_blks;
        uint32_t chunk_bytes = chunk_blks * li.block_size;
        uint64_t md_off = base_md_off + done_blks * (uint64_t)li.block_size;

        uint32_t slot = g41_take_slot();
        G41PrdtEntry *prdt = g41_ufs.slot_prdt[slot];

        uint32_t nprdt = 0U;
        bool can_zc = true;
        uint64_t scan = 0ULL;
        while (scan < (uint64_t)chunk_bytes) {
            IOByteCount segLen = 0;
            addr64_t pa = md->getPhysicalSegment((IOByteCount)(md_off + scan), &segLen, kIOMemoryMapperNone);
            if (!pa || !segLen) { can_zc = false; break; }
            uint64_t take = ((uint64_t)segLen < ((uint64_t)chunk_bytes - scan))
                                ? (uint64_t)segLen
                                : ((uint64_t)chunk_bytes - scan);
            if (!g41_ufs.dma64_ok && ((uint64_t)pa + take) > 0x100000000ULL) {
                can_zc = false;
                break;
            }
            if (!g41_ufs_append_prdt(prdt, G41_UFS_MAX_PRDT, &nprdt, (uint64_t)pa, take)) {
                can_zc = false;
                break;
            }
            scan += take;
        }

        if (can_zc && nprdt > 0U && g282_dcache_civac_md(md, md_off, (uint64_t)chunk_bytes)) {
            uint8_t cdb[16];
            uint32_t cdb_len = 0U;
            g41_ufs_build_cdb_read(cur_lba, chunk_blks, cdb, &cdb_len);
            uint32_t ocs = 0U, st = 0U, us = 0U;
            uint32_t rc = g41_submit_scsi_slot_ro(slot, lun, cdb, cdb_len, chunk_bytes,
                                                  prdt, nprdt, 2000U, &ocs, &st, &us);
            g41_give_slot(slot);
            if (rc != 0U) {
                __atomic_add_fetch(&g41_ufs.stat_errors, 1ULL, __ATOMIC_RELAXED);
                ret = (rc == 1U) ? kIOReturnTimeout : kIOReturnIOError;
                break;
            }
            (void)g282_dcache_civac_md(md, md_off, (uint64_t)chunk_bytes);
            __atomic_add_fetch(&g41_ufs.stat_zc_ops, 1ULL, __ATOMIC_RELAXED);
            __atomic_add_fetch(&g41_ufs.stat_total_us, (uint64_t)us, __ATOMIC_RELAXED);
            done_blks += (uint64_t)chunk_blks;
        } else {
            /* Device-safe 16-slot concurrent 64 KiB <4 GiB bounce pool -> 4 KiB normal-RAM stage */
            uint32_t b_blks = (chunk_blks > bounce_blks) ? bounce_blks : chunk_blks;
            uint32_t b_bytes = b_blks * li.block_size;
            uint8_t cdb[16];
            uint32_t cdb_len = 0U;
            g41_ufs_build_cdb_read(cur_lba, b_blks, cdb, &cdb_len);
            uint32_t bn = 0U;
            (void)g41_ufs_append_prdt(prdt, 1U, &bn, g41_ufs.bounce_pa[slot], (uint64_t)b_bytes);
            uint32_t ocs = 0U, st = 0U, us = 0U;
            uint32_t rc = g41_submit_scsi_slot_ro(slot, lun, cdb, cdb_len, b_bytes,
                                                  prdt, bn, 2000U, &ocs, &st, &us);
            if (rc == 0U) {
                uint8_t *tmp4k = g41_ufs.slot_copy4k[slot];
                for (uint32_t off = 0U; off < b_bytes; off += 4096U) {
                    uint32_t piece = (b_bytes - off > 4096U) ? 4096U : (b_bytes - off);
                    g41_io_read_bytes(tmp4k, g41_ufs.bounce_va[slot] + off, (size_t)piece);
                    IOByteCount wrote = md->writeBytes((IOByteCount)(md_off + off), tmp4k, (IOByteCount)piece);
                    if (wrote != (IOByteCount)piece) { rc = 7U; break; }
                }
            }
            g41_give_slot(slot);
            if (rc != 0U) {
                __atomic_add_fetch(&g41_ufs.stat_errors, 1ULL, __ATOMIC_RELAXED);
                ret = (rc == 1U) ? kIOReturnTimeout : kIOReturnIOError;
                break;
            }
            __atomic_add_fetch(&g41_ufs.stat_bounce_ops, 1ULL, __ATOMIC_RELAXED);
            __atomic_add_fetch(&g41_ufs.stat_total_us, (uint64_t)us, __ATOMIC_RELAXED);
            done_blks += (uint64_t)b_blks;
        }
    }

    md->complete(kIODirectionIn);
    uint64_t done_bytes = done_blks * (uint64_t)li.block_size;
    if (actual_bytes_out) *actual_bytes_out = done_bytes;
    __atomic_add_fetch(&g41_ufs.stat_reads, 1ULL, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g41_ufs.stat_read_bytes, done_bytes, __ATOMIC_RELAXED);
    return ret;
}

static void g41_trim_ascii(char *dst, const uint8_t *src, size_t len) {
    size_t n = len;
    while (n > 0U && (src[n - 1U] == ' ' || src[n - 1U] == 0U)) --n;
    for (size_t i = 0U; i < n; ++i) {
        uint8_t c = src[i];
        dst[i] = (c >= 32U && c < 127U) ? (char)c : ' ';
    }
    dst[n] = '\0';
}

static const char *g41_fs_kind_name(uint32_t kind) {
    switch (kind) {
    case G41_FS_EXT4:   return "ext4";
    case G41_FS_F2FS:   return "f2fs";
    case G41_FS_APFS:   return "apfs";
    case G41_FS_ZEROED: return "zeroed";
    default:            return "unknown";
    }
}

static void g41_log_userdata_summary(void) {
    if (!g41_ufs.userdata_inspected) return;
    const G41GptPartInfo &ud = g41_ufs.userdata_part;
    const G41FsInfo &fi = g41_ufs.userdata_fs;
    g259_log_str("[UFS-UD] lba=0x"); g35_log_hex32((uint32_t)ud.first_lba);
    g259_log_str(" mib="); g259_log_u32(ud.size_mib);
    g259_log_str(" fs="); g259_log_str(g41_fs_kind_name(fi.kind));
    g259_log_str(" magic=0x"); g35_log_hex32(fi.magic);
    g259_log_str(" bs="); g259_log_u32(fi.block_size);
    g259_log_str(" free_mib="); g259_log_u32(fi.free_mib);
    g259_log_str(" fbe="); g259_log_u32(fi.has_fbe_encrypt ? 1U : 0U);
    g259_log_str(" fde="); g259_log_u32(fi.has_fde_footer ? 1U : 0U);
    g259_log_str(" shngroot="); g259_log_u32(g41_ufs.shngroot.valid ? 1U : 0U);
    if (g41_ufs.shngroot.valid) {
        g259_log_str(" sver="); g259_log_u32(g41_ufs.shngroot.version);
        g259_log_str(" scnt="); g259_log_u32(g41_ufs.shngroot.count);
    }
    if (fi.label[0]) { g259_log_str(" label="); g259_log_str(fi.label); }
    g259_log_str("\r\n");
}

/* Strictly READ-ONLY UFSHCI UIC DME_GET (0x01) — NEVER DME_SET! */
static bool g41_ufs_dme_get_ro(uint32_t mib_attr, uint32_t *out_val) {
    if (!g41_ufs.mmio || !out_val) return false;
    *out_val = 0U;
    if ((g41_ufs_r32(G41_REG_HCS) & G41_HCS_UCRDY) == 0U) return false;
    g41_ufs_w32(G41_REG_IS, G41_IS_UCCS);
    g41_ufs_w32(G41_REG_UICCMDARG1, mib_attr << 16);
    g41_ufs_w32(G41_REG_UICCMDARG2, 0U);
    g41_ufs_w32(G41_REG_UICCMDARG3, 0U);
    __asm__ volatile("dsb sy" ::: "memory");
    g41_ufs_w32(G41_REG_UICCMD, G41_UIC_DME_GET);
    __asm__ volatile("dsb sy" ::: "memory");
    bool done = false;
    for (uint32_t spin = 0U; spin < 4000U; ++spin) {
        if ((g41_ufs_r32(G41_REG_IS) & G41_IS_UCCS) != 0U) { done = true; break; }
        __asm__ volatile("yield" ::: "memory");
    }
    for (uint32_t ms = 0U; !done && ms < 50U; ++ms) {
        IOSleep(1);
        if ((g41_ufs_r32(G41_REG_IS) & G41_IS_UCCS) != 0U) { done = true; break; }
    }
    if (!done) return false;
    g41_ufs_w32(G41_REG_IS, G41_IS_UCCS);
    uint32_t st = g41_ufs_r32(G41_REG_UICCMDARG2) & 0xFFU;
    if (st != 0U) return false;
    *out_val = g41_ufs_r32(G41_REG_UICCMDARG3);
    return true;
}

static void g41_ufs_query_link_ro(void) {
    bool ok = true;
    ok &= g41_ufs_dme_get_ro(G41_MIB_PA_TXGEAR,    &g41_ufs.link_tx_gear);
    ok &= g41_ufs_dme_get_ro(G41_MIB_PA_RXGEAR,    &g41_ufs.link_rx_gear);
    ok &= g41_ufs_dme_get_ro(G41_MIB_PA_HSSERIES,  &g41_ufs.link_hs_series);
    ok &= g41_ufs_dme_get_ro(G41_MIB_PA_PWRMODE,   &g41_ufs.link_pwr_mode);
    (void)g41_ufs_dme_get_ro(G41_MIB_PA_ACTIVE_TX, &g41_ufs.link_tx_lanes);
    (void)g41_ufs_dme_get_ro(G41_MIB_PA_ACTIVE_RX, &g41_ufs.link_rx_lanes);
    g41_ufs.link_queried = ok;
}

static void g41_ufs_log_link(void) {
    g259_log_str("[UFS-LINK] ok="); g259_log_u32(g41_ufs.link_queried ? 1U : 0U);
    g259_log_str(" tx_gear="); g259_log_u32(g41_ufs.link_tx_gear);
    g259_log_str(" rx_gear="); g259_log_u32(g41_ufs.link_rx_gear);
    g259_log_str(" hs_series="); g259_log_u32(g41_ufs.link_hs_series);
    g259_log_str(" pwr=0x"); g35_log_hex32(g41_ufs.link_pwr_mode);
    g259_log_str(" lanes="); g259_log_u32(g41_ufs.link_tx_lanes);
    g259_log_str("/"); g259_log_u32(g41_ufs.link_rx_lanes);
    g259_log_str("\r\n");
}

static void g41_probe_dma64_capability_ro(void) {
    g41_ufs.dma64_ok = false;
    g41_ufs.dma64_test_rc = 0xFFU;
    g41_ufs.dma64_test_pa = 0ULL;
    if (!g41_ufs.luns[0].present || g41_ufs.luns[0].block_size != 4096U) return;

    IOBufferMemoryDescriptor *md = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut | kIOMemoryMapperNone | kIOMemoryPhysicallyContiguous,
        4096U, 4096U);
    if (!md) { g41_ufs.dma64_test_rc = 0xFEU; return; }
    if (md->prepare(kIODirectionInOut) != kIOReturnSuccess) {
        md->release();
        g41_ufs.dma64_test_rc = 0xFDU;
        return;
    }
    uint8_t *cpu = (uint8_t *)md->getBytesNoCopy();
    IOByteCount segLen = 0;
    addr64_t pa = md->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
    g41_ufs.dma64_test_pa = (uint64_t)pa;
    if (cpu && pa && segLen >= 4096U && (pa & 3ULL) == 0ULL) {
        bzero(cpu, 4096U);
        g282_dcache_civac_range(cpu, 4096U);
        uint8_t cdb[16];
        uint32_t cdb_len = 0U, nprdt = 0U, ocs = 0U, st = 0U, us = 0U;
        g41_ufs_build_cdb_read(1ULL, 1U, cdb, &cdb_len);
        uint32_t slot = g41_take_slot();
        G41PrdtEntry *prdt = g41_ufs.slot_prdt[slot];
        (void)g41_ufs_append_prdt(prdt, 1U, &nprdt, (uint64_t)pa, 4096ULL);
        uint32_t rc = g41_submit_scsi_slot_ro(slot, 0U, cdb, cdb_len, 4096U,
                                              prdt, nprdt, 100U, &ocs, &st, &us);
        g41_give_slot(slot);
        g282_dcache_civac_range(cpu, 4096U);
        if (rc == 0U && memcmp(cpu, "EFI PART", 8U) == 0) {
            g41_ufs.dma64_ok = true;
            g41_ufs.dma64_test_rc = 0U;
        } else {
            g41_ufs.dma64_test_rc = (rc != 0U) ? rc : 0xEEU;
        }
    }
    md->complete(kIODirectionInOut);
    md->release();
}

static void g41_inspect_lun0_gpt_and_userdata_ro(void) {
    const G41UfsLunInfo &li = g41_ufs.luns[0];
    if (!li.present || li.block_size != 4096U) return;

    uint8_t *blk = g41_insp_blk;
    uint8_t *foot = g41_insp_foot;

    uint8_t cdb[16];
    uint32_t cdb_len = 0U, ocs = 0U, st = 0U;
    g41_ufs_build_cdb_read(1ULL, 1U, cdb, &cdb_len);
    if (g41_scsi_bounce_ro(0U, cdb, cdb_len, blk, 4096U, &ocs, &st) == 0U) {
        uint64_t part_lba = 0ULL;
        uint32_t num_ent = 0U, ent_sz = 0U;
        if (g41_gpt_parse_header(blk, 4096U, &part_lba, &num_ent, &ent_sz)) {
            uint32_t per_blk = 4096U / ent_sz;
            uint32_t nblks = (num_ent + per_blk - 1U) / per_blk;
            for (uint32_t bi = 0U; bi < nblks; ++bi) {
                g41_ufs_build_cdb_read(part_lba + (uint64_t)bi, 1U, cdb, &cdb_len);
                if (g41_scsi_bounce_ro(0U, cdb, cdb_len, blk, 4096U, &ocs, &st) != 0U) break;
                for (uint32_t ei = 0U; ei < per_blk; ++ei) {
                    G41GptPartInfo pi{};
                    if (!g41_gpt_parse_entry(blk + (size_t)ei * ent_sz, 4096U, &pi)) continue;
                    if (strcmp(pi.name, "userdata") == 0) {
                        g41_ufs.userdata_part = pi;
                    }
                }
            }
        }
    }

    if (g41_ufs.userdata_part.valid) {
        const G41GptPartInfo &ud = g41_ufs.userdata_part;
        bool head_ok = false, foot_ok = false;
        g41_ufs_build_cdb_read(ud.first_lba, 1U, cdb, &cdb_len);
        head_ok = (g41_scsi_bounce_ro(0U, cdb, cdb_len, blk, 4096U, &ocs, &st) == 0U);
        if (ud.last_lba >= ud.first_lba + 4ULL) {
            g41_ufs_build_cdb_read(ud.last_lba - 3ULL, 1U, cdb, &cdb_len);
            foot_ok = (g41_scsi_bounce_ro(0U, cdb, cdb_len, foot, 4096U, &ocs, &st) == 0U);
        }
        if (head_ok) {
            g41_fs_inspect_ro(blk, foot_ok ? foot : nullptr, &g41_ufs.userdata_fs);
            uint64_t ud_bytes = (ud.last_lba - ud.first_lba + 1ULL) * 4096ULL;
            (void)g41_shngroot_parse_ro(blk, ud_bytes, &g41_ufs.shngroot);
            g41_ufs.userdata_inspected = true;
            g41_log_userdata_summary();
        }
    }
}

static bool g41_ufs_hw_init_ro(void) {
    if (g41_ufs.ready) return true;
    if (g41_ufs.init_tried) return false;
    g41_ufs.init_tried = true;
    g41_ufs.fail_step = 1U;
    g259_log_str("[UFS-STEP] 1 mmio\r\n");

    if (!g41_ufs.mmio) {
        g41_ufs.mmio = (volatile uint32_t *)ml_io_map((vm_offset_t)G41_UFS_MMIO_PHYS, (vm_size_t)G41_UFS_MMIO_SIZE);
    }
    if (!g41_ufs.mmio) { g41_ufs.fail_step = 2U; return false; }

    g41_ufs.cap   = g41_ufs_r32(G41_REG_CAP);
    g41_ufs.ver   = g41_ufs_r32(G41_REG_VER);
    g41_ufs.hcs   = g41_ufs_r32(G41_REG_HCS);
    g41_ufs.hce   = g41_ufs_r32(G41_REG_HCE);
    uint32_t dbr  = g41_ufs_r32(G41_REG_UTRLDBR);
    g41_ufs.hwver = g41_ufs_r32(G41_REG_HWVER);

    if (g41_ufs.cap == 0U || g41_ufs.cap == 0xFFFFFFFFU ||
        (g41_ufs.hce & 1U) == 0U || (g41_ufs.hcs & 3U) != 3U || dbr != 0U) {
        g41_ufs.fail_step = 3U;
        g41_ufs.fail_a = g41_ufs.hcs;
        g41_ufs.fail_b = dbr;
        return false;
    }

    uint32_t cap_slots = (g41_ufs.cap & 0x1FU) + 1U;
    g41_ufs.num_slots = (cap_slots < G41_UFS_ACTIVE_SLOTS) ? cap_slots : G41_UFS_ACTIVE_SLOTS;
    if (!g41_ufs.slot_lock) g41_ufs.slot_lock = IOLockAlloc();
    if (!g41_ufs.slot_lock) { g41_ufs.fail_step = 4U; return false; }
    g41_ufs.pool.init(g41_ufs.num_slots);

    uint32_t old_ba  = g41_ufs_r32(G41_REG_UTRLBA);
    uint32_t old_bau = g41_ufs_r32(G41_REG_UTRLBAU);
    uint32_t old_rsr = g41_ufs_r32(G41_REG_UTRLRSR);
    uint32_t sys1    = g41_ufs_r32(G41_REG_SYS1CLK_1US);
    uint32_t cfg1    = g41_ufs_r32(G41_REG_CFG1);
    uint32_t cfg2    = g41_ufs_r32(G41_REG_CFG2);
    uint32_t ie_reg  = g41_ufs_r32(G41_REG_IE);
    g259_log_str("[UFS-STEP] 2 carveout old_utrl=0x"); g35_log_hex32(old_bau);
    g259_log_str("_"); g35_log_hex32(old_ba);
    g259_log_str(" rsr=0x"); g35_log_hex32(old_rsr);
    g259_log_str(" sys1=0x"); g35_log_hex32(sys1);
    g259_log_str(" cfg1=0x"); g35_log_hex32(cfg1);
    g259_log_str(" cfg2=0x"); g35_log_hex32(cfg2);
    g259_log_str(" ie=0x"); g35_log_hex32(ie_reg);
    g259_log_str("\r\n");

    g41_ufs.utrl_pa = G41_UFS_UTRL_PHYS;
    g41_ufs.ucd_pa  = G41_UFS_UCD_PHYS;
    if (!g41_ufs.utrl_va) {
        g41_ufs.utrl_va = (volatile uint32_t *)ml_io_map((vm_offset_t)G41_UFS_UTRL_PHYS, 4096U);
    }
    if (!g41_ufs.ucd_va) {
        g41_ufs.ucd_va  = (volatile uint8_t  *)ml_io_map((vm_offset_t)G41_UFS_UCD_PHYS,
                                                         (vm_size_t)g41_ufs.num_slots * G41_UFS_UCD_STRIDE);
    }
    const size_t bounce_total = (size_t)g41_ufs.num_slots * G41_UFS_BOUNCE_BYTES;
    volatile uint8_t *bva = g41_ufs.bounce_va[0];
    if (!bva) {
        bva = (volatile uint8_t *)ml_io_map((vm_offset_t)G41_UFS_BOUNCE_PHYS, (vm_size_t)bounce_total);
    }
    if (!g41_ufs.utrl_va || !g41_ufs.ucd_va || !bva) {
        g41_ufs.fail_step = 5U;
        return false;
    }
    /* Strict aligned scalar zeroing on Device-nGnRE (NEVER bzero / dc zva!) */
    g41_io_zero_u64((volatile uint8_t *)g41_ufs.utrl_va, 4096U);
    g41_io_zero_u64(bva, bounce_total);
    for (uint32_t s = 0U; s < g41_ufs.num_slots; ++s) {
        g41_ufs.bounce_va[s] = bva + ((size_t)s * G41_UFS_BOUNCE_BYTES);
        g41_ufs.bounce_pa[s] = G41_UFS_BOUNCE_PHYS + ((uint64_t)s * G41_UFS_BOUNCE_BYTES);
    }

    if ((cfg2 & 0xFFU) != 0U) {
        g41_ufs_w32(G41_REG_CFG2, cfg2 & ~0xFFU);
        __asm__ volatile("dsb sy" ::: "memory");
    }

    g259_log_str("[UFS-STEP] 3 utrl takeover pa=0x"); g35_log_hex32((uint32_t)g41_ufs.utrl_pa);
    g259_log_str("\r\n");
    g41_ufs_w32(G41_REG_UTRLRSR, 0U);
    __asm__ volatile("dsb sy" ::: "memory");
    for (int w = 0; w < 1000 && (g41_ufs_r32(G41_REG_UTRLRSR) & 1U) != 0U; ++w) IODelay(1);
    g41_ufs_w32(G41_REG_UTRLBA,  (uint32_t)(g41_ufs.utrl_pa & 0xFFFFFFFFULL));
    g41_ufs_w32(G41_REG_UTRLBAU, (uint32_t)(g41_ufs.utrl_pa >> 32));
    __asm__ volatile("dsb sy" ::: "memory");
    g41_ufs_w32(G41_REG_UTRLRSR, 1U);
    __asm__ volatile("dsb sy" ::: "memory");

    uint32_t nb = g41_ufs_r32(G41_REG_UTRLBA);
    uint32_t nbu = g41_ufs_r32(G41_REG_UTRLBAU);
    uint32_t nrsr = g41_ufs_r32(G41_REG_UTRLRSR);
    if (nb != (uint32_t)(g41_ufs.utrl_pa & 0xFFFFFFFFULL) ||
        nbu != (uint32_t)(g41_ufs.utrl_pa >> 32) || (nrsr & 1U) == 0U) {
        g41_ufs.fail_step = 7U;
        g41_ufs.fail_a = nb;
        g41_ufs.fail_b = nrsr;
        return false;
    }

    g259_log_str("[UFS-STEP] 4 nop\r\n");
    g41_ufs_encode_nop_out(g41_ufs.utrl_va, g41_ufs.ucd_va, g41_ufs.ucd_pa, 1U);
    __asm__ volatile("dsb sy" ::: "memory");
    g41_ufs_w32(G41_REG_IS, 1U);
    g41_ufs_w32(G41_REG_UTRLDBR, 1U);
    __asm__ volatile("dsb sy" ::: "memory");

    uint32_t nop_us = 0U;
    bool nop_ok = g41_wait_slot_done(0U, 200U, &nop_us);
    __asm__ volatile("dsb sy" ::: "memory");
    if (!nop_ok) {
        g41_ufs.fail_step = 8U;
        g41_ufs.fail_a = g41_ufs.utrl_va[2] & 0xFFU;
        g41_ufs.fail_b = g41_ufs_r32(G41_REG_IS);
        g259_log_str("[UFS-NOP-FAIL] w0=0x"); g35_log_hex32(g41_ufs.utrl_va[0]);
        g259_log_str(" w2=0x"); g35_log_hex32(g41_ufs.utrl_va[2]);
        g259_log_str(" w4=0x"); g35_log_hex32(g41_ufs.utrl_va[4]);
        g259_log_str(" w6=0x"); g35_log_hex32(g41_ufs.utrl_va[6]);
        g259_log_str(" dbr=0x"); g35_log_hex32(g41_ufs_r32(G41_REG_UTRLDBR));
        g259_log_str(" hcs=0x"); g35_log_hex32(g41_ufs_r32(G41_REG_HCS));
        g259_log_str(" uecpa=0x"); g35_log_hex32(g41_ufs_r32(G41_REG_UECPA));
        g259_log_str(" uecdl=0x"); g35_log_hex32(g41_ufs_r32(G41_REG_UECDL));
        g259_log_str("\r\n");
        return false;
    }
    uint32_t nop_ocs = g41_ufs.utrl_va[2] & 0xFFU;
    if (nop_ocs != 0U) {
        g41_ufs.fail_step = 9U;
        g41_ufs.fail_a = nop_ocs;
        g41_ufs.fail_b = g41_ufs.ucd_va[G41_UFS_RSP_OFFSET];
        return false;
    }

    g41_ufs.nop_us = nop_us;
    g41_ufs.fail_step = 0U;
    g41_ufs.ready = true;
    g41_ufs_query_link_ro();

    g259_log_str("[UFS-STEP] 5 luns\r\n");
    const uint8_t tur[6]   = { G41_SCSI_TEST_UNIT_READY, 0, 0, 0, 0, 0 };
    const uint8_t inq[6]   = { G41_SCSI_INQUIRY, 0, 0, 0, 36, 0 };
    const uint8_t cap10[10]= { G41_SCSI_READ_CAP_10, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const uint8_t cap16[16]= { G41_SCSI_SERVICE_ACT_IN, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0 };
    alignas(8) uint8_t buf[64];

    for (uint8_t lun = 0U; lun < G41_UFS_MAX_LUNS; ++lun) {
        uint32_t ocs = 0U, st = 0U, rc = 0U;
        for (int tries = 0; tries < 2; ++tries) {
            rc = g41_scsi_bounce_ro(lun, tur, 6U, nullptr, 0U, &ocs, &st);
            if (rc == 0U || rc == 1U) break;
        }
        if (rc == 1U) break;

        bzero(buf, sizeof(buf));
        rc = g41_scsi_bounce_ro(lun, cap10, 10U, buf, 8U, &ocs, &st);
        if (rc != 0U) continue;
        uint32_t last32 = g41_be32(buf, 0U);
        uint32_t blksz  = g41_be32(buf, 4U);
        uint64_t num_blks = (uint64_t)last32 + 1ULL;
        if (last32 == 0xFFFFFFFFU) {
            bzero(buf, sizeof(buf));
            if (g41_scsi_bounce_ro(lun, cap16, 16U, buf, 32U, &ocs, &st) == 0U) {
                num_blks = g41_be64(buf, 0U) + 1ULL;
                blksz    = g41_be32(buf, 8U);
            }
        }
        if (blksz == 0U || (blksz & 511U) != 0U) continue;

        G41UfsLunInfo &li = g41_ufs.luns[lun];
        li.present    = true;
        li.lun        = lun;
        li.block_size = blksz;
        li.num_blocks = num_blks;
        strlcpy(li.vendor, "Qualcomm", sizeof(li.vendor));
        strlcpy(li.product, "MSM8996 UFS2 RO", sizeof(li.product));
        strlcpy(li.revision, "2.0", sizeof(li.revision));

        bzero(buf, sizeof(buf));
        if (g41_scsi_bounce_ro(lun, inq, 6U, buf, 36U, &ocs, &st) == 0U) {
            g41_trim_ascii(li.vendor,   buf + 8U,  8U);
            g41_trim_ascii(li.product,  buf + 16U, 16U);
            g41_trim_ascii(li.revision, buf + 32U, 4U);
        }
    }

    if (!g41_ufs.luns[0].present) {
        g41_ufs.fail_step = 10U;
        return false;
    }

    g259_log_str("[UFS-STEP] 6 dma64\r\n");
    g41_probe_dma64_capability_ro();
    g259_log_str("[UFS-STEP] 7 gpt_ud\r\n");
    g41_inspect_lun0_gpt_and_userdata_ro();
    return true;
}

/* =========================================================================
 * 2. G0345dUfsBlockDevice — Dynamic IOBlockStorageDevice Subclass (READ-ONLY)
 *    Vtable slots 168..189 binary-verified against 20F66 IOStorageFamily
 *    vtable at 0xfffffff005c73f60 (TARGET_OS_OSX == 0, iOS 16.5 arm64).
 * ========================================================================= */
class G0345dUfsBlockDeviceMetaClass : public OSMetaClass {
public:
    static void *operator new(size_t, void *p) { return p; }
    static void operator delete(void *, void *) {}
    static void operator delete(void *, size_t) {}
    G0345dUfsBlockDeviceMetaClass(const OSMetaClass *superMeta);
    OSObject *alloc() const override;
    void noteConstructed() const { instanceConstructed(); }
};

class G0345dUfsBlockDevice : public IOService {
private:
    void    *_expansionData;
    uint8_t  fLun;
    bool     fOnline;
    bool     fIsApfsRamTest;
    const G48ExtentMap *fExtMap;
    uint32_t fBlockSize;
    uint64_t fNumBlocks;
    char     fVendor[16];
    char     fProduct[24];
    char     fRevision[12];
    char     fExtra[40];

public:
    static const G0345dUfsBlockDeviceMetaClass *sMeta;

    G0345dUfsBlockDevice() : IOService(), _expansionData(nullptr), fLun(0U), fOnline(false),
                             fIsApfsRamTest(false), fExtMap(nullptr), fBlockSize(4096U), fNumBlocks(0ULL) {
        fVendor[0] = fProduct[0] = fRevision[0] = fExtra[0] = '\0';
        if (sMeta != nullptr) sMeta->noteConstructed();
    }
    const OSMetaClass *getMetaClass() const override { return sMeta; }
    bool init(OSDictionary *properties = nullptr) override {
        if (!IOService::init(properties)) return false;
        return setProperty("device-type", "Generic");
    }
    void free() override { IOService::free(); }

    void configureLun(const G41UfsLunInfo &li) {
        fLun           = li.lun;
        fBlockSize     = li.block_size;
        fNumBlocks     = li.num_blocks;
        fOnline        = li.present;
        fIsApfsRamTest = false;
        fExtMap        = nullptr;
        strlcpy(fVendor,   li.vendor,   sizeof(fVendor));
        strlcpy(fProduct,  li.product,  sizeof(fProduct));
        strlcpy(fRevision, li.revision, sizeof(fRevision));
        strlcpy(fExtra, "MSM8996 UFS 2.0 READ-ONLY", sizeof(fExtra));
    }

    void configureApfsRamTest(void) {
        fLun           = 0U;
        fBlockSize     = G46_APFS_DISK_BLK_SIZE;
        fNumBlocks     = G46_APFS_DISK_BLOCKS;
        fOnline        = true;
        fIsApfsRamTest = true;
        fExtMap        = nullptr;
        strlcpy(fVendor,   "UniXNU",      sizeof(fVendor));
        strlcpy(fProduct,  "APFS-RAM-RO", sizeof(fProduct));
        strlcpy(fRevision, "R46",         sizeof(fRevision));
        strlcpy(fExtra, "RAM GPT+APFS TEST READ-ONLY", sizeof(fExtra));
    }

    void configureExtentMap(const G48ExtentMap *map, const char *prod) {
        fExtMap        = map;
        fLun           = map ? map->lun : 0U;
        fBlockSize     = G48_BLK_SIZE;
        fNumBlocks     = (map && map->valid) ? map->gpt.total_blocks : 0ULL;
        fOnline        = (map != nullptr && map->valid);
        fIsApfsRamTest = false;
        strlcpy(fVendor,   "UniXNU", sizeof(fVendor));
        strlcpy(fProduct,  prod ? prod : "UFS-APFS-RO", sizeof(fProduct));
        strlcpy(fRevision, "R48", sizeof(fRevision));
        strlcpy(fExtra, "MSM8996 UFS EXT4-EXTENT APFS RO", sizeof(fExtra));
    }

    /* ---- Exact 22 virtual slots (168..189) matching 20F66 IOBlockStorageDevice ---- */
    /* 168 */ virtual IOReturn doEjectMedia(void) { return kIOReturnUnsupported; }
    /* 169 */ virtual IOReturn doFormatMedia(UInt64 byteCapacity __unused) { return kIOReturnNotWritable; }
    /* 170 */ virtual UInt32   doGetFormatCapacities(UInt64 *capacities __unused, UInt32 maxCount __unused) const { return 0U; }
    /* 171 */ virtual IOReturn doSynchronizeCache(void) { return kIOReturnSuccess; }
    /* 172 */ virtual char *   getVendorString(void) { return fVendor; }
    /* 173 */ virtual char *   getProductString(void) { return fProduct; }
    /* 174 */ virtual char *   getRevisionString(void) { return fRevision; }
    /* 175 */ virtual char *   getAdditionalDeviceInfoString(void) { return fExtra; }
    /* 176 */ virtual IOReturn reportBlockSize(UInt64 *blockSize) {
        if (!blockSize) return kIOReturnBadArgument;
        *blockSize = (UInt64)fBlockSize;
        return kIOReturnSuccess;
    }
    /* 177 */ virtual IOReturn reportEjectability(bool *isEjectable) {
        if (!isEjectable) return kIOReturnBadArgument;
        *isEjectable = false;
        return kIOReturnSuccess;
    }
    /* 178 */ virtual IOReturn reportMaxValidBlock(UInt64 *maxBlock) {
        if (!maxBlock) return kIOReturnBadArgument;
        *maxBlock = (fNumBlocks > 0ULL) ? (UInt64)(fNumBlocks - 1ULL) : 0ULL;
        return kIOReturnSuccess;
    }
    /* 179 */ virtual IOReturn reportMediaState(bool *mediaPresent, bool *changedState = nullptr) {
        if (!mediaPresent) return kIOReturnBadArgument;
        *mediaPresent = fOnline;
        if (changedState) *changedState = false;
        return kIOReturnSuccess;
    }
    /* 180 */ virtual IOReturn reportRemovability(bool *isRemovable) {
        if (!isRemovable) return kIOReturnBadArgument;
        *isRemovable = false;
        return kIOReturnSuccess;
    }
    /* 181 */ virtual IOReturn reportWriteProtection(bool *isWriteProtected) {
        if (!isWriteProtected) return kIOReturnBadArgument;
        *isWriteProtected = true;
        return kIOReturnSuccess;
    }
    /* 182 */ virtual IOReturn getWriteCacheState(bool *enabled) {
        if (!enabled) return kIOReturnBadArgument;
        *enabled = false;
        return kIOReturnSuccess;
    }
    /* 183 */ virtual IOReturn setWriteCacheState(bool enabled __unused) { return kIOReturnNotWritable; }
    /* 184 */ virtual IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer,
                                                UInt64 block,
                                                UInt64 nblks,
                                                void *attributes __unused,
                                                G41StorageCompletion *completion) {
        if (!fOnline) return kIOReturnNotReady;
        if (!buffer || !completion || !completion->action || nblks == 0ULL) return kIOReturnBadArgument;
        if (buffer->getDirection() != kIODirectionIn) {
            __atomic_add_fetch(&g41_ufs.stat_write_rejects, 1ULL, __ATOMIC_RELAXED);
            return kIOReturnNotWritable;
        }
        if (fIsApfsRamTest) {
            if (block >= fNumBlocks || nblks > (fNumBlocks - block)) {
                completion->action(completion->target, completion->parameter, kIOReturnBadArgument, 0ULL);
                return kIOReturnSuccess;
            }
            uint8_t *page = (uint8_t *)IOMalloc(G46_APFS_DISK_BLK_SIZE);
            if (!page) {
                completion->action(completion->target, completion->parameter, kIOReturnNoMemory, 0ULL);
                return kIOReturnSuccess;
            }
            uint64_t done = 0ULL;
            for (UInt64 bi = 0ULL; bi < nblks; ++bi) {
                uint32_t lba = (uint32_t)(block + bi);
                bzero(page, G46_APFS_DISK_BLK_SIZE);
                for (uint32_t r = 0U; r < G46_APFS_RUN_COUNT; ++r) {
                    if (g46_apfs_runs[r].lba == lba) {
                        memcpy(page + g46_apfs_runs[r].off,
                               g46_apfs_blob + g46_apfs_runs[r].data_off,
                               g46_apfs_runs[r].len);
                    }
                }
                IOByteCount w = buffer->writeBytes((IOByteCount)done, page, G46_APFS_DISK_BLK_SIZE);
                done += (uint64_t)w;
                if (w != G46_APFS_DISK_BLK_SIZE) break;
            }
            IOFree(page, G46_APFS_DISK_BLK_SIZE);
            IOReturn st = (done == nblks * (uint64_t)G46_APFS_DISK_BLK_SIZE) ? kIOReturnSuccess : kIOReturnIOError;
            completion->action(completion->target, completion->parameter, st, (UInt64)done);
            return kIOReturnSuccess;
        }
        if (fExtMap != nullptr) {
            if (!g41_ufs.ready) return kIOReturnNotReady;
            if (block >= fNumBlocks || nblks > (fNumBlocks - block)) {
                completion->action(completion->target, completion->parameter, kIOReturnBadArgument, 0ULL);
                return kIOReturnSuccess;
            }
            uint8_t *page4k = nullptr;
            uint64_t done_blks = 0ULL;
            IOReturn st = kIOReturnSuccess;
            while (done_blks < nblks) {
                uint64_t cur_lba = (uint64_t)block + done_blks;
                uint64_t cur_md_off = done_blks * (uint64_t)G48_BLK_SIZE;
                if (cur_lba < fExtMap->gpt.first_usable || cur_lba > fExtMap->gpt.last_usable) {
                    if (!page4k) {
                        page4k = (uint8_t *)IOMalloc(G48_BLK_SIZE);
                        if (!page4k) { st = kIOReturnNoMemory; break; }
                    }
                    g48_synth_gpt_render_lba(&fExtMap->gpt, cur_lba, page4k);
                    if (buffer->writeBytes((IOByteCount)cur_md_off, page4k, G48_BLK_SIZE) != G48_BLK_SIZE) {
                        st = kIOReturnIOError;
                        break;
                    }
                    done_blks += 1ULL;
                    continue;
                }
                uint64_t img_blk = cur_lba - fExtMap->gpt.first_usable;
                uint64_t rem_in_part = (fExtMap->gpt.last_usable - cur_lba) + 1ULL;
                uint64_t want = nblks - done_blks;
                if (want > rem_in_part) want = rem_in_part;
                G48TranslateResult tr = g48_extent_map_translate(fExtMap, img_blk, want);
                if (tr.run_blks == 0ULL) { st = kIOReturnIOError; break; }
                if (tr.is_hole) {
                    if (!page4k) {
                        page4k = (uint8_t *)IOMalloc(G48_BLK_SIZE);
                        if (!page4k) { st = kIOReturnNoMemory; break; }
                    }
                    bzero(page4k, G48_BLK_SIZE);
                    bool ok_z = true;
                    for (uint64_t zi = 0ULL; zi < tr.run_blks; ++zi) {
                        IOByteCount off_z = (IOByteCount)(cur_md_off + zi * (uint64_t)G48_BLK_SIZE);
                        if (buffer->writeBytes(off_z, page4k, G48_BLK_SIZE) != G48_BLK_SIZE) {
                            ok_z = false; break;
                        }
                    }
                    if (!ok_z) { st = kIOReturnIOError; break; }
                } else {
                    uint64_t actual = 0ULL;
                    st = g41_ufs_read_md_ro(fExtMap->lun, buffer, tr.phys_lba, tr.run_blks, &actual, cur_md_off);
                    if (st != kIOReturnSuccess || actual != tr.run_blks * (uint64_t)G48_BLK_SIZE) {
                        if (st == kIOReturnSuccess) st = kIOReturnIOError;
                        break;
                    }
                }
                done_blks += tr.run_blks;
            }
            if (page4k) IOFree(page4k, G48_BLK_SIZE);
            completion->action(completion->target, completion->parameter, st, (UInt64)(done_blks * (uint64_t)G48_BLK_SIZE));
            return kIOReturnSuccess;
        }
        if (!g41_ufs.ready) return kIOReturnNotReady;
        uint64_t actual = 0ULL;
        IOReturn st = g41_ufs_read_md_ro(fLun, buffer, (uint64_t)block, (uint64_t)nblks, &actual);
        completion->action(completion->target, completion->parameter, st, (UInt64)actual);
        return kIOReturnSuccess;
    }
    /* 185 */ virtual IOReturn requestIdle(void) { return kIOReturnSuccess; }
    /* 186 */ virtual IOReturn doUnmap(void *extents __unused, UInt32 count __unused, UInt32 opts __unused) {
        return kIOReturnNotWritable;
    }
    /* 187 */ virtual IOReturn doSetPriority(void *extents __unused, UInt32 count __unused, UInt32 prio __unused) {
        return kIOReturnUnsupported;
    }
    /* 188 */ virtual IOReturn doSynchronize(UInt64 block __unused, UInt64 nblks __unused, IOOptionBits opts __unused) {
        return kIOReturnSuccess;
    }
    /* 189 */ virtual IOReturn doGetProvisionStatus(UInt64 block __unused, UInt64 nblks __unused,
                                                    UInt32 *extentsCount __unused, void *extents __unused,
                                                    UInt64 opts __unused) {
        return kIOReturnUnsupported;
    }
};

const G0345dUfsBlockDeviceMetaClass *G0345dUfsBlockDevice::sMeta = nullptr;
alignas(G0345dUfsBlockDeviceMetaClass) static unsigned char g41_ufs_meta_buf[sizeof(G0345dUfsBlockDeviceMetaClass)];

G0345dUfsBlockDeviceMetaClass::G0345dUfsBlockDeviceMetaClass(const OSMetaClass *superMeta)
    : OSMetaClass("G0345dUfsBlockDevice", superMeta, (unsigned int)sizeof(G0345dUfsBlockDevice)) {}

OSObject *G0345dUfsBlockDeviceMetaClass::alloc() const {
    G0345dUfsBlockDevice *obj = new G0345dUfsBlockDevice;
    if (obj && !obj->init(nullptr)) {
        obj->release();
        return nullptr;
    }
    return obj;
}

static void g41_register_native_ufs_ro(IOService *provider) {
    /* Save provider only during early StartIOKitMatching(); bring up UFS safely after COM43 is live */
    g41_ufs_root_provider = provider;
}

static void g41_ufs_publish_block_dev_ro(void) {
    if (g41_ufs_block_dev != nullptr) return;
    g41_ufs.reg_step = 1U;
    if (!g41_ufs_hw_init_ro()) {
        g41_ufs.reg_step = 2U;
        return;
    }
    g41_ufs.reg_step = 3U;
    g259_log_str("[UFS-STEP] 8 register_blk\r\n");

    const OSSymbol *blkSym = OSSymbol::withCStringNoCopy("IOBlockStorageDevice");
    if (!blkSym) { g41_ufs.reg_step = 4U; return; }
    const OSMetaClass *blkMeta = OSMetaClass::getMetaClassWithName(blkSym);
    if (!blkMeta) {
        (void)OSKext::loadKextWithIdentifier("com.apple.iokit.IOStorageFamily", false);
        blkMeta = OSMetaClass::getMetaClassWithName(blkSym);
    }
    blkSym->release();
    if (!blkMeta) { g41_ufs.reg_step = 5U; return; }

    if (G0345dUfsBlockDevice::sMeta == nullptr) {
        void *loadHandle = OSMetaClass::preModLoad("__kernel__");
        if (!loadHandle) { g41_ufs.reg_step = 6U; return; }
        G0345dUfsBlockDeviceMetaClass *mc =
            new (g41_ufs_meta_buf) G0345dUfsBlockDeviceMetaClass(blkMeta);
        G0345dUfsBlockDevice::sMeta = mc;
        if (OSMetaClass::postModLoad(loadHandle) != kOSReturnSuccess) {
            g41_ufs.reg_step = 7U;
            return;
        }
    }

    G0345dUfsBlockDevice *dev = new G0345dUfsBlockDevice;
    if (!dev || !dev->init(nullptr)) {
        if (dev) dev->release();
        g41_ufs.reg_step = 8U;
        return;
    }
    dev->configureLun(g41_ufs.luns[0]);
    dev->setName("NativeUfs8996LUN0");
    dev->setProperty("IOClass", "G0345dUfsBlockDevice");
    dev->setProperty("ReadOnly", kOSBooleanTrue);

    OSDictionary *devChars = OSDictionary::withCapacity(1);
    OSString *ssd = OSString::withCString("Solid State");
    if (devChars && ssd && devChars->setObject("Medium Type", ssd)) {
        dev->setProperty("Device Characteristics", devChars);
    }
    OSSafeReleaseNULL(ssd);
    OSSafeReleaseNULL(devChars);

    OSDictionary *protoChars = OSDictionary::withCapacity(2);
    OSString *bus = OSString::withCString("UFS");
    OSString *loc = OSString::withCString("Internal");
    if (protoChars && bus && loc) {
        protoChars->setObject("Physical Interconnect", bus);
        protoChars->setObject("Physical Interconnect Location", loc);
        dev->setProperty("Protocol Characteristics", protoChars);
    }
    OSSafeReleaseNULL(loc);
    OSSafeReleaseNULL(bus);
    OSSafeReleaseNULL(protoChars);

    IOService *provider = g41_ufs_root_provider;
    if (provider && !dev->attach(provider)) {
        dev->release();
        g41_ufs.reg_step = 9U;
        return;
    }
    if (!dev->start(provider)) {
        if (provider) dev->detach(provider);
        dev->release();
        g41_ufs.reg_step = 10U;
        return;
    }
    g41_ufs_block_dev = dev;
    dev->registerService();
    g41_ufs.reg_step = 11U;
    /* Give IOKit matching thread a brief window so IOBlockStorageDriver + IOGUIDPartitionScheme attach */
    IOSleep(250);
    g259_log_str("[UFS-STEP] 9 done\r\n");
}

/* =========================================================================
 * 3. Async Console Diagnostics ('U' command): Bring-up + IOMedia + Verify
 * ========================================================================= */
static void g41_dump_iomedia_tree(IORegistryEntry *node, uint32_t depth) {
    if (!node || depth > 6U) return;
    if (node->metaCast("IOMedia")) {
        OSString *bsd = OSDynamicCast(OSString, node->getProperty(kIOBSDNameKey));
        OSNumber *sz  = OSDynamicCast(OSNumber, node->getProperty("Size"));
        OSBoolean *wr = OSDynamicCast(OSBoolean, node->getProperty("Writable"));
        OSBoolean *wh = OSDynamicCast(OSBoolean, node->getProperty("Whole"));
        g259_log_str("[UFS-MEDIA] name="); g259_log_str(node->getName() ? node->getName() : "?");
        g259_log_str(" bsd="); g259_log_str(bsd ? bsd->getCStringNoCopy() : "none");
        g259_log_str(" mib="); g259_log_u32(sz ? (uint32_t)(sz->unsigned64BitValue() >> 20) : 0U);
        g259_log_str(" wr="); g259_log_u32((wr && wr->isTrue()) ? 1U : 0U);
        g259_log_str(" whole="); g259_log_u32((wh && wh->isTrue()) ? 1U : 0U);
        g259_log_str("\r\n");
    }
    OSIterator *it = node->getChildIterator(gIOServicePlane);
    if (!it) return;
    while (OSObject *obj = it->getNextObject()) {
        IORegistryEntry *ch = OSDynamicCast(IORegistryEntry, obj);
        if (ch) g41_dump_iomedia_tree(ch, depth + 1U);
    }
    it->release();
}

static uint32_t g41_fnv1a(const uint8_t *p, size_t n) {
    uint32_t h = 2166136261U;
    for (size_t i = 0U; i < n; ++i) {
        h ^= (uint32_t)p[i];
        h *= 16777619U;
    }
    return h;
}

/* =========================================================================
 * 3b. Official ufs.md Read-Only Multi-Size / Multi-QD Concurrent Benchmark
 *     Exercises all 8 hardware UTRL slots via 8 concurrent XNU kernel threads.
 * ========================================================================= */
struct G46BenchCtx {
    IOLock   *lock;
    uint32_t  workers;
    uint32_t  ready;
    uint32_t  go;
    uint32_t  done;
    uint64_t  base_lba;
    uint64_t  span_blks;
    uint32_t  nblks;
    uint32_t  ops_per_worker;
    bool      random;
    volatile uint32_t errors;
    IOBufferMemoryDescriptor *mds[G41_UFS_ACTIVE_SLOTS];
};

struct G46BenchWorkerArg {
    G46BenchCtx *ctx;
    uint32_t     id;
};

static void g46_bench_worker(void *param, wait_result_t __unused wr) {
    G46BenchWorkerArg *a = (G46BenchWorkerArg *)param;
    G46BenchCtx *c = a->ctx;
    uint32_t id = a->id;
    IOBufferMemoryDescriptor *md = c->mds[id];

    IOLockLock(c->lock);
    c->ready++;
    if (c->ready == c->workers) IOLockWakeup(c->lock, &c->ready, true);
    while (!c->go) IOLockSleep(c->lock, &c->go, THREAD_UNINT);
    IOLockUnlock(c->lock);

    uint64_t rng = 0x9e3779b97f4a7c15ULL ^ ((uint64_t)(id + 1U) * 0xbf58476d1ce4e5b9ULL);
    uint64_t max_off = (c->span_blks > c->nblks) ? (c->span_blks - c->nblks) : 1ULL;
    for (uint32_t op = 0U; op < c->ops_per_worker; ++op) {
        uint64_t off = 0ULL;
        if (c->random) {
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            off = ((rng * 2685821657736338717ULL) % max_off) & ~((uint64_t)c->nblks - 1ULL);
        } else {
            off = (((uint64_t)id * c->ops_per_worker + op) * (uint64_t)c->nblks) % max_off;
        }
        uint64_t got = 0ULL;
        IOReturn r = g41_ufs_read_md_ro(0U, md, c->base_lba + off, (uint64_t)c->nblks, &got);
        if (r != kIOReturnSuccess || got != (uint64_t)c->nblks * 4096ULL) {
            __atomic_add_fetch(&c->errors, 1U, __ATOMIC_RELAXED);
        }
    }

    IOLockLock(c->lock);
    c->done++;
    if (c->done == c->workers) IOLockWakeup(c->lock, &c->done, true);
    IOLockUnlock(c->lock);
    thread_terminate(current_thread());
}

static void g46_bench_run_one(G46BenchCtx *c, const char *label,
                              uint32_t qd, uint32_t nblks, uint32_t ops_per_w, bool rnd) {
    c->workers        = qd;
    c->ready          = 0U;
    c->go             = 0U;
    c->done           = 0U;
    c->nblks          = nblks;
    c->ops_per_worker = ops_per_w;
    c->random         = rnd;
    c->errors         = 0U;

    uint64_t t0 = 0ULL;
    if (qd == 1U) {
        t0 = g41_now_ticks();
        uint64_t rng = 0x243f6a8885a308d3ULL ^ ((uint64_t)nblks << 8);
        uint64_t max_off = (c->span_blks > nblks) ? (c->span_blks - nblks) : 1ULL;
        for (uint32_t op = 0U; op < ops_per_w; ++op) {
            uint64_t off = 0ULL;
            if (rnd) {
                rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
                off = ((rng * 2685821657736338717ULL) % max_off) & ~((uint64_t)nblks - 1ULL);
            } else {
                off = ((uint64_t)op * (uint64_t)nblks) % max_off;
            }
            uint64_t got = 0ULL;
            IOReturn r = g41_ufs_read_md_ro(0U, c->mds[0], c->base_lba + off, (uint64_t)nblks, &got);
            if (r != kIOReturnSuccess || got != (uint64_t)nblks * 4096ULL) c->errors++;
        }
    } else {
        static G46BenchWorkerArg wargs[G41_UFS_ACTIVE_SLOTS];
        for (uint32_t i = 0U; i < qd; ++i) {
            wargs[i].ctx = c;
            wargs[i].id  = i;
            thread_t th = THREAD_NULL;
            if (kernel_thread_start(g46_bench_worker, &wargs[i], &th) == KERN_SUCCESS && th != THREAD_NULL) {
                thread_deallocate(th);
            } else {
                c->errors++;
                return;
            }
        }
        IOLockLock(c->lock);
        while (c->ready < qd) IOLockSleep(c->lock, &c->ready, THREAD_UNINT);
        t0 = g41_now_ticks();
        c->go = 1U;
        IOLockWakeup(c->lock, &c->go, false);
        while (c->done < qd) IOLockSleep(c->lock, &c->done, THREAD_UNINT);
        IOLockUnlock(c->lock);
    }
    uint32_t us = g41_elapsed_us(t0);
    if (us == 0U) us = 1U;
    uint32_t total_ops = qd * ops_per_w;
    uint64_t total_bytes = (uint64_t)total_ops * (uint64_t)nblks * 4096ULL;
    /* MB/s * 10 (decimal MB = 1,000,000 bytes -> bytes * 10 / us) */
    uint32_t mbps_x10 = (uint32_t)((total_bytes * 10ULL) / (uint64_t)us);
    uint32_t iops     = (uint32_t)(((uint64_t)total_ops * 1000000ULL) / (uint64_t)us);
    g259_log_str("[UFS-BENCH] mode="); g259_log_str(label);
    g259_log_str(" qd="); g259_log_u32(qd);
    g259_log_str(" ops="); g259_log_u32(total_ops);
    g259_log_str(" kib="); g259_log_u32((uint32_t)(total_bytes >> 10));
    g259_log_str(" us="); g259_log_u32(us);
    g259_log_str(" mbps="); g259_log_u32(mbps_x10 / 10U);
    g259_log_str("."); g259_log_u32(mbps_x10 % 10U);
    g259_log_str(" iops="); g259_log_u32(iops);
    g259_log_str(" err="); g259_log_u32(c->errors);
    g259_log_str("\r\n");
}

static void g46_ufs_run_bench_ro(void) {
    if (g46_bench_ran || !g41_ufs.ready || !g41_ufs.userdata_part.valid) return;
    g46_bench_ran = true;

    G46BenchCtx ctx = {};
    ctx.lock = IOLockAlloc();
    if (!ctx.lock) return;
    ctx.base_lba  = g41_ufs.userdata_part.first_lba;
    uint64_t ud_blks = g41_ufs.userdata_part.last_lba - g41_ufs.userdata_part.first_lba + 1ULL;
    ctx.span_blks = (ud_blks > 65536ULL) ? 65536ULL : ud_blks; /* cap read-only span to 256 MiB */

    uint32_t alloc_ok = 0U;
    for (uint32_t i = 0U; i < G41_UFS_ACTIVE_SLOTS; ++i) {
        ctx.mds[i] = IOBufferMemoryDescriptor::inTaskWithOptions(
            kernel_task, kIODirectionIn | kIOMemoryMapperNone, 128U * 4096U, 4096U);
        if (!ctx.mds[i]) break;
        alloc_ok++;
    }
    if (alloc_ok == G41_UFS_ACTIVE_SLOTS) {
        /* Official ufs.md matrix: 4K / 16K / 128K / 512K sequential & random at QD1 and QD8 */
        g46_bench_run_one(&ctx, "seq4k",   1U,   1U, 128U, false);
        g46_bench_run_one(&ctx, "rand4k",  1U,   1U, 128U, true);
        g46_bench_run_one(&ctx, "seq16k",  1U,   4U,  64U, false);
        g46_bench_run_one(&ctx, "rand16k", 1U,   4U,  64U, true);
        g46_bench_run_one(&ctx, "seq128k", 1U,  32U,  32U, false);
        g46_bench_run_one(&ctx, "seq512k", 1U, 128U,  16U, false);
        g46_bench_run_one(&ctx, "rand4k",  8U,   1U,  64U, true);
        g46_bench_run_one(&ctx, "rand16k", 8U,   4U,  32U, true);
        g46_bench_run_one(&ctx, "seq128k", 8U,  32U,  16U, false);
        g46_bench_run_one(&ctx, "seq512k", 8U, 128U,   8U, false);
    }
    for (uint32_t i = 0U; i < alloc_ok; ++i) ctx.mds[i]->release();
    IOLockFree(ctx.lock);
}

/* =========================================================================
 * 3c. Stage B3 / R46 — Pure-RAM Read-Only APFS Container → Volume → Live VFS
 *     Mount & File Readback Qualification (ZERO UFS writes!)
 * ========================================================================= */
static void g46_dump_apfs_tree(IORegistryEntry *node, uint32_t depth,
                               bool *found, uint32_t *out_maj, uint32_t *out_min,
                               char out_bsd[32]) {
    if (!node || depth > 8U) return;
    const char *cls = node->getMetaClass() ? node->getMetaClass()->getClassName() : "?";
    if (node->metaCast("IOMedia") || depth <= 5U) {
        OSString *bsd  = OSDynamicCast(OSString, node->getProperty(kIOBSDNameKey));
        OSString *uuid = OSDynamicCast(OSString, node->getProperty("UUID"));
        OSString *fn   = OSDynamicCast(OSString, node->getProperty("FullName"));
        OSString *cnt  = OSDynamicCast(OSString, node->getProperty("Content"));
        OSNumber *maj  = OSDynamicCast(OSNumber, node->getProperty(kIOBSDMajorKey));
        OSNumber *min  = OSDynamicCast(OSNumber, node->getProperty(kIOBSDMinorKey));
        g259_log_str("[APFS-TREE] d="); g259_log_u32(depth);
        g259_log_str(" cls="); g259_log_str(cls);
        g259_log_str(" name="); g259_log_str(node->getName() ? node->getName() : "?");
        if (bsd)  { g259_log_str(" bsd="); g259_log_str(bsd->getCStringNoCopy()); }
        if (cnt)  { g259_log_str(" content="); g259_log_str(cnt->getCStringNoCopy()); }
        if (fn)   { g259_log_str(" full="); g259_log_str(fn->getCStringNoCopy()); }
        if (uuid) {
            g259_log_str(" uuid="); g259_log_str(uuid->getCStringNoCopy());
            if (found && !*found && bsd && maj && min &&
                strcmp(uuid->getCStringNoCopy(), G46_APFS_VOL_UUID) == 0) {
                *found = true;
                *out_maj = maj->unsigned32BitValue();
                *out_min = min->unsigned32BitValue();
                strlcpy(out_bsd, bsd->getCStringNoCopy(), 32U);
            }
        }
        g259_log_str("\r\n");
    }
    OSIterator *it = node->getChildIterator(gIOServicePlane);
    if (!it) return;
    while (OSObject *obj = it->getNextObject()) {
        IORegistryEntry *ch = OSDynamicCast(IORegistryEntry, obj);
        if (ch) g46_dump_apfs_tree(ch, depth + 1U, found, out_maj, out_min, out_bsd);
    }
    it->release();
}

static void g46_run_apfs_ram_mount_test(void) {
    if (g46_apfs_probe_ran) {
        g259_log_str("[APFS-VFS] vfs="); g259_log_u32(g46_apfs_last_vfs);
        g259_log_str(" dev="); g259_log_str(g46_apfs_last_dev[0] ? g46_apfs_last_dev : "none");
        g259_log_str(" stage="); g259_log_u32(g46_apfs_last_stage);
        g259_log_str(" rc="); g259_log_u32((uint32_t)g46_apfs_last_rc);
        g259_log_str(" bytes="); g259_log_u32(g46_apfs_last_bytes);
        g259_log_str(" match="); g259_log_u32(g46_apfs_last_match);
        g259_log_str("\r\n");
        return;
    }
    g46_apfs_probe_ran = true;

    if (!g46_apfs_ram_dev && G0345dUfsBlockDevice::sMeta != nullptr) {
        G0345dUfsBlockDevice *dev = new G0345dUfsBlockDevice;
        if (dev && dev->init(nullptr)) {
            dev->configureApfsRamTest();
            dev->setName("UniXNUApfsRamTest");
            dev->setProperty("IOClass", "G0345dUfsBlockDevice");
            dev->setProperty("ReadOnly", kOSBooleanTrue);

            OSDictionary *devChars = OSDictionary::withCapacity(1);
            OSString *ssd = OSString::withCString("Solid State");
            if (devChars && ssd && devChars->setObject("Medium Type", ssd)) {
                dev->setProperty("Device Characteristics", devChars);
            }
            OSSafeReleaseNULL(ssd);
            OSSafeReleaseNULL(devChars);

            IOService *provider = g41_ufs_root_provider;
            if ((!provider || dev->attach(provider)) && dev->start(provider)) {
                g46_apfs_ram_dev = dev;
                dev->registerService();
            } else {
                if (provider) dev->detach(provider);
                dev->release();
            }
        } else if (dev) {
            dev->release();
        }
    }

    if (!g46_apfs_ram_dev) {
        g259_log_str("[APFS-VFS] ram_dev=0\r\n");
        return;
    }

    /* Wait up to 3.0s for IOGUIDPartitionScheme -> AppleAPFSContainerScheme -> AppleAPFSVolume -> BSD Name */
    bool found = false;
    uint32_t maj = 0U, min = 0U;
    char bsd_name[32] = {};
    for (uint32_t w = 0U; w < 30U && !found; ++w) {
        IOSleep(100);
        OSDictionary *matching = IOService::serviceMatching("IOMedia");
        OSDictionary *props = OSDictionary::withCapacity(1);
        OSString *want = OSString::withCString(G46_APFS_VOL_UUID);
        if (matching && props && want &&
            props->setObject("UUID", want) && matching->setObject("IOPropertyMatch", props)) {
            OSIterator *it = IOService::getMatchingServices(matching);
            if (it) {
                while (OSObject *o = it->getNextObject()) {
                    IOService *m = OSDynamicCast(IOService, o);
                    if (!m) continue;
                    OSString *b = OSDynamicCast(OSString, m->getProperty(kIOBSDNameKey));
                    OSNumber *mj = OSDynamicCast(OSNumber, m->getProperty(kIOBSDMajorKey));
                    OSNumber *mn = OSDynamicCast(OSNumber, m->getProperty(kIOBSDMinorKey));
                    if (b && mj && mn) {
                        found = true;
                        maj = mj->unsigned32BitValue();
                        min = mn->unsigned32BitValue();
                        strlcpy(bsd_name, b->getCStringNoCopy(), sizeof(bsd_name));
                        break;
                    }
                }
                it->release();
            }
        }
        OSSafeReleaseNULL(want);
        OSSafeReleaseNULL(props);
        OSSafeReleaseNULL(matching);
    }

    /* Dump full IOMedia hierarchy under UniXNUApfsRamTest (GPT -> APFS Container -> APFS Volume) */
    g46_dump_apfs_tree(g46_apfs_ram_dev, 0U, &found, &maj, &min, bsd_name);

    char devpath[48] = {};
    if (found) {
        snprintf(devpath, sizeof(devpath), "/dev/%s", bsd_name);
        strlcpy(g46_apfs_last_dev, devpath, sizeof(g46_apfs_last_dev));
    }

    char readbuf[80];
    bzero(readbuf, sizeof(readbuf));
    uint32_t stage = 0U, nbytes = 0U, vfs_ok = 0U;
    int rc = g46_apfs_vfs_probe(maj, min, found ? devpath : nullptr,
                                G46_APFS_TEST_FILE, readbuf, 64U,
                                &stage, &nbytes, &vfs_ok);
    uint32_t match = (rc == 0 && nbytes == G46_APFS_TEST_LEN &&
                      memcmp(readbuf, G46_APFS_TEST_EXPECT, G46_APFS_TEST_LEN) == 0) ? 1U : 0U;

    /* Sanitize trailing newline for clean serial log */
    for (uint32_t i = 0U; i < sizeof(readbuf); ++i) {
        if (readbuf[i] == '\r' || readbuf[i] == '\n') readbuf[i] = '\0';
    }
    g46_apfs_last_vfs   = vfs_ok;
    g46_apfs_last_stage = stage;
    g46_apfs_last_rc    = rc;
    g46_apfs_last_bytes = nbytes;
    g46_apfs_last_match = match;
    strlcpy(g46_apfs_last_text, readbuf, sizeof(g46_apfs_last_text));

    g259_log_str("[APFS-VFS] vfs="); g259_log_u32(vfs_ok);
    g259_log_str(" dev="); g259_log_str(found ? devpath : "none");
    g259_log_str(" maj="); g259_log_u32(maj);
    g259_log_str(" min="); g259_log_u32(min);
    g259_log_str(" stage="); g259_log_u32(stage);
    g259_log_str(" rc="); g259_log_u32((uint32_t)rc);
    g259_log_str(" bytes="); g259_log_u32(nbytes);
    g259_log_str(" match="); g259_log_u32(match);
    if (readbuf[0]) { g259_log_str(" text=\""); g259_log_str(readbuf); g259_log_str("\""); }
    g259_log_str("\r\n");

    /* If APFS volume mount didn't reach stage 7, dump recent kernel IOLog/msgbuf for exact APFS diagnostic */
    if (stage < 7U) {
        char mbuf[2048];
        uint32_t mlen = g46_dump_msgbuf_tail(mbuf, sizeof(mbuf) - 1U);
        if (mlen > 0U) {
            mbuf[mlen] = '\0';
            g259_log_str("[APFS-MSGBUF-BEGIN]\r\n");
            g259_log_str(mbuf);
            g259_log_str("\r\n[APFS-MSGBUF-END]\r\n");
        }
    }
}


/* =========================================================================
 * 3d. Stage B4a / R48 — Strictly Read-Only Ext4-Extent Virtual APFS Disks
 *     Resolves /unixnu/sysos.apfs & /unixnu/os.apfs inside userdata ext4,
 *     publishes zero-copy 64-bit UFS DMA IOBlockStorageDevices with in-RAM
 *     synthetic GPT wrappers, and live-mounts authentic 20F66 APFS volumes!
 * ========================================================================= */
struct G48UfsPartReadCtx {
    uint8_t  lun;
    uint64_t part_first_lba;
    uint64_t part_blocks_4k;
};

static bool g48_ufs_read_part_blk_ro(void *vctx, uint64_t rel_blk4k, uint8_t out_4k[G48_BLK_SIZE]) {
    G48UfsPartReadCtx *c = (G48UfsPartReadCtx *)vctx;
    if (!c || !g41_ufs.ready || rel_blk4k >= c->part_blocks_4k) return false;
    uint64_t abs_lba = c->part_first_lba + rel_blk4k;
    uint8_t cdb[16];
    uint32_t cdb_len = 0U;
    g41_ufs_build_cdb_read(abs_lba, 1U, cdb, &cdb_len);
    uint32_t ocs = 0U, st = 0U;
    return g41_scsi_bounce_ro(c->lun, cdb, cdb_len, out_4k, G48_BLK_SIZE, &ocs, &st) == 0U;
}

struct G48RealVolState {
    bool          attempted;
    bool          map_ok;
    bool          vol_found;
    bool          mounted_ok;
    G48ExtentMap *map;
    IOService    *dev;
    uint32_t      stage;
    uint32_t      vfs_ok;
    int           rc;
    uint32_t      maj;
    uint32_t      min;
    char          bsd[32];
    char          vol_name[64];
    char          vol_uuid[48];
    char          summary[192];
};

static bool g48_real_apfs_ran = false;
static G48RealVolState g48_vol_state[2] = {};

static void g48_find_apfs_vol_under(IORegistryEntry *node, uint32_t depth,
                                    bool dump_tree, const char *tag,
                                    bool *found, uint32_t *out_maj, uint32_t *out_min,
                                    char out_bsd[32], char out_uuid[48], char out_name[64]) {
    if (!node || depth > 8U) return;
    const char *cls = node->getMetaClass() ? node->getMetaClass()->getClassName() : "?";
    OSString *bsd  = OSDynamicCast(OSString, node->getProperty(kIOBSDNameKey));
    OSString *uuid = OSDynamicCast(OSString, node->getProperty("UUID"));
    OSString *fn   = OSDynamicCast(OSString, node->getProperty("FullName"));
    OSString *cnt  = OSDynamicCast(OSString, node->getProperty("Content"));
    OSNumber *maj  = OSDynamicCast(OSNumber, node->getProperty(kIOBSDMajorKey));
    OSNumber *min  = OSDynamicCast(OSNumber, node->getProperty(kIOBSDMinorKey));
    OSBoolean *sld = OSDynamicCast(OSBoolean, node->getProperty("Sealed"));
    if (dump_tree && (node->metaCast("IOMedia") || depth <= 5U)) {
        g259_log_str("[APFS-REAL-TREE] tag="); g259_log_str(tag);
        g259_log_str(" d="); g259_log_u32(depth);
        g259_log_str(" cls="); g259_log_str(cls);
        g259_log_str(" name="); g259_log_str(node->getName() ? node->getName() : "?");
        if (bsd)  { g259_log_str(" bsd="); g259_log_str(bsd->getCStringNoCopy()); }
        if (cnt)  { g259_log_str(" content="); g259_log_str(cnt->getCStringNoCopy()); }
        if (fn)   { g259_log_str(" full="); g259_log_str(fn->getCStringNoCopy()); }
        if (sld)  { g259_log_str(" sealed="); g259_log_u32(sld->isTrue() ? 1U : 0U); }
        if (uuid) { g259_log_str(" uuid="); g259_log_str(uuid->getCStringNoCopy()); }
        g259_log_str("\r\n");
    }
    if (found && !*found && node->metaCast("AppleAPFSVolume") && bsd && maj && min) {
        *found = true;
        *out_maj = maj->unsigned32BitValue();
        *out_min = min->unsigned32BitValue();
        strlcpy(out_bsd, bsd->getCStringNoCopy(), 32U);
        if (uuid) strlcpy(out_uuid, uuid->getCStringNoCopy(), 48U);
        if (fn) strlcpy(out_name, fn->getCStringNoCopy(), 64U);
        else if (node->getName()) strlcpy(out_name, node->getName(), 64U);
    }
    OSIterator *it = node->getChildIterator(gIOServicePlane);
    if (!it) return;
    while (OSObject *obj = it->getNextObject()) {
        IORegistryEntry *ch = OSDynamicCast(IORegistryEntry, obj);
        if (ch) g48_find_apfs_vol_under(ch, depth + 1U, dump_tree, tag,
                                        found, out_maj, out_min, out_bsd, out_uuid, out_name);
    }
    it->release();
}

static bool g48_buf_contains(const char *buf, uint32_t len, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0U || len < nlen) return false;
    for (uint32_t i = 0U; i + (uint32_t)nlen <= len; ++i) {
        if (memcmp(buf + i, needle, nlen) == 0) return true;
    }
    return false;
}

static void g48_log_vol_cached(const char *tag, const G48RealVolState &vs) {
    if (vs.map && vs.map->valid) {
        g259_log_str("[EXT4-MAP] tag="); g259_log_str(tag);
        g259_log_str(" st="); g259_log_u32(vs.map->status);
        g259_log_str(" ino="); g259_log_u32(vs.map->inode_num);
        g259_log_str(" mib="); g259_log_u32((uint32_t)(vs.map->file_bytes >> 20));
        g259_log_str(" raw="); g259_log_u32(vs.map->raw_leaf_extents);
        g259_log_str(" ext="); g259_log_u32(vs.map->extent_count);
        g259_log_str(" lba0=0x"); g35_log_hex32((uint32_t)(vs.map->extents[0].phys_blk + vs.map->part_first_lba));
        g259_log_str("\r\n");
    } else {
        g259_log_str("[EXT4-MAP] tag="); g259_log_str(tag);
        g259_log_str(" st="); g259_log_u32(vs.map ? vs.map->status : 99U);
        g259_log_str(" ok=0\r\n");
    }
    g259_log_str("[APFS-REAL] tag="); g259_log_str(tag);
    g259_log_str(" vfs="); g259_log_u32(vs.vfs_ok);
    g259_log_str(" dev=/dev/"); g259_log_str(vs.bsd[0] ? vs.bsd : "none");
    g259_log_str(" stage="); g259_log_u32(vs.stage);
    g259_log_str(" rc="); g259_log_u32((uint32_t)vs.rc);
    if (vs.vol_name[0]) { g259_log_str(" vol="); g259_log_str(vs.vol_name); }
    if (vs.summary[0])  { g259_log_str(" "); g259_log_str(vs.summary); }
    g259_log_str("\r\n");
}

static void g48_run_real_apfs_volumes_ro(void) {
    static const char *const kTags[2]      = { "sysos", "os" };
    static const char *const kRelPaths[2]  = { "/unixnu/sysos.apfs", "/unixnu/os.apfs" };
    static const char *const kDevNames[2]  = { "UniXNUSysOS", "UniXNUOS" };
    static const char *const kPartNames[2] = { "UniXNU SystemOS", "UniXNU OS" };
    static const char *const kProdNames[2] = { "UFS-SYSOS-RO", "UFS-OS-RO" };
    static const char *const kMntNames[2]  = { "/dev/apfs-sysos", "/dev/apfs-os" };

    if (g48_real_apfs_ran) {
        for (uint32_t i = 0U; i < 2U; ++i) g48_log_vol_cached(kTags[i], g48_vol_state[i]);
        g49_log_status_lines();
        return;
    }
    g48_real_apfs_ran = true;

    if (!g41_ufs.ready || !g41_ufs.userdata_part.valid ||
        G0345dUfsBlockDevice::sMeta == nullptr) {
        g259_log_str("[EXT4-MAP] skip=1 ready="); g259_log_u32(g41_ufs.ready ? 1U : 0U);
        g259_log_str(" ud="); g259_log_u32(g41_ufs.userdata_part.valid ? 1U : 0U);
        g259_log_str("\r\n");
        return;
    }

    {
        uint32_t zrc = (uint32_t)OSKext::loadKextWithIdentifier(
            "com.apple.AppleFSCompression.AppleFSCompressionTypeZlib", false);
        g259_log_str("[APFS-REAL] decmpfs_zlib_load=0x"); g35_log_hex32(zrc); g259_log_str("\r\n");
    }

    G48Ext4Scratch *scratch = (G48Ext4Scratch *)IOMalloc(sizeof(G48Ext4Scratch));
    if (!scratch) {
        g259_log_str("[EXT4-MAP] oom=1\r\n");
        return;
    }

    G48UfsPartReadCtx rctx = {
        0U,
        g41_ufs.userdata_part.first_lba,
        g41_ufs.userdata_part.last_lba - g41_ufs.userdata_part.first_lba + 1ULL
    };

    for (uint32_t i = 0U; i < 2U; ++i) {
        G48RealVolState &vs = g48_vol_state[i];
        bzero(&vs, sizeof(vs));
        vs.attempted = true;
        vs.rc = -1;

        G48ExtentMap *map = (G48ExtentMap *)IOMalloc(sizeof(G48ExtentMap));
        if (!map) continue;
        vs.map = map;

        G48Ext4Status st = g48_ext4_resolve_apfs_file(
            g48_ufs_read_part_blk_ro, &rctx, 0U,
            rctx.part_first_lba, rctx.part_blocks_4k,
            kRelPaths[i], kPartNames[i], scratch, map);
        if (st != G48_OK || !map->valid) {
            g48_log_vol_cached(kTags[i], vs);
            continue;
        }
        vs.map_ok = true;

        G0345dUfsBlockDevice *dev = new G0345dUfsBlockDevice;
        if (dev && dev->init(nullptr)) {
            dev->configureExtentMap(map, kProdNames[i]);
            dev->setName(kDevNames[i]);
            dev->setProperty("IOClass", "G0345dUfsBlockDevice");
            dev->setProperty("ReadOnly", kOSBooleanTrue);

            OSDictionary *devChars = OSDictionary::withCapacity(1);
            OSString *ssd = OSString::withCString("Solid State");
            if (devChars && ssd && devChars->setObject("Medium Type", ssd)) {
                dev->setProperty("Device Characteristics", devChars);
            }
            OSSafeReleaseNULL(ssd);
            OSSafeReleaseNULL(devChars);

            IOService *provider = g41_ufs_root_provider;
            if ((!provider || dev->attach(provider)) && dev->start(provider)) {
                vs.dev = dev;
                dev->registerService();
            } else {
                if (provider) dev->detach(provider);
                dev->release();
            }
        } else if (dev) {
            dev->release();
        }
        if (!vs.dev) {
            g48_log_vol_cached(kTags[i], vs);
            continue;
        }

        /* Wait up to 6.0s for IOGUIDPartitionScheme -> AppleAPFSContainerScheme -> AppleAPFSVolume */
        for (uint32_t w = 0U; w < 60U && !vs.vol_found; ++w) {
            IOSleep(100);
            g48_find_apfs_vol_under(vs.dev, 0U, false, kTags[i],
                                    &vs.vol_found, &vs.maj, &vs.min,
                                    vs.bsd, vs.vol_uuid, vs.vol_name);
        }
        g48_find_apfs_vol_under(vs.dev, 0U, true, kTags[i],
                                &vs.vol_found, &vs.maj, &vs.min,
                                vs.bsd, vs.vol_uuid, vs.vol_name);
        if (!vs.vol_found) {
            g48_log_vol_cached(kTags[i], vs);
            continue;
        }

        char devpath[48] = {};
        snprintf(devpath, sizeof(devpath), "/dev/%s", vs.bsd);

        if (i == 0U) {
            /* SystemOS (Cryptex1): read dyld_shared_cache_arm64 header */
            char hdr64[65];
            bzero(hdr64, sizeof(hdr64));
            struct g48_apfs_file_req reqs[1] = {
                { "System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64", hdr64, 64U, 0U, 0 }
            };
            vs.rc = g48_apfs_vfs_mount_and_read(vs.maj, vs.min, devpath, kMntNames[i],
                                                reqs, 1U, &vs.stage, &vs.vfs_ok);
            uint32_t fnv = (reqs[0].err == 0 && reqs[0].out_bytes > 0U)
                               ? g41_fnv1a((const uint8_t *)hdr64, reqs[0].out_bytes)
                               : 0U;
            bool dyld_ok = (reqs[0].err == 0 && reqs[0].out_bytes >= 16U &&
                            memcmp(hdr64, "dyld_v1   arm64", 15U) == 0);
            char mstr[20];
            bzero(mstr, sizeof(mstr));
            for (uint32_t k = 0U; k < 15U && k < reqs[0].out_bytes; ++k) {
                char ch = hdr64[k];
                mstr[k] = (ch >= 32 && ch < 127) ? ch : '.';
            }
            snprintf(vs.summary, sizeof(vs.summary),
                     "dyld_ok=%u bytes=%u magic=\"%s\" fnv=0x%08x",
                     dyld_ok ? 1U : 0U, reqs[0].out_bytes, mstr, fnv);
            vs.mounted_ok = (vs.rc == 0 && dyld_ok);
        } else {
            /* OS (20F66 RootFS): verify SystemVersion.plist + DECMPFS launchd/SpringBoard/powerd */
            char *plist = (char *)IOMalloc(512U);
            char b_launchd[64], b_sb[64], b_powerd[64];
            bzero(b_launchd, sizeof(b_launchd));
            bzero(b_sb, sizeof(b_sb));
            bzero(b_powerd, sizeof(b_powerd));
            if (plist) {
                bzero(plist, 512U);
                struct g48_apfs_file_req reqs[4] = {
                    { "System/Library/CoreServices/SystemVersion.plist", plist, 511U, 0U, 0 },
                    { "sbin/launchd", b_launchd, 64U, 0U, 0 },
                    { "System/Library/CoreServices/SpringBoard.app/SpringBoard", b_sb, 64U, 0U, 0 },
                    { "System/Library/CoreServices/powerd.bundle/powerd", b_powerd, 64U, 0U, 0 },
                };
                vs.rc = g48_apfs_vfs_mount_and_read(vs.maj, vs.min, devpath, kMntNames[i],
                                                    reqs, 4U, &vs.stage, &vs.vfs_ok);
                bool has_20f66 = (reqs[0].err == 0 && g48_buf_contains(plist, reqs[0].out_bytes, "20F66"));
                bool has_16_5  = (reqs[0].err == 0 && g48_buf_contains(plist, reqs[0].out_bytes, "16.5"));
                bool has_ios   = (reqs[0].err == 0 && g48_buf_contains(plist, reqs[0].out_bytes, "iPhone OS"));
                uint32_t m_ld  = (reqs[1].err == 0 && reqs[1].out_bytes >= 4U) ? g48_le32((const uint8_t *)b_launchd, 0U) : 0U;
                uint32_t m_sb  = (reqs[2].err == 0 && reqs[2].out_bytes >= 4U) ? g48_le32((const uint8_t *)b_sb, 0U) : 0U;
                uint32_t m_pw  = (reqs[3].err == 0 && reqs[3].out_bytes >= 4U) ? g48_le32((const uint8_t *)b_powerd, 0U) : 0U;
                snprintf(vs.summary, sizeof(vs.summary),
                         "plist=%u(20F66=%u,16.5=%u,ios=%u) ld=0x%08x(e=%d) sb=0x%08x(e=%d) pw=0x%08x(e=%d)",
                         reqs[0].out_bytes, has_20f66 ? 1U : 0U, has_16_5 ? 1U : 0U, has_ios ? 1U : 0U,
                         m_ld, reqs[1].err, m_sb, reqs[2].err, m_pw, reqs[3].err);
                vs.mounted_ok = (vs.rc == 0 && has_20f66 && has_16_5 &&
                                 m_ld == 0xfeedfacfU && m_sb == 0xfeedfacfU && m_pw == 0xfeedfacfU);
                IOFree(plist, 512U);
            }
        }

        g48_log_vol_cached(kTags[i], vs);
        if (vs.rc != 0) {
            char *mb = (char *)IOMalloc(1024U);
            if (mb) {
                uint32_t ml = g46_dump_msgbuf_tail(mb, 1023U);
                if (ml > 0U) {
                    mb[ml] = '\0';
                    g259_log_str("[APFS-REAL-KLOG] "); g259_log_str(mb); g259_log_str("\r\n");
                }
                IOFree(mb, 1024U);
            }
        }
    }

    IOFree(scratch, sizeof(G48Ext4Scratch));
}


/* =========================================================================
 * 3e. Stage B4b / R49 — Early-Boot Live VFS Mount of Real 20F66 APFS Volumes
 *     Called right before /sbin/launchd in bsd_init(). Strictly read-only (wr=0).
 *     Mounts /mnt/sysos & /mnt/os into real XNU mountlist, activates lock-safe
 *     read-only mockfs APFS symlink overlay, and links com.apple.powerd.plist!
 * ========================================================================= */
static bool     g49_early_ran = false;
static int      g49_sysos_mnt_rc = -1;
static int      g49_os_mnt_rc    = -1;
static int      g49_powerd_link_rc = -1;
static uint32_t g49_powerd_magic = 0U;
static uint32_t g49_overlay_enabled = 0U;
static void    *g49_sysos_mp = nullptr;
static void    *g49_os_mp    = nullptr;
static int      g50_calc_stage_rc = -1;
static uint32_t g50_calc_magic = 0U;
static uint32_t g50_calc_bin_sz = 0U;
static uint32_t g50_fw_links_ok = 0U;
static int      g53_comp_stage_rc = -1;
static uint32_t g53_comp_bin_sz = 0U;
static int      g53_cont_stage_rc = -1;
static uint32_t g53_cont_bin_sz = 0U;
static int      g53_clk_stage_rc  = -1;
static uint32_t g53_clk_bin_sz  = 0U;

extern "C" void g49_log_status_lines_ext(void);
static void g49_log_status_lines(void) {
    uint32_t mat = 0U, probes = 0U, hits = 0U, misses = 0U;
    mockfs_get_overlay_stats(&mat, &probes, &hits, &misses);
    g259_log_str("[R49-MOUNT] ran="); g259_log_u32(g49_early_ran ? 1U : 0U);
    g259_log_str(" sysos_rc="); g259_log_u32((uint32_t)g49_sysos_mnt_rc);
    g259_log_str(" os_rc="); g259_log_u32((uint32_t)g49_os_mnt_rc);
    g259_log_str(" overlay="); g259_log_u32(g49_overlay_enabled);
    g259_log_str(" powerd_lnk="); g259_log_u32((uint32_t)g49_powerd_link_rc);
    g259_log_str(" pw_magic=0x"); g35_log_hex32(g49_powerd_magic);
    g259_log_str("\r\n");
    g259_log_str("[R49-OVERLAY] mat="); g259_log_u32(mat);
    g259_log_str(" probes="); g259_log_u32(probes);
    g259_log_str(" hits="); g259_log_u32(hits);
    g259_log_str(" misses="); g259_log_u32(misses);
    g259_log_str("\r\n");
    g259_log_str("[R50-APPS] calc_rc="); g259_log_u32((uint32_t)g50_calc_stage_rc);
    g259_log_str(" calc_sz="); g259_log_u32(g50_calc_bin_sz);
    g259_log_str(" calc_magic=0x"); g35_log_hex32(g50_calc_magic);
    g259_log_str(" fw_links="); g259_log_u32(g50_fw_links_ok);
    g259_log_str("\r\n");
    g259_log_str("[R53-APPS] calc_rc="); g259_log_u32((uint32_t)g50_calc_stage_rc);
    g259_log_str("(sz="); g259_log_u32(g50_calc_bin_sz);
    g259_log_str(") comp_rc="); g259_log_u32((uint32_t)g53_comp_stage_rc);
    g259_log_str("(sz="); g259_log_u32(g53_comp_bin_sz);
    g259_log_str(") cont_rc="); g259_log_u32((uint32_t)g53_cont_stage_rc);
    g259_log_str("(sz="); g259_log_u32(g53_cont_bin_sz);
    g259_log_str(") clk_rc="); g259_log_u32((uint32_t)g53_clk_stage_rc);
    g259_log_str("(sz="); g259_log_u32(g53_clk_bin_sz);
    g259_log_str(") fw_links="); g259_log_u32(g50_fw_links_ok);
    g259_log_str("\r\n");
}

extern "C" void g49_log_status_lines_ext(void) { g49_log_status_lines(); }

static volatile uint32_t g49_worker_done = 0U;

static void g49_early_mount_ufs_apfs_ro_body(void) {
    if (g49_early_ran) return;
    g49_early_ran = true;

    /* 1. Strictly read-only UFS bring-up (fail-safe: returns cleanly if unavailable) */
    if (!g41_ufs.ready) {
        g41_ufs.init_tried = false;
        g41_ufs_publish_block_dev_ro();
    }
    if (!g41_ufs.ready || !g41_ufs.userdata_part.valid ||
        G0345dUfsBlockDevice::sMeta == nullptr) {
        g259_log_str("[R49-MOUNT] skip ufs_ready="); g259_log_u32(g41_ufs.ready ? 1U : 0U);
        g259_log_str(" ud="); g259_log_u32(g41_ufs.userdata_part.valid ? 1U : 0U);
        g259_log_str("\r\n");
        return;
    }

    /* 2. Ensure genuine prelinked APFS + DECMPFS Zlib kexts are started */
    (void)OSKext::loadKextWithIdentifier("com.apple.filesystems.apfs", false);
    uint32_t zrc = (uint32_t)OSKext::loadKextWithIdentifier(
        "com.apple.AppleFSCompression.AppleFSCompressionTypeZlib", false);
    g259_log_str("[R49-MOUNT] early_boot decmpfs_zlib=0x"); g35_log_hex32(zrc); g259_log_str("\r\n");

    /* 3. Create read-only in-RAM mockfs mountpoints /mnt, /mnt/sysos, /mnt/os */
    (void)mockfs_kernel_add_dir("/", "mnt");
    (void)mockfs_kernel_add_dir("/mnt", "sysos");
    (void)mockfs_kernel_add_dir("/mnt", "os");

    G48Ext4Scratch *scratch = (G48Ext4Scratch *)IOMalloc(sizeof(G48Ext4Scratch));
    if (!scratch) {
        g259_log_str("[R49-MOUNT] oom_scratch=1\r\n");
        return;
    }

    G48UfsPartReadCtx rctx = {
        0U,
        g41_ufs.userdata_part.first_lba,
        g41_ufs.userdata_part.last_lba - g41_ufs.userdata_part.first_lba + 1ULL
    };

    static const char *const kTags[2]      = { "sysos", "os" };
    static const char *const kRelPaths[2]  = { "/unixnu/sysos.apfs", "/unixnu/os.apfs" };
    static const char *const kDevNames[2]  = { "UniXNUSysOS", "UniXNUOS" };
    static const char *const kPartNames[2] = { "UniXNU SystemOS", "UniXNU OS" };
    static const char *const kProdNames[2] = { "UFS-SYSOS-RO", "UFS-OS-RO" };
    static const char *const kMntPaths[2]  = { "/mnt/sysos", "/mnt/os" };

    g48_real_apfs_ran = true;

    for (uint32_t i = 0U; i < 2U; ++i) {
        G48RealVolState &vs = g48_vol_state[i];
        bzero(&vs, sizeof(vs));
        vs.attempted = true;
        vs.rc = -1;

        G48ExtentMap *map = (G48ExtentMap *)IOMalloc(sizeof(G48ExtentMap));
        if (!map) continue;
        vs.map = map;

        G48Ext4Status st = g48_ext4_resolve_apfs_file(
            g48_ufs_read_part_blk_ro, &rctx, 0U,
            rctx.part_first_lba, rctx.part_blocks_4k,
            kRelPaths[i], kPartNames[i], scratch, map);
        if (st != G48_OK || !map->valid) {
            g48_log_vol_cached(kTags[i], vs);
            continue;
        }
        vs.map_ok = true;

        G0345dUfsBlockDevice *dev = new G0345dUfsBlockDevice;
        if (dev && dev->init(nullptr)) {
            dev->configureExtentMap(map, kProdNames[i]);
            dev->setName(kDevNames[i]);
            dev->setProperty("IOClass", "G0345dUfsBlockDevice");
            dev->setProperty("ReadOnly", kOSBooleanTrue);

            OSDictionary *devChars = OSDictionary::withCapacity(1);
            OSString *ssd = OSString::withCString("Solid State");
            if (devChars && ssd && devChars->setObject("Medium Type", ssd)) {
                dev->setProperty("Device Characteristics", devChars);
            }
            OSSafeReleaseNULL(ssd);
            OSSafeReleaseNULL(devChars);

            IOService *provider = g41_ufs_root_provider;
            if ((!provider || dev->attach(provider)) && dev->start(provider)) {
                vs.dev = dev;
                dev->registerService();
            } else {
                if (provider) dev->detach(provider);
                dev->release();
            }
        } else if (dev) {
            dev->release();
        }
        if (!vs.dev) {
            g48_log_vol_cached(kTags[i], vs);
            continue;
        }

        /* Wait up to 6.0s for AppleAPFSVolume + /dev/<bsd> node in devfs */
        char devpath[48] = {};
        bool dev_ready = false;
        for (uint32_t w = 0U; w < 60U; ++w) {
            if (!vs.vol_found) {
                g48_find_apfs_vol_under(vs.dev, 0U, false, kTags[i],
                                        &vs.vol_found, &vs.maj, &vs.min,
                                        vs.bsd, vs.vol_uuid, vs.vol_name);
                if (vs.vol_found) {
                    snprintf(devpath, sizeof(devpath), "/dev/%s", vs.bsd);
                }
            }
            if (vs.vol_found && g49_check_devnode_ready(devpath)) {
                dev_ready = true;
                break;
            }
            IOSleep(100);
        }
        g48_find_apfs_vol_under(vs.dev, 0U, true, kTags[i],
                                &vs.vol_found, &vs.maj, &vs.min,
                                vs.bsd, vs.vol_uuid, vs.vol_name);
        if (!vs.vol_found || !dev_ready) {
            g259_log_str("[R49-MOUNT] not_ready tag="); g259_log_str(kTags[i]);
            g259_log_str(" vol="); g259_log_u32(vs.vol_found ? 1U : 0U);
            g259_log_str(" dev="); g259_log_u32(dev_ready ? 1U : 0U);
            g259_log_str("\r\n");
            continue;
        }

        void *mp_out = nullptr;
        int mrc = g49_apfs_live_kernel_mount(devpath, kMntPaths[i], &mp_out);
        vs.vfs_ok = (mrc == 0) ? 1U : 0U;
        vs.rc = mrc;
        vs.stage = (mrc == 0) ? 5U : 3U;

        if (i == 0U) {
            g49_sysos_mnt_rc = mrc;
            g49_sysos_mp = mp_out;
            if (mrc == 0) {
                char hdr64[65];
                bzero(hdr64, sizeof(hdr64));
                uint32_t got = 0U;
                int rrc = g49_vfs_read_path("/mnt/sysos/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64",
                                            hdr64, 64U, &got);
                uint32_t fnv = (rrc == 0 && got > 0U) ? g41_fnv1a((const uint8_t *)hdr64, got) : 0U;
                bool dyld_ok = (rrc == 0 && got >= 16U && memcmp(hdr64, "dyld_v1   arm64", 15U) == 0);
                char mstr[20];
                bzero(mstr, sizeof(mstr));
                for (uint32_t k = 0U; k < 15U && k < got; ++k) {
                    char ch = hdr64[k];
                    mstr[k] = (ch >= 32 && ch < 127) ? ch : '.';
                }
                vs.rc = rrc;
                vs.stage = (rrc == 0 && dyld_ok) ? 7U : 6U;
                vs.mounted_ok = (rrc == 0 && dyld_ok);
                snprintf(vs.summary, sizeof(vs.summary),
                         "mnt=/mnt/sysos dyld_ok=%u bytes=%u magic=\"%s\" fnv=0x%08x",
                         dyld_ok ? 1U : 0U, got, mstr, fnv);
            }
        } else {
            g49_os_mnt_rc = mrc;
            g49_os_mp = mp_out;
            if (mrc == 0 && mp_out != nullptr) {
                /* Activate lock-safe read-only APFS symlink overlay & explicit core symlinks */
                mockfs_set_apfs_overlay_mount(mp_out);
                g49_overlay_enabled = 1U;

                /* Explicit curated LaunchDaemon activation: powerd ONLY (genuine DT_REG 0444 file
                 * read live from /mnt/os so launchd accepts it even under O_NOFOLLOW/S_ISREG!) */
                {
                    char *pw_plist = (char *)IOMalloc(4096U);
                    uint32_t pw_len = 0U;
                    if (pw_plist) {
                        bzero(pw_plist, 4096U);
                        int prc = g49_vfs_read_path("/mnt/os/System/Library/LaunchDaemons/com.apple.powerd.plist",
                                                    pw_plist, 4096U, &pw_len);
                        if (prc == 0 && pw_len > 0U && pw_len < 4096U) {
                            g49_powerd_link_rc = mockfs_kernel_add_file(
                                "/System/Library/LaunchDaemons", "com.apple.powerd.plist",
                                pw_plist, pw_len, 0444U);
                        } else {
                            g49_powerd_link_rc = (prc != 0) ? prc : -2;
                        }
                        IOFree(pw_plist, 4096U);
                    }
                }

                /* Pre-link high-value read-only Apple system bundles/localization roots */
                (void)mockfs_kernel_add_symlink("/System/Library/CoreServices", "powerd.bundle",
                    "/mnt/os/System/Library/CoreServices/powerd.bundle");
                (void)mockfs_kernel_add_symlink("/System/Library", "PreferenceBundles",
                    "/mnt/os/System/Library/PreferenceBundles");
                (void)mockfs_kernel_add_symlink("/System/Library", "PreferenceManifests",
                    "/mnt/os/System/Library/PreferenceManifests");
                (void)mockfs_kernel_add_symlink("/System/Library", "AssetTypeDescriptors",
                    "/mnt/os/System/Library/AssetTypeDescriptors");
                (void)mockfs_kernel_add_symlink("/System/Library/PrivateFrameworks", "AppleAccountUI.framework",
                    "/mnt/os/System/Library/PrivateFrameworks/AppleAccountUI.framework");
                (void)mockfs_kernel_add_symlink("/Applications/Preferences.app", "en.lproj",
                    "/mnt/os/Applications/Preferences.app/en.lproj");
                (void)mockfs_kernel_add_symlink("/", "Library", "/mnt/os/Library");
                (void)mockfs_kernel_add_symlink("/", "bin", "/mnt/os/bin");
                (void)mockfs_kernel_add_symlink("/usr", "share", "/mnt/os/usr/share");

                /* R50: Curated DAEMON=0 Settings & UI frameworks (verified zero LaunchDaemons/XPC/PlugIns) */
                {
                    static const char *const kSafePrivFws[] = {
                        "Settings",
                        "SettingsFoundation.framework",
                        "SettingsUIKit.framework",
                        "Calculate.framework",
                        "BatteryCenter.framework",
                        "BatteryCenterUI.framework",
                        "LowPowerMode.framework",
                        "PowerUI.framework",
                        "StorageSettings.framework",
                        "AccountsUI.framework",
                        "AppleAccount.framework",
                        "CoreChartSwift.framework",
                        "CoreRepairKit.framework",
                        "OnBoardingKit.framework",
                        "SoftwareUpdateSettings.framework",
                        "SoftwareUpdateSettingsUI.framework",
                        "InternationalSupport.framework",
                        "CoreBrightness.framework",
                        "ControlCenterUIKit.framework",
                        "ControlCenterServices.framework",
                    };
                    char tgt_buf[256];
                    g50_fw_links_ok = 0U;
                    for (uint32_t fi = 0U; fi < (uint32_t)(sizeof(kSafePrivFws) / sizeof(kSafePrivFws[0])); ++fi) {
                        snprintf(tgt_buf, sizeof(tgt_buf),
                                 "/mnt/os/System/Library/PrivateFrameworks/%s", kSafePrivFws[fi]);
                        if (mockfs_kernel_add_symlink("/System/Library/PrivateFrameworks",
                                                      kSafePrivFws[fi], tgt_buf) == 0) {
                            g50_fw_links_ok++;
                        }
                    }
                    if (mockfs_kernel_add_symlink("/System/Library/Frameworks", "SwiftUI.framework",
                            "/mnt/os/System/Library/Frameworks/SwiftUI.framework") == 0) {
                        g50_fw_links_ok++;
                    }
                }

                /* R50b: Pre-link MobileIcons TableIconMask/Outline PNGs (eliminates Settings icon warnings) */
                {
                    static const char *const kMobIcons[] = {
                        "TableIconMask@2x.png",
                        "TableIconMask@3x.png",
                        "TableIconOutline@2x.png",
                        "TableIconOutline@3x.png",
                    };
                    char itgt[256];
                    for (uint32_t mi = 0U; mi < 4U; ++mi) {
                        snprintf(itgt, sizeof(itgt),
                                 "/mnt/os/System/Library/PrivateFrameworks/MobileIcons.framework/%s",
                                 kMobIcons[mi]);
                        (void)mockfs_kernel_add_symlink(
                            "/System/Library/PrivateFrameworks/MobileIcons.framework",
                            kMobIcons[mi], itgt);
                    }
                }

                /* R50b+R53a: Table-driven DT_REG staging for 4 audited 20F66 apps
                 * (Calculator, Compass, Contacts, MobileTimer) read live from /mnt/os APFS +
                 * DECMPFS Zlib; ZERO escaping symlinks for executables/_CodeSignature so lsd /
                 * MIExecutableBundle registers all 4 cleanly. PlugIns & XPCServices stay blocked. */
                {
                    struct G53FileSpec {
                        const char *rel;
                        const char *sub_dir; /* nullptr => app root */
                        const char *dst_name;
                        uint32_t    mode;
                        bool        is_bin;
                    };
                    auto g53_stage_app = [](const char *app_name,
                                            const G53FileSpec *files, uint32_t nfiles,
                                            char *buf, uint32_t buf_cap,
                                            uint32_t *out_bin_sz, uint32_t *out_magic) -> int {
                        char dst_root[128], dst_dir[160], src_p[256];
                        snprintf(dst_root, sizeof(dst_root), "/Applications/%s", app_name);
                        int rc = mockfs_kernel_add_dir("/Applications", app_name);
                        rc |= mockfs_kernel_add_dir(dst_root, "en.lproj");
                        rc |= mockfs_kernel_add_dir(dst_root, "_CodeSignature");
                        if (rc != 0) return rc;
                        for (uint32_t fi = 0U; fi < nfiles; ++fi) {
                            snprintf(src_p, sizeof(src_p),
                                     "/mnt/os/private/var/staged_system_apps/%s/%s",
                                     app_name, files[fi].rel);
                            if (files[fi].sub_dir) {
                                snprintf(dst_dir, sizeof(dst_dir), "%s/%s", dst_root, files[fi].sub_dir);
                            } else {
                                snprintf(dst_dir, sizeof(dst_dir), "%s", dst_root);
                            }
                            uint32_t got = 0U;
                            int rrc = g49_vfs_read_path(src_p, buf, buf_cap, &got);
                            if (rrc == 0 && got > 0U && got < buf_cap) {
                                int arc = mockfs_kernel_add_file(dst_dir, files[fi].dst_name,
                                                                 buf, got, files[fi].mode);
                                rc |= arc;
                                if (files[fi].is_bin && arc == 0) {
                                    if (out_bin_sz) *out_bin_sz = got;
                                    if (out_magic && got >= 4U) {
                                        *out_magic = g48_le32((const uint8_t *)buf, 0U);
                                    }
                                }
                            } else {
                                rc |= (rrc != 0) ? rrc : -2;
                            }
                        }
                        return rc;
                    };

                    const uint32_t kBufCap = 1024U * 1024U;
                    char *c_buf = (char *)IOMalloc(kBufCap);
                    if (c_buf) {
                        static const G53FileSpec kCalcFiles[] = {
                            { "Calculator",                   nullptr,          "Calculator",           0555U, true  },
                            { "Info.plist",                   nullptr,          "Info.plist",           0444U, false },
                            { "PkgInfo",                      nullptr,          "PkgInfo",              0444U, false },
                            { "Assets.car",                   nullptr,          "Assets.car",           0444U, false },
                            { "AppIcon60x60@2x.png",          nullptr,          "AppIcon60x60@2x.png",  0444U, false },
                            { "InfoPlist.loctable",           nullptr,          "InfoPlist.loctable",   0444U, false },
                            { "Localizable.loctable",         nullptr,          "Localizable.loctable", 0444U, false },
                            { "_CodeSignature/CodeResources", "_CodeSignature", "CodeResources",        0444U, false },
                        };
                        static const G53FileSpec kCompFiles[] = {
                            { "Compass",                      nullptr,          "Compass",              0555U, true  },
                            { "Info.plist",                   nullptr,          "Info.plist",           0444U, false },
                            { "PkgInfo",                      nullptr,          "PkgInfo",              0444U, false },
                            { "Assets.car",                   nullptr,          "Assets.car",           0444U, false },
                            { "AppIcon60x60@2x.png",          nullptr,          "AppIcon60x60@2x.png",  0444U, false },
                            { "InfoPlist.loctable",           nullptr,          "InfoPlist.loctable",   0444U, false },
                            { "Localizable.loctable",         nullptr,          "Localizable.loctable", 0444U, false },
                            { "_CodeSignature/CodeResources", "_CodeSignature", "CodeResources",        0444U, false },
                        };
                        static const G53FileSpec kContFiles[] = {
                            { "Contacts",                     nullptr,          "Contacts",                 0555U, true  },
                            { "Info.plist",                   nullptr,          "Info.plist",               0444U, false },
                            { "PkgInfo",                      nullptr,          "PkgInfo",                  0444U, false },
                            { "Assets.car",                   nullptr,          "Assets.car",               0444U, false },
                            { "InfoPlist.loctable",           nullptr,          "InfoPlist.loctable",       0444U, false },
                            { "Intents.loctable",             nullptr,          "Intents.loctable",         0444U, false },
                            { "UninstallStrings.loctable",    nullptr,          "UninstallStrings.loctable",0444U, false },
                            { "_CodeSignature/CodeResources", "_CodeSignature", "CodeResources",            0444U, false },
                        };
                        static const G53FileSpec kClkFiles[] = {
                            { "MobileTimer",                  nullptr,          "MobileTimer",          0555U, true  },
                            { "Info.plist",                   nullptr,          "Info.plist",           0444U, false },
                            { "PkgInfo",                      nullptr,          "PkgInfo",              0444U, false },
                            { "Assets.car",                   nullptr,          "Assets.car",           0444U, false },
                            { "AppIcon60x60@2x.png",          nullptr,          "AppIcon60x60@2x.png",  0444U, false },
                            { "InfoPlist.loctable",           nullptr,          "InfoPlist.loctable",   0444U, false },
                            { "Localizable.loctable",         nullptr,          "Localizable.loctable", 0444U, false },
                            { "_CodeSignature/CodeResources", "_CodeSignature", "CodeResources",        0444U, false },
                        };
                        uint32_t dummy_m = 0U;
                        g50_calc_stage_rc = g53_stage_app("Calculator.app", kCalcFiles,
                            sizeof(kCalcFiles) / sizeof(kCalcFiles[0]), c_buf, kBufCap,
                            &g50_calc_bin_sz, &g50_calc_magic);
                        g53_comp_stage_rc = g53_stage_app("Compass.app", kCompFiles,
                            sizeof(kCompFiles) / sizeof(kCompFiles[0]), c_buf, kBufCap,
                            &g53_comp_bin_sz, &dummy_m);
                        g53_cont_stage_rc = g53_stage_app("Contacts.app", kContFiles,
                            sizeof(kContFiles) / sizeof(kContFiles[0]), c_buf, kBufCap,
                            &g53_cont_bin_sz, &dummy_m);
                        g53_clk_stage_rc = g53_stage_app("MobileTimer.app", kClkFiles,
                            sizeof(kClkFiles) / sizeof(kClkFiles[0]), c_buf, kBufCap,
                            &g53_clk_bin_sz, &dummy_m);
                        IOFree(c_buf, kBufCap);
                    } else {
                        g50_calc_stage_rc = -1;
                        g53_comp_stage_rc = -1;
                        g53_cont_stage_rc = -1;
                        g53_clk_stage_rc  = -1;
                    }
                }

                /* End-to-end live VFS readback verification (crossing mockfs symlinks -> /mnt/os APFS + DECMPFS!) */
                char *plist = (char *)IOMalloc(512U);
                char b_ld[64], b_sb[64], b_pw[64];
                bzero(b_ld, sizeof(b_ld)); bzero(b_sb, sizeof(b_sb)); bzero(b_pw, sizeof(b_pw));
                if (plist) {
                    bzero(plist, 512U);
                    uint32_t n_pl = 0U, n_ld = 0U, n_sb = 0U, n_pw = 0U;
                    int e_pl = g49_vfs_read_path("/mnt/os/System/Library/CoreServices/SystemVersion.plist", plist, 511U, &n_pl);
                    int e_ld = g49_vfs_read_path("/mnt/os/sbin/launchd", b_ld, 64U, &n_ld);
                    int e_sb = g49_vfs_read_path("/mnt/os/System/Library/CoreServices/SpringBoard.app/SpringBoard", b_sb, 64U, &n_sb);
                    /* Read powerd THROUGH the /System/Library/CoreServices/powerd.bundle symlink! */
                    int e_pw = g49_vfs_read_path("/System/Library/CoreServices/powerd.bundle/powerd", b_pw, 64U, &n_pw);
                    bool h20 = (e_pl == 0 && g48_buf_contains(plist, n_pl, "20F66"));
                    bool h16 = (e_pl == 0 && g48_buf_contains(plist, n_pl, "16.5"));
                    bool hio = (e_pl == 0 && g48_buf_contains(plist, n_pl, "iPhone OS"));
                    uint32_t m_ld = (e_ld == 0 && n_ld >= 4U) ? g48_le32((const uint8_t *)b_ld, 0U) : 0U;
                    uint32_t m_sb = (e_sb == 0 && n_sb >= 4U) ? g48_le32((const uint8_t *)b_sb, 0U) : 0U;
                    uint32_t m_pw = (e_pw == 0 && n_pw >= 4U) ? g48_le32((const uint8_t *)b_pw, 0U) : 0U;
                    g49_powerd_magic = m_pw;
                    vs.rc = (e_pl | e_ld | e_sb | e_pw);
                    vs.stage = (vs.rc == 0 && h20 && h16 && m_pw == 0xfeedfacfU) ? 7U : 6U;
                    vs.mounted_ok = (vs.stage == 7U);
                    snprintf(vs.summary, sizeof(vs.summary),
                             "mnt=/mnt/os plist=%u(20F66=%u,16.5=%u,ios=%u) ld=0x%08x(e=%d) sb=0x%08x(e=%d) pw=0x%08x(e=%d)",
                             n_pl, h20 ? 1U : 0U, h16 ? 1U : 0U, hio ? 1U : 0U,
                             m_ld, e_ld, m_sb, e_sb, m_pw, e_pw);
                    IOFree(plist, 512U);
                }
            }
        }
        g48_log_vol_cached(kTags[i], vs);
    }

    IOFree(scratch, sizeof(G48Ext4Scratch));
    g49_log_status_lines();
}

extern "C" void g51_cpufreq_early_boot_init(void);
static void g49_early_mount_worker(void *param __unused, wait_result_t wr __unused) {
    /* R51b: Boost MSM8996 Kryo APC0/CBF/APC1 safely within live PM8994 S11 BEFORE APFS & /sbin/launchd! */
    g51_cpufreq_early_boot_init();
    g49_early_mount_ufs_apfs_ro_body();
    __atomic_store_n(&g49_worker_done, 1U, __ATOMIC_RELEASE);
    thread_terminate(current_thread());
}

extern "C" void g49_early_mount_ufs_apfs_ro(void) {
    if (g49_early_ran) return;
    /* Execute on a kernel_task thread (kernel_pmap) so apfs_vfsop_mount copyin()
     * uses copyin_kern() instead of returning EFAULT (14) on initproc user pmap! */
    __atomic_store_n(&g49_worker_done, 0U, __ATOMIC_RELEASE);
    thread_t th = THREAD_NULL;
    if (kernel_thread_start(g49_early_mount_worker, nullptr, &th) == KERN_SUCCESS &&
        th != THREAD_NULL) {
        thread_deallocate(th);
        for (uint32_t w = 0U; w < 2000U; ++w) {
            if (__atomic_load_n(&g49_worker_done, __ATOMIC_ACQUIRE) != 0U) break;
            IOSleep(10);
        }
    } else {
        g49_early_mount_ufs_apfs_ro_body();
    }
}

static void g41_ufs_run_console_diag(void) {
    if (!g41_ufs.ready) {
        g41_ufs.init_tried = false;
        g41_ufs_publish_block_dev_ro();
    }

    g259_log_str("[UFS-RO] ready="); g259_log_u32(g41_ufs.ready ? 1U : 0U);
    g259_log_str(" reg="); g259_log_u32(g41_ufs.reg_step);
    g259_log_str(" fail="); g259_log_u32(g41_ufs.fail_step);
    g259_log_str(" a=0x"); g35_log_hex32(g41_ufs.fail_a);
    g259_log_str(" b=0x"); g35_log_hex32(g41_ufs.fail_b);
    g259_log_str(" cap=0x"); g35_log_hex32(g41_ufs.cap);
    g259_log_str(" ver=0x"); g35_log_hex32(g41_ufs.ver);
    g259_log_str(" hcs=0x"); g35_log_hex32(g41_ufs.hcs);
    g259_log_str(" hce=0x"); g35_log_hex32(g41_ufs.hce);
    g259_log_str(" nop_us="); g259_log_u32(g41_ufs.nop_us);
    g259_log_str(" dma64="); g259_log_u32(g41_ufs.dma64_ok ? 1U : 0U);
    g259_log_str(" d64rc=0x"); g35_log_hex32(g41_ufs.dma64_test_rc);
    g259_log_str(" d64pa=0x"); g35_log_hex32((uint32_t)(g41_ufs.dma64_test_pa >> 32));
    g259_log_str("_"); g35_log_hex32((uint32_t)g41_ufs.dma64_test_pa);
    g259_log_str("\r\n");

    /* Stage B2 check: verify prelinked com.apple.filesystems.apfs & AppleEffaceableStorage presence */
    {
        const OSSymbol *sSym = OSSymbol::withCStringNoCopy("AppleAPFSContainerScheme");
        const OSSymbol *cSym = OSSymbol::withCStringNoCopy("AppleAPFSContainer");
        const OSSymbol *vSym = OSSymbol::withCStringNoCopy("AppleAPFSVolume");
        const OSSymbol *eSym = OSSymbol::withCStringNoCopy("AppleEffaceableStorage");
        bool hasC = (cSym && OSMetaClass::getMetaClassWithName(cSym) != nullptr);
        uint32_t loadRc = 0U;
        if (!hasC) {
            loadRc = (uint32_t)OSKext::loadKextWithIdentifier("com.apple.filesystems.apfs", false);
            hasC = (cSym && OSMetaClass::getMetaClassWithName(cSym) != nullptr);
        }
        bool hasS = (sSym && OSMetaClass::getMetaClassWithName(sSym) != nullptr);
        bool hasV = (vSym && OSMetaClass::getMetaClassWithName(vSym) != nullptr);
        bool hasE = (eSym && OSMetaClass::getMetaClassWithName(eSym) != nullptr);
        if (sSym) sSym->release();
        if (cSym) cSym->release();
        if (vSym) vSym->release();
        if (eSym) eSym->release();
        g259_log_str("[APFS-KEXT] scheme="); g259_log_u32(hasS ? 1U : 0U);
        g259_log_str(" container="); g259_log_u32(hasC ? 1U : 0U);
        g259_log_str(" volume="); g259_log_u32(hasV ? 1U : 0U);
        g259_log_str(" effaceable="); g259_log_u32(hasE ? 1U : 0U);
        g259_log_str(" rc=0x"); g35_log_hex32(loadRc);
        g259_log_str("\r\n");
    }

    if (!g41_ufs.ready) return;

    g41_ufs_log_link();
    if (g41_ufs.luns[0].present) {
        const G41UfsLunInfo &li = g41_ufs.luns[0];
        uint32_t mib = (uint32_t)((li.num_blocks * (uint64_t)li.block_size) >> 20);
        g259_log_str("[UFS-LUN0] blk="); g259_log_u32(li.block_size);
        g259_log_str(" mib="); g259_log_u32(mib);
        g259_log_str(" dev="); g259_log_str(li.vendor);
        g259_log_str("/"); g259_log_str(li.product);
        g259_log_str(" rev="); g259_log_str(li.revision);
        g259_log_str("\r\n");
    }

    g259_log_str("[UFS-DIAG] reads="); g259_log_u32((uint32_t)g41_ufs.stat_reads);
    g259_log_str(" kib="); g259_log_u32((uint32_t)(g41_ufs.stat_read_bytes >> 10));
    g259_log_str(" zc="); g259_log_u32((uint32_t)g41_ufs.stat_zc_ops);
    g259_log_str(" bnc="); g259_log_u32((uint32_t)g41_ufs.stat_bounce_ops);
    g259_log_str(" err="); g259_log_u32((uint32_t)g41_ufs.stat_errors);
    g259_log_str(" w_rej="); g259_log_u32((uint32_t)g41_ufs.stat_write_rejects);
    g259_log_str(" max_qd="); g259_log_u32(g41_ufs.pool.max_inflight);
    g259_log_str("\r\n");
    g41_log_userdata_summary();

    if (g41_ufs_block_dev) {
        g41_dump_iomedia_tree(g41_ufs_block_dev, 0U);
    }

    /* Cross-slot uncached UTRL verification: slot 0 vs slot 1 (adjacent 32B UTRD in same 64B line) */
    IOBufferMemoryDescriptor *md = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionIn | kIOMemoryMapperNone, 64U * 4096U, 4096U);
    if (md) {
        uint64_t t0 = g41_now_ticks();
        uint64_t got1 = 0ULL, got2 = 0ULL;
        IOReturn r1 = g41_ufs_read_md_ro(0U, md, 0ULL, 64ULL, &got1);
        uint32_t us1 = g41_elapsed_us(t0);
        uint32_t h1 = (r1 == kIOReturnSuccess && got1 == 64U * 4096U)
                          ? g41_fnv1a((const uint8_t *)md->getBytesNoCopy(), 64U * 4096U)
                          : 0U;
        bzero(md->getBytesNoCopy(), 64U * 4096U);
        uint32_t held_slot = g41_take_slot();
        uint64_t t1 = g41_now_ticks();
        IOReturn r2 = g41_ufs_read_md_ro(0U, md, 0ULL, 64ULL, &got2);
        uint32_t us2 = g41_elapsed_us(t1);
        g41_give_slot(held_slot);
        uint32_t h2 = (r2 == kIOReturnSuccess && got2 == 64U * 4096U)
                          ? g41_fnv1a((const uint8_t *)md->getBytesNoCopy(), 64U * 4096U)
                          : 0U;
        g259_log_str("[UFS-VERIFY] 256K rc="); g259_log_u32((uint32_t)(r1 | r2));
        g259_log_str(" us1="); g259_log_u32(us1);
        g259_log_str(" us2="); g259_log_u32(us2);
        g259_log_str(" h1=0x"); g35_log_hex32(h1);
        g259_log_str(" eq="); g259_log_u32((h1 != 0U && h1 == h2) ? 1U : 0U);
        g259_log_str("\r\n");
        md->release();
    }

    /* Official ufs.md multi-size/multi-QD read-only benchmark (runs once on first 'U') */
    g46_ufs_run_bench_ro();

    /* Stage B3 pure-RAM read-only APFS live mount & file readback qualification */
    g46_run_apfs_ram_mount_test();

    /* Stage B4a / R48: Read-only ext4-extent virtual APFS disks (real 20F66 SystemOS + OS) */
    g48_run_real_apfs_volumes_ro();
}

#endif /* G41_NATIVE_UFS8996_H */
