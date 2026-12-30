#ifndef G51_NATIVE_CPUFREQ8996_H
#define G51_NATIVE_CPUFREQ8996_H

/*
 * Stage R51b — MSM8996 v3.1 Native Kryo CpuFreq Driver + Dynamic Governor (Official Order 7 power.md)
 *
 * Verified live hardware facts from R51a silicon probe:
 *   - QFPROM Speed Bin = 0 (efuse=0x11b40947)
 *   - PM8994 S11 (1:0x32, FTS2.5 type=0x1c09) = 905 mV Nominal ceiling (strictly READ-ONLY OBSRVR!)
 *   - Kryo0 & Kryo1 in BHS bypass mode (k0_bhs=1, k1_bhs=1 -> full 905 mV on both clusters)
 *   - ABL handoff: APC0=883.2 MHz (L=92/2), CBF=960.0 MHz (L=100/2), APC1=1017.6 MHz (L=106/2),
 *     all 3 PLLs already in HW-FSM mode (0xc0118007) with MSM8996 v3 CONFIG_CTL (0x200d4828)
 *   - TSENS0 (13) + TSENS1 (8) = 21/21 valid live die sensors (~38-41 C)
 *
 * Safety invariants:
 *   - ZERO PMIC voltage writes! PM8994 S11 is read-only OBSRVR; every upward step re-verifies live S11 mV & BHS!
 *   - Strictly caps OPP to factory msm8996-regulator.dtsi CPR ceiling <= live eff_mv (905 mV -> max 1228.8 MHz
 *     APC0 / 1190.4 MHz CBF / 1248.0 MHz APC1; 1140 mV Turbo corners are strictly blocked at 905 mV).
 *   - Glitch-free HW-FSM switching: park MUX on GPLL0/2 (300 MHz AUX) -> write L_VAL -> 100 us settle ->
 *     verify MODE[31] lock (fail-closed rollback on timeout) -> switch MUX to 1:1 Early PLL, IRQ-masked.
 *   - Closed-loop TSENS v2 thermal guard (70 C soft / 80 C hot / 88 C crit).
 */

#include "g51_cpufreq_core.h"

extern "C" boolean_t ml_set_interrupts_enabled(boolean_t enable);

struct G51CpuFreqState {
    bool               initialized;
    bool               aux_div2_ready;
    volatile uint32_t  lock;
    volatile uint8_t  *apc0_va;
    volatile uint8_t  *apc1_va;
    volatile uint8_t  *cbf_mux_va;
    volatile uint8_t  *cbf_pll_va;
    volatile uint8_t  *aux_va;
    volatile uint8_t  *kryo0_va;
    volatile uint8_t  *kryo1_va;
    volatile uint8_t  *efuse_va;
    volatile uint8_t  *tsens0_va;
    volatile uint8_t  *tsens1_va;

    uint64_t           mpidr;
    uint32_t           efuse_raw;
    uint32_t           speed_bin;

    /* Live clock snapshots */
    uint32_t           aux_reg;
    uint32_t           apc0_mux, apc0_mode, apc0_l, apc0_user, apc0_cfg, apc0_sts, apc0_ctl;
    uint32_t           apc0_amode, apc0_al;
    uint32_t           apc1_mux, apc1_mode, apc1_l, apc1_sts;
    uint32_t           apc1_amode, apc1_al;
    uint32_t           cbf_mux, cbf_mode, cbf_l, cbf_user, cbf_sts;
    uint32_t           apc0_hz, apc1_hz, cbf_hz;

    /* Live voltage snapshots (STRICTLY READ-ONLY) */
    bool               s11_ok;
    uint8_t            s11_type, s11_sub, s11_rng, s11_vset, s11_mode, s11_en;
    uint32_t           s11_mv;
    uint32_t           kryo0_pgmode, kryo0_vref, kryo0_sts;
    uint32_t           kryo1_pgmode, kryo1_vref, kryo1_sts;
    uint32_t           kryo0_ldo_mv, kryo1_ldo_mv;
    bool               kryo0_bhs, kryo1_bhs;

    /* Live TSENS thermal snapshots */
    uint32_t           tsens_valid_cnt;
    int32_t            tsens_max_dc;
    int32_t            tsens0_max_dc;
    int32_t            tsens1_max_dc;

    /* Active scaling & dynamic governor telemetry */
    bool               early_boost_done;
    uint32_t           boot_init_apc0_mhz;
    uint32_t           boot_init_bench_mhz;
    uint32_t           boot_post_apc0_mhz;
    uint32_t           boot_post_bench_mhz;
    uint32_t           set_ok_cnt;
    uint32_t           set_fail_cnt;
    uint32_t           gov_mode;
    uint32_t           gov_ups;
    uint32_t           gov_downs;
    uint32_t           gov_therm_caps;
    uint64_t           last_gov_ms;
    uint64_t           last_touch_ms;
    uint64_t           last_swap_ms;
    uint64_t           last_seen_swaps;
    uint64_t           last_seen_touches;

    /* Empirical benchmark last sample */
    uint32_t           bench_us;
    uint32_t           bench_mhz_est;
};

static G51CpuFreqState g51_cpu = {};

