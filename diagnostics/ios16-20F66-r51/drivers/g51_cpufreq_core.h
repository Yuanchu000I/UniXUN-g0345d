#ifndef G51_CPUFREQ_CORE_H
#define G51_CPUFREQ_CORE_H

/*
 * Stage R51 — Pure C/C++17 Host-Testable Core Logic for MSM8996 v3.1 Kryo CpuFreq (Order 7 power.md)
 *
 * Derived directly from Gree G0345D MSM8996 v3.1 hardware definitions & R51a live silicon verification:
 *   - msm8996.dtsi / msm8996-v3.dtsi / msm8996-regulator.dtsi
 *   - drivers/clk/msm/clock-cpu-8996.c & clock-pll.c
 *   - drivers/regulator/spm-regulator.c & kryo-regulator.c
 *   - drivers/thermal/msm-tsens.c (TSENS_TYPE3 / TSENS v2)
 *   - R51a silicon verified: bin=0, PM8994 S11 FTS2.5 = 905 mV, k0_bhs=1, k1_bhs=1, TSENS 21/21 valid
 *
 * Strictly NO XNU headers — compiles cleanly under host g++ -Wall -Wextra -Werror -fsanitize=address,undefined
 * as well as XNU ARM64 kernel build (-fno-vectorize -fno-slp-vectorize).
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- MSM8996 v3.1 Physical Register Map ---- */
#define G51_APC0_PHYS           0x06400000ULL /* Silver / PWRCL PLL + MUX (4 KiB) */
#define G51_APC1_PHYS           0x06480000ULL /* Gold   / PERFCL PLL + MUX (4 KiB) */
#define G51_CBF_MUX_PHYS        0x09A11000ULL /* HMSS Coherent Bus Fabric MUX (4 KiB) */
#define G51_CBF_PLL_PHYS        0x09A20000ULL /* HMSS CBF PLL (4 KiB) */
#define G51_APCS_AUX_PAGE_PHYS  0x09820000ULL /* APCS AUX divider @ +0x50 */
#define G51_APCS_AUX_OFF        0x00000050U
#define G51_KRYO0_VREG_PHYS     0x099A2000ULL /* Kryo0 LDO/BHS control */
#define G51_KRYO1_VREG_PHYS     0x099D2000ULL /* Kryo1 LDO/BHS control */
#define G51_EFUSE_PAGE_PHYS     0x00074000ULL /* QFPROM Speed Bin @ +0x130 */
#define G51_EFUSE_SPEEDBIN_OFF  0x00000130U
#define G51_TSENS0_PHYS         0x004A8000ULL /* TSENS0 (2 pages, status @ +0x10A0) */
#define G51_TSENS1_PHYS         0x004AC000ULL /* TSENS1 (2 pages, status @ +0x10A0) */
#define G51_TSENS_MAP_SIZE      0x00002000ULL
#define G51_TSENS_SN_STATUS_OFF 0x000010A0U
#define G51_TSENS_TRDY_OFF      0x000010E4U
#define G51_TSENS0_NUM_SENSORS  13U
#define G51_TSENS1_NUM_SENSORS  8U

/* APC0 / APC1 PLL + MUX Register Offsets */
#define G51_APC_PLL_MODE        0x0000U
#define G51_APC_PLL_L_VAL       0x0004U
#define G51_APC_PLL_ALPHA       0x0008U
#define G51_APC_PLL_USER_CTL    0x0010U
#define G51_APC_PLL_CONFIG_CTL  0x0018U
#define G51_APC_PLL_CONFIG_HI   0x001CU
#define G51_APC_PLL_TEST_LO     0x0020U
#define G51_APC_PLL_TEST_HI     0x0024U
#define G51_APC_PLL_STATUS      0x0028U
#define G51_APC_MUX_OFF         0x0040U
#define G51_APC_CLK_CTL_OFF     0x0044U
#define G51_APC_PLLA_MODE       0x0100U
#define G51_APC_PLLA_L_VAL      0x0104U
#define G51_APC_PLLA_USER_CTL   0x0110U
#define G51_APC_PLLA_STATUS     0x0128U
#define G51_APC_PSCTL_OFF       0x0164U

