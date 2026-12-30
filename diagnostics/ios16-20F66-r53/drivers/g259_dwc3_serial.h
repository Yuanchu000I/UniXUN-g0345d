/*
 * Stage 168 / V259: Native MSM8996 Synopsys DWC3 (0x06A00000) USB 2.0 High-Speed
 * CDC-ACM Virtual Serial Console for real-time XNU kernel + userspace log streaming.
 * Zero external drivers required on Windows 10/11 (binds built-in usbser.sys).
 */
#ifndef G259_DWC3_SERIAL_H
#define G259_DWC3_SERIAL_H

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <stdint.h>
#include <string.h>

extern "C" vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern "C" volatile uint64_t g181_wdt_va;
extern "C" void g282_dump_boot_status(void);
extern "C" void g282_set_pon_bootloader_mode(void);
extern "C" void g52_smp_quiesce_others_for_reboot(void);
extern "C" void g52_psci_system_reset(void);
static volatile uint32_t *g282_pshold_va = nullptr;
static volatile uint32_t g268_synth_mode = 0;
static volatile uint32_t g268_synth_step = 0;
static volatile uint32_t g268_want_diag = 0;
static volatile uint32_t g41_ufs_want_diag = 0;
static volatile uint32_t g47_pmic_want_diag = 0;
static volatile uint32_t g51_want_cpufreq_diag = 0;
static volatile uint32_t g52_want_smp_diag = 0;
static volatile uint32_t g281_want_gpu_smoke = 0;
static void g281_trigger_gpu_smoke(void);
static volatile uint32_t g268_reboot_ticks = 0;
/* R35-USB-UFS-CMDS */
/* R35-FWD-FIX */
static void g259_log_str(const char *s);
static volatile uint32_t g35_rx_cmds = 0;
static volatile uint32_t g35_rx_bytes = 0;
static inline void g35_log_hex32(uint32_t v) {
    static const char hx[] = "0123456789abcdef";
    char b[9];
    for (int i = 0; i < 8; i++) b[i] = hx[(v >> (28 - i * 4)) & 0xFU];
    b[8] = 0;
    g259_log_str(b);
}
/* R36-UFS-REGS + R37-UFS-GPT-RO (clean C++ helpers, dma passed by param) */
static volatile uint32_t *g36_ufs_va = 0;
static uint8_t r37_tag = 1U;

static inline uint32_t r37_be32(volatile uint8_t *b, uint32_t off) {
    return ((uint32_t)b[off] << 24) | ((uint32_t)b[off + 1U] << 16) |
           ((uint32_t)b[off + 2U] << 8) | (uint32_t)b[off + 3U];
}
static inline uint32_t r37_le32(volatile uint8_t *b, uint32_t off) {
    return (uint32_t)b[off] | ((uint32_t)b[off + 1U] << 8) |
           ((uint32_t)b[off + 2U] << 16) | ((uint32_t)b[off + 3U] << 24);
}
static inline uint64_t r37_le64(volatile uint8_t *b, uint32_t off) {
    return (uint64_t)r37_le32(b, off) | ((uint64_t)r37_le32(b, off + 4U) << 32);
}

static uint32_t r37_scsi_ro(volatile uint32_t *ufs,
                            volatile uint32_t *utrl_w, volatile uint8_t *ucd_b,
                            volatile uint32_t *prdt_w, uint64_t ucd_pa, uint64_t data_pa,
                            uint8_t lun, const uint8_t *cdb, uint32_t cdb_len, uint32_t dlen,
                            uint32_t *ocs_out, uint32_t *st_out) {
    for (uint32_t i = 0; i < 8U; i++) utrl_w[i] = 0U;
    for (uint32_t i = 0; i < 1040U; i++) ucd_b[i] = 0U;

    ucd_b[0] = 0x01U; /* COMMAND UPIU */
    ucd_b[1] = dlen ? 0x40U : 0x00U; /* R (device->host) */
    ucd_b[2] = lun;
    ucd_b[3] = ++r37_tag;
    ucd_b[12] = (uint8_t)(dlen >> 24);
    ucd_b[13] = (uint8_t)(dlen >> 16);
    ucd_b[14] = (uint8_t)(dlen >> 8);
    ucd_b[15] = (uint8_t)(dlen);
    for (uint32_t i = 0; i < cdb_len; i++) ucd_b[16U + i] = cdb[i];

    /* R39-UFSHCI11-CT0: UFSHCI v1.1 (0x00010100) requires CT=0 (UTP_CMD_TYPE_SCSI) for SCSI COMMAND UPIUs */
    utrl_w[0] = (0U << 28) | ((dlen ? 2U : 0U) << 25) | (1U << 24);
    utrl_w[2] = 0x0FU;
    utrl_w[4] = (uint32_t)ucd_pa;
    utrl_w[5] = (uint32_t)(ucd_pa >> 32);
    utrl_w[6] = ((512U / 4U) << 16) | (512U / 4U);
    if (dlen) {
        prdt_w[0] = (uint32_t)data_pa;
        prdt_w[1] = (uint32_t)(data_pa >> 32);
        prdt_w[2] = 0U;
        prdt_w[3] = dlen - 1U;
        utrl_w[7] = ((1024U / 4U) << 16) | 1U;
    } else {
        utrl_w[7] = 0U;
    }
    __asm__ volatile("dsb sy" ::: "memory");

    ufs[0x20 / 4] = 1U; /* ack previous UTRCS */
    ufs[0x58 / 4] = 1U;
    __asm__ volatile("dsb sy" ::: "memory");

    uint64_t t0 = 0, t1 = 0;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(t0));
    while (ufs[0x58 / 4] & 1U) {
        __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(t1));
        if ((t1 - t0) > 1920000ULL) { /* 100 ms @ 19.2 MHz */
            ufs[0x5C / 4] = ~1U;
            __asm__ volatile("dsb sy" ::: "memory");
            *ocs_out = utrl_w[2] & 0xFFU;
            *st_out = ufs[0x20 / 4];
            return 1U;
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    *ocs_out = utrl_w[2] & 0xFFU;
    *st_out = ucd_b[512U + 7U];
    if (*ocs_out != 0U) return 2U;
    if (ucd_b[512U + 0U] != 0x21U) return 3U;
    return (*st_out != 0U) ? 4U : 0U;
}