static inline void g51_lock(void) {
    while (__atomic_exchange_n(&g51_cpu.lock, 1U, __ATOMIC_ACQUIRE) != 0U) {
        asm volatile("yield" ::: "memory");
    }
}
static inline void g51_unlock(void) {
    __atomic_store_n(&g51_cpu.lock, 0U, __ATOMIC_RELEASE);
}

static inline uint32_t g51_r32(volatile uint8_t *base, uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(base + off);
    asm volatile("dmb ld" ::: "memory");
    return v;
}
static inline void g51_w32(volatile uint8_t *base, uint32_t off, uint32_t val) {
    asm volatile("dmb st" ::: "memory");
    *(volatile uint32_t *)(base + off) = val;
    asm volatile("dsb sy" ::: "memory");
}

static inline uint64_t g51_now_ms(void) {
    uint64_t t = 0, ns = 0;
    clock_get_uptime(&t);
    absolutetime_to_nanoseconds(t, &ns);
    return ns / 1000000ULL;
}

static inline uint64_t g51_now_us(void) {
    uint64_t t = 0, ns = 0;
    clock_get_uptime(&t);
    absolutetime_to_nanoseconds(t, &ns);
    return ns / 1000ULL;
}

static void g51_cpufreq_sample_ro(void) {
    if (!g51_cpu.initialized) return;

    uint64_t mpidr = 0;
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    g51_cpu.mpidr = mpidr;

    if (g51_cpu.efuse_va) {
        g51_cpu.efuse_raw = g51_r32(g51_cpu.efuse_va, G51_EFUSE_SPEEDBIN_OFF);
        g51_cpu.speed_bin = g51_decode_speedbin(g51_cpu.efuse_raw);
    }
    if (g51_cpu.aux_va) {
        g51_cpu.aux_reg = g51_r32(g51_cpu.aux_va, G51_APCS_AUX_OFF);
    }
    if (g51_cpu.apc0_va) {
        g51_cpu.apc0_mode  = g51_r32(g51_cpu.apc0_va, G51_APC_PLL_MODE);
        g51_cpu.apc0_l     = g51_r32(g51_cpu.apc0_va, G51_APC_PLL_L_VAL);
        g51_cpu.apc0_user  = g51_r32(g51_cpu.apc0_va, G51_APC_PLL_USER_CTL);
        g51_cpu.apc0_cfg   = g51_r32(g51_cpu.apc0_va, G51_APC_PLL_CONFIG_CTL);
        g51_cpu.apc0_sts   = g51_r32(g51_cpu.apc0_va, G51_APC_PLL_STATUS);
        g51_cpu.apc0_mux   = g51_r32(g51_cpu.apc0_va, G51_APC_MUX_OFF);
        g51_cpu.apc0_ctl   = g51_r32(g51_cpu.apc0_va, G51_APC_CLK_CTL_OFF);
        g51_cpu.apc0_amode = g51_r32(g51_cpu.apc0_va, G51_APC_PLLA_MODE);
        g51_cpu.apc0_al    = g51_r32(g51_cpu.apc0_va, G51_APC_PLLA_L_VAL);
        g51_cpu.apc0_hz    = g51_decode_apc_hz(g51_cpu.apc0_mux, g51_cpu.apc0_mode, g51_cpu.apc0_l,
                                               g51_cpu.apc0_amode, g51_cpu.apc0_al, g51_cpu.aux_reg);
    }
    if (g51_cpu.apc1_va) {
        g51_cpu.apc1_mode  = g51_r32(g51_cpu.apc1_va, G51_APC_PLL_MODE);
        g51_cpu.apc1_l     = g51_r32(g51_cpu.apc1_va, G51_APC_PLL_L_VAL);
        g51_cpu.apc1_sts   = g51_r32(g51_cpu.apc1_va, G51_APC_PLL_STATUS);
        g51_cpu.apc1_mux   = g51_r32(g51_cpu.apc1_va, G51_APC_MUX_OFF);
        g51_cpu.apc1_amode = g51_r32(g51_cpu.apc1_va, G51_APC_PLLA_MODE);
        g51_cpu.apc1_al    = g51_r32(g51_cpu.apc1_va, G51_APC_PLLA_L_VAL);
        g51_cpu.apc1_hz    = g51_decode_apc_hz(g51_cpu.apc1_mux, g51_cpu.apc1_mode, g51_cpu.apc1_l,
                                               g51_cpu.apc1_amode, g51_cpu.apc1_al, g51_cpu.aux_reg);
    }
    if (g51_cpu.cbf_mux_va && g51_cpu.cbf_pll_va) {
        g51_cpu.cbf_mux  = g51_r32(g51_cpu.cbf_mux_va, G51_CBF_MUX_OFF);
        g51_cpu.cbf_mode = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_MODE);
        g51_cpu.cbf_l    = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_L_VAL);
        g51_cpu.cbf_user = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_USER_CTL);
        g51_cpu.cbf_sts  = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_STATUS);
        g51_cpu.cbf_hz   = g51_decode_cbf_hz(g51_cpu.cbf_mux, g51_cpu.cbf_mode, g51_cpu.cbf_l,
                                             g51_cpu.aux_reg);
    }

    /* Strictly read-only PM8994 S11 SPMI OBSRVR readout */
    uint8_t ts[2] = {}, vs[2] = {}, me[2] = {};
    if (g47_spmi_read_n(G47_P_PM8994_S11, G51_SMPS_REG_TYPE, ts, 2U) &&
        g47_spmi_read_n(G47_P_PM8994_S11, G51_SMPS_REG_VRANGE, vs, 2U) &&
        g47_spmi_read_n(G47_P_PM8994_S11, G51_SMPS_REG_MODE, me, 2U)) {
        g51_cpu.s11_ok   = true;
        g51_cpu.s11_type = ts[0];
        g51_cpu.s11_sub  = ts[1];
        g51_cpu.s11_rng  = vs[0];
        g51_cpu.s11_vset = vs[1];
        g51_cpu.s11_mode = me[0];
        g51_cpu.s11_en   = me[1];
        g51_cpu.s11_mv   = g51_decode_smps_mv(ts[0], ts[1], vs[0], vs[1]);
    } else {
        g51_cpu.s11_ok = false;
        g51_cpu.s11_mv = 0U;
    }

    if (g51_cpu.kryo0_va) {
        g51_cpu.kryo0_vref   = g51_r32(g51_cpu.kryo0_va, G51_KRYO_LDO_VREF_SET);
        g51_cpu.kryo0_pgmode = g51_r32(g51_cpu.kryo0_va, G51_KRYO_PWR_GATE_MODE);
        g51_cpu.kryo0_sts    = g51_r32(g51_cpu.kryo0_va, G51_KRYO_PGSCTL_STS);
        g51_cpu.kryo0_ldo_mv = g51_decode_kryo_ldo_mv(g51_cpu.kryo0_vref);
        g51_cpu.kryo0_bhs    = ((g51_cpu.kryo0_pgmode & 1U) != 0U);
    }
    if (g51_cpu.kryo1_va) {
        g51_cpu.kryo1_vref   = g51_r32(g51_cpu.kryo1_va, G51_KRYO_LDO_VREF_SET);
        g51_cpu.kryo1_pgmode = g51_r32(g51_cpu.kryo1_va, G51_KRYO_PWR_GATE_MODE);
        g51_cpu.kryo1_sts    = g51_r32(g51_cpu.kryo1_va, G51_KRYO_PGSCTL_STS);
        g51_cpu.kryo1_ldo_mv = g51_decode_kryo_ldo_mv(g51_cpu.kryo1_vref);
        g51_cpu.kryo1_bhs    = ((g51_cpu.kryo1_pgmode & 1U) != 0U);
    }

    g51_cpu.tsens_valid_cnt = 0U;
    g51_cpu.tsens_max_dc    = -999;
    g51_cpu.tsens0_max_dc   = -999;
    g51_cpu.tsens1_max_dc   = -999;
    if (g51_cpu.tsens0_va) {
        for (uint32_t s = 0U; s < G51_TSENS0_NUM_SENSORS; ++s) {
            uint32_t st = g51_r32(g51_cpu.tsens0_va, G51_TSENS_SN_STATUS_OFF + s * 4U);
            int32_t dc = 0;
            if (g51_decode_tsens_v2(st, &dc)) {
                g51_cpu.tsens_valid_cnt++;
                if (dc > g51_cpu.tsens0_max_dc) g51_cpu.tsens0_max_dc = dc;
                if (dc > g51_cpu.tsens_max_dc)  g51_cpu.tsens_max_dc  = dc;
            }
        }
    }
    if (g51_cpu.tsens1_va) {
        for (uint32_t s = 0U; s < G51_TSENS1_NUM_SENSORS; ++s) {
            uint32_t st = g51_r32(g51_cpu.tsens1_va, G51_TSENS_SN_STATUS_OFF + s * 4U);
            int32_t dc = 0;
            if (g51_decode_tsens_v2(st, &dc)) {
                g51_cpu.tsens_valid_cnt++;
                if (dc > g51_cpu.tsens1_max_dc) g51_cpu.tsens1_max_dc = dc;
                if (dc > g51_cpu.tsens_max_dc)  g51_cpu.tsens_max_dc  = dc;
            }
        }
    }
}

