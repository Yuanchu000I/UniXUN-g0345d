#ifndef G47_PMIC_CORE_H
#define G47_PMIC_CORE_H

/*
 * Stage R47 — MSM8996 / PM8994 / PMI8994 Pure SPMI/Backlight/Buttons/Battery Core
 * Zero XNU/IOKit dependencies — 100% host-testable under ASan + UBSan + -Werror.
 *
 * Register definitions verified against Qualcomm MSM8996 Linux kernel sources:
 *   - drivers/spmi/spmi-pmic-arb.c (PMIC Arbiter v2: core=0x0400f000, cnfg=0x0400a000)
 *   - drivers/leds/leds-qpnp-wled.c (PMI8994 WLED ctrl=3:0xd800, sink=3:0xd900)
 *   - drivers/input/misc/qpnp-power-on.c (PM8994 PON=0:0x0800, RT_STS=+0x10)
 *   - drivers/gpio/qpnp-pin.c (PM8994 GPIO2=0:0xc100 Vol+, GPIO4=0:0xc300 Home/Gree)
 *   - drivers/power/supply/qcom/qpnp-fg.c (PMI8994 FG SOC=2:0x4000, BATT=2:0x4100)
 *   - drivers/power/supply/qcom/bcl_peripheral.c (PMI8994 BCL ADC=2:0x4200)
 *   - drivers/power/supply/qcom/qpnp-smbcharger.c (PMI8994 CHGR=2:0x1000, BAT=2:0x1200, USB=2:0x1300)
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- MSM8996 SPMI PMIC Arbiter v2 physical map (g0345d-live.dts:7039) ---- */
static constexpr uint64_t G47_SPMI_CORE_PHYS   = 0x0400F000ULL;
static constexpr uint64_t G47_SPMI_CNFG_PHYS   = 0x0400A000ULL;
static constexpr uint64_t G47_SPMI_CHNLS_PHYS  = 0x04400000ULL;
static constexpr uint64_t G47_SPMI_OBSRVR_PHYS = 0x04C00000ULL;

static constexpr uint32_t G47_SPMI_VERSION_V2_MIN = 0x20010000U;
static constexpr uint32_t G47_SPMI_OWNERSHIP_BASE = 0x0700U; /* in cnfg */
static constexpr uint32_t G47_SPMI_REG_CHNL_BASE  = 0x0800U; /* in core */
static constexpr uint32_t G47_SPMI_MAX_APIDS      = 256U;
static constexpr uint32_t G47_SPMI_APID_STRIDE    = 0x8000U;

static constexpr uint32_t G47_SPMI_CMD_OFF    = 0x00U;
static constexpr uint32_t G47_SPMI_STATUS_OFF = 0x08U;
static constexpr uint32_t G47_SPMI_WDATA0_OFF = 0x10U;
static constexpr uint32_t G47_SPMI_RDATA0_OFF = 0x18U;

static constexpr uint32_t G47_SPMI_OP_EXT_WRITEL = 0U;
static constexpr uint32_t G47_SPMI_OP_EXT_READL  = 1U;
static constexpr uint32_t G47_SPMI_ST_DONE       = 0x1U;
static constexpr uint32_t G47_SPMI_ST_ERR_MASK   = 0xEU;

/* ---- PM8994 / PMI8994 peripheral IDs (SID, PPID) ---- */
static constexpr uint8_t G47_SID_PM8994_0  = 0U;
static constexpr uint8_t G47_SID_PMI8994_2 = 2U;
static constexpr uint8_t G47_SID_PMI8994_3 = 3U;

static constexpr uint8_t G47_PPID_REVID    = 0x01U;
static constexpr uint8_t G47_PPID_PON      = 0x08U;
static constexpr uint8_t G47_PPID_GPIO2    = 0xC1U; /* vol_up (active low) */
static constexpr uint8_t G47_PPID_GPIO4    = 0xC3U; /* key_gree / Home (active low) */

