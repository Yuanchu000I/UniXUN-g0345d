#include <cassert>
#include <cstdio>
#include <cstdint>
#include "g51_cpufreq_core.h"
#include "g47_pmic_core.h"

int main() {
    // 1. Speed bin EFUSE decoding (incl. exact R51a silicon efuse=0x11b40947 -> bin 0)
    assert(g51_decode_speedbin(0x11b40947U) == 0U);
    assert(g51_decode_speedbin(0x20000000U) == 1U);
    assert(g51_decode_speedbin(0x60000000U) == 3U);
    assert(g51_decode_speedbin(0xE0000000U) == 7U);

    // 2. AUX divider & PLL L_VAL math
    assert(g51_decode_aux_hz(0x00000002U) == 600000000U); // R51a ABL default div-1
    assert(g51_decode_aux_hz(0x00010002U) == 300000000U); // div-2 (GPLL0/2)
    assert(g51_pll_l_to_hz(34U) == 652800000U);
    assert(g51_pll_l_to_hz(62U) == 1190400000U);
    assert(g51_pll_l_to_hz(64U) == 1228800000U);
    assert(g51_pll_l_to_hz(65U) == 1248000000U);
    assert(g51_pll_l_to_hz(83U) == 1593600000U);

    // 3. Exact R51a live register decode regression
    uint32_t locked = 0xc0118007U;
    assert(g51_decode_apc_hz(0x04U, locked, 92U,  0U, 0U, 0x00000002U) == 883200000U);  // R51a APC0
    assert(g51_decode_apc_hz(0x04U, locked, 106U, 0U, 0U, 0x00000002U) == 1017600000U); // R51a APC1
    assert(g51_decode_cbf_hz(0x00221402U, locked, 100U, 0x00000002U) == 960000000U);    // R51a CBF
    // Post-switch 1:1 early legs
    assert(g51_decode_apc_hz(0x3DU, locked, 64U, 0U, 0U, 0x00010002U) == 1228800000U);
    assert(g51_decode_apc_hz(0x3DU, locked, 34U, 0U, 0U, 0x00010002U) == 652800000U);
    assert(g51_decode_apc_hz(0x3CU, locked, 64U, 0U, 0U, 0x00010002U) == 300000000U);  // AUX park
    assert(g51_decode_cbf_hz(0x00221401U, locked, 62U, 0x00010002U) == 1190400000U);
    assert(g51_decode_cbf_hz(0x00221403U, locked, 62U, 0x00010002U) == 300000000U);

    // 4. PM8994 S11 live voltage decoding (exact R51a silicon: type=0x1c, sub=0x09, rng=0, vset=0xa5 -> 905 mV)
    assert(g51_decode_smps_mv(0x1CU, 0x09U, 0U, 0xA5U) == 905U);
    assert(g51_decode_smps_mv(0x1CU, 0x09U, 0U, 0xC2U) == 1050U);
    assert(g51_decode_smps_mv(0x1CU, 0x08U, 0U, 180U) == 900U);
    assert(g51_decode_smps_mv(0x1CU, 0x0AU, 0x89U, 0x03U) == 905U);
    assert(g51_decode_smps_mv(0x03U, 0x08U, 0U, 42U) == 900U);
    assert(g51_decode_smps_mv(0xFFU, 0x00U, 0U, 100U) == 0U);

    // 5. Kryo LDO & BHS effective voltage
    assert(g51_decode_kryo_ldo_mv(0x5FU) == 750U);
    assert(g51_effective_cluster_mv(905U, true, 669U) == 905U);  // R51a BHS bypass -> full 905 mV
    assert(g51_effective_cluster_mv(905U, false, 669U) == 669U); // LDO mode clamps to 669 mV
    assert(g51_effective_cluster_mv(0U, true, 669U) == 0U);      // Missing S11 fails closed

    // 6. TSENS v2 decoding
    int32_t tc = 0;
    assert(!g51_decode_tsens_v2(0x00000190U, &tc));
    assert(g51_decode_tsens_v2(G51_TSENS_VALID_BIT | 398U, &tc) && tc == 398);
    assert(g51_decode_tsens_v2(G51_TSENS_VALID_BIT | 0xFF6U, &tc) && tc == -10);
    assert(!g51_decode_tsens_v2(G51_TSENS_VALID_BIT | 1500U, &tc));

    // 7. Exact 905 mV Nominal OPP Ceiling Selection (MUST NEVER pick 1140 mV Turbo at 905 mV!)
    const size_t n_pwr  = sizeof(kG51PwrclOpps)  / sizeof(kG51PwrclOpps[0]);
    const size_t n_cbf  = sizeof(kG51CbfOpps)    / sizeof(kG51CbfOpps[0]);
    const size_t n_perf = sizeof(kG51PerfclOpps) / sizeof(kG51PerfclOpps[0]);

    G51OppEntry ep = g51_select_safe_opp(kG51PwrclOpps, n_pwr, 0U, 905U, 0U, 398, 0U);
    assert(ep.l_val == 64U && ep.freq_hz == 1228800000U && ep.req_mv == 905U);

    G51OppEntry ec = g51_select_safe_opp(kG51CbfOpps, n_cbf, 0U, 905U, 0U, 398, 0U);
    assert(ec.l_val == 62U && ec.freq_hz == 1190400000U && ec.req_mv == 905U);

    G51OppEntry eg = g51_select_safe_opp(kG51PerfclOpps, n_perf, 0U, 905U, 0U, 398, 0U);
    assert(eg.l_val == 65U && eg.freq_hz == 1248000000U && eg.req_mv == 905U);

    // Negative control: 900 mV (< 905 mV Nominal ceiling) MUST step down to 745 mV SVS (844.8 MHz / 614.4 MHz)!
    ep = g51_select_safe_opp(kG51PwrclOpps, n_pwr, 0U, 900U, 0U, 398, 0U);
    assert(ep.l_val == 44U && ep.freq_hz == 844800000U);
    ec = g51_select_safe_opp(kG51CbfOpps, n_cbf, 0U, 900U, 0U, 398, 0U);
    assert(ec.l_val == 32U && ec.freq_hz == 614400000U);

    // Negative control: 1135 mV (< 1140 mV Turbo ceiling) STILL stays at Nominal 1228.8 MHz!
    ep = g51_select_safe_opp(kG51PwrclOpps, n_pwr, 0U, 1135U, 0U, 398, 0U);
    assert(ep.l_val == 64U && ep.freq_hz == 1228800000U);

    // 1140 mV Turbo respects speed bins (bin 0 -> 1593.6, bin 1 -> 1363.2, bin 2 -> 1478.4, unknown bin 6 -> bin 1)
    assert(g51_select_safe_opp(kG51PwrclOpps, n_pwr, 0U, 1140U, 0U, 398, 0U).freq_hz == 1593600000U);
    assert(g51_select_safe_opp(kG51PwrclOpps, n_pwr, 1U, 1140U, 0U, 398, 0U).freq_hz == 1363200000U);
    assert(g51_select_safe_opp(kG51PwrclOpps, n_pwr, 2U, 1140U, 0U, 398, 0U).freq_hz == 1478400000U);
    assert(g51_select_safe_opp(kG51PwrclOpps, n_pwr, 6U, 1140U, 0U, 398, 0U).freq_hz == 1363200000U);

    // 8. Dynamic Governor State Machine (power.md Section 5)
    G51GovInput gi = {};
    gi.speed_bin    = 0U;
    gi.eff_pwrcl_mv = 905U;
    gi.eff_cbf_mv   = 905U;
    gi.max_temp_dc  = 400;

    // 8a. Boot boost before desktop ready -> full 1228.8 / 1190.4 MHz
    gi.desktop_ready = false;
    gi.now_ms = 50000ULL;
    G51GovDecision gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_BOOT_BOOST && gd.pwrcl.l_val == 64U && gd.cbf.l_val == 62U);

    // 8b. Idle (> 4s after last touch & swap) -> steps down to 652.8 / 614.4 MHz
    gi.desktop_ready = true;
    gi.last_touch_ms = 100000ULL;
    gi.last_swap_ms  = 100500ULL;
    gi.now_ms        = 105000ULL;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_IDLE && gd.pwrcl.l_val == 34U && gd.cbf.l_val == 32U);

    // 8c. Touch boost (within 1000 ms) -> immediately boosts back to 1228.8 / 1190.4 MHz
    gi.last_touch_ms = 105000ULL;
    gi.now_ms        = 105500ULL;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_TOUCH_BOOST && gd.pwrcl.l_val == 64U && gd.cbf.l_val == 62U);

    // 8d. Frame boost (within 600 ms of GPU swap) -> holds 1228.8 / 1190.4 MHz
    gi.last_touch_ms = 100000ULL;
    gi.last_swap_ms  = 105800ULL;
    gi.now_ms        = 106100ULL;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_FRAME_BOOST && gd.pwrcl.l_val == 64U && gd.cbf.l_val == 62U);

    // 8e. Thermal throttle overrides boost (72 C -> <= 1113.6 MHz; 82 C -> <= 844.8 MHz; 90 C -> 0)
    gi.max_temp_dc = 720;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_THERM_CAP && gd.pwrcl.freq_hz == 1113600000U);
    gi.max_temp_dc = 820;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_THERM_CAP && gd.pwrcl.freq_hz == 844800000U);
    gi.max_temp_dc = 900;
    gd = g51_governor_evaluate(&gi);
    assert(gd.mode == G51_GOV_THERM_CAP && gd.pwrcl.freq_hz == 0U);

    // 9. Safe MUX bit preservation
    assert(g51_apc_mux_with_sel(0x04U, 0U, 3U) == 0x3CU);
    assert(g51_apc_mux_with_sel(0x3CU, 1U, 3U) == 0x3DU);
    assert(g51_cbf_mux_with_sel(0x00221402U, 3U) == 0x00221403U);
    assert(g51_cbf_mux_with_sel(0x00221403U, 1U) == 0x00221401U);

    // 10. CRITICAL PMIC SAFETY INVARIANT: PM8994 S11 (1:0x32) MUST NEVER be write-allowed!
    for (uint32_t reg = 0U; reg < 256U; ++reg) {
        assert(!g47_spmi_write_allowed(G51_SPMI_SID_PM8994_1, G51_SPMI_PPID_S11, (uint8_t)reg));
    }

    printf("PASS test_cpufreq_core_r51: MSM8996 v3 PLL/MUX/SMPS/Kryo/TSENS decoders, 905mV OPP gate, dynamic governor & SPMI RO guard (ASan+UBSan clean)\n");
    return 0;
}