/* Deterministic 8-cycle dependent ALU chain (1,000,000 iters = 8M cycles) -> direct MHz proof */
static uint32_t g51_cpufreq_run_bench(uint32_t *out_us) {
    const uint32_t kIters = 1000000U;
    uint64_t t0 = 0, t1 = 0, ns = 0;
    clock_get_uptime(&t0);
    uint64_t acc = 1ULL;
    uint32_t cnt = kIters;
    asm volatile(
        "1:\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "add %0, %0, #1\n"
        "subs %w1, %w1, #1\n"
        "b.ne 1b\n"
        : "+r"(acc), "+r"(cnt)
        :
        : "cc"
    );
    clock_get_uptime(&t1);
    absolutetime_to_nanoseconds(t1 - t0, &ns);
    uint32_t us = (uint32_t)(ns / 1000ULL);
    uint32_t est = (us > 0U) ? (uint32_t)((8ULL * (uint64_t)kIters) / (uint64_t)us) : 0U;
    g51_cpu.bench_us      = us;
    g51_cpu.bench_mhz_est = est;
    if (out_us) *out_us = us;
    (void)acc;
    return est;
}

/* Ensure GPLL0 AUX divider is set to div-2 (300 MHz, safe at ALL voltage corners) */
static void g51_ensure_aux_300mhz(void) {
    if (!g51_cpu.aux_va || g51_cpu.aux_div2_ready) return;
    uint32_t aux = g51_r32(g51_cpu.aux_va, G51_APCS_AUX_OFF);
    if (((aux >> 16) & 0x3U) != 1U) {
        aux = (aux & ~(3U << 16)) | (1U << 16);
        g51_w32(g51_cpu.aux_va, G51_APCS_AUX_OFF, aux);
        IODelay(5);
    }
    g51_cpu.aux_div2_ready = true;
}