static constexpr uint8_t G47_PPID_CHGR     = 0x10U;
static constexpr uint8_t G47_PPID_BAT_IF   = 0x12U;
static constexpr uint8_t G47_PPID_USB_CHG  = 0x13U;
static constexpr uint8_t G47_PPID_FG_SOC   = 0x40U;
static constexpr uint8_t G47_PPID_FG_BATT  = 0x41U;
static constexpr uint8_t G47_PPID_FG_BCL   = 0x42U;

static constexpr uint8_t G47_PPID_WLED_CTRL = 0xD8U;
static constexpr uint8_t G47_PPID_WLED_SINK = 0xD9U;

/* ---- WLED sink register offsets (leds-qpnp-wled.c:132-184) ---- */
static constexpr uint8_t G47_WLED_CTRL_EN_REG   = 0x46U; /* bit 7 = module enable */
static constexpr uint8_t G47_WLED_CURR_SINK_REG = 0x46U; /* bits [7:4] = enabled strings 0..3 */
static constexpr uint8_t G47_WLED_SYNC_REG      = 0x47U; /* 0x0F -> delay -> 0x00 */
static constexpr uint8_t G47_WLED_SYNC_SET      = 0x0FU;
static constexpr uint8_t G47_WLED_SYNC_CLR      = 0x00U;
static constexpr uint32_t G47_WLED_MAX_LEVEL    = 4095U;
static constexpr uint32_t G47_WLED_MIN_NONZERO  = 16U;   /* 4095 * 4 / 1000 = 16 (0.4% HW floor) */
static constexpr uint32_t G47_IOS_BL_MAX        = 1024U;

static inline uint8_t g47_wled_bright_lsb_reg(uint8_t str_idx) {
    return (uint8_t)(0x57U + (str_idx * 0x10U));
}
static inline uint8_t g47_wled_bright_msb_reg(uint8_t str_idx) {
    return (uint8_t)(0x58U + (str_idx * 0x10U));
}

/* ---- SPMI v2 command & strict write allowlist ---- */
static inline uint32_t g47_spmi_fmt_cmd_v2(uint32_t opc, uint8_t reg_off, uint8_t nbytes) {
    uint32_t bc = (nbytes > 0U && nbytes <= 8U) ? (uint32_t)(nbytes - 1U) : 0U;
    return ((opc & 0x1FU) << 27) | ((uint32_t)reg_off << 4) | (bc & 0x7U);
}

/*
 * Hard safety allowlist for R47 SPMI writes:
 * ONLY PMI8994 WLED sink brightness LSB/MSB (strings 0..3) and SYNC_REG may be written.
 * All PON, regulator, FG, SMBCHG, and GPIO peripherals remain strictly read-only here
 * (leaving g282_set_pon_bootloader_mode untouched for 'F' fastboot return).
 */
static inline bool g47_spmi_write_allowed(uint8_t sid, uint8_t ppid, uint8_t reg_off) {
    if (sid != G47_SID_PMI8994_3 || ppid != G47_PPID_WLED_SINK) {
        return false;
    }
    if (reg_off == G47_WLED_SYNC_REG) {
        return true;
    }
    for (uint8_t s = 0U; s < 4U; ++s) {
        if (reg_off == g47_wled_bright_lsb_reg(s) || reg_off == g47_wled_bright_msb_reg(s)) {
            return true;
        }
    }
    return false;
}

/* ---- Backlight conversions (Order 3: display.md) ---- */
static inline uint8_t g47_wled_active_strings(uint8_t curr_sink_reg) {
    uint8_t mask = (uint8_t)((curr_sink_reg >> 4) & 0x0FU);
    return (mask != 0U) ? mask : 0x0FU; /* g0345d-live.dts: <0x10203> -> strings 0..3 */
}