static inline void g35_probe_ufs_ro(uint8_t *dma_va, uint64_t dma_pa) {
    /* Strictly read-only MSM8996 UFS 2.0 (ufshc@0x00624000) probe: zero SCSI writes. */
    if (!g36_ufs_va) {
        g36_ufs_va = (volatile uint32_t *)ml_io_map(0x00624000UL, 0x1000UL);
    }
    volatile uint32_t *ufs = g36_ufs_va;
    if (!ufs) {
        g259_log_str("[R35-UFS] map_fail=1\r\n");
        return;
    }
    uint32_t cap      = ufs[0x00 / 4];
    uint32_t ver      = ufs[0x08 / 4];
    uint32_t is       = ufs[0x20 / 4];
    uint32_t hcs      = ufs[0x30 / 4];
    uint32_t hce      = ufs[0x34 / 4];
    uint32_t utrlba   = ufs[0x50 / 4];
    uint32_t utrlbau  = ufs[0x54 / 4];
    uint32_t utrldbr  = ufs[0x58 / 4];
    uint32_t utrlrsr  = ufs[0x60 / 4];
    uint32_t utmrlba  = ufs[0x70 / 4];
    uint32_t utmrlbau = ufs[0x74 / 4];
    uint32_t utmrldbr = ufs[0x78 / 4];
    uint32_t utmrlrsr = ufs[0x80 / 4];
    uint32_t uiccmd   = ufs[0x90 / 4];
    uint32_t uicarg1  = ufs[0x94 / 4];
    uint32_t uicarg2  = ufs[0x98 / 4];
    g259_log_str("[R35-UFS] cap=0x"); g35_log_hex32(cap);
    g259_log_str(" ver=0x"); g35_log_hex32(ver);
    g259_log_str(" is=0x"); g35_log_hex32(is);
    g259_log_str(" hcs=0x"); g35_log_hex32(hcs);
    g259_log_str(" hce=0x"); g35_log_hex32(hce);
    g259_log_str("\r\n");
    g259_log_str("[R35-UFS2] utrl=0x"); g35_log_hex32(utrlbau); g259_log_str("_"); g35_log_hex32(utrlba);
    g259_log_str(" dbr=0x"); g35_log_hex32(utrldbr);
    g259_log_str(" rsr=0x"); g35_log_hex32(utrlrsr);
    g259_log_str(" utmrl=0x"); g35_log_hex32(utmrlbau); g259_log_str("_"); g35_log_hex32(utmrlba);
    g259_log_str(" mdbr=0x"); g35_log_hex32(utmrldbr);
    g259_log_str(" mrsr=0x"); g35_log_hex32(utmrlrsr);
    g259_log_str(" uic=0x"); g35_log_hex32(uiccmd);
    g259_log_str(" a1=0x"); g35_log_hex32(uicarg1);
    g259_log_str(" a2=0x"); g35_log_hex32(uicarg2);
    g259_log_str("\r\n");

    if (!(hce & 1U) || !(hcs & 1U) || !(hcs & 2U)) {
        g259_log_str("[R37-UFS] not_ready\r\n");
        return;
    }
    if (utrldbr != 0U) {
        g259_log_str("[R37-UFS] busy_dbr\r\n");
        return;
    }
    if (!dma_va || !dma_pa) {
        g259_log_str("[R37-UFS] no_dma\r\n");
        return;
    }

    const uint32_t off_utrl = 0x4000U;
    const uint32_t off_ucd  = 0x4400U;
    const uint32_t off_data = 0x5000U;
    uint64_t utrl_pa = dma_pa + off_utrl;
    uint64_t ucd_pa  = dma_pa + off_ucd;
    uint64_t data_pa = dma_pa + off_data;
    volatile uint32_t *utrl_w = (volatile uint32_t *)(dma_va + off_utrl);
    volatile uint8_t  *ucd_b  = (volatile uint8_t  *)(dma_va + off_ucd);
    volatile uint32_t *prdt_w = (volatile uint32_t *)(dma_va + off_ucd + 1024U);
    volatile uint8_t  *data_b = (volatile uint8_t  *)(dma_va + off_data);

    for (uint32_t i = 0; i < 256U; i++) utrl_w[i] = 0U;
    __asm__ volatile("dsb sy" ::: "memory");

    ufs[0x60 / 4] = 0U;
    __asm__ volatile("dsb sy" ::: "memory");
    ufs[0x50 / 4] = (uint32_t)utrl_pa;
    ufs[0x54 / 4] = (uint32_t)(utrl_pa >> 32);
    __asm__ volatile("dsb sy" ::: "memory");
    ufs[0x60 / 4] = 1U;
    __asm__ volatile("dsb sy" ::: "memory");

    uint32_t nb = ufs[0x50 / 4];
    uint32_t nbu = ufs[0x54 / 4];
    uint32_t nrsr = ufs[0x60 / 4];
    g259_log_str("[R37-UFS] set_utrl=0x"); g35_log_hex32(nbu); g259_log_str("_"); g35_log_hex32(nb);
    g259_log_str(" rsr=0x"); g35_log_hex32(nrsr); g259_log_str("\r\n");
    if (nb != (uint32_t)utrl_pa || nbu != (uint32_t)(utrl_pa >> 32) || !(nrsr & 1U)) {
        g259_log_str("[R37-UFS] utrl_takeover_fail\r\n");
        return;
    }

    /* R38-UFS-NOP-DIAG: dump vendor/UEC regs & test NOP OUT (pure transport ping, zero media writes) */
    uint32_t ahit   = ufs[0x18 / 4];
    uint32_t ie     = ufs[0x24 / 4];
    uint32_t uecpa  = ufs[0x38 / 4];
    uint32_t uecdl  = ufs[0x3C / 4];
    uint32_t uecn   = ufs[0x40 / 4];
    uint32_t uect   = ufs[0x44 / 4];
    uint32_t uecdme = ufs[0x48 / 4];
    uint32_t sys1   = ufs[0xC0 / 4];
    uint32_t cfg1   = ufs[0xDC / 4];
    uint32_t cfg2   = ufs[0xE0 / 4];
    uint32_t hwver  = ufs[0x100 / 4];
    g259_log_str("[R38-UFS] ahit=0x"); g35_log_hex32(ahit);
    g259_log_str(" ie=0x"); g35_log_hex32(ie);
    g259_log_str(" sys1=0x"); g35_log_hex32(sys1);
    g259_log_str(" cfg1=0x"); g35_log_hex32(cfg1);
    g259_log_str(" cfg2=0x"); g35_log_hex32(cfg2);
    g259_log_str(" hw=0x"); g35_log_hex32(hwver);
    g259_log_str("\r\n");
    g259_log_str("[R38-UFS] uec pa=0x"); g35_log_hex32(uecpa);
    g259_log_str(" dl=0x"); g35_log_hex32(uecdl);
    g259_log_str(" n=0x"); g35_log_hex32(uecn);
    g259_log_str(" t=0x"); g35_log_hex32(uect);
    g259_log_str(" dme=0x"); g35_log_hex32(uecdme);
    g259_log_str("\r\n");

    /* Disable UTP internal clock gating (CFG2[7:0]) if set, matching G0345D RO2 */
    if (cfg2 & 0xFFU) {
        ufs[0xE0 / 4] = cfg2 & ~0xFFU;
        __asm__ volatile("dsb sy" ::: "memory");
        g259_log_str("[R38-UFS] cfg2_after=0x"); g35_log_hex32(ufs[0xE0 / 4]);
        g259_log_str("\r\n");
    }

    /* Send NOP OUT (transaction type 0x00, CT=1 UFS Storage, DD=0) on slot 0 */
    for (uint32_t i = 0; i < 8U; i++) utrl_w[i] = 0U;
    for (uint32_t i = 0; i < 1040U; i++) ucd_b[i] = 0U;
    ucd_b[0] = 0x00U; /* NOP OUT */
    ucd_b[3] = ++r37_tag;
    utrl_w[0] = (1U << 28) | (1U << 24);
    utrl_w[2] = 0x0FU;
    utrl_w[4] = (uint32_t)ucd_pa;
    utrl_w[5] = (uint32_t)(ucd_pa >> 32);
    utrl_w[6] = ((512U / 4U) << 16) | (512U / 4U);
    utrl_w[7] = 0U;
    __asm__ volatile("dsb sy" ::: "memory");
    ufs[0x20 / 4] = 1U; /* clear UTRCS if set */
    ufs[0x58 / 4] = 1U;
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t nt0 = 0, nt1 = 0;
    uint32_t nop_to = 0U;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(nt0));
    while (ufs[0x58 / 4] & 1U) {
        __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(nt1));
        if ((nt1 - nt0) > 1920000ULL) {
            ufs[0x5C / 4] = ~1U;
            __asm__ volatile("dsb sy" ::: "memory");
            nop_to = 1U;
            break;
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    g259_log_str("[R38-UFS] nop to=0x"); g35_log_hex32(nop_to);
    g259_log_str(" ocs=0x"); g35_log_hex32(utrl_w[2] & 0xFFU);
    g259_log_str(" rsp0=0x"); g35_log_hex32(ucd_b[512U + 0U]);
    g259_log_str(" is=0x"); g35_log_hex32(ufs[0x20 / 4]);
    g259_log_str(" hcs=0x"); g35_log_hex32(ufs[0x30 / 4]);
    g259_log_str(" uecpa=0x"); g35_log_hex32(ufs[0x38 / 4]);
    g259_log_str(" uecdl=0x"); g35_log_hex32(ufs[0x3C / 4]);
    g259_log_str("\r\n");
    if (nop_to) return;

    const uint8_t tur[6] = { 0x00, 0, 0, 0, 0, 0 };
    const uint8_t cap10[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

    for (uint8_t lun = 0; lun < 6U; lun++) {
        uint32_t ocs = 0, st = 0, rc = 0;
        for (int tries = 0; tries < 2; tries++) {
            rc = r37_scsi_ro(ufs, utrl_w, ucd_b, prdt_w, ucd_pa, data_pa, lun, tur, 6U, 0U, &ocs, &st);
            if (rc == 0U || rc == 1U) break;
        }
        if (rc == 1U) {
            g259_log_str("[R37-LUN] lun=0x"); g35_log_hex32(lun);
            g259_log_str(" tur_timeout ocs=0x"); g35_log_hex32(ocs);
            g259_log_str(" is=0x"); g35_log_hex32(st);
            g259_log_str("\r\n");
            break;
        }
        rc = r37_scsi_ro(ufs, utrl_w, ucd_b, prdt_w, ucd_pa, data_pa, lun, cap10, 10U, 8U, &ocs, &st);
        if (rc != 0U) {
            g259_log_str("[R37-LUN] lun=0x"); g35_log_hex32(lun);
            g259_log_str(" cap_rc=0x"); g35_log_hex32(rc);
            g259_log_str(" ocs=0x"); g35_log_hex32(ocs);
            g259_log_str(" st=0x"); g35_log_hex32(st);
            g259_log_str("\r\n");
            continue;
        }
        uint32_t lastlba = r37_be32(data_b, 0U);
        uint32_t blksz   = r37_be32(data_b, 4U);
        g259_log_str("[R37-LUN] lun=0x"); g35_log_hex32(lun);
        g259_log_str(" lastlba=0x"); g35_log_hex32(lastlba);
        g259_log_str(" blk=0x"); g35_log_hex32(blksz);
        g259_log_str("\r\n");

        if (blksz != 4096U) continue;

        const uint8_t rd1[10] = { 0x28, 0, 0, 0, 0, 1, 0, 0, 1, 0 };
        rc = r37_scsi_ro(ufs, utrl_w, ucd_b, prdt_w, ucd_pa, data_pa, lun, rd1, 10U, 4096U, &ocs, &st);
        if (rc != 0U) continue;
        if (data_b[0] != 'E' || data_b[1] != 'F' || data_b[2] != 'I' || data_b[3] != ' ' ||
            data_b[4] != 'P' || data_b[5] != 'A' || data_b[6] != 'R' || data_b[7] != 'T') {
            continue;
        }
        uint32_t part_lba = (uint32_t)r37_le64(data_b, 72U);
        uint32_t num_ent  = r37_le32(data_b, 80U);
        uint32_t ent_sz   = r37_le32(data_b, 84U);
        if (ent_sz != 128U || num_ent == 0U) continue;
        if (num_ent > 128U) num_ent = 128U;
        uint32_t blocks = (num_ent * 128U + 4095U) / 4096U;
        for (uint32_t bi = 0; bi < blocks; bi++) {
            uint32_t lba = part_lba + bi;
            uint8_t rde[10] = {
                0x28, 0,
                (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                0, 0, 1, 0
            };
            if (r37_scsi_ro(ufs, utrl_w, ucd_b, prdt_w, ucd_pa, data_pa, lun, rde, 10U, 4096U, &ocs, &st) != 0U) break;
            for (uint32_t ei = 0; ei < 32U; ei++) {
                uint32_t eoff = ei * 128U;
                uint64_t first = r37_le64(data_b, eoff + 32U);
                uint64_t last  = r37_le64(data_b, eoff + 40U);
                if (first == 0U || last < first) continue;
                uint32_t mib = (uint32_t)((last - first + 1ULL) >> 8);
                if (mib < 16U) continue;
                char nm[20];
                uint32_t nc = 0;
                for (; nc < 18U; nc++) {
                    uint8_t ch = data_b[eoff + 56U + nc * 2U];
                    if (ch == 0U) break;
                    nm[nc] = (ch >= 32U && ch < 127U) ? (char)ch : '?';
                }
                nm[nc] = 0;
                g259_log_str("[R37-GPT] lun=0x"); g35_log_hex32(lun);
                g259_log_str(" name="); g259_log_str(nm);
                g259_log_str(" lba=0x"); g35_log_hex32((uint32_t)first);
                g259_log_str(" mib=0x"); g35_log_hex32(mib);
                g259_log_str("\r\n");
            }
        }
    }
}

static volatile uint32_t g282_use_pshold = 0;

/* ---- 256 KB lock-free log ring buffer ---- */
#define G259_LOG_SIZE  (262144U)
#define G259_LOG_MASK  (G259_LOG_SIZE - 1U)

static char g259_log_buf[G259_LOG_SIZE];
static volatile uint32_t g259_log_head = 0;
static volatile uint32_t g259_log_tail = 0;
static volatile uint32_t g259_log_lock = 0;

static inline uint64_t g259_log_irq_lock(void) {
    uint64_t daif = 0;
    __asm__ volatile("mrs %0, daif; msr daifset, #0x3" : "=r"(daif) :: "memory");
    while (__atomic_exchange_n(&g259_log_lock, 1U, __ATOMIC_ACQUIRE) != 0U) {
        __asm__ volatile("yield" ::: "memory");
    }
    return daif;
}

static inline void g259_log_irq_unlock(uint64_t daif) {
    __atomic_store_n(&g259_log_lock, 0U, __ATOMIC_RELEASE);
    __asm__ volatile("msr daif, %0" :: "r"(daif) : "memory");
}

static inline void g259_usb_log_putc_locked(char c) {
    uint32_t h = g259_log_head;
    g259_log_buf[h & G259_LOG_MASK] = c;
    uint32_t t = __atomic_load_n(&g259_log_tail, __ATOMIC_RELAXED);
    if ((h + 1U - t) >= G259_LOG_SIZE) {
        __atomic_compare_exchange_n(&g259_log_tail, &t, h + 1U - (G259_LOG_SIZE - 1024U),
            true, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g259_log_head, h + 1U, __ATOMIC_RELEASE);
}

extern "C" void
g259_usb_log_putc(char c)
{
    uint64_t daif = g259_log_irq_lock();
    g259_usb_log_putc_locked(c);
    g259_log_irq_unlock(daif);
}

extern "C" void
g259_usb_log_write(const char *buf, size_t len)
{
    if (!buf || len == 0) return;
    if (len > 2048U) len = 2048U;
    uint64_t daif = g259_log_irq_lock();
    for (size_t i = 0; i < len; i++) {
        g259_usb_log_putc_locked(buf[i]);
    }
    g259_log_irq_unlock(daif);
}

static void
g259_log_str(const char *s)
{
    if (!s) return;
    while (*s) g259_usb_log_putc(*s++);
}

static void
g259_log_u32(uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0) { g259_usb_log_putc('0'); return; }
    while (v > 0 && n < 11) { tmp[n++] = (char)('0' + (v % 10U)); v /= 10U; }
    while (n > 0) g259_usb_log_putc(tmp[--n]);
}

static void
g259_log_hex32(uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    for (int s = 28; s >= 0; s -= 4) g259_usb_log_putc(hx[(v >> s) & 0xFU]);
}

/* ---- DWC3 Register Offsets (MSM8996 base 0x06A00000) ---- */
#define DWC3_GCTL          0xC110U
#define DWC3_GSNPSID       0xC120U
#define DWC3_GEVNTADRLO(n) (0xC400U + ((n) * 0x10U))
#define DWC3_GEVNTADRHI(n) (0xC404U + ((n) * 0x10U))
#define DWC3_GEVNTSIZ(n)   (0xC408U + ((n) * 0x10U))
#define DWC3_GEVNTCOUNT(n) (0xC40CU + ((n) * 0x10U))
#define DWC3_DCFG          0xC700U
#define DWC3_DCTL          0xC704U
#define DWC3_DEVTEN        0xC708U
#define DWC3_DSTS          0xC70CU
#define DWC3_DALEPENA      0xC720U
#define DWC3_DEPCMDPAR2(n) (0xC800U + ((n) * 0x10U))
#define DWC3_DEPCMDPAR1(n) (0xC804U + ((n) * 0x10U))
#define DWC3_DEPCMDPAR0(n) (0xC808U + ((n) * 0x10U))
#define DWC3_DEPCMD(n)     (0xC80CU + ((n) * 0x10U))

#define DWC3_CMD_DEPCFG      0x01U
#define DWC3_CMD_DEPXFERCFG  0x02U
#define DWC3_CMD_DEPSETSTALL 0x04U
#define DWC3_CMD_DEPSTRTXFER 0x06U
#define DWC3_CMD_DEPENDXFER  0x08U
#define DWC3_CMD_DEPSTARTCFG 0x09U
#define DWC3_CMD_CMDACT      (1U << 10)

#define DWC3_TRB_HWO         (1U << 0)
#define DWC3_TRB_LST         (1U << 1)
#define DWC3_TRB_IOC         (1U << 10)
#define DWC3_TRBCTL_NORMAL   (1U << 4)
#define DWC3_TRBCTL_SETUP    (2U << 4)
#define DWC3_TRBCTL_STATUS2  (3U << 4)
#define DWC3_TRBCTL_STATUS3  (4U << 4)
#define DWC3_TRBCTL_DATA     (5U << 4)

struct g259_trb {
    uint32_t bpl;
    uint32_t bph;
    uint32_t size;
    uint32_t ctrl;
};

/* DMA buffer layout (16 KB contiguous, < 4GB PA, 64-byte aligned sections) */
#define G259_OFF_EVBUF     0x0000U  /* 4096 B (1024 x u32) */
#define G259_OFF_SETUP     0x1000U  /* 64 B */
#define G259_OFF_EP0_TRB   0x1040U  /* 64 B */
#define G259_OFF_EP0_DATA  0x1080U  /* 512 B */
#define G259_OFF_IN_TRB    0x1280U  /* 64 B */
#define G259_OFF_OUT_TRB   0x12C0U  /* 64 B */
#define G259_OFF_TX_BUF    0x1400U  /* 1024 B */
#define G259_OFF_RX_BUF    0x1800U  /* 1024 B */

enum g259_ep0_st {
    G259_EP0_SETUP = 0,
    G259_EP0_DATA_IN,
    G259_EP0_DATA_OUT,
    G259_EP0_STATUS_2STAGE,
    G259_EP0_STATUS_WAIT,
};

static volatile uint8_t *g259_dwc_va = nullptr;
static IOBufferMemoryDescriptor *g259_dma_md = nullptr;
static uint8_t *g259_dma_va = nullptr;
static uint64_t g259_dma_pa = 0;
static uint32_t g259_ev_idx = 0;
static enum g259_ep0_st g259_ep0_state = G259_EP0_SETUP;
static uint32_t g259_ep0_three_stage = 0;
static uint32_t g259_ep0_setup_armed = 0;
static uint32_t g259_configured = 0;
static uint32_t g259_dtr = 0;
static uint32_t g259_in_busy = 0;
static uint32_t g259_in_rsc = 0;
static uint32_t g259_out_rsc = 0;
static uint32_t g259_poll_ticks = 0;
static volatile uint32_t g259_usb_started = 0;
static thread_call_t g259_usb_tc = nullptr;
static uint8_t g259_line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08 }; /* 115200 8N1 */

/* Standard USB 2.0 High-Speed CDC-ACM Descriptors */
static const uint8_t g259_dev_desc[18] = {
    18, 0x01,       /* bLength, DEVICE */
    0x00, 0x02,     /* bcdUSB 2.00 */
    0x02, 0x00, 0x00, /* bDeviceClass=CDC, Sub=0, Proto=0 */
    64,             /* bMaxPacketSize0 */
    0xD1, 0x18,     /* idVendor = 0x18D1 */
    0x50, 0x4E,     /* idProduct = 0x4E50 */
    0x00, 0x01,     /* bcdDevice = 1.00 */
    1, 2, 3,        /* iManufacturer, iProduct, iSerialNumber */
    1               /* bNumConfigurations */
};

static const uint8_t g259_qual_desc[10] = {
    10, 0x06, 0x00, 0x02, 0x02, 0x00, 0x00, 64, 1, 0
};

static const uint8_t g259_cfg_desc[67] = {
    /* Configuration Descriptor (9) */
    9, 0x02, 67, 0, 2, 1, 0, 0xC0, 250,
    /* Interface 0: CDC Comm (9) */
    9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
    /* CDC Header (5) */
    5, 0x24, 0x00, 0x10, 0x01,
    /* CDC Call Management (5) */
    5, 0x24, 0x01, 0x00, 0x01,
    /* CDC ACM (4) */
    4, 0x24, 0x02, 0x02,
    /* CDC Union (5) */
    5, 0x24, 0x06, 0x00, 0x01,
    /* Endpoint 0x82 Interrupt IN (7) */
    7, 0x05, 0x82, 0x03, 16, 0, 9,
    /* Interface 1: CDC Data (9) */
    9, 0x04, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    /* Endpoint 0x01 Bulk OUT (7) */
    7, 0x05, 0x01, 0x02, 0x00, 0x02, 0,
    /* Endpoint 0x81 Bulk IN (7) */
    7, 0x05, 0x81, 0x02, 0x00, 0x02, 0,
};

static inline uint32_t g259_r32(uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(g259_dwc_va + off);
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}
static inline void g259_w32(uint32_t off, uint32_t v) {
    __asm__ volatile("dsb st" ::: "memory");
    *(volatile uint32_t *)(g259_dwc_va + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline void g259_dc_clean(const void *p, size_t len) {
    uintptr_t a = (uintptr_t)p & ~63UL;
    uintptr_t e = ((uintptr_t)p + len + 63UL) & ~63UL;
    for (; a < e; a += 64UL) __asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline void g259_mmio_write(volatile uint8_t *dst, const uint8_t *src, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline void g259_mmio_read(uint8_t *dst, const volatile uint8_t *src, uint32_t n) {
    __asm__ volatile("dsb ld" ::: "memory");
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
}
static inline void g259_dc_inv(void *p, size_t len) {
    uintptr_t a = (uintptr_t)p & ~63UL;
    uintptr_t e = ((uintptr_t)p + len + 63UL) & ~63UL;
    for (; a < e; a += 64UL) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static uint32_t
g259_ep_cmd(uint32_t ep, uint32_t cmd, uint32_t p0, uint32_t p1, uint32_t p2)
{
    g259_w32(DWC3_DEPCMDPAR2(ep), p2);
    g259_w32(DWC3_DEPCMDPAR1(ep), p1);
    g259_w32(DWC3_DEPCMDPAR0(ep), p0);
    g259_w32(DWC3_DEPCMD(ep), cmd | DWC3_CMD_CMDACT);
    for (int i = 0; i < 10000; i++) {
        uint32_t v = g259_r32(DWC3_DEPCMD(ep));
        if ((v & DWC3_CMD_CMDACT) == 0) return v;
        delay(1);
    }
    return 0xFFFFFFFFU;
}

static void
g259_ep0_cfg(uint32_t maxpkt, uint32_t action)
{
    /* action: 0=Initialize, 2=Modify */
    uint32_t p0 = (action << 30) | (maxpkt << 3); /* Control type = 0 */
    uint32_t p1_out = (1U << 8) | (1U << 10) | (0U << 25); /* XferCmpl + XferNotReady, ep0 */
    uint32_t p1_in  = (1U << 8) | (1U << 10) | (1U << 25); /* XferCmpl + XferNotReady, ep1 */
    g259_ep_cmd(0, DWC3_CMD_DEPCFG, p0, p1_out, 0);
    g259_ep_cmd(1, DWC3_CMD_DEPCFG, p0, p1_in, 0);
}

static void
g259_ep0_start_trb(uint32_t ep, uint64_t buf_pa, uint32_t len, uint32_t trbctl)
{
    volatile struct g259_trb *trb = (volatile struct g259_trb *)(g259_dma_va + G259_OFF_EP0_TRB);
    trb->bpl  = (uint32_t)(buf_pa & 0xFFFFFFFFULL);
    trb->bph  = (uint32_t)(buf_pa >> 32);
    trb->size = len & 0x00FFFFFFU;
    __asm__ volatile("dsb st" ::: "memory");
    trb->ctrl = trbctl | DWC3_TRB_HWO | DWC3_TRB_LST | DWC3_TRB_IOC;
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t tpa = g259_dma_pa + G259_OFF_EP0_TRB;
    g259_ep_cmd(ep, DWC3_CMD_DEPSTRTXFER, (uint32_t)(tpa >> 32), (uint32_t)tpa, 0);
}

static void
g259_ep0_queue_setup(void)
{
    if (g259_ep0_setup_armed) return;
    g259_ep0_state = G259_EP0_SETUP;
    g259_ep0_three_stage = 0;
    g259_ep0_setup_armed = 1;
    g259_ep0_start_trb(0, g259_dma_pa + G259_OFF_SETUP, 8U, DWC3_TRBCTL_SETUP);
}

static void
g259_queue_bulk_out(void)
{
    volatile struct g259_trb *trb = (volatile struct g259_trb *)(g259_dma_va + G259_OFF_OUT_TRB);
    uint64_t bpa = g259_dma_pa + G259_OFF_RX_BUF;
    trb->bpl  = (uint32_t)bpa;
    trb->bph  = (uint32_t)(bpa >> 32);
    trb->size = 512U;
    __asm__ volatile("dsb st" ::: "memory");
    trb->ctrl = DWC3_TRBCTL_NORMAL | DWC3_TRB_HWO | DWC3_TRB_LST | DWC3_TRB_IOC;
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t tpa = g259_dma_pa + G259_OFF_OUT_TRB;
    uint32_t r = g259_ep_cmd(2, DWC3_CMD_DEPSTRTXFER, (uint32_t)(tpa >> 32), (uint32_t)tpa, 0);
    g259_out_rsc = (r >> 16) & 0x7FU;
}

static void
g259_kick_tx(void)
{
    if (!g259_configured || g259_in_busy) return;
    uint32_t h = __atomic_load_n(&g259_log_head, __ATOMIC_ACQUIRE);
    uint32_t t = __atomic_load_n(&g259_log_tail, __ATOMIC_RELAXED);
    if (h == t) return;
    uint32_t avail = h - t;
    if (avail > G259_LOG_SIZE) {
        t = h - (G259_LOG_SIZE - 512U);
        avail = h - t;
    }
    uint32_t n = (avail > 512U) ? 512U : avail;
    volatile uint8_t *tx = g259_dma_va + G259_OFF_TX_BUF;
    for (uint32_t i = 0; i < n; i++) {
        tx[i] = (uint8_t)g259_log_buf[(t + i) & G259_LOG_MASK];
    }
    __atomic_store_n(&g259_log_tail, t + n, __ATOMIC_RELEASE);
    __asm__ volatile("dsb st" ::: "memory");

    volatile struct g259_trb *trb = (volatile struct g259_trb *)(g259_dma_va + G259_OFF_IN_TRB);
    uint64_t bpa = g259_dma_pa + G259_OFF_TX_BUF;
    trb->bpl  = (uint32_t)bpa;
    trb->bph  = (uint32_t)(bpa >> 32);
    trb->size = n;
    __asm__ volatile("dsb st" ::: "memory");
    trb->ctrl = DWC3_TRBCTL_NORMAL | DWC3_TRB_HWO | DWC3_TRB_LST | DWC3_TRB_IOC;
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t tpa = g259_dma_pa + G259_OFF_IN_TRB;
    g259_in_busy = 1;
    uint32_t r = g259_ep_cmd(3, DWC3_CMD_DEPSTRTXFER, (uint32_t)(tpa >> 32), (uint32_t)tpa, 0);
    g259_in_rsc = (r >> 16) & 0x7FU;
}

static void
g259_enable_data_eps(void)
{
    /* DEPSTARTCFG with XferRscIdx = 2 for non-EP0 endpoints */
    g259_ep_cmd(0, DWC3_CMD_DEPSTARTCFG | (2U << 16), 0, 0, 0);

    /* EP1-OUT (phys ep 2): Bulk (2), maxpkt=512, USB ep=2 (1 OUT) */
    g259_ep_cmd(2, DWC3_CMD_DEPCFG, (2U << 1) | (512U << 3), (1U << 8) | (2U << 25), 0);
    g259_ep_cmd(2, DWC3_CMD_DEPXFERCFG, 1U, 0, 0);

    /* EP1-IN (phys ep 3): Bulk (2), maxpkt=512, FIFO 1, USB ep=3 (1 IN) */
    g259_ep_cmd(3, DWC3_CMD_DEPCFG, (2U << 1) | (512U << 3) | (1U << 17), (1U << 8) | (3U << 25), 0);
    g259_ep_cmd(3, DWC3_CMD_DEPXFERCFG, 1U, 0, 0);

    /* EP2-IN (phys ep 5): Interrupt (3), maxpkt=16, FIFO 2, USB ep=5 (2 IN) */
    g259_ep_cmd(5, DWC3_CMD_DEPCFG, (3U << 1) | (16U << 3) | (2U << 17), (1U << 8) | (5U << 25) | (8U << 16), 0);
    g259_ep_cmd(5, DWC3_CMD_DEPXFERCFG, 1U, 0, 0);

    g259_w32(DWC3_DALEPENA, (1U << 0) | (1U << 1) | (1U << 2) | (1U << 3) | (1U << 5));
    g259_configured = 1;
    g259_in_busy = 0;
    g259_queue_bulk_out();
}

static uint32_t
g259_make_str_desc(uint8_t *dst, const char *s)
{
    uint32_t len = 2;
    dst[1] = 0x03;
    while (*s && len < 126) {
        dst[len++] = (uint8_t)*s++;
        dst[len++] = 0;
    }
    dst[0] = (uint8_t)len;
    return len;
}

static void
g259_handle_setup(void)
{
    uint8_t *su = g259_dma_va + G259_OFF_SETUP;
    g259_dc_inv(su, 8);
    uint8_t bmReq = su[0];
    uint8_t bReq  = su[1];
    uint16_t wVal = (uint16_t)su[2] | ((uint16_t)su[3] << 8);
    uint16_t wLen = (uint16_t)su[6] | ((uint16_t)su[7] << 8);
    uint8_t *dbuf = g259_dma_va + G259_OFF_EP0_DATA;

    if ((bmReq & 0x60U) == 0x00U) {
        /* Standard request */
        if (bReq == 0x05U) { /* SET_ADDRESS */
            uint32_t dcfg = g259_r32(DWC3_DCFG);
            dcfg = (dcfg & ~(0x7FU << 3)) | (((uint32_t)wVal & 0x7FU) << 3);
            g259_w32(DWC3_DCFG, dcfg);
            g259_ep0_state = G259_EP0_STATUS_2STAGE;
            g259_ep0_three_stage = 0;
            return;
        }
        if (bReq == 0x06U) { /* GET_DESCRIPTOR */
            uint8_t dtype = (uint8_t)(wVal >> 8);
            uint8_t didx  = (uint8_t)(wVal & 0xFFU);
            uint32_t n = 0;
            if (dtype == 0x01U) {
                g259_mmio_write(dbuf, g259_dev_desc, sizeof(g259_dev_desc));
                n = sizeof(g259_dev_desc);
            } else if (dtype == 0x02U) {
                g259_mmio_write(dbuf, g259_cfg_desc, sizeof(g259_cfg_desc));
                n = sizeof(g259_cfg_desc);
            } else if (dtype == 0x06U) {
                g259_mmio_write(dbuf, g259_qual_desc, sizeof(g259_qual_desc));
                n = sizeof(g259_qual_desc);
            } else if (dtype == 0x03U) {
                uint8_t sbuf[128];
                if (didx == 0) {
                    sbuf[0] = 4; sbuf[1] = 3; sbuf[2] = 0x09; sbuf[3] = 0x04; n = 4;
                } else if (didx == 1) {
                    n = g259_make_str_desc(sbuf, "G0345D");
                } else if (didx == 2) {
                    n = g259_make_str_desc(sbuf, "G0345D XNU Serial Log");
                } else {
                    n = g259_make_str_desc(sbuf, "V280");
                }
                g259_mmio_write(dbuf, sbuf, n);
            }
            if (n > 0) {
                if (n > wLen) n = wLen;
                g259_dc_clean(dbuf, n);
                g259_ep0_state = G259_EP0_DATA_IN;
                g259_ep0_three_stage = 1;
                g259_ep0_start_trb(1, g259_dma_pa + G259_OFF_EP0_DATA, n, DWC3_TRBCTL_DATA);
                return;
            }
        }
        if (bReq == 0x09U) { /* SET_CONFIGURATION */
            if ((wVal & 0xFFU) != 0) g259_enable_data_eps();
            g259_ep0_state = G259_EP0_STATUS_2STAGE;
            g259_ep0_three_stage = 0;
            return;
        }
        if (bReq == 0x08U) { /* GET_CONFIGURATION */
            dbuf[0] = (uint8_t)g259_configured;
            g259_dc_clean(dbuf, 1);
            g259_ep0_state = G259_EP0_DATA_IN;
            g259_ep0_three_stage = 1;
            g259_ep0_start_trb(1, g259_dma_pa + G259_OFF_EP0_DATA, 1U, DWC3_TRBCTL_DATA);
            return;
        }
        if (bReq == 0x00U) { /* GET_STATUS */
            dbuf[0] = 0; dbuf[1] = 0;
            g259_dc_clean(dbuf, 2);
            g259_ep0_state = G259_EP0_DATA_IN;
            g259_ep0_three_stage = 1;
            g259_ep0_start_trb(1, g259_dma_pa + G259_OFF_EP0_DATA, (wLen < 2U) ? wLen : 2U, DWC3_TRBCTL_DATA);
            return;
        }
    } else if ((bmReq & 0x60U) == 0x20U) {
        /* CDC Class requests */
        if (bReq == 0x20U && wLen > 0) { /* SET_LINE_CODING */
            g259_ep0_state = G259_EP0_DATA_OUT;
            g259_ep0_three_stage = 1;
            g259_ep0_start_trb(0, g259_dma_pa + G259_OFF_EP0_DATA, 64U, DWC3_TRBCTL_DATA);
            return;
        }
        if (bReq == 0x21U) { /* GET_LINE_CODING */
            uint32_t n = (wLen < 7U) ? wLen : 7U;
            g259_mmio_write(dbuf, g259_line_coding, 7);
            g259_dc_clean(dbuf, n);
            g259_ep0_state = G259_EP0_DATA_IN;
            g259_ep0_three_stage = 1;
            g259_ep0_start_trb(1, g259_dma_pa + G259_OFF_EP0_DATA, n, DWC3_TRBCTL_DATA);
            return;
        }
        if (bReq == 0x22U) { /* SET_CONTROL_LINE_STATE */
            g259_dtr = wVal & 1U;
            g259_ep0_state = G259_EP0_STATUS_2STAGE;
            g259_ep0_three_stage = 0;
            return;
        }
    }

    /* Unsupported request -> stall EP0-OUT and re-arm SETUP */
    g259_ep_cmd(0, DWC3_CMD_DEPSETSTALL, 0, 0, 0);
    g259_ep0_queue_setup();
}

static void
g259_dwc3_init_hw(void)
{
    g259_dwc_va = (volatile uint8_t *)ml_io_map(0x06A00000UL, 0x10000UL);
    if (!g259_dwc_va) return;

    /* Use 16 KB of unused cont_splash carveout at PA 0x84000000 (uncacheable, <4GB, contiguous) */
    g259_dma_pa = 0x84000000ULL;
    g259_dma_va = (uint8_t *)ml_io_map(0x84000000UL, 0x10000UL);
    if (!g259_dma_va) return;
    for (uint32_t zi = 0; zi < 16384U; zi += 4U) {
        *(volatile uint32_t *)(g259_dma_va + zi) = 0U;
    }
    __asm__ volatile("dsb sy" ::: "memory");

    uint32_t snpsid = g259_r32(DWC3_GSNPSID);
    g259_log_str("\r\n[V259-USB] DWC3 init GSNPSID=0x");
    g259_log_hex32(snpsid);
    g259_log_str(" dma_pa=0x");
    g259_log_hex32((uint32_t)g259_dma_pa);
    g259_log_str("\r\n");

    /* Assert Qualcomm QSCRATCH_HS_PHY_CTRL (0x06AF8810) UTMI_OTG_VBUS_VALID | SW_SESSVLD_SEL */
    volatile uint8_t *qscratch_va = (volatile uint8_t *)ml_io_map(0x06AF8000UL, 0x1000UL);
    if (qscratch_va) {
        uint32_t hpc = *(volatile uint32_t *)(qscratch_va + 0x810U);
        __asm__ volatile("dsb ld" ::: "memory");
        hpc |= (1U << 20) | (1U << 28);
        __asm__ volatile("dsb st" ::: "memory");
        *(volatile uint32_t *)(qscratch_va + 0x810U) = hpc;
        __asm__ volatile("dsb sy" ::: "memory");
    }

    /* Clear GUSB2PHYCFG(0).SUSPHY (bit 6) so HS PHY stays awake */
    g259_w32(0xC200U, g259_r32(0xC200U) & ~(1U << 6));

    /* Stop + Device Soft Reset */
    g259_w32(DWC3_DCTL, g259_r32(DWC3_DCTL) & ~(1U << 31));
    delay(2000);
    g259_w32(DWC3_DCTL, (1U << 30));
    for (int i = 0; i < 5000; i++) {
        if ((g259_r32(DWC3_DCTL) & (1U << 30)) == 0) break;
        delay(2);
    }
    g259_w32(0xC200U, g259_r32(0xC200U) & ~(1U << 6));

    /* Device mode, disable clock gating */
    uint32_t gctl = g259_r32(DWC3_GCTL);
    gctl &= ~(3U << 12);
    gctl |= (2U << 12) | 1U;
    g259_w32(DWC3_GCTL, gctl);

    /* Event buffer 0 (4 KB, IRQ masked for polling) */
    g259_ev_idx = 0;
    g259_w32(DWC3_GEVNTADRLO(0), (uint32_t)g259_dma_pa);
    g259_w32(DWC3_GEVNTADRHI(0), (uint32_t)(g259_dma_pa >> 32));
    g259_w32(DWC3_GEVNTSIZ(0), 4096U | (1U << 31));
    uint32_t stale = g259_r32(DWC3_GEVNTCOUNT(0)) & 0xFFFCU;
    if (stale) g259_w32(DWC3_GEVNTCOUNT(0), stale);

    /* DCFG: High-Speed (0), DevAddr=0, NUMP=4 */
    uint32_t dcfg = g259_r32(DWC3_DCFG);
    dcfg &= ~((7U << 0) | (0x7FU << 3) | (0x1FU << 17));
    dcfg |= (0U << 0) | (4U << 17);
    g259_w32(DWC3_DCFG, dcfg);

    /* Enable Reset, ConnectDone, Disconnect events */
    g259_w32(DWC3_DEVTEN, 0x07U);

    /* Configure EP0-OUT (0) and EP0-IN (1) */
    g259_ep_cmd(0, DWC3_CMD_DEPSTARTCFG, 0, 0, 0);
    g259_ep0_cfg(64U, 0U);
    g259_ep_cmd(0, DWC3_CMD_DEPXFERCFG, 1U, 0, 0);
    g259_ep_cmd(1, DWC3_CMD_DEPXFERCFG, 1U, 0, 0);
    g259_w32(DWC3_DALEPENA, 0x03U);

    /* Arm initial SETUP TRB and assert RunStop to enumerate on Windows */
    g259_ep0_queue_setup();
    g259_w32(DWC3_DCTL, g259_r32(DWC3_DCTL) | (1U << 31));
}

static void
g259_dwc3_poll(void)
{
    if (!g259_dwc_va || !g259_dma_va) return;

    uint32_t cnt = g259_r32(DWC3_GEVNTCOUNT(0)) & 0xFFFCU;
    uint32_t *evbuf = (uint32_t *)(g259_dma_va + G259_OFF_EVBUF);
    uint32_t processed = 0;

    while (cnt >= 4U && processed < 64U) {
        g259_dc_inv(&evbuf[g259_ev_idx], 4U);
        uint32_t ev = evbuf[g259_ev_idx];
        g259_ev_idx = (g259_ev_idx + 1U) & 1023U;
        g259_w32(DWC3_GEVNTCOUNT(0), 4U);
        cnt -= 4U;
        processed++;

        if (ev & 1U) {
            /* Device-specific event */
            uint32_t etype = (ev >> 8) & 0xFU;
            if (etype == 1U) { /* USB Reset */
                g259_configured = 0;
                g259_dtr = 0;
                g259_in_busy = 0;
                g259_w32(DWC3_DALEPENA, 0x03U);
                g259_w32(DWC3_DCFG, g259_r32(DWC3_DCFG) & ~(0x7FU << 3));
                g259_ep0_queue_setup();
            } else if (etype == 2U) { /* Connect Done */
                g259_ep0_cfg(64U, 2U); /* Modify maxpkt=64 */
            } else if (etype == 0U) { /* Disconnect */
                g259_configured = 0;
                g259_dtr = 0;
                g259_in_busy = 0;
            }
        } else {
            /* Endpoint-specific event */
            uint32_t ep    = (ev >> 1) & 0x1FU;
            uint32_t etype = (ev >> 6) & 0xFU;
            uint32_t estat = (ev >> 12) & 0xFU;

            if (ep == 0U || ep == 1U) {
                if (etype == 1U) { /* XferComplete */
                    if (g259_ep0_state == G259_EP0_SETUP && ep == 0U) {
                        g259_ep0_setup_armed = 0;
                        g259_handle_setup();
                    } else if (g259_ep0_state == G259_EP0_DATA_OUT && ep == 0U) {
                        g259_dc_inv(g259_dma_va + G259_OFF_EP0_DATA, 7);
                        g259_mmio_read(g259_line_coding, g259_dma_va + G259_OFF_EP0_DATA, 7);
                    } else if (g259_ep0_state == G259_EP0_STATUS_WAIT) {
                        g259_ep0_queue_setup();
                    }
                } else if (etype == 3U && (estat & 3U) == 2U) { /* XferNotReady: Control Status */
                    uint32_t trbctl = g259_ep0_three_stage ? DWC3_TRBCTL_STATUS3 : DWC3_TRBCTL_STATUS2;
                    g259_ep0_state = G259_EP0_STATUS_WAIT;
                    g259_ep0_start_trb(ep, g259_dma_pa + G259_OFF_EP0_DATA, 0U, trbctl);
                }
            } else if (ep == 3U && etype == 1U) { /* Bulk IN complete */
                g259_in_busy = 0;
            } else if (ep == 2U && etype == 1U) { /* Bulk OUT complete */
                volatile struct g259_trb *rtrb = (volatile struct g259_trb *)(g259_dma_va + G259_OFF_OUT_TRB);
                uint32_t rem = rtrb->size & 0x00FFFFFFU;
                uint32_t rlen = (rem <= 512U) ? (512U - rem) : 0U;
                volatile uint8_t *rx = g259_dma_va + G259_OFF_RX_BUF;
                for (uint32_t ri = 0; ri < rlen; ri++) {
                    uint8_t ch = rx[ri];
                    if (ch == 'R') {
                        g259_log_str("[V268-CMD] Reboot via APSS WDT\r\n");
                        g268_reboot_ticks = 40U;
                    } else if (ch == 'T') {
                        g259_log_str("[V268-CMD] Synthetic tap Settings (670,259)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 1;
                    } else if (ch == 'S') {
                        g259_log_str("[V268-CMD] Synthetic swipe left (850->150,1200)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 2;
                    } else if (ch == '1') {
                        g259_log_str("[R50-CMD] Tap Home Col4 Calculator (939,255)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 3;
                    } else if (ch == '2') {
                        g259_log_str("[R50-CMD] Tap Settings General (540,1740)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 4;
                    } else if (ch == '3') {
                        g259_log_str("[R50-CMD] Tap General About (540,420)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 5;
                    } else if (ch == '4') {
                        g259_log_str("[R50-CMD] Scroll Settings down (540,1850->550)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 6;
                    } else if (ch == '5') {
                        g259_log_str("[R50-CMD] Tap Settings Display/Row (540,2004)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 7;
                    } else if (ch == '6') {
                        g259_log_str("[R50-CMD] Tap Nav Back (133,210)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 8;
                    } else if (ch == '7') {
                        g259_log_str("[R50-CMD] Press HID Home Button (Consumer 0x40)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 9;
                    } else if (ch == '8') {
                        g259_log_str("[R53-CMD] Tap Home Row2 Col1 Clock (141,550)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 10;
                    } else if (ch == '9') {
                        g259_log_str("[R53-CMD] Tap Home Row2 Col2 Compass (407,550)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 11;
                    } else if (ch == '0') {
                        g259_log_str("[R53-CMD] Tap Home Row2 Col3 Contacts (670,550)\r\n");
                        g268_synth_step = 0;
                        g268_synth_mode = 12;
                    } else if (ch == 'Q') {
                        __atomic_store_n(&g268_want_diag, 2U, __ATOMIC_RELEASE);
                    } else if (ch == 'D') {
                        g268_want_diag = 1;
                        g282_dump_boot_status();
                    } else if (ch == 'G') {
                        g259_log_str("[V281-CMD] GPU smoke requested\r\n");
                        g281_trigger_gpu_smoke();
                    } else if (ch == 'M') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        g259_log_str("[R35-STAT] rx_cmds=0x"); g35_log_hex32(g35_rx_cmds);
                        g259_log_str(" rx_bytes=0x"); g35_log_hex32(g35_rx_bytes);
                        g259_log_str("\r\n");
                    } else if (ch == 'U') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g41_ufs_want_diag, 1U, __ATOMIC_RELEASE);
                    } else if (ch == 'B') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g47_pmic_want_diag, 1U, __ATOMIC_RELEASE);
                    } else if (ch == 'C') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g51_want_cpufreq_diag, 1U, __ATOMIC_RELEASE);
                    } else if (ch == 'X') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g52_want_smp_diag, 1U, __ATOMIC_RELEASE);
                    } else if (ch == 'P') {
                        g259_log_str("[V282-CMD] Probe PON bootloader flag (no reset)\r\n");
                        g282_set_pon_bootloader_mode();
                    } else if (ch == 'F') {
                        g259_log_str("[V282-CMD] Reboot to fastboot (PS_HOLD WARM + PON_SOFT_RB_SPARE + IMEM=0x77665500)\r\n");
                        g282_set_pon_bootloader_mode();
                        volatile uint32_t *imem = (volatile uint32_t *)ml_io_map(0x066BF000UL, 0x1000UL);
                        if (imem) {
                            imem[0x65CU / 4U] = 0x77665500U;
                            __asm__ volatile("dsb sy" ::: "memory");
                        }
                        volatile uint32_t *tcsr = (volatile uint32_t *)ml_io_map(0x007B3000UL, 0x1000UL);
                        if (tcsr) {
                            tcsr[0] = 0x00000000U; /* ensure not EDL 9008 */
                            __asm__ volatile("dsb sy" ::: "memory");
                        }
                        if (!g282_pshold_va) {
                            g282_pshold_va = (volatile uint32_t *)ml_io_map(0x004AB000UL, 0x1000UL);
                        }
                        g282_use_pshold = 1U;
                        g268_reboot_ticks = 150U; /* ~0.6s so USB log flushes */
                    }
                }
                g259_queue_bulk_out();
            }
        }
    }

    g259_kick_tx();
    if (g268_reboot_ticks > 0U) {
        g268_reboot_ticks--;
        if (g268_reboot_ticks == 0U) {
            /* R52c: Quiesce all other Kryo cores & detach DWC3 before reset */
            g52_smp_quiesce_others_for_reboot();
            if (g259_dwc_va) {
                g259_w32(DWC3_DCTL, g259_r32(DWC3_DCTL) & ~(1U << 31));
                __asm__ volatile("dsb sy" ::: "memory");
                IODelay(20000);
            }
            if (g282_use_pshold && g282_pshold_va) {
                *g282_pshold_va = 0x00000000U;
                __asm__ volatile("dsb sy" ::: "memory");
                IODelay(200000);
            }
            /* Fallback 1: PSCI SYSTEM_RESET */
            g52_psci_system_reset();
            IODelay(200000);
            /* Fallback 2: APSS WDT immediate bite */
            uint64_t wva = __atomic_exchange_n(&g181_wdt_va, 0ULL, __ATOMIC_ACQ_REL);
            if (wva) {
                *(volatile uint32_t *)(wva + 0x10) = 0x200U;
                *(volatile uint32_t *)(wva + 0x14) = 0x400U;
                *(volatile uint32_t *)(wva + 0x04) = 1U;
                *(volatile uint32_t *)(wva + 0x08) = 1U;
                __asm__ volatile("dsb sy" ::: "memory");
            }
            for (;;) { __asm__ volatile("wfi"); }
        }
    }
    g259_poll_ticks++;
    if ((g259_poll_ticks % 1250U) == 0U) { /* every ~5s */
        g259_log_str("[V259] alive cfg=");
        g259_log_u32(g259_configured);
        g259_log_str(" dtr=");
        g259_log_u32(g259_dtr);
        g259_log_str("\r\n");
    }
}

static void
g259_usb_poll_cb(thread_call_param_t p0 __unused, thread_call_param_t p1 __unused)
{
    if (!g259_dwc_va) {
        g259_dwc3_init_hw();
    } else {
        g259_dwc3_poll();
    }
    if (g259_usb_tc) {
        uint64_t dl = 0;
        clock_interval_to_deadline(g259_configured ? 4U : 1U, kMillisecondScale, &dl);
        thread_call_enter_delayed(g259_usb_tc, dl);
    }
}

static void
g259_usb_start(void)
{
    if (__atomic_exchange_n(&g259_usb_started, 1U, __ATOMIC_ACQ_REL)) return;
    g259_usb_tc = thread_call_allocate(g259_usb_poll_cb, nullptr);
    if (g259_usb_tc) {
        uint64_t dl = 0;
        clock_interval_to_deadline(100U, kMillisecondScale, &dl);
        thread_call_enter_delayed(g259_usb_tc, dl);
    }
}

#endif /* G259_DWC3_SERIAL_H */