/*
 * Glitch-free MSM8996 v3 HW-FSM APC0/APC1 Primary PLL 1:1 Rate Transition:
 *   1. Park MUX on safe GPLL0/2 (300 MHz AUX: HF=0, LF=3, AO=GPLL0)
 *   2. Ensure USER_CTL has MAIN|EARLY enabled, wait 1 us, write new L_VAL
 *   3. Wait 100 us + poll MODE[31] lock up to 500 us (fail-closed rollback on timeout!)
 *   4. Switch MUX to 1:1 Early Primary PLL (HF=1, LF=3, AO=GPLL0 -> 0x3D)
 */
static bool g51_set_apc_lval_locked(volatile uint8_t *base, uint32_t target_l, uint32_t max_l) {
    if (!base || target_l < G51_PLL_VCO_MIN_L || target_l > max_l) return false;
    uint32_t cur_mode = g51_r32(base, G51_APC_PLL_MODE);
    if ((cur_mode & (G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) != (G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) {
        return false; /* Only touch PLLs verified in locked HW-FSM mode */
    }
    uint32_t cur_mux = g51_r32(base, G51_APC_MUX_OFF);
    uint32_t cur_l   = g51_r32(base, G51_APC_PLL_L_VAL) & 0xFFU;
    if ((cur_mux & 0x3U) == 1U && cur_l == target_l) {
        return true; /* Already at exact target */
    }

    g51_ensure_aux_300mhz();
    boolean_t prev_irq = ml_set_interrupts_enabled(FALSE);

    /* Step 1: Park cluster glitch-free on 300 MHz AUX (GPLL0/2) */
    uint32_t m_aux = g51_apc_mux_with_sel(cur_mux, 0U, 3U); /* 0x3C */
    g51_w32(base, G51_APC_MUX_OFF, m_aux);
    IODelay(5);

    /* Ensure EARLY + MAIN outputs enabled while off primary PLL */
    uint32_t uctl = g51_r32(base, G51_APC_PLL_USER_CTL);
    if ((uctl & G51_PLL_UCTL_MAIN_EARLY) != G51_PLL_UCTL_MAIN_EARLY) {
        g51_w32(base, G51_APC_PLL_USER_CTL, uctl | G51_PLL_UCTL_MAIN_EARLY);
    }

    /* Step 2: Reprogram L_VAL per Qualcomm clock-pll.c variable_rate_pll_set_rate (v3 HW-FSM) */
    IODelay(1);
    g51_w32(base, G51_APC_PLL_L_VAL, target_l);
    IODelay(100);

    bool locked = false;
    for (uint32_t i = 0U; i < 500U; ++i) {
        if ((g51_r32(base, G51_APC_PLL_MODE) & G51_PLL_LOCK_DET) != 0U) {
            locked = true;
            break;
        }
        IODelay(1);
    }

    if (!locked) {
        /* Fail-closed rollback: restore previous L_VAL & stay on safe AUX if still unlocked */
        g51_w32(base, G51_APC_PLL_L_VAL, cur_l);
        IODelay(100);
        if ((g51_r32(base, G51_APC_PLL_MODE) & G51_PLL_LOCK_DET) != 0U) {
            g51_w32(base, G51_APC_MUX_OFF, cur_mux);
            IODelay(5);
        }
        ml_set_interrupts_enabled(prev_irq);
        return false;
    }

    /* Step 3: Switch cluster to 1:1 Early Primary PLL (HF=1, LF=3 AUX parked, AO=GPLL0 -> 0x3D) */
    uint32_t m_pri = g51_apc_mux_with_sel(m_aux, 1U, 3U);
    g51_w32(base, G51_APC_MUX_OFF, m_pri);
    IODelay(5);

    ml_set_interrupts_enabled(prev_irq);
    return true;
}

/* Glitch-free MSM8996 v3 HW-FSM CBF Primary PLL 1:1 Rate Transition */
static bool g51_set_cbf_lval_locked(uint32_t target_l) {
    if (!g51_cpu.cbf_mux_va || !g51_cpu.cbf_pll_va ||
        target_l < G51_PLL_VCO_MIN_L || target_l > G51_CBF_MAX_L) {
        return false;
    }
    uint32_t cur_mode = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_MODE);
    if ((cur_mode & (G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) != (G51_PLL_VOTE_FSM_ENA | G51_PLL_LOCK_DET)) {
        return false;
    }
    uint32_t cur_mux = g51_r32(g51_cpu.cbf_mux_va, G51_CBF_MUX_OFF);
    uint32_t cur_l   = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_L_VAL) & 0xFFU;
    if ((cur_mux & 0x3U) == 1U && cur_l == target_l) {
        return true;
    }

    g51_ensure_aux_300mhz();
    boolean_t prev_irq = ml_set_interrupts_enabled(FALSE);

    /* Park CBF on 300 MHz AUX (sel=3, preserving upper bits) */
    g51_w32(g51_cpu.cbf_mux_va, G51_CBF_MUX_OFF, g51_cbf_mux_with_sel(cur_mux, 3U));
    IODelay(5);

    uint32_t uctl = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_USER_CTL);
    if ((uctl & G51_PLL_UCTL_MAIN_EARLY) != G51_PLL_UCTL_MAIN_EARLY) {
        g51_w32(g51_cpu.cbf_pll_va, G51_CBF_PLL_USER_CTL, uctl | G51_PLL_UCTL_MAIN_EARLY);
    }

    /* CBF pgm_test_ctl_enable stays true on v3: set BIT(16) stay-in-CFA across L_VAL write */
    uint32_t tlo = g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_TEST_LO);
    g51_w32(g51_cpu.cbf_pll_va, G51_CBF_PLL_TEST_LO, tlo | (1U << 16));
    IODelay(1);
    g51_w32(g51_cpu.cbf_pll_va, G51_CBF_PLL_L_VAL, target_l);
    g51_w32(g51_cpu.cbf_pll_va, G51_CBF_PLL_TEST_LO, tlo & ~(1U << 16));
    IODelay(100);

    bool locked = false;
    for (uint32_t i = 0U; i < 500U; ++i) {
        if ((g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_MODE) & G51_PLL_LOCK_DET) != 0U) {
            locked = true;
            break;
        }
        IODelay(1);
    }

    if (!locked) {
        g51_w32(g51_cpu.cbf_pll_va, G51_CBF_PLL_L_VAL, cur_l);
        IODelay(100);
        if ((g51_r32(g51_cpu.cbf_pll_va, G51_CBF_PLL_MODE) & G51_PLL_LOCK_DET) != 0U) {
            g51_w32(g51_cpu.cbf_mux_va, G51_CBF_MUX_OFF, cur_mux);
            IODelay(5);
        }
        ml_set_interrupts_enabled(prev_irq);
        return false;
    }

    /* Switch CBF to 1:1 Primary PLL (sel=1) */
    g51_w32(g51_cpu.cbf_mux_va, G51_CBF_MUX_OFF, g51_cbf_mux_with_sel(cur_mux, 1U));
    IODelay(5);

    ml_set_interrupts_enabled(prev_irq);
    return true;
}