static inline uint32_t g47_bl_ios_to_wled(uint32_t ios_lvl) {
    if (ios_lvl == 0U) {
        return 0U;
    }
    if (ios_lvl >= G47_IOS_BL_MAX) {
        return G47_WLED_MAX_LEVEL;
    }
    uint32_t w = (ios_lvl * G47_WLED_MAX_LEVEL + (G47_IOS_BL_MAX / 2U)) / G47_IOS_BL_MAX;
    if (w < G47_WLED_MIN_NONZERO) {
        w = G47_WLED_MIN_NONZERO;
    }
    if (w > G47_WLED_MAX_LEVEL) {
        w = G47_WLED_MAX_LEVEL;
    }
    return w;
}

static inline uint32_t g47_bl_wled_to_ios(uint32_t wled_lvl) {
    if (wled_lvl == 0U) {
        return 0U;
    }
    if (wled_lvl >= G47_WLED_MAX_LEVEL) {
        return G47_IOS_BL_MAX;
    }
    uint32_t lvl = (wled_lvl * G47_IOS_BL_MAX + (G47_WLED_MAX_LEVEL / 2U)) / G47_WLED_MAX_LEVEL;
    return (lvl == 0U) ? 1U : lvl;
}

static inline uint32_t g47_bl_nits_to_ios(int32_t nits_16_16, uint32_t max_nits = 500U) {
    if (nits_16_16 <= 0 || max_nits == 0U) {
        return 0U;
    }
    uint64_t max_fp = (uint64_t)max_nits << 16;
    uint64_t v = (uint64_t)(uint32_t)nits_16_16;
    if (v >= max_fp) {
        return G47_IOS_BL_MAX;
    }
    uint32_t lvl = (uint32_t)((v * (uint64_t)G47_IOS_BL_MAX + (max_fp / 2ULL)) / max_fp);
    return (lvl == 0U) ? 1U : lvl;
}

/* ---- Physical Buttons decoder & debouncer (Order 4: input.md) ---- */
static constexpr uint8_t G47_BTN_POWER    = (1U << 0); /* Consumer 0x30 Power */
static constexpr uint8_t G47_BTN_VOL_UP   = (1U << 1); /* Consumer 0xE9 Volume Increment */
static constexpr uint8_t G47_BTN_VOL_DOWN = (1U << 2); /* Consumer 0xEA Volume Decrement */
static constexpr uint8_t G47_BTN_HOME     = (1U << 3); /* Consumer 0x40 Menu (Gree side key) */

static inline uint8_t g47_buttons_decode(uint8_t pon_rt_sts,
                                         bool g2_valid, uint8_t gpio2_sts1,
                                         bool g4_valid, uint8_t gpio4_sts1) {
    uint8_t mask = 0U;
    /* PM8994 PON RT_STS (+0x10): bit 0 = KPDPWR_N_SET (pressed), bit 1 = RESIN_N_SET (Vol- pressed) */
    if ((pon_rt_sts & 0x01U) != 0U) mask |= G47_BTN_POWER;
    if ((pon_rt_sts & 0x02U) != 0U) mask |= G47_BTN_VOL_DOWN;
    /* PM8994 GPIO STATUS1 (+0x08): bit 7 = GPIO_EN, bit 0 = pin value (active-low -> 0 = pressed) */
    if (g2_valid && ((gpio2_sts1 & 0x80U) != 0U) && ((gpio2_sts1 & 0x01U) == 0U)) {
        mask |= G47_BTN_VOL_UP;
    }
    if (g4_valid && ((gpio4_sts1 & 0x80U) != 0U) && ((gpio4_sts1 & 0x01U) == 0U)) {
        mask |= G47_BTN_HOME;
    }
    return mask;
}

struct G47ButtonDebouncer {
    uint8_t stable_mask;
    uint8_t pending_mask;
    uint8_t pending_count;
    uint8_t threshold; /* consecutive identical samples needed (default 2) */

    void init(uint8_t init_mask = 0U, uint8_t thresh = 2U) {
        stable_mask = init_mask;
        pending_mask = init_mask;
        pending_count = 0U;
        threshold = (thresh == 0U) ? 1U : thresh;
    }

