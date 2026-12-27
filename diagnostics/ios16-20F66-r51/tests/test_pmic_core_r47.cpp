#include <assert.h>
#include <stdio.h>
#include "g47_pmic_core.h"

int main(void) {
    /* 1. SPMI write allowlist: ONLY PMI8994 WLED SINK brightness/sync allowed */
    assert(g47_spmi_write_allowed(3, 0xD9, 0x47));
    for (uint8_t s = 0; s < 4; ++s) {
        assert(g47_spmi_write_allowed(3, 0xD9, g47_wled_bright_lsb_reg(s)));
        assert(g47_spmi_write_allowed(3, 0xD9, g47_wled_bright_msb_reg(s)));
    }
    /* Reject all non-brightness regs and all other peripherals (PON, FG, SMB, GPIO, WLED_CTRL) */
    assert(!g47_spmi_write_allowed(3, 0xD9, 0x46)); /* CURR_SINK */
    assert(!g47_spmi_write_allowed(3, 0xD9, 0xD0)); /* SEC_ACCESS */
    assert(!g47_spmi_write_allowed(3, 0xD8, 0x46)); /* WLED_CTRL */
    assert(!g47_spmi_write_allowed(0, 0x08, 0x8F)); /* PON */
    assert(!g47_spmi_write_allowed(0, 0xC1, 0x40)); /* GPIO2 */
    assert(!g47_spmi_write_allowed(2, 0x10, 0x42)); /* SMBCHG */
    assert(!g47_spmi_write_allowed(2, 0x40, 0x51)); /* FG */
    assert(!g47_spmi_write_allowed(3, 0x17, 0x46)); /* vdd-gfx */

    /* 2. SPMI v2 command formatting */
    assert(g47_spmi_fmt_cmd_v2(G47_SPMI_OP_EXT_READL, 0x09, 2) == ((1U << 27) | (0x09U << 4) | 1U));
    assert(g47_spmi_fmt_cmd_v2(G47_SPMI_OP_EXT_WRITEL, 0x47, 1) == ((0U << 27) | (0x47U << 4) | 0U));

    /* 3. Backlight level conversions + 0.4% WLED hardware floor */
    assert(g47_bl_ios_to_wled(0) == 0);
    assert(g47_bl_ios_to_wled(1) == 16);
    assert(g47_bl_ios_to_wled(512) == 2048);
    assert(g47_bl_ios_to_wled(1024) == 4095);
    assert(g47_bl_ios_to_wled(9999) == 4095);
    assert(g47_bl_wled_to_ios(0) == 0);
    assert(g47_bl_wled_to_ios(16) == 4);
    assert(g47_bl_wled_to_ios(2048) == 512);
    assert(g47_bl_wled_to_ios(4095) == 1024);
    assert(g47_bl_nits_to_ios(0) == 0);
    assert(g47_bl_nits_to_ios(-100) == 0);
    assert(g47_bl_nits_to_ios(250 << 16) == 512);
    assert(g47_bl_nits_to_ios(500 << 16) == 1024);
    assert(g47_wled_active_strings(0xE0) == 0x0E);
    assert(g47_wled_active_strings(0x00) == 0x0F);

    /* 4. Physical buttons decoding + fail-safe disabled GPIO + debouncer */
    assert(g47_buttons_decode(0x00, true, 0x81, true, 0x81) == 0);
    assert(g47_buttons_decode(0x01, true, 0x81, true, 0x81) == G47_BTN_POWER);
    assert(g47_buttons_decode(0x02, true, 0x81, true, 0x81) == G47_BTN_VOL_DOWN);
    assert(g47_buttons_decode(0x00, true, 0x80, true, 0x81) == G47_BTN_VOL_UP);
    assert(g47_buttons_decode(0x00, true, 0x81, true, 0x80) == G47_BTN_HOME);
    /* Disabled GPIO (bit7==0) must NEVER report phantom press */
    assert(g47_buttons_decode(0x00, true, 0x00, true, 0x00) == 0);
    assert(g47_buttons_decode(0x03, false, 0x00, false, 0x00) == (G47_BTN_POWER | G47_BTN_VOL_DOWN));

    G47ButtonDebouncer db;
    db.init(0, 2);
    assert(!db.sample(G47_BTN_VOL_UP)); /* 1st glitch sample ignored */
    assert(!db.sample(0));              /* bounced back */
    assert(!db.sample(G47_BTN_HOME));   /* 1st press */
    assert(db.sample(G47_BTN_HOME));    /* 2nd sample confirms press! */
    assert(db.stable_mask == G47_BTN_HOME);
    assert(!db.sample(0));              /* 1st release */
    assert(db.sample(0));               /* 2nd release confirms! */
    assert(db.stable_mask == 0);

    /* 5. Fuel gauge SOC, BCL VBAT/IBAT, and SMBCHG status decoding */
    assert(g47_fg_raw_soc_to_pct(0x00) == 0);
    assert(g47_fg_raw_soc_to_pct(0x01) == 1);
    assert(g47_fg_raw_soc_to_pct(0x80) == 50);
    assert(g47_fg_raw_soc_to_pct(0xFE) == 99);
    assert(g47_fg_raw_soc_to_pct(0xFF) == 100);

    /* VBAT: raw=100, gain=0 -> (100+2)*39000/1000 = 3978 mV */
    assert(g47_bcl_adc_to_vbat_mv(100, 0) == 3978);
    assert(g47_bcl_adc_to_vbat_mv(0, 0) == 0);
    /* IBAT: raw=10, gain=0, off=0 -> 390 mA; raw=-15, gain=0, off=0 -> -585 mA */
    assert(g47_bcl_adc_to_ibat_ma(10, 0, 0) == 390);
    assert(g47_bcl_adc_to_ibat_ma(-15, 0, 0) == -585);

    /* SMBCHG charging / full / discharging / OV fault */
    G47SmbStatus st1 = g47_smb_decode_status(0x04, 0x08, 0x00, 0x04, 0x80); /* USB LV, fastchg */
    assert(st1.usb_present && st1.battery_present && st1.is_charging && !st1.is_full && st1.chg_type == 2);
    G47SmbStatus st2 = g47_smb_decode_status(0x04, 0x08, 0x80, 0x00, 0x80); /* BAT_TCC_REACHED */
    assert(st2.usb_present && !st2.is_charging && st2.is_full);
    G47SmbStatus st3 = g47_smb_decode_status(0x06, 0x08, 0x00, 0x04, 0x80); /* USBIN_OV set */
    assert(!st3.usb_present && !st3.is_charging);
    G47SmbStatus st4 = g47_smb_decode_status(0x00, 0x00, 0x00, 0x00, 0x80); /* unplugged */
    assert(!st4.usb_present && st4.battery_present && !st4.is_charging && !st4.is_full);

    printf("PASS test_pmic_core_r47: SPMI allowlist, WLED math, Buttons debouncer, FG/BCL/SMBCHG decoder\n");
    return 0;
}