/* Voltage-verified & thermal-guarded apply of target APC0 + CBF OPPs */
static bool g51_apply_opps(G51OppEntry pwr_opp, G51OppEntry cbf_opp, bool also_apc1, uint32_t apc1_cap_hz = 0U) {
    if (!g51_cpu.initialized || pwr_opp.l_val == 0U || cbf_opp.l_val == 0U) return false;
    g51_lock();
    g51_cpufreq_sample_ro();

    uint32_t eff0 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo0_bhs, g51_cpu.kryo0_ldo_mv);
    int32_t  tmax = (g51_cpu.tsens_valid_cnt > 0U) ? g51_cpu.tsens_max_dc : 450;

    /* Hard fail-closed rail voltage & critical thermal check right before switching! */
    if (!g51_cpu.s11_ok || eff0 < pwr_opp.req_mv || g51_cpu.s11_mv < cbf_opp.req_mv ||
        tmax >= G51_THERM_CRIT_DC) {
        g51_cpu.set_fail_cnt++;
        g51_unlock();
        return false;
    }

    bool ok0 = g51_set_apc_lval_locked(g51_cpu.apc0_va, pwr_opp.l_val, G51_PWRCL_MAX_L);
    bool okc = g51_set_cbf_lval_locked(cbf_opp.l_val);
    if (also_apc1) {
        uint32_t eff1 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo1_bhs, g51_cpu.kryo1_ldo_mv);
        G51OppEntry perf_opp = g51_select_safe_opp(kG51PerfclOpps,
            sizeof(kG51PerfclOpps)/sizeof(kG51PerfclOpps[0]),
            g51_cpu.speed_bin, eff1, 0U, tmax, apc1_cap_hz);
        if (perf_opp.l_val >= G51_PLL_VCO_MIN_L && eff1 >= perf_opp.req_mv) {
            (void)g51_set_apc_lval_locked(g51_cpu.apc1_va, perf_opp.l_val, G51_PERFCL_MAX_L);
        }
    }

    g51_cpufreq_sample_ro();
    if (ok0 && okc) g51_cpu.set_ok_cnt++;
    else            g51_cpu.set_fail_cnt++;
    g51_unlock();
    return (ok0 && okc);
}