/* CBF PLL + MUX Register Offsets (8-byte spaced PLL regs!) */
#define G51_CBF_MUX_OFF         0x0018U
#define G51_CBF_PLL_MODE        0x0000U
#define G51_CBF_PLL_L_VAL       0x0008U
#define G51_CBF_PLL_ALPHA       0x0010U
#define G51_CBF_PLL_USER_CTL    0x0018U
#define G51_CBF_PLL_CONFIG_CTL  0x0020U
#define G51_CBF_PLL_CONFIG_HI   0x0024U
#define G51_CBF_PLL_STATUS      0x0028U
#define G51_CBF_PLL_TEST_LO     0x0030U
#define G51_CBF_PLL_TEST_HI     0x0034U

/* PLL Mode, User Control & Status Bits (MSM8996 v3 variable-rate HW-FSM PLL) */
#define G51_PLL_OUTCTRL         (1U << 0)
#define G51_PLL_BYPASSNL        (1U << 1)
#define G51_PLL_RESET_N         (1U << 2)
#define G51_PLL_VOTE_FSM_ENA    (1U << 20)
#define G51_PLL_LOCK_DET        (1U << 31) /* PLL_ACTIVE_FLAG in MODE */
#define G51_PLL_HWFSM_MODE_VAL  0x00118000U
#define G51_PLL_UCTL_MAIN_EARLY 0x00000009U /* BIT(0) MAIN | BIT(3) EARLY */

/* MSM8996 v3 PLL Tuning Constants (from clock-cpu-8996.c cpu_clocks_v3) */
#define G51_V3_CONFIG_CTL_LO    0x200D4828U
#define G51_V3_CONFIG_CTL_HI    0x00000006U
#define G51_V3_TEST_CTL_LO      0x1C000000U
#define G51_V3_TEST_CTL_HI      0x00004000U
#define G51_XO_HZ               19200000ULL
#define G51_GPLL0_HZ            600000000ULL
#define G51_PLL_VCO_MIN_L       32U  /* 32 * 19.2 MHz = 614.4 MHz (> 600 MHz VCO min) */
#define G51_PWRCL_MAX_L         83U  /* 83 * 19.2 MHz = 1593.6 MHz */
#define G51_PERFCL_MAX_L        112U /* 112 * 19.2 MHz = 2150.4 MHz */
#define G51_CBF_MAX_L           83U  /* 83 * 19.2 MHz = 1593.6 MHz */

/* Kryo Regulator Offsets (0x099A2000 / 0x099D2000) */
#define G51_KRYO_LDO_VREF_SET   0x0008U
#define G51_KRYO_RET_VREF_SET   0x0010U
#define G51_KRYO_PWR_GATE_MODE  0x0018U /* bit 0: 0=LDO, 1=BHS bypass */
#define G51_KRYO_PGSCTL_STS     0x0060U

/* PM8994 S11 SPMI Address (4-phase VDD_APCC gang leader, STRICTLY READ-ONLY OBSRVR!) */
#define G51_SPMI_SID_PM8994_1   0x01U
#define G51_SPMI_PPID_S11       0x32U
#define G51_SMPS_REG_TYPE       0x04U
#define G51_SMPS_REG_SUBTYPE    0x05U
#define G51_SMPS_REG_VRANGE     0x40U
#define G51_SMPS_REG_VSET       0x41U
#define G51_SMPS_REG_MODE       0x45U
#define G51_SMPS_REG_EN_CTL     0x46U

/* TSENS v2 (TSENS_TYPE3) Status Bits */
#define G51_TSENS_VALID_BIT     (1U << 21)
#define G51_TSENS_TEMP_MASK     0x0FFFU
#define G51_TSENS_SIGN_BIT      0x0800U

/* Thermal thresholds in decidegrees C (0.1 C) */
#define G51_THERM_SOFT_DC       700  /* 70.0 C: step down to <= 1113.6 MHz */
#define G51_THERM_HOT_DC        800  /* 80.0 C: throttle to <= 844.8 MHz */
#define G51_THERM_CRIT_DC       880  /* 88.0 C: drop to safe min / AUX */

/* ---- Decoders (Pure, Side-Effect Free) ---- */

static inline uint32_t g51_decode_speedbin(uint32_t efuse_val) {
    return (efuse_val >> 29) & 0x7U;
}

static inline uint32_t g51_decode_aux_hz(uint32_t aux_reg) {
    uint32_t div = ((aux_reg >> 16) & 0x3U) + 1U;
    return (uint32_t)(G51_GPLL0_HZ / div);
}