    /* Returns true if stable_mask changed. */
    bool sample(uint8_t raw_mask) {
        if (raw_mask == stable_mask) {
            pending_mask = raw_mask;
            pending_count = 0U;
            return false;
        }
        if (raw_mask == pending_mask) {
            if (pending_count < 255U) pending_count++;
        } else {
            pending_mask = raw_mask;
            pending_count = 1U;
        }
        if (pending_count >= threshold) {
            stable_mask = raw_mask;
            pending_count = 0U;
            return true;
        }
        return false;
    }
};

/* ---- PMI8994 FG + BCL ADC + SMBCHG Battery Decoder (Order 7: power.md) ---- */
static inline uint32_t g47_fg_raw_soc_to_pct(uint8_t raw_soc) {
    if (raw_soc == 0U) return 0U;
    if (raw_soc == 0xFFU) return 100U;
    /* Exact qpnp-fg.c:2248 DIV_ROUND_CLOSEST((raw - 1) * 98, 253) + 1 */
    return (((uint32_t)(raw_soc - 1U) * 98U + 126U) / 253U) + 1U;
}

/* Exact bcl_peripheral.c:265 + g0345d-live.dts (scaling=39000 uV, num=1, den=128, const=32) */
static inline uint32_t g47_bcl_adc_to_vbat_mv(uint8_t raw_adc, int8_t gain_reg) {
    uint32_t adc = (uint32_t)(raw_adc & 0x7FU);
    if (adc == 0U) return 0U;
    int64_t base_uv = (int64_t)(adc + 2U) * 39000LL;
    int64_t corr = 100LL + ((int64_t)gain_reg * 32LL) / 128LL;
    int64_t uv = (base_uv * corr) / 100LL;
    if (uv < 0LL) return 0U;
    return (uint32_t)(uv / 1000LL);
}

/* Exact bcl_peripheral.c:317 + g0345d-live.dts (scaling=39000 uA, off_num=1200, gain_const=32/128) */
static inline int32_t g47_bcl_adc_to_ibat_ma(int8_t raw_adc, int8_t gain_reg, int8_t offset_reg) {
    int64_t base_ua = (int64_t)raw_adc * 39000LL + 1200LL * (int64_t)offset_reg;
    int64_t corr = 100LL + ((int64_t)gain_reg * 32LL) / 128LL;
    int64_t ua = (base_ua * corr) / 100LL;
    return (int32_t)(ua / 1000LL);
}

struct G47SmbStatus {
    bool usb_present;
    bool battery_present;
    bool is_charging;
    bool is_full;
    uint8_t chg_type; /* 0=not charging, 1=prechg, 2=fastchg, 3=taper */
};

/* Exact qpnp-smbcharger.c:793-957 bit definitions */
static inline G47SmbStatus g47_smb_decode_status(uint8_t usb_rt_sts,
                                                 uint8_t usb_input_sts,
                                                 uint8_t chgr_rt_sts,
                                                 uint8_t chgr_sts,
                                                 uint8_t bat_pres_sts) {
    G47SmbStatus s;
    s.battery_present = ((bat_pres_sts & 0x80U) != 0U);
    bool src_det = ((usb_rt_sts & 0x04U) != 0U) && ((usb_rt_sts & 0x02U) == 0U); /* SRC_DET && !OV */
    bool in_ok   = ((usb_input_sts & (0x20U | 0x10U | 0x08U)) != 0U);           /* 9V|UNREG|LV */
    s.usb_present = src_det && in_ok;
    s.chg_type = (uint8_t)((chgr_sts >> 1) & 0x03U);
    s.is_full = false;
    s.is_charging = false;
    if (s.usb_present) {
        if ((chgr_rt_sts & 0x80U) != 0U || (chgr_rt_sts & 0x02U) != 0U) {
            s.is_full = true;
        } else if ((chgr_sts & 0x08U) == 0U && s.chg_type != 0U) {
            s.is_charging = true;
        }
    }
    return s;
}

#endif /* G47_PMIC_CORE_H */