static void g51_cpufreq_log_diag(bool run_selftest) {
    if (!g51_cpu.initialized) return;

    if (run_selftest) {
        /* Live bidirectional scaling proof: step down to SVS 652.8 MHz -> bench -> restore Nominal 1228.8 MHz -> bench */
        g51_cpufreq_sample_ro();
        uint32_t eff0 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo0_bhs, g51_cpu.kryo0_ldo_mv);
        int32_t  tmax = (g51_cpu.tsens_valid_cnt > 0U) ? g51_cpu.tsens_max_dc : 450;
        G51OppEntry low_p  = g51_select_safe_opp(kG51PwrclOpps, sizeof(kG51PwrclOpps)/sizeof(kG51PwrclOpps[0]),
                                                 g51_cpu.speed_bin, eff0, 0U, tmax, 652800000U);
        G51OppEntry low_c  = g51_select_safe_opp(kG51CbfOpps, sizeof(kG51CbfOpps)/sizeof(kG51CbfOpps[0]),
                                                 g51_cpu.speed_bin, g51_cpu.s11_mv, 0U, tmax, 614400000U);
        G51OppEntry high_p = g51_select_safe_opp(kG51PwrclOpps, sizeof(kG51PwrclOpps)/sizeof(kG51PwrclOpps[0]),
                                                 g51_cpu.speed_bin, eff0, 0U, tmax, 0U);
        G51OppEntry high_c = g51_select_safe_opp(kG51CbfOpps, sizeof(kG51CbfOpps)/sizeof(kG51CbfOpps[0]),
                                                 g51_cpu.speed_bin, g51_cpu.s11_mv, 0U, tmax, 0U);
        uint32_t lo_us = 0, hi_us = 0;
        bool ok_lo = g51_apply_opps(low_p, low_c, true, 652800000U);
        uint32_t lo_reg = g51_cpu.apc0_hz / 1000000U;
        uint32_t lo_est = g51_cpufreq_run_bench(&lo_us);

        bool ok_hi = g51_apply_opps(high_p, high_c, true, 0U);
        uint32_t hi_reg = g51_cpu.apc0_hz / 1000000U;
        uint32_t hi_est = g51_cpufreq_run_bench(&hi_us);

        g259_log_str("[CPUFREQ-SET] selftest lo_ok="); g259_log_u32(ok_lo ? 1U : 0U);
        g259_log_str(" lo_mhz="); g259_log_u32(lo_reg);
        g259_log_str(" lo_est="); g259_log_u32(lo_est);
        g259_log_str(" lo_us="); g259_log_u32(lo_us);
        g259_log_str(" hi_ok="); g259_log_u32(ok_hi ? 1U : 0U);
        g259_log_str(" hi_mhz="); g259_log_u32(hi_reg);
        g259_log_str(" hi_est="); g259_log_u32(hi_est);
        g259_log_str(" hi_us="); g259_log_u32(hi_us);
        g259_log_str("\r\n");
    } else {
        g51_cpufreq_sample_ro();
    }

    g259_log_str("[CPUFREQ-INFO] mpidr=0x"); g35_log_hex32((uint32_t)g51_cpu.mpidr);
    g259_log_str(" bin="); g259_log_u32(g51_cpu.speed_bin);
    g259_log_str(" efuse=0x"); g35_log_hex32(g51_cpu.efuse_raw);
    g259_log_str(" aux=0x"); g35_log_hex32(g51_cpu.aux_reg);
    g259_log_str(" aux_mhz="); g259_log_u32(g51_decode_aux_hz(g51_cpu.aux_reg) / 1000000U);
    g259_log_str("\r\n");

    g259_log_str("[CPUFREQ-APC0] mhz="); g259_log_u32(g51_cpu.apc0_hz / 1000000U);
    g259_log_str(" mux=0x"); g35_log_hex32(g51_cpu.apc0_mux);
    g259_log_str(" mode=0x"); g35_log_hex32(g51_cpu.apc0_mode);
    g259_log_str(" l="); g259_log_u32(g51_cpu.apc0_l & 0xFFU);
    g259_log_str(" uctl=0x"); g35_log_hex32(g51_cpu.apc0_user);
    g259_log_str(" boot="); g259_log_u32(g51_cpu.boot_init_apc0_mhz);
    g259_log_str("->"); g259_log_u32(g51_cpu.boot_post_apc0_mhz);
    g259_log_str(" est="); g259_log_u32(g51_cpu.boot_init_bench_mhz);
    g259_log_str("->"); g259_log_u32(g51_cpu.boot_post_bench_mhz);
    g259_log_str("\r\n");

    g259_log_str("[CPUFREQ-APC1] mhz="); g259_log_u32(g51_cpu.apc1_hz / 1000000U);
    g259_log_str(" mux=0x"); g35_log_hex32(g51_cpu.apc1_mux);
    g259_log_str(" l="); g259_log_u32(g51_cpu.apc1_l & 0xFFU);
    g259_log_str(" cbf_mhz="); g259_log_u32(g51_cpu.cbf_hz / 1000000U);
    g259_log_str(" cbf_mux=0x"); g35_log_hex32(g51_cpu.cbf_mux);
    g259_log_str(" cbf_l="); g259_log_u32(g51_cpu.cbf_l & 0xFFU);
    g259_log_str(" cbf_uctl=0x"); g35_log_hex32(g51_cpu.cbf_user);
    g259_log_str("\r\n");

    g259_log_str("[CPUFREQ-VREG] s11_ok="); g259_log_u32(g51_cpu.s11_ok ? 1U : 0U);
    g259_log_str(" type=0x"); g35_log_hex32(((uint32_t)g51_cpu.s11_type << 8) | g51_cpu.s11_sub);
    g259_log_str(" s11_mv="); g259_log_u32(g51_cpu.s11_mv);
    g259_log_str(" k0_bhs="); g259_log_u32(g51_cpu.kryo0_bhs ? 1U : 0U);
    g259_log_str(" k1_bhs="); g259_log_u32(g51_cpu.kryo1_bhs ? 1U : 0U);
    g259_log_str(" valid="); g259_log_u32(g51_cpu.tsens_valid_cnt);
    g259_log_str(" max_dC=");
    if (g51_cpu.tsens_max_dc < 0) { g259_log_str("-"); g259_log_u32((uint32_t)(-g51_cpu.tsens_max_dc)); }
    else { g259_log_u32((uint32_t)g51_cpu.tsens_max_dc); }
    g259_log_str("\r\n");

    g259_log_str("[CPUFREQ-GOV] mode="); g259_log_u32(g51_cpu.gov_mode);
    g259_log_str(" ok="); g259_log_u32(g51_cpu.set_ok_cnt);
    g259_log_str(" fail="); g259_log_u32(g51_cpu.set_fail_cnt);
    g259_log_str(" ups="); g259_log_u32(g51_cpu.gov_ups);
    g259_log_str(" downs="); g259_log_u32(g51_cpu.gov_downs);
    g259_log_str(" therm="); g259_log_u32(g51_cpu.gov_therm_caps);
    g259_log_str("\r\n");
}