static inline uint32_t g51_pll_l_to_hz(uint32_t l_val) {
    return (uint32_t)((uint64_t)(l_val & 0xFFU) * G51_XO_HZ);
}

static inline bool g51_pll_is_locked(uint32_t mode_reg, uint32_t status_reg) {
    return ((mode_reg & G51_PLL_LOCK_DET) != 0U) || ((status_reg & (1U << 16)) != 0U);
}

/* Decode effective APC0/APC1 cluster clock frequency in Hz from raw hardware registers */
static inline uint32_t g51_decode_apc_hz(uint32_t mux_reg, uint32_t mode_reg, uint32_t l_val,
                                         uint32_t plla_mode, uint32_t plla_l_val, uint32_t aux_reg) {
    uint32_t hf_sel = mux_reg & 0x3U;
    uint32_t lf_sel = (mux_reg >> 2) & 0x3U;
    uint32_t aux_hz = g51_decode_aux_hz(aux_reg);
    bool pri_on = ((mode_reg & (G51_PLL_OUTCTRL | G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) != 0U);
    uint32_t pri_hz = pri_on ? g51_pll_l_to_hz(l_val) : 0U;

    if (hf_sel == 1U || hf_sel == 2U) {
        return pri_hz; /* Early (1:1) or ACD (1:1) primary PLL leg */
    }
    if (hf_sel == 3U) {
        bool alt_on = ((plla_mode & (G51_PLL_OUTCTRL | G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) != 0U);
        return alt_on ? g51_pll_l_to_hz(plla_l_val) : 0U;
    }
    /* hf_sel == 0: LF_MUX */
    if (lf_sel == 1U) {
        return pri_hz / 2U; /* Primary PLL main / 2 */
    }
    if (lf_sel == 3U) {
        return aux_hz; /* GPLL0 / (aux_div + 1) */
    }
    return (uint32_t)G51_XO_HZ; /* XO 19.2 MHz */
}

/* Decode effective HMSS CBF clock frequency in Hz from raw hardware registers */
static inline uint32_t g51_decode_cbf_hz(uint32_t cbf_mux_reg, uint32_t cbf_mode, uint32_t cbf_l_val,
                                         uint32_t aux_reg) {
    uint32_t sel = cbf_mux_reg & 0x3U;
    bool on = ((cbf_mode & (G51_PLL_OUTCTRL | G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) != 0U);
    uint32_t pri_hz = on ? g51_pll_l_to_hz(cbf_l_val) : 0U;
    if (sel == 1U) return pri_hz;
    if (sel == 2U) return pri_hz / 2U;
    if (sel == 3U) return g51_decode_aux_hz(aux_reg);
    return (uint32_t)G51_XO_HZ;
}

/* Decode PM8994 SMPS live voltage in mV (matches spm-regulator.c FTS2 / FTS2.5 / FTS426 / HF) */
static inline uint32_t g51_decode_smps_mv(uint8_t type, uint8_t subtype, uint8_t vrange, uint8_t vset) {
    if (type == 0x1CU) {
        if (subtype == 0x09U) {
            return (vrange == 0U) ? (80U + (uint32_t)vset * 5U) : (160U + (uint32_t)vset * 10U);
        }
        if (subtype == 0x08U) {
            return (vrange == 0U) ? ((uint32_t)vset * 5U) : ((uint32_t)vset * 10U);
        }
        if (subtype == 0x0AU) {
            return (uint32_t)vrange | ((uint32_t)vset << 8);
        }
    } else if (type == 0x03U && subtype == 0x08U) {
        return (vrange == 0U) ? (375U + ((uint32_t)vset * 25U) / 2U) : (1550U + (uint32_t)vset * 25U);
    }
    return 0U;
}

/* Decode Kryo LDO VREF_SET (from msm8996-regulator.dtsi: 325285 uV + vref * 4466 uV) -> mV */
static inline uint32_t g51_decode_kryo_ldo_mv(uint32_t vref_reg) {
    uint32_t code = vref_reg & 0x7FU;
    return (325285U + code * 4466U + 500U) / 1000U;
}

/* Decode TSENS v2 (TSENS_TYPE3) status register -> valid + decidegrees C (0.1 C) */
static inline bool g51_decode_tsens_v2(uint32_t status_reg, int32_t *out_deci_c) {
    if ((status_reg & G51_TSENS_VALID_BIT) == 0U) {
        return false;
    }
    int32_t raw = (int32_t)(status_reg & G51_TSENS_TEMP_MASK);
    if ((raw & (int32_t)G51_TSENS_SIGN_BIT) != 0) {
        raw |= ~(int32_t)G51_TSENS_TEMP_MASK;
    }
    if (raw < -400 || raw > 1350) {
        return false;
    }
    if (out_deci_c) *out_deci_c = raw;
    return true;
}

/* ---- MSM8996 v3 Factory CPR-Ceiling Voltage-Safe OPP Tables ---- */

struct G51OppEntry {
    uint32_t l_val;        /* Primary PLL L value (freq = l_val * 19.2 MHz; >= 32 for 1:1 VCO) */
    uint32_t freq_hz;      /* Exact Hz */
    uint32_t req_mv;       /* Official msm8996-regulator.dtsi qcom,cpr-voltage-ceiling (mV) */
    uint8_t  max_bin_mask; /* Bitmask of allowed speed bins (bit b = bin b allowed) */
};

/*
 * MSM8996 v3 PWRCL (Silver, APC0) OPP table (from msm8996-v3.dtsi + msm8996-regulator.dtsi):
 *   - Corners 5..7  (652.8..844.8 MHz):   CPR worst-case ceiling =  745 mV (SVS)
 *   - Corners 8..12 (960.0..1228.8 MHz):  CPR worst-case ceiling =  905 mV (Nominal)
 *   - Corners 13..16 (1324.8..1593.6 MHz): CPR worst-case ceiling = 1140 mV (Turbo — strictly blocked at 905 mV!)
 */
static const G51OppEntry kG51PwrclOpps[] = {
    { 34U,  652800000U,  745U, 0x0FU },
    { 38U,  729600000U,  745U, 0x0FU },
    { 44U,  844800000U,  745U, 0x0FU },
    { 50U,  960000000U,  905U, 0x0FU },
    { 54U, 1036800000U,  905U, 0x0FU },
    { 58U, 1113600000U,  905U, 0x0FU },
    { 62U, 1190400000U,  905U, 0x0FU },
    { 64U, 1228800000U,  905U, 0x0FU }, /* Max Nominal (905 mV) */
    { 69U, 1324800000U, 1140U, 0x0FU }, /* Turbo (blocked unless S11 >= 1140 mV) */
    { 71U, 1363200000U, 1140U, 0x0FU },
    { 73U, 1401600000U, 1140U, 0x0DU }, /* excludes bin 1 */
    { 77U, 1478400000U, 1140U, 0x0DU },
    { 83U, 1593600000U, 1140U, 0x09U }, /* bins 0,3 only */
};

/*
 * MSM8996 v3 CBF (L3 / Coherent Bus Fabric) OPP table (from msm8996-v3.dtsi + msm8996-regulator.dtsi):
 *   - Corner 5      (614.4 MHz):         CPR ceiling =  745 mV
 *   - Corners 6..13 (672.0..1190.4 MHz): CPR ceiling =  905 mV (Nominal)
 *   - Corners 14..19 (1228.8..1593.6):   CPR ceiling = 1140 mV (Turbo — strictly blocked at 905 mV!)
 */
static const G51OppEntry kG51CbfOpps[] = {
    { 32U,  614400000U,  745U, 0x0FU },
    { 35U,  672000000U,  905U, 0x0FU },
    { 39U,  748800000U,  905U, 0x0FU },
    { 43U,  825600000U,  905U, 0x0FU },
    { 47U,  902400000U,  905U, 0x0FU },
    { 51U,  979200000U,  905U, 0x0FU },
    { 55U, 1056000000U,  905U, 0x0FU },
    { 59U, 1132800000U,  905U, 0x0FU },
    { 62U, 1190400000U,  905U, 0x0FU }, /* Max Nominal (905 mV) */
    { 64U, 1228800000U, 1140U, 0x0FU }, /* Turbo */
    { 68U, 1305600000U, 1140U, 0x0FU },
    { 72U, 1382400000U, 1140U, 0x0DU },
    { 76U, 1459200000U, 1140U, 0x0DU },
    { 83U, 1593600000U, 1140U, 0x09U },
};

/*
 * MSM8996 v3 PERFCL (Gold, APC1) OPP table (from msm8996-v3.dtsi + msm8996-regulator.dtsi):
 *   - Corners 5..9   (652.8..940.8 MHz):   CPR ceiling =  745 mV (SVS)
 *   - Corners 10..13 (1036.8..1248.0 MHz): CPR ceiling =  905 mV (Nominal)
 *   - Corners 14..25 (1324.8..2150.4 MHz): CPR ceiling = 1140 mV (Turbo)
 */
static const G51OppEntry kG51PerfclOpps[] = {
    { 34U,  652800000U,  745U, 0x0FU },
    { 42U,  806400000U,  745U, 0x0FU },
    { 49U,  940800000U,  745U, 0x0FU },
    { 54U, 1036800000U,  905U, 0x0FU },
    { 58U, 1113600000U,  905U, 0x0FU },
    { 62U, 1190400000U,  905U, 0x0FU },
    { 65U, 1248000000U,  905U, 0x0FU }, /* Max Nominal (905 mV) */
    { 69U, 1324800000U, 1140U, 0x0FU }, /* Turbo */
    { 94U, 1804800000U, 1140U, 0x0FU },
    { 112U, 2150400000U, 1140U, 0x0DU },
};

/* Effective cluster rail voltage in mV: in BHS mode = S11 directly; in LDO mode = min(S11, ldo_mv) */
static inline uint32_t g51_effective_cluster_mv(uint32_t s11_mv, bool bhs_mode, uint32_t ldo_mv) {
    if (s11_mv == 0U) return 0U;
    if (bhs_mode) return s11_mv;
    if (ldo_mv == 0U) return 0U;
    return (ldo_mv < s11_mv) ? ldo_mv : s11_mv;
}

/*
 * Select highest safe OPP strictly within:
 *   1. Already-present live cluster voltage (against factory CPR ceiling + optional margin — ZERO PMIC writes!),
 *   2. Silicon speed bin ceiling (unknown bin falls back conservatively to bin 1),
 *   3. Thermal cap (G51_THERM_SOFT_DC / HOT_DC / CRIT_DC),
 *   4. Caller cap_hz (0 = no extra cap).
 * Returns selected G51OppEntry, or {0,0,0,0} if rail voltage is too low / over-temp critical.
 */
static inline G51OppEntry g51_select_safe_opp(const G51OppEntry *tbl, size_t n,
                                              uint32_t speed_bin, uint32_t eff_mv,
                                              uint32_t safety_margin_mv,
                                              int32_t max_temp_dc, uint32_t cap_hz) {
    G51OppEntry none = { 0U, 0U, 0U, 0U };
    if (!tbl || n == 0U || eff_mv <= safety_margin_mv) return none;
    if (max_temp_dc >= G51_THERM_CRIT_DC) return none;

    uint32_t usable_mv = eff_mv - safety_margin_mv;
    uint32_t eff_cap = cap_hz;
    if (max_temp_dc >= G51_THERM_HOT_DC) {
        uint32_t hot_cap = 844800000U;
        if (eff_cap == 0U || hot_cap < eff_cap) eff_cap = hot_cap;
    } else if (max_temp_dc >= G51_THERM_SOFT_DC) {
        uint32_t soft_cap = 1113600000U;
        if (eff_cap == 0U || soft_cap < eff_cap) eff_cap = soft_cap;
    }

    uint8_t bin_bit = (speed_bin <= 3U) ? (uint8_t)(1U << speed_bin) : (uint8_t)(1U << 1);
    G51OppEntry best = none;
    for (size_t i = 0; i < n; ++i) {
        if ((tbl[i].max_bin_mask & bin_bit) == 0U) continue;
        if (tbl[i].l_val < G51_PLL_VCO_MIN_L) continue;
        if (tbl[i].req_mv > usable_mv) continue;
        if (eff_cap != 0U && tbl[i].freq_hz > eff_cap) continue;
        if (tbl[i].freq_hz > best.freq_hz) {
            best = tbl[i];
        }
    }
    return best;
}

/* ---- Official power.md Section 5 Dynamic Governor Policy (Host-Testable Pure Logic) ---- */

enum G51GovMode {
    G51_GOV_BOOT_BOOST  = 0, /* Hold max safe OPP until desktop/first frames settle */
    G51_GOV_TOUCH_BOOST = 1, /* Hold max safe OPP for 1000 ms after last touch event */
    G51_GOV_FRAME_BOOST = 2, /* Hold max safe OPP for 600 ms after GPU swap activity */
    G51_GOV_IDLE        = 3, /* Step down to cool SVS OPP (652.8 MHz / 614.4 MHz) after 4 s idle */
    G51_GOV_THERM_CAP   = 4, /* Over-temp soft/hot/crit throttle active */
};

struct G51GovInput {
    bool     desktop_ready;       /* True once SpringBoard has presented >= 8 swaps */
    uint64_t now_ms;              /* Monotonic time in ms */
    uint64_t last_touch_ms;       /* Timestamp of last touch/button event */
    uint64_t last_swap_ms;        /* Timestamp of last GPU fb_swap */
    uint32_t speed_bin;
    uint32_t eff_pwrcl_mv;
    uint32_t eff_cbf_mv;
    int32_t  max_temp_dc;
};

struct G51GovDecision {
    G51GovMode  mode;
    G51OppEntry pwrcl;
    G51OppEntry cbf;
};

#define G51_TOUCH_BOOST_MS 1000ULL
#define G51_FRAME_BOOST_MS  600ULL
#define G51_IDLE_DELAY_MS  4000ULL

static inline G51GovDecision g51_governor_evaluate(const G51GovInput *in) {
    G51GovDecision out = {};
    if (!in) return out;

    uint32_t pwr_cap = 0U;
    uint32_t cbf_cap = 0U;

    if (in->max_temp_dc >= G51_THERM_SOFT_DC) {
        out.mode = G51_GOV_THERM_CAP;
    } else if (!in->desktop_ready) {
        out.mode = G51_GOV_BOOT_BOOST;
    } else if (in->last_touch_ms > 0ULL && in->now_ms >= in->last_touch_ms &&
               (in->now_ms - in->last_touch_ms) <= G51_TOUCH_BOOST_MS) {
        out.mode = G51_GOV_TOUCH_BOOST;
    } else if (in->last_swap_ms > 0ULL && in->now_ms >= in->last_swap_ms &&
               (in->now_ms - in->last_swap_ms) <= G51_FRAME_BOOST_MS) {
        out.mode = G51_GOV_FRAME_BOOST;
    } else {
        uint64_t last_act = (in->last_touch_ms > in->last_swap_ms) ? in->last_touch_ms : in->last_swap_ms;
        if (last_act > 0ULL && in->now_ms >= last_act && (in->now_ms - last_act) >= G51_IDLE_DELAY_MS) {
            out.mode = G51_GOV_IDLE;
            pwr_cap = 652800000U; /* Cool SVS idle floor (L=34) */
            cbf_cap = 614400000U; /* Cool SVS CBF floor  (L=32) */
        } else {
            out.mode = G51_GOV_FRAME_BOOST;
        }
    }

    /* Factory CPR ceiling already includes aging + margin -> 0 extra margin needed! */
    out.pwrcl = g51_select_safe_opp(kG51PwrclOpps, sizeof(kG51PwrclOpps)/sizeof(kG51PwrclOpps[0]),
                                    in->speed_bin, in->eff_pwrcl_mv, 0U, in->max_temp_dc, pwr_cap);
    out.cbf   = g51_select_safe_opp(kG51CbfOpps, sizeof(kG51CbfOpps)/sizeof(kG51CbfOpps[0]),
                                    in->speed_bin, in->eff_cbf_mv, 0U, in->max_temp_dc, cbf_cap);
    return out;
}

/* Compute safe APC MUX register value preserving upper bits (e.g. always-on bits [5:4] = 0x3) */
static inline uint32_t g51_apc_mux_with_sel(uint32_t cur_mux, uint32_t hf_sel, uint32_t lf_sel) {
    return (cur_mux & ~0x3FU) | 0x30U | ((lf_sel & 0x3U) << 2) | (hf_sel & 0x3U);
}

/* Compute safe CBF MUX register value preserving upper bits (e.g. 0x00221400) */
static inline uint32_t g51_cbf_mux_with_sel(uint32_t cur_mux, uint32_t sel) {
    return (cur_mux & ~0x3U) | (sel & 0x3U);
}

#ifdef __cplusplus
}
#endif

#endif /* G51_CPUFREQ_CORE_H */