/*
 * Dynamic Governor Tick (called from g248_touch_poll_cb every ~50-100 ms):
 *   - Tracks live touch/button events & GPU fb_swaps
 *   - Evaluates g51_governor_evaluate() every 250 ms (or immediately on new touch/swap from IDLE!)
 *   - Smoothly scales APC0 & CBF up/down within live PM8994 S11 ceiling & TSENS thermal envelope.
 */
static void g51_cpufreq_gov_tick(uint64_t fb_swaps, uint64_t hid_events) {
    if (!g51_cpu.initialized) return;
    uint64_t now = g51_now_ms();
    bool new_activity = false;

    if (hid_events != g51_cpu.last_seen_touches) {
        g51_cpu.last_seen_touches = hid_events;
        g51_cpu.last_touch_ms = now;
        new_activity = true;
    }
    if (fb_swaps != g51_cpu.last_seen_swaps) {
        g51_cpu.last_seen_swaps = fb_swaps;
        g51_cpu.last_swap_ms = now;
        new_activity = true;
    }

    /* Fast wakeup from IDLE on first touch/swap; otherwise evaluate every 250 ms */
    bool fast_wake = (new_activity && g51_cpu.gov_mode == (uint32_t)G51_GOV_IDLE);
    if (!fast_wake && (now - g51_cpu.last_gov_ms) < 250ULL) {
        return;
    }
    g51_cpu.last_gov_ms = now;

    g51_cpufreq_sample_ro();
    uint32_t eff0 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo0_bhs, g51_cpu.kryo0_ldo_mv);
    int32_t  tmax = (g51_cpu.tsens_valid_cnt > 0U) ? g51_cpu.tsens_max_dc : 450;

    G51GovInput gi = {};
    gi.desktop_ready = (fb_swaps >= 8ULL);
    gi.now_ms        = now;
    gi.last_touch_ms = g51_cpu.last_touch_ms;
    gi.last_swap_ms  = g51_cpu.last_swap_ms;
    gi.speed_bin     = g51_cpu.speed_bin;
    gi.eff_pwrcl_mv  = eff0;
    gi.eff_cbf_mv    = g51_cpu.s11_mv;
    gi.max_temp_dc   = tmax;

    G51GovDecision gd = g51_governor_evaluate(&gi);
    g51_cpu.gov_mode = (uint32_t)gd.mode;
    if (gd.mode == G51_GOV_THERM_CAP) {
        g51_cpu.gov_therm_caps++;
    }
    if (gd.pwrcl.l_val == 0U || gd.cbf.l_val == 0U) return;

    uint32_t prev_hz = g51_cpu.apc0_hz;
    if (gd.pwrcl.freq_hz != prev_hz || gd.cbf.freq_hz != g51_cpu.cbf_hz) {
        uint32_t apc1_cap = (gd.mode == G51_GOV_IDLE) ? 652800000U : 0U;
        if (g51_apply_opps(gd.pwrcl, gd.cbf, true, apc1_cap)) {
            if (gd.pwrcl.freq_hz > prev_hz)      g51_cpu.gov_ups++;
            else if (gd.pwrcl.freq_hz < prev_hz) g51_cpu.gov_downs++;
        }
    }
}

/* Early-boot init + safe Nominal boost (called BEFORE /sbin/launchd starts for maximum boot speedup!) */
static void g51_cpufreq_init(void) {
    if (g51_cpu.initialized) return;

    /* Ensure read-only SPMI bus is initialized so PM8994 S11 can be verified BEFORE any PLL write! */
    g47_spmi_bus_init();

    g51_cpu.apc0_va    = (volatile uint8_t *)ml_io_map(G51_APC0_PHYS, 0x1000UL);
    g51_cpu.apc1_va    = (volatile uint8_t *)ml_io_map(G51_APC1_PHYS, 0x1000UL);
    g51_cpu.cbf_mux_va = (volatile uint8_t *)ml_io_map(G51_CBF_MUX_PHYS, 0x1000UL);
    g51_cpu.cbf_pll_va = (volatile uint8_t *)ml_io_map(G51_CBF_PLL_PHYS, 0x1000UL);
    g51_cpu.aux_va     = (volatile uint8_t *)ml_io_map(G51_APCS_AUX_PAGE_PHYS, 0x1000UL);
    g51_cpu.kryo0_va   = (volatile uint8_t *)ml_io_map(G51_KRYO0_VREG_PHYS, 0x1000UL);
    g51_cpu.kryo1_va   = (volatile uint8_t *)ml_io_map(G51_KRYO1_VREG_PHYS, 0x1000UL);
    g51_cpu.efuse_va   = (volatile uint8_t *)ml_io_map(G51_EFUSE_PAGE_PHYS, 0x1000UL);
    g51_cpu.tsens0_va  = (volatile uint8_t *)ml_io_map(G51_TSENS0_PHYS, G51_TSENS_MAP_SIZE);
    g51_cpu.tsens1_va  = (volatile uint8_t *)ml_io_map(G51_TSENS1_PHYS, G51_TSENS_MAP_SIZE);
    g51_cpu.initialized = true;

    /* Measure ABL handoff baseline BEFORE touching any PLL */
    g51_cpufreq_sample_ro();
    g51_cpu.boot_init_apc0_mhz  = g51_cpu.apc0_hz / 1000000U;
    g51_cpu.boot_init_bench_mhz = g51_cpufreq_run_bench(nullptr);

    /* Compute voltage-verified Nominal boot boost (at live 905 mV -> APC0=1228.8, CBF=1190.4, APC1=1248.0) */
    uint32_t eff0 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo0_bhs, g51_cpu.kryo0_ldo_mv);
    int32_t  tmax = (g51_cpu.tsens_valid_cnt > 0U) ? g51_cpu.tsens_max_dc : 450;
    G51OppEntry pwr_opp = g51_select_safe_opp(kG51PwrclOpps, sizeof(kG51PwrclOpps)/sizeof(kG51PwrclOpps[0]),
                                              g51_cpu.speed_bin, eff0, 0U, tmax, 0U);
    G51OppEntry cbf_opp = g51_select_safe_opp(kG51CbfOpps, sizeof(kG51CbfOpps)/sizeof(kG51CbfOpps[0]),
                                              g51_cpu.speed_bin, g51_cpu.s11_mv, 0U, tmax, 0U);

    if (pwr_opp.l_val >= G51_PLL_VCO_MIN_L && cbf_opp.l_val >= G51_PLL_VCO_MIN_L &&
        pwr_opp.freq_hz > g51_cpu.apc0_hz) {
        g51_cpu.early_boost_done = g51_apply_opps(pwr_opp, cbf_opp, true);
    }

    g51_cpu.boot_post_apc0_mhz  = g51_cpu.apc0_hz / 1000000U;
    g51_cpu.boot_post_bench_mhz = g51_cpufreq_run_bench(nullptr);
    g51_cpu.last_gov_ms = g51_now_ms();
    g51_cpufreq_log_diag(false);
}

/* R52: Re-verify/re-boost APC1 (Gold) after PSCI CPU_ON in case TZ reset APC1_MUX */
static void g51_cpufreq_reverify_after_smp(void) {
    if (!g51_cpu.initialized) return;
    g51_lock();
    g51_cpufreq_sample_ro();
    uint32_t eff1 = g51_effective_cluster_mv(g51_cpu.s11_mv, g51_cpu.kryo1_bhs, g51_cpu.kryo1_ldo_mv);
    int32_t  tmax = (g51_cpu.tsens_valid_cnt > 0U) ? g51_cpu.tsens_max_dc : 450;
    G51OppEntry perf_opp = g51_select_safe_opp(kG51PerfclOpps,
        sizeof(kG51PerfclOpps)/sizeof(kG51PerfclOpps[0]),
        g51_cpu.speed_bin, eff1, 0U, tmax, 0U);
    if (g51_cpu.s11_ok && perf_opp.l_val >= G51_PLL_VCO_MIN_L &&
        eff1 >= perf_opp.req_mv && g51_cpu.apc1_hz < perf_opp.freq_hz) {
        if (g51_set_apc_lval_locked(g51_cpu.apc1_va, perf_opp.l_val, G51_PERFCL_MAX_L)) {
            g51_cpu.set_ok_cnt++;
        } else {
            g51_cpu.set_fail_cnt++;
        }
        g51_cpufreq_sample_ro();
    }
    g51_unlock();
}

#endif /* G51_NATIVE_CPUFREQ8996_H */
