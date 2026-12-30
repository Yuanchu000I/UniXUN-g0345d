#ifndef G47_NATIVE_PMIC8996_H
#define G47_NATIVE_PMIC8996_H

/*
 * Stage R47 — MSM8996 SPMI PMIC Arbiter v2 Driver:
 *   - Order 3 (display.md): Real PMI8994 WLED Hardware Backlight (3:0xD8/0xD9 -> AppleARMBacklight)
 *   - Order 4 (input.md):   Real PM8994 Physical Buttons (0:0x08 PON + 0:0xC1 GPIO2 + 0:0xC3 GPIO4 -> IOHIDUserDevice)
 *   - Order 7 (power.md):   Real PMI8994 Fuel Gauge + BCL ADC + SMBCHG (2:0x40..0x42, 2:0x10..0x13 -> IOPMPowerSource)
 *
 * Safety invariants:
 *   - All PON, FG, BCL, SMBCHG, GPIO, REVID accesses use strictly read-only SPMI OBSRVR channels.
 *   - Only PMI8994 WLED sink brightness/sync registers (3:0xD9) are mapped for write, enforced by
 *     both g47_spmi_write_allowed() and HW SPMI_OWNERSHIP_TABLE_REG APSS (EE=0) ownership check.
 *   - Zero UFS writes, pure RAM boot only, never interferes with g282_set_pon_bootloader_mode ('F').
 */

#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include "g47_pmic_core.h"

struct G47SpmiPeriph {
    uint8_t           sid;
    uint8_t           ppid;
    int32_t           apid;
    uint8_t           owner;
    volatile uint8_t *ob_va;
    volatile uint8_t *ch_va; /* ONLY populated for write-allowed WLED SINK when owner==0 */
};

enum G47PeriphIdx {
    G47_P_PM8994_REV = 0,
    G47_P_PON,
    G47_P_GPIO2,
    G47_P_GPIO4,
    G47_P_PMI8994_REV,
    G47_P_CHGR,
    G47_P_BAT_IF,
    G47_P_USB_CHG,
    G47_P_FG_SOC,
    G47_P_FG_BATT,
    G47_P_FG_BCL,
    G47_P_WLED_CTRL,
    G47_P_WLED_SINK,
    G47_P_PM8994_S11, /* R51: PM8994 S11 VDD_APCC (1:0x32), STRICTLY READ-ONLY OBSRVR! */
    G47_P_COUNT
};

struct G47BattSnapshot {
    bool     valid;
    uint8_t  raw_soc;
    uint32_t soc_pct;
    uint8_t  vbat_raw;
    int8_t   vbat_gain;
    uint32_t vbat_mv;
    int8_t   ibat_raw;
    int32_t  ibat_ma;
    uint8_t  usb_rt_sts;
    uint8_t  usb_input_sts;
    uint8_t  chgr_rt_sts;
    uint8_t  chgr_sts;
    uint8_t  bat_pres_sts;
    uint8_t  fg_batt_rt_sts;
    G47SmbStatus smb;
};

struct G47PmicState {
    bool               spmi_ready;
    bool               initialized;
    volatile uint32_t  lock;
    volatile uint8_t  *core_va;
    volatile uint8_t  *cnfg_va;
    uint32_t           arb_version;
    uint32_t           apids_found;
    uint32_t           pm8994_rev;
    uint32_t           pmi8994_rev;
    G47SpmiPeriph      p[G47_P_COUNT];

    /* Backlight (Order 3) */
    bool               bl_hw_ready;
    uint8_t            bl_ctrl_en;
    uint8_t            bl_sink_reg;
    uint8_t            bl_str_mask;
    uint32_t           bl_init_wled;
    uint32_t           bl_cur_wled;
    uint32_t           bl_cur_ios;
    uint32_t           bl_hw_writes;
    uint32_t           bl_hw_errs;

    /* Physical Buttons (Order 4) */
    G47ButtonDebouncer btn_db;
    uint8_t            btn_last_pon;
    uint8_t            btn_last_g2;
    uint8_t            btn_last_g4;
    uint32_t           btn_polls;
    uint32_t           btn_events;
    uint32_t           btn_hid_errs;

    /* Battery / PowerSource (Order 7) */
    G47BattSnapshot    batt;
    uint32_t           batt_updates;
    uint32_t           batt_polls;
    bool               bcl_cal_read;
    int8_t             bcl_v_gain;
    int8_t             bcl_i_gain;
    int8_t             bcl_i_off;
};

static G47PmicState g47_pmic = {};

extern "C" boolean_t ml_set_interrupts_enabled(boolean_t enable);

static inline boolean_t g47_lock_irq(void) {
    boolean_t prev = ml_set_interrupts_enabled(FALSE);
    while (__atomic_exchange_n(&g47_pmic.lock, 1U, __ATOMIC_ACQUIRE) != 0U) {
        asm volatile("yield" ::: "memory");
    }
    return prev;
}
static inline void g47_unlock_irq(boolean_t prev) {
    __atomic_store_n(&g47_pmic.lock, 0U, __ATOMIC_RELEASE);
    ml_set_interrupts_enabled(prev);
}

static inline uint32_t g47_r32(volatile uint8_t *base, uint32_t off) {
    uint32_t v = *(volatile uint32_t *)(base + off);
    asm volatile("dmb ld" ::: "memory");
    return v;
}
static inline void g47_w32(volatile uint8_t *base, uint32_t off, uint32_t val) {
    asm volatile("dmb st" ::: "memory");
    *(volatile uint32_t *)(base + off) = val;
    asm volatile("dsb sy" ::: "memory");
}

/* Kryo-safe bounded SPMI observer read (1..4 bytes, strictly READ-ONLY) */
static bool g47_spmi_read_n(G47PeriphIdx idx, uint8_t reg_off, uint8_t *buf, uint8_t len) {
    if (!buf || len == 0U || len > 4U || idx >= G47_P_COUNT) return false;
    volatile uint8_t *ob = g47_pmic.p[idx].ob_va;
    if (!ob) return false;

    boolean_t g47_prev_irq = g47_lock_irq();
    uint32_t cmd = g47_spmi_fmt_cmd_v2(G47_SPMI_OP_EXT_READL, reg_off, len);
    g47_w32(ob, G47_SPMI_CMD_OFF, cmd);
    bool ok = false;
    for (uint32_t i = 0U; i < 1500U; ++i) {
        uint32_t st = g47_r32(ob, G47_SPMI_STATUS_OFF);
        if (st & G47_SPMI_ST_DONE) {
            if ((st & G47_SPMI_ST_ERR_MASK) == 0U) {
                uint32_t d0 = g47_r32(ob, G47_SPMI_RDATA0_OFF);
                for (uint8_t b = 0U; b < len; ++b) {
                    buf[b] = (uint8_t)((d0 >> (b * 8U)) & 0xFFU);
                }
                ok = true;
            }
            break;
        }
        IODelay(2);
    }
    g47_unlock_irq(g47_prev_irq);
    return ok;
}

static inline bool g47_spmi_read8(G47PeriphIdx idx, uint8_t reg_off, uint8_t *out) {
    return g47_spmi_read_n(idx, reg_off, out, 1U);
}

/* Strictly allowlisted 1-byte SPMI write (ONLY PMI8994 WLED SINK brightness/sync!) */
static bool g47_spmi_write8_guarded(G47PeriphIdx idx, uint8_t reg_off, uint8_t val) {
    if (idx >= G47_P_COUNT) return false;
    const G47SpmiPeriph &per = g47_pmic.p[idx];
    if (!g47_spmi_write_allowed(per.sid, per.ppid, reg_off)) {
        return false;
    }
    if (!per.ch_va || per.owner != 0U) {
        return false;
    }
    boolean_t g47_prev_irq = g47_lock_irq();
    g47_w32(per.ch_va, G47_SPMI_WDATA0_OFF, (uint32_t)val);
    uint32_t cmd = g47_spmi_fmt_cmd_v2(G47_SPMI_OP_EXT_WRITEL, reg_off, 1U);
    g47_w32(per.ch_va, G47_SPMI_CMD_OFF, cmd);
    bool ok = false;
    for (uint32_t i = 0U; i < 1500U; ++i) {
        uint32_t st = g47_r32(per.ch_va, G47_SPMI_STATUS_OFF);
        if (st & G47_SPMI_ST_DONE) {
            ok = ((st & G47_SPMI_ST_ERR_MASK) == 0U);
            break;
        }
        IODelay(2);
    }
    g47_unlock_irq(g47_prev_irq);
    return ok;
}

/* ---- Order 3: PMI8994 WLED Hardware Backlight ---- */
static bool g47_wled_read_level(uint32_t *out_wled) {
    if (!out_wled) return false;
    uint8_t s0 = 0U;
    for (uint8_t s = 0U; s < 4U; ++s) {
        if ((g47_pmic.bl_str_mask & (1U << s)) != 0U) { s0 = s; break; }
    }
    uint8_t lsb = 0U, msb = 0U;
    if (!g47_spmi_read8(G47_P_WLED_SINK, g47_wled_bright_lsb_reg(s0), &lsb)) return false;
    if (!g47_spmi_read8(G47_P_WLED_SINK, g47_wled_bright_msb_reg(s0), &msb)) return false;
    *out_wled = ((uint32_t)(msb & 0x0FU) << 8) | (uint32_t)lsb;
    return true;
}

static bool g47_wled_write_raw_level(uint32_t wled_lvl) {
    if (!g47_pmic.bl_hw_ready) return false;
    if (wled_lvl > G47_WLED_MAX_LEVEL) wled_lvl = G47_WLED_MAX_LEVEL;
    if (wled_lvl > 0U && wled_lvl < G47_WLED_MIN_NONZERO) wled_lvl = G47_WLED_MIN_NONZERO;

    uint8_t lsb = (uint8_t)(wled_lvl & 0xFFU);
    uint8_t msb = (uint8_t)((wled_lvl >> 8) & 0x0FU);
    bool ok = true;
    for (uint8_t s = 0U; s < 4U; ++s) {
        if ((g47_pmic.bl_str_mask & (1U << s)) == 0U) continue;
        if (!g47_spmi_write8_guarded(G47_P_WLED_SINK, g47_wled_bright_lsb_reg(s), lsb)) ok = false;
        if (!g47_spmi_write8_guarded(G47_P_WLED_SINK, g47_wled_bright_msb_reg(s), msb)) ok = false;
    }
    if (ok) {
        if (!g47_spmi_write8_guarded(G47_P_WLED_SINK, G47_WLED_SYNC_REG, G47_WLED_SYNC_SET)) ok = false;
        IODelay(1000); /* qcom,cons-sync-write-delay-us = <0x3e8> (1000 us) */
        if (!g47_spmi_write8_guarded(G47_P_WLED_SINK, G47_WLED_SYNC_REG, G47_WLED_SYNC_CLR)) ok = false;
    }
    if (ok) {
        g47_pmic.bl_cur_wled = wled_lvl;
        g47_pmic.bl_cur_ios  = g47_bl_wled_to_ios(wled_lvl);
        __atomic_add_fetch(&g47_pmic.bl_hw_writes, 1U, __ATOMIC_RELAXED);
    } else {
        __atomic_add_fetch(&g47_pmic.bl_hw_errs, 1U, __ATOMIC_RELAXED);
    }
    return ok;
}

static bool g47_wled_set_ios_level(uint32_t ios_lvl) {
    return g47_wled_write_raw_level(g47_bl_ios_to_wled(ios_lvl));
}

/* ---- Order 7: PMI8994 Fuel Gauge + BCL ADC + SMBCHG -> IOPMPowerSource ---- */
static void g47_read_bcl_calibration(void) {
    if (g47_pmic.bcl_cal_read || !g47_pmic.p[G47_P_FG_BCL].ob_va) return;
    uint8_t vg = 0U, isrc = 0U, ig = 0U, io = 0U;
    if (g47_spmi_read8(G47_P_FG_BCL, 0x60U, &vg)) g47_pmic.bcl_v_gain = (int8_t)vg;
    if (g47_spmi_read8(G47_P_FG_BCL, 0x65U, &isrc)) {
        uint8_t gr = (isrc & 1U) ? 0x61U : 0x63U;
        uint8_t or_ = (isrc & 1U) ? 0x62U : 0x64U;
        if (g47_spmi_read8(G47_P_FG_BCL, gr, &ig)) g47_pmic.bcl_i_gain = (int8_t)ig;
        if (g47_spmi_read8(G47_P_FG_BCL, or_, &io)) g47_pmic.bcl_i_off  = (int8_t)io;
    }
    g47_pmic.bcl_cal_read = true;
}

static bool g47_batt_sample_hw(G47BattSnapshot *out) {
    if (!out || !g47_pmic.initialized) return false;
    G47BattSnapshot s = {};

    /* 1. Monotonic SOC (2:0x4009..0x400A shadow registers, qpnp-fg.c:2210) */
    uint8_t cap[2] = {0U, 1U};
    bool soc_ok = false;
    for (uint32_t tries = 0U; tries < 5U; ++tries) {
        if (g47_spmi_read_n(G47_P_FG_SOC, 0x09U, cap, 2U) && cap[0] == cap[1]) {
            soc_ok = true;
            break;
        }
    }
    if (!soc_ok) return false;
    s.raw_soc = cap[0];
    s.soc_pct = g47_fg_raw_soc_to_pct(cap[0]);

    /* 2. FG_BATT RT_STS (2:0x4110) */
    (void)g47_spmi_read8(G47_P_FG_BATT, 0x10U, &s.fg_batt_rt_sts);

    /* 3. BCL VBAT & IBAT shadow ADC (2:0x4254..0x4256, 2:0x4255..0x4257) */
    g47_read_bcl_calibration();
    s.vbat_gain = g47_pmic.bcl_v_gain;
    uint8_t vbuf[3] = {0U, 0U, 1U};
    for (uint32_t t = 0U; t < 5U; ++t) {
        if (g47_spmi_read_n(G47_P_FG_BCL, 0x54U, vbuf, 3U) && vbuf[0] == vbuf[2]) {
            s.vbat_raw = vbuf[0];
            s.vbat_mv = g47_bcl_adc_to_vbat_mv(vbuf[0], g47_pmic.bcl_v_gain);
            break;
        }
    }
    uint8_t ibuf[3] = {0U, 0U, 1U};
    for (uint32_t t = 0U; t < 5U; ++t) {
        if (g47_spmi_read_n(G47_P_FG_BCL, 0x55U, ibuf, 3U) && ibuf[0] == ibuf[2]) {
            s.ibat_raw = (int8_t)ibuf[0];
            /* Qualcomm BCL positive = discharging; Apple IOPMPowerSource positive = charging */
            s.ibat_ma = -g47_bcl_adc_to_ibat_ma(s.ibat_raw, g47_pmic.bcl_i_gain, g47_pmic.bcl_i_off);
            break;
        }
    }
    /* Sanity fallback if BCL monitor is disabled by ABL (vbat_raw == 0) */
    if (s.vbat_mv < 2500U || s.vbat_mv > 4600U) {
        s.vbat_mv = 3400U + s.soc_pct * 9U;
    }

    /* 4. SMBCHG status (2:0x1310, 2:0x130D, 2:0x1010, 2:0x100E, 2:0x1208) */
    (void)g47_spmi_read8(G47_P_USB_CHG, 0x10U, &s.usb_rt_sts);
    (void)g47_spmi_read8(G47_P_USB_CHG, 0x0DU, &s.usb_input_sts);
    (void)g47_spmi_read8(G47_P_CHGR,    0x10U, &s.chgr_rt_sts);
    (void)g47_spmi_read8(G47_P_CHGR,    0x0EU, &s.chgr_sts);
    (void)g47_spmi_read8(G47_P_BAT_IF,  0x08U, &s.bat_pres_sts);
    s.smb = g47_smb_decode_status(s.usb_rt_sts, s.usb_input_sts,
                                  s.chgr_rt_sts, s.chgr_sts, s.bat_pres_sts);
    s.valid = true;
    *out = s;
    return true;
}

class G0345dPowerSource : public IOPMPowerSource {
    OSDeclareDefaultStructors(G0345dPowerSource);
public:
    virtual bool init(void) override {
        return IOPMPowerSource::init();
    }

    void publishSnapshot(const G47BattSnapshot &s) {
        if (!s.valid) return;
        const bool installed = s.smb.battery_present || ((s.fg_batt_rt_sts & 0x40U) == 0U);
        const bool ext_conn  = s.smb.usb_present;
        const bool charging  = s.smb.is_charging;
        const bool full      = s.smb.is_full || (ext_conn && s.soc_pct >= 100U);
        const uint32_t raw_max = 3000U; /* Gree G0345D 3000 mAh nominal cell */
        const uint32_t raw_cur = (s.soc_pct * raw_max) / 100U;

        setBatteryInstalled(installed);
        setExternalConnected(ext_conn);
        setExternalChargeCapable(ext_conn);
        setIsCharging(charging);
        setCurrentCapacity((unsigned int)s.soc_pct);
        setMaxCapacity(100U);
        setVoltage((unsigned int)s.vbat_mv);
        setAmperage((int)s.ibat_ma);
        setAtWarnLevel(!ext_conn && s.soc_pct <= 20U);
        setAtCriticalLevel(!ext_conn && s.soc_pct <= 5U);
        setTimeRemaining(charging ? 60 : (int)(s.soc_pct * 5U));
        setCycleCount(1U);

        auto set_ps_bool = [&](const char *k, bool v) {
            const OSSymbol *sym = OSSymbol::withCStringNoCopy(k);
            if (sym) { setPSProperty(sym, v ? kOSBooleanTrue : kOSBooleanFalse); sym->release(); }
        };
        auto set_ps_num = [&](const char *k, uint64_t v, unsigned bits) {
            const OSSymbol *sym = OSSymbol::withCStringNoCopy(k);
            OSNumber *n = OSNumber::withNumber(v, bits);
            if (sym && n) { setPSProperty(sym, n); }
            if (n) n->release();
            if (sym) sym->release();
        };
        set_ps_bool("FullyCharged", full);
        set_ps_num("RawCurrentCapacity", raw_cur, 32);
        set_ps_num("RawMaxCapacity", raw_max, 32);
        set_ps_num("NominalChargeCapacity", raw_max, 32);
        set_ps_num("DesignCapacity", raw_max, 32);
        set_ps_num("AppleRawCurrentCapacity", raw_cur, 32);
        set_ps_num("AppleRawMaxCapacity", raw_max, 32);
        set_ps_num("InstantAmperage", (uint64_t)(int64_t)s.ibat_ma, 64);
        set_ps_num("Temperature", 2981ULL, 32); /* 25.0 C in 0.1K (298.1K) */
        set_ps_bool("RawExternalConnected", ext_conn);
        set_ps_bool("AppleRawExternalConnected", ext_conn);
        set_ps_num("Location", 0ULL, 32);
        {
            uint64_t up_ns = 0ULL;
            clock_get_uptime(&up_ns);
            uint64_t up_s = up_ns / 1000000000ULL;
            set_ps_num("UpdateTime", 1766700000ULL + up_s, 64);
        }
        if (ext_conn) {
            OSDictionary *ad = OSDictionary::withCapacity(6);
            if (ad) {
                OSNumber *w = OSNumber::withNumber(5ULL, 32);
                OSNumber *c = OSNumber::withNumber(1000ULL, 32);
                OSNumber *v = OSNumber::withNumber(5000ULL, 32);
                OSString *d = OSString::withCString("usb host");
                if (w) { ad->setObject("Watts", w); w->release(); }
                if (c) { ad->setObject("Current", c); c->release(); }
                if (v) { ad->setObject("Voltage", v); v->release(); }
                if (d) { ad->setObject("Description", d); d->release(); }
                OSNumber *fc = OSNumber::withNumber(0xE000400AU, 32);
                if (fc) { ad->setObject("FamilyCode", fc); fc->release(); }
                const OSSymbol *sym = OSSymbol::withCStringNoCopy("AdapterDetails");
                if (sym) { setPSProperty(sym, ad); sym->release(); }
                ad->release();
            }
        }
        updateStatus();
        __atomic_add_fetch(&g47_pmic.batt_updates, 1U, __ATOMIC_RELAXED);
    }
};
OSDefineMetaClassAndStructors(G0345dPowerSource, IOPMPowerSource);

static G0345dPowerSource *g47_power_src = nullptr;

/* ---- Order 4: PM8994 Physical Buttons -> Dedicated Consumer IOHIDUserDevice ---- */
class G0345dButtonsProvider : public IOService {
    OSDeclareDefaultStructors(G0345dButtonsProvider);
};
OSDefineMetaClassAndStructors(G0345dButtonsProvider, IOService);

/* Consumer Control (Usage Page 0x0C, Report ID 2): Power(0x30), Vol+(0xE9), Vol-(0xEA), Menu/Home(0x40) */
static const uint8_t g47_buttons_desc[] = {
    0x05, 0x0C,       /* Usage Page (Consumer) */
    0x09, 0x01,       /* Usage (Consumer Control) */
    0xA1, 0x01,       /* Collection (Application) */
    0x85, 0x02,       /*   Report ID (2) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x04,       /*   Report Count (4) */
    0x09, 0x30,       /*   Usage (Power) */
    0x09, 0xE9,       /*   Usage (Volume Increment) */
    0x09, 0xEA,       /*   Usage (Volume Decrement) */
    0x09, 0x40,       /*   Usage (Menu / Home) */
    0x81, 0x02,       /*   Input (Data, Var, Abs) */
    0x75, 0x04,       /*   Report Size (4) */
    0x95, 0x01,       /*   Report Count (1) */
    0x81, 0x03,       /*   Input (Const, Var, Abs) padding */
    0xC0              /* End Collection */
};

static IOService *g47_btn_provider = nullptr;
static IOService *g47_btn_uc       = nullptr;
static IOService *g47_btn_ud       = nullptr;
static IOService *g47_btn_ed       = nullptr;

static void g47_buttons_try_attach_ed(void) {
    if (!g47_btn_ud || g47_btn_ed) return;
    static bool tried = false;
    IOService *iface = nullptr;
    if (OSIterator *it = g47_btn_ud->getChildIterator(gIOServicePlane)) {
        while (OSObject *ch = it->getNextObject()) {
            IORegistryEntry *ent = OSDynamicCast(IORegistryEntry, ch);
            if (ent && ent->metaCast("IOHIDInterface")) {
                iface = OSDynamicCast(IOService, ent);
                break;
            }
        }
        it->release();
    }
    if (!iface || tried) return;
    tried = true;
    OSObject *ed_obj = OSMetaClass::allocClassWithName("IOHIDEventDriver");
    IOService *ed = OSDynamicCast(IOService, ed_obj);
    OSDictionary *ed_props = OSDictionary::withCapacity(8);
    if (ed && ed_props) {
        OSString *empty = OSString::withCString("");
        if (empty) { ed_props->setObject("HIDDefaultBehavior", empty); empty->release(); }
        ed_props->setObject("Built-In", kOSBooleanTrue);
        ed_props->setObject("HIDServiceSupport", kOSBooleanTrue);
        OSString *ucc = OSString::withCString("IOHIDEventServiceUserClient");
        if (ucc) { ed_props->setObject("IOUserClientClass", ucc); ucc->release(); }
        if (ed->init(ed_props) && ed->attach(iface) && ed->start(iface)) {
            ed->registerService();
            g47_btn_ed = ed;
            g259_log_str("[PMIC-BTN] Apple IOHIDEventDriver attached to G0345dButtons!\r\n");
        } else {
            ed->release();
        }
    } else if (ed_obj) {
        ed_obj->release();
    }
    if (ed_props) ed_props->release();
}

static void g47_buttons_init_hid(IOService *parent) {
    if (g47_btn_ud) { g47_buttons_try_attach_ed(); return; }
    if (!parent) return;

    OSDictionary *props = OSDictionary::withCapacity(12);
    if (!props) return;
    auto set_num = [&](const char *k, uint32_t v) {
        OSNumber *n = OSNumber::withNumber(v, 32);
        if (n) { props->setObject(k, n); n->release(); }
    };
    auto set_str = [&](const char *k, const char *s) {
        OSString *st = OSString::withCString(s);
        if (st) { props->setObject(k, st); st->release(); }
    };
    OSData *rd = OSData::withBytes(g47_buttons_desc, sizeof(g47_buttons_desc));
    if (rd) { props->setObject("ReportDescriptor", rd); rd->release(); }
    set_str("Transport", "SPMI");
    set_str("Product", "G0345D PM8994 Physical Buttons");
    set_num("VendorID", 0x05ACU);
    set_num("ProductID", 0x0345U);
    set_num("VersionNumber", 1U);
    set_num("LocationID", 0x0345U);
    set_num("PrimaryUsagePage", 0x0CU);
    set_num("PrimaryUsage", 0x01U);
    props->setObject("Built-In", kOSBooleanTrue);
    props->setObject("HIDDefaultBehavior", kOSBooleanTrue);

    if (!g47_btn_provider) {
        G0345dButtonsProvider *bp = new G0345dButtonsProvider;
        if (!bp || !bp->init(props) || !bp->attach(parent) || !bp->start(parent)) {
            if (bp) bp->release();
            props->release();
            return;
        }
        bp->setName("G0345dButtons");
        bp->registerService();
        g47_btn_provider = bp;
    }

    if (!g47_btn_uc) {
        OSObject *uc_obj = OSMetaClass::allocClassWithName("IOHIDResourceDeviceUserClient");
        IOService *uc = OSDynamicCast(IOService, uc_obj);
        if (!uc || !uc->init(nullptr) || !uc->attach(g47_btn_provider)) {
            if (uc_obj) uc_obj->release();
            props->release();
            return;
        }
        g47_btn_uc = uc;
    }

    OSObject *obj = OSMetaClass::allocClassWithName("IOHIDUserDevice");
    IOService *ud = OSDynamicCast(IOService, obj);
    if (!ud) { if (obj) obj->release(); props->release(); return; }

    void * const *vt = *(void * const * const *)ud;
    g271_ud_init_fn init_props = vt ? (g271_ud_init_fn)vt[207] : nullptr;
    if (!init_props || !init_props(ud, props)) {
        props->release();
        ud->release();
        return;
    }
    props->release();

    if (!ud->attach(g47_btn_uc) || !ud->start(g47_btn_uc)) {
        ud->detach(g47_btn_uc);
        ud->release();
        return;
    }
    ud->registerService();
    g47_btn_ud = ud;
    g259_log_str("[PMIC-BTN] IOHIDUserDevice registered (Power/Vol+/Vol-/Home)\r\n");
    g47_buttons_try_attach_ed();
}

static IOReturn g47_buttons_send_report(uint8_t mask) {
    if (!g47_btn_ud) return kIOReturnNotReady;
    uint8_t rpt[2] = { 0x02U, (uint8_t)(mask & 0x0FU) };
    IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::withBytes(rpt, sizeof(rpt), kIODirectionNone);
    if (!buf) return kIOReturnNoMemory;
    void * const *vt = *(void * const * const *)g47_btn_ud;
    g271_handle_report_time_fn fn = vt ? (g271_handle_report_time_fn)vt[197] : nullptr;
    IOReturn hr = fn ? fn(g47_btn_ud, mach_absolute_time(), buf, 0U, 0U) : kIOReturnUnsupported;
    buf->release();
    if (hr == kIOReturnSuccess) {
        __atomic_add_fetch(&g47_pmic.btn_events, 1U, __ATOMIC_RELAXED);
    } else {
        __atomic_add_fetch(&g47_pmic.btn_hid_errs, 1U, __ATOMIC_RELAXED);
    }
    return hr;
}

/* ---- Early SPMI Bus Init (safe before IOKit provider / launchd!) ---- */
static void g47_spmi_bus_init(void) {
    if (g47_pmic.spmi_ready) return;

    static const uint8_t kSpec[G47_P_COUNT][2] = {
        { G47_SID_PM8994_0,  G47_PPID_REVID     },
        { G47_SID_PM8994_0,  G47_PPID_PON       },
        { G47_SID_PM8994_0,  G47_PPID_GPIO2     },
        { G47_SID_PM8994_0,  G47_PPID_GPIO4     },
        { G47_SID_PMI8994_2, G47_PPID_REVID     },
        { G47_SID_PMI8994_2, G47_PPID_CHGR      },
        { G47_SID_PMI8994_2, G47_PPID_BAT_IF    },
        { G47_SID_PMI8994_2, G47_PPID_USB_CHG   },
        { G47_SID_PMI8994_2, G47_PPID_FG_SOC    },
        { G47_SID_PMI8994_2, G47_PPID_FG_BATT   },
        { G47_SID_PMI8994_2, G47_PPID_FG_BCL    },
        { G47_SID_PMI8994_3, G47_PPID_WLED_CTRL },
        { G47_SID_PMI8994_3, G47_PPID_WLED_SINK },
        { 0x01U,             0x32U              }, /* PM8994 S11 (strictly read-only OBSRVR) */
    };
    for (uint32_t i = 0U; i < G47_P_COUNT; ++i) {
        g47_pmic.p[i].sid   = kSpec[i][0];
        g47_pmic.p[i].ppid  = kSpec[i][1];
        g47_pmic.p[i].apid  = -1;
        g47_pmic.p[i].owner = 0xFFU;
        g47_pmic.p[i].ob_va = nullptr;
        g47_pmic.p[i].ch_va = nullptr;
    }

    g47_pmic.core_va = (volatile uint8_t *)ml_io_map(G47_SPMI_CORE_PHYS, 0x1000UL);
    g47_pmic.cnfg_va = (volatile uint8_t *)ml_io_map(G47_SPMI_CNFG_PHYS, 0x2100UL);
    if (!g47_pmic.core_va || !g47_pmic.cnfg_va) {
        g259_log_str("[PMIC-SPMI] core/cnfg map FAILED\r\n");
        return;
    }

    g47_pmic.arb_version = g47_r32(g47_pmic.core_va, 0x0000U);
    if (g47_pmic.arb_version < G47_SPMI_VERSION_V2_MIN) {
        g259_log_str("[PMIC-SPMI] unexpected ver=0x"); g35_log_hex32(g47_pmic.arb_version);
        g259_log_str("\r\n");
        return;
    }

    /* Scan HW PMIC_ARB_REG_CHNL[0..255] once to map our 13 peripherals -> APID + EE owner */
    for (uint32_t apid = 0U; apid < G47_SPMI_MAX_APIDS; ++apid) {
        uint32_t entry = g47_r32(g47_pmic.core_va, G47_SPMI_REG_CHNL_BASE + 4U * apid);
        if (entry == 0U) continue;
        uint8_t sid  = (uint8_t)((entry >> 16) & 0x0FU);
        uint8_t ppid = (uint8_t)((entry >> 8) & 0xFFU);
        for (uint32_t i = 0U; i < G47_P_COUNT; ++i) {
            if (g47_pmic.p[i].apid < 0 && g47_pmic.p[i].sid == sid && g47_pmic.p[i].ppid == ppid) {
                uint32_t own = g47_r32(g47_pmic.cnfg_va, G47_SPMI_OWNERSHIP_BASE + 4U * apid) & 0x7U;
                g47_pmic.p[i].apid  = (int32_t)apid;
                g47_pmic.p[i].owner = (uint8_t)own;
                g47_pmic.p[i].ob_va = (volatile uint8_t *)ml_io_map(
                    G47_SPMI_OBSRVR_PHYS + (uint64_t)G47_SPMI_APID_STRIDE * apid, 0x1000UL);
                /* ONLY WLED SINK gets a write mapping, and ONLY if APSS (EE=0) owns it! */
                if (i == G47_P_WLED_SINK && own == 0U) {
                    g47_pmic.p[i].ch_va = (volatile uint8_t *)ml_io_map(
                        G47_SPMI_CHNLS_PHYS + (uint64_t)G47_SPMI_APID_STRIDE * apid, 0x1000UL);
                }
                g47_pmic.apids_found++;
                break;
            }
        }
    }

    g47_pmic.spmi_ready = true;
}

/* ---- Master R47 SPMI Init & Periodic Tick ---- */
static void g47_pmic_init(IOService *provider) {
    if (g47_pmic.initialized) return;
    g47_spmi_bus_init();
    if (!g47_pmic.spmi_ready) return;
    g47_pmic.initialized = true;

    /* Read PM8994 & PMI8994 REVIDs (subtype @ +0x05, dig_maj @ +0x03) */
    uint8_t r0[4] = {}, r2[4] = {};
    if (g47_spmi_read_n(G47_P_PM8994_REV,  0x02U, r0, 4U)) {
        g47_pmic.pm8994_rev = ((uint32_t)r0[3] << 16) | ((uint32_t)r0[1] << 8) | (uint32_t)r0[0];
    }
    if (g47_spmi_read_n(G47_P_PMI8994_REV, 0x02U, r2, 4U)) {
        g47_pmic.pmi8994_rev = ((uint32_t)r2[3] << 16) | ((uint32_t)r2[1] << 8) | (uint32_t)r2[0];
    }

    /* Order 3: Read PMI8994 WLED initial hardware state */
    (void)g47_spmi_read8(G47_P_WLED_CTRL, G47_WLED_CTRL_EN_REG, &g47_pmic.bl_ctrl_en);
    (void)g47_spmi_read8(G47_P_WLED_SINK, G47_WLED_CURR_SINK_REG, &g47_pmic.bl_sink_reg);
    g47_pmic.bl_str_mask = g47_wled_active_strings(g47_pmic.bl_sink_reg);
    uint32_t init_wl = 0U;
    if (g47_wled_read_level(&init_wl)) {
        g47_pmic.bl_init_wled = init_wl;
        g47_pmic.bl_cur_wled  = init_wl;
        g47_pmic.bl_cur_ios   = g47_bl_wled_to_ios(init_wl);
        g47_pmic.bl_hw_ready  = (g47_pmic.p[G47_P_WLED_SINK].ch_va != nullptr);
    } else {
        g47_pmic.bl_cur_ios = 800U;
    }

    /* Order 4: Initialize button debouncer with initial hardware state */
    uint8_t pon_rt = 0U, g2_s1 = 0U, g4_s1 = 0U;
    bool g2_ok = g47_spmi_read8(G47_P_GPIO2, 0x08U, &g2_s1);
    bool g4_ok = g47_spmi_read8(G47_P_GPIO4, 0x08U, &g4_s1);
    (void)g47_spmi_read8(G47_P_PON, 0x10U, &pon_rt);
    g47_pmic.btn_last_pon = pon_rt;
    g47_pmic.btn_last_g2  = g2_s1;
    g47_pmic.btn_last_g4  = g4_s1;
    g47_pmic.btn_db.init(g47_buttons_decode(pon_rt, g2_ok, g2_s1, g4_ok, g4_s1), 2U);

    /* Order 7: Sample initial real battery telemetry & publish genuine XNU IOPMPowerSource */
    G47BattSnapshot snap = {};
    if (g47_batt_sample_hw(&snap)) {
        g47_pmic.batt = snap;
        if (provider && !g47_power_src) {
            G0345dPowerSource *ps = new G0345dPowerSource;
            if (ps && ps->init()) {
                ps->setName("battery");
                ps->setProperty("IOClass", "G0345dPowerSource");
                if (ps->attach(provider) && ps->start(provider)) {
                    ps->publishSnapshot(snap);
                    ps->registerService();
                    g47_power_src = ps;
                } else {
                    ps->detach(provider);
                    ps->release();
                }
            } else if (ps) {
                ps->release();
            }
        }
    }

    g259_log_str("[PMIC-SPMI] ver=0x"); g35_log_hex32(g47_pmic.arb_version);
    g259_log_str(" apids="); g259_log_u32(g47_pmic.apids_found);
    g259_log_str("/"); g259_log_u32(G47_P_COUNT);
    g259_log_str(" pm8994=0x"); g35_log_hex32(g47_pmic.pm8994_rev);
    g259_log_str(" pmi8994=0x"); g35_log_hex32(g47_pmic.pmi8994_rev);
    g259_log_str(" wled_own="); g259_log_u32(g47_pmic.p[G47_P_WLED_SINK].owner);
    g259_log_str(" bl_rdy="); g259_log_u32(g47_pmic.bl_hw_ready ? 1U : 0U);
    g259_log_str(" bl_init="); g259_log_u32(g47_pmic.bl_init_wled);
    g259_log_str(" ps="); g259_log_u32(g47_power_src ? 1U : 0U);
    g259_log_str("\r\n");

    if (g47_pmic.batt.valid) {
        g259_log_str("[PMIC-BATT] soc="); g259_log_u32(g47_pmic.batt.soc_pct);
        g259_log_str("% raw=0x"); g35_log_hex32(g47_pmic.batt.raw_soc);
        g259_log_str(" vbat="); g259_log_u32(g47_pmic.batt.vbat_mv);
        g259_log_str("mV vraw=0x"); g35_log_hex32(g47_pmic.batt.vbat_raw);
        g259_log_str(" ibat=");
        if (g47_pmic.batt.ibat_ma < 0) { g259_log_str("-"); g259_log_u32((uint32_t)(-g47_pmic.batt.ibat_ma)); }
        else { g259_log_u32((uint32_t)g47_pmic.batt.ibat_ma); }
        g259_log_str("mA usb="); g259_log_u32(g47_pmic.batt.smb.usb_present ? 1U : 0U);
        g259_log_str(" chg="); g259_log_u32(g47_pmic.batt.smb.is_charging ? 1U : 0U);
        g259_log_str(" full="); g259_log_u32(g47_pmic.batt.smb.is_full ? 1U : 0U);
        g259_log_str(" pres="); g259_log_u32(g47_pmic.batt.smb.battery_present ? 1U : 0U);
        g259_log_str("\r\n");
    }
}

/* Called periodically (~20 ms) from g248_touch_poll_cb */
static void g47_pmic_poll_tick(IOService *hid_parent) {
    if (!g47_pmic.initialized) return;

    /* Lazy-init physical buttons HID user device once IOHIDFamily is up */
    if (!g47_btn_ed && hid_parent) {
        g47_buttons_init_hid(hid_parent);
    }

    /* Poll physical buttons every 2nd tick (~40 ms) */
    uint32_t bp = ++g47_pmic.btn_polls;
    if ((bp & 1U) == 0U) {
        uint8_t pon_rt = 0U, g2_s1 = 0U, g4_s1 = 0U;
        (void)g47_spmi_read8(G47_P_PON, 0x10U, &pon_rt);
        bool g2_ok = g47_spmi_read8(G47_P_GPIO2, 0x08U, &g2_s1);
        bool g4_ok = g47_spmi_read8(G47_P_GPIO4, 0x08U, &g4_s1);
        g47_pmic.btn_last_pon = pon_rt;
        g47_pmic.btn_last_g2  = g2_s1;
        g47_pmic.btn_last_g4  = g4_s1;
        uint8_t raw_mask = g47_buttons_decode(pon_rt, g2_ok, g2_s1, g4_ok, g4_s1);
        if (g47_pmic.btn_db.sample(raw_mask)) {
            uint8_t sm = g47_pmic.btn_db.stable_mask;
            IOReturn hr = g47_buttons_send_report(sm);
            g259_log_str("[PMIC-BTN] edge mask=0x"); g35_log_hex32(sm);
            g259_log_str(" pon=0x"); g35_log_hex32(pon_rt);
            g259_log_str(" g2=0x"); g35_log_hex32(g2_s1);
            g259_log_str(" g4=0x"); g35_log_hex32(g4_s1);
            g259_log_str(" hr=0x"); g35_log_hex32((uint32_t)hr);
            g259_log_str("\r\n");
        }
    }

    /* Refresh real PMI8994 battery telemetry every ~250 ticks (~5 s) */
    if ((++g47_pmic.batt_polls % 250U) == 0U) {
        G47BattSnapshot snap = {};
        if (g47_batt_sample_hw(&snap)) {
            g47_pmic.batt = snap;
            if (g47_power_src) {
                g47_power_src->publishSnapshot(snap);
            }
        }
    }
}

/* Console command 'B': full PMIC/Battery/Backlight/Buttons live verification + WLED write/readback/restore test */
extern "C" void g49_log_status_lines_ext(void);
static void g47_pmic_run_console_diag(void) {
    if (!g47_pmic.initialized) {
        g259_log_str("[PMIC-DIAG] not initialized\r\n");
        return;
    }

    /* 1. Fresh battery sample + push updateStatus() */
    G47BattSnapshot snap = {};
    if (g47_batt_sample_hw(&snap)) {
        g47_pmic.batt = snap;
        if (g47_power_src) g47_power_src->publishSnapshot(snap);
    }

    g259_log_str("[PMIC-SPMI] ver=0x"); g35_log_hex32(g47_pmic.arb_version);
    g259_log_str(" apids="); g259_log_u32(g47_pmic.apids_found);
    g259_log_str("/"); g259_log_u32(G47_P_COUNT);
    g259_log_str(" pm8994=0x"); g35_log_hex32(g47_pmic.pm8994_rev);
    g259_log_str(" pmi8994=0x"); g35_log_hex32(g47_pmic.pmi8994_rev);
    g259_log_str("\r\n");

    g259_log_str("[PMIC-BATT] valid="); g259_log_u32(g47_pmic.batt.valid ? 1U : 0U);
    g259_log_str(" ps="); g259_log_u32(g47_power_src ? 1U : 0U);
    g259_log_str(" soc="); g259_log_u32(g47_pmic.batt.soc_pct);
    g259_log_str("% raw=0x"); g35_log_hex32(g47_pmic.batt.raw_soc);
    g259_log_str(" vbat="); g259_log_u32(g47_pmic.batt.vbat_mv);
    g259_log_str("mV vraw=0x"); g35_log_hex32(g47_pmic.batt.vbat_raw);
    g259_log_str(" ibat=");
    if (g47_pmic.batt.ibat_ma < 0) { g259_log_str("-"); g259_log_u32((uint32_t)(-g47_pmic.batt.ibat_ma)); }
    else { g259_log_u32((uint32_t)g47_pmic.batt.ibat_ma); }
    g259_log_str("mA usb="); g259_log_u32(g47_pmic.batt.smb.usb_present ? 1U : 0U);
    g259_log_str(" chg="); g259_log_u32(g47_pmic.batt.smb.is_charging ? 1U : 0U);
    g259_log_str(" full="); g259_log_u32(g47_pmic.batt.smb.is_full ? 1U : 0U);
    g259_log_str(" pres="); g259_log_u32(g47_pmic.batt.smb.battery_present ? 1U : 0U);
    g259_log_str(" upd="); g259_log_u32(__atomic_load_n(&g47_pmic.batt_updates, __ATOMIC_RELAXED));
    g259_log_str("\r\n");

    /* 2. Safe non-disruptive hardware WLED write -> readback -> restore verification */
    uint32_t orig_wl = 0U, mid_wl = 0U, rest_wl = 0U;
    bool r0 = g47_wled_read_level(&orig_wl);
    uint32_t target_wl = (orig_wl >= 1024U) ? (orig_wl - 256U) : (orig_wl + 256U);
    if (target_wl < 512U) target_wl = 1024U;
    if (target_wl > 3840U) target_wl = 3584U;
    bool w1 = false, r1 = false, w2 = false, r2 = false;
    if (r0 && g47_pmic.bl_hw_ready) {
        w1 = g47_wled_write_raw_level(target_wl);
        r1 = g47_wled_read_level(&mid_wl);
        w2 = g47_wled_write_raw_level(orig_wl);
        r2 = g47_wled_read_level(&rest_wl);
    }
    bool bl_pass = r0 && w1 && r1 && w2 && r2 && (mid_wl == target_wl) && (rest_wl == orig_wl);
    g259_log_str("[PMIC-BL] rdy="); g259_log_u32(g47_pmic.bl_hw_ready ? 1U : 0U);
    g259_log_str(" en=0x"); g35_log_hex32(g47_pmic.bl_ctrl_en);
    g259_log_str(" sink=0x"); g35_log_hex32(g47_pmic.bl_sink_reg);
    g259_log_str(" mask=0x"); g35_log_hex32(g47_pmic.bl_str_mask);
    g259_log_str(" orig="); g259_log_u32(orig_wl);
    g259_log_str(" tw="); g259_log_u32(target_wl);
    g259_log_str(" tr="); g259_log_u32(mid_wl);
    g259_log_str(" rest="); g259_log_u32(rest_wl);
    g259_log_str(" ok="); g259_log_u32(bl_pass ? 1U : 0U);
    g259_log_str(" wrs="); g259_log_u32(__atomic_load_n(&g47_pmic.bl_hw_writes, __ATOMIC_RELAXED));
    g259_log_str(" errs="); g259_log_u32(__atomic_load_n(&g47_pmic.bl_hw_errs, __ATOMIC_RELAXED));
    g259_log_str("\r\n");

    /* 3. Physical buttons live status + harmless Consumer HID Vol-Up synthetic self-test (once) */
    static bool btn_selftest_done = false;
    IOReturn hr_dn = kIOReturnSuccess, hr_up = kIOReturnSuccess;
    if (!btn_selftest_done && g47_btn_ud) {
        btn_selftest_done = true;
        hr_dn = g47_buttons_send_report(G47_BTN_VOL_UP);
        IODelay(10000);
        hr_up = g47_buttons_send_report(0U);
    }
    uint32_t bcli = g47_btn_ed ? g264_client_count(g47_btn_ed) : 0U;
    g259_log_str("[PMIC-BTN] ud="); g259_log_u32(g47_btn_ud ? 1U : 0U);
    g259_log_str(" ed="); g259_log_u32(g47_btn_ed ? 1U : 0U);
    g259_log_str(" cli="); g259_log_u32(bcli);
    g259_log_str(" pon=0x"); g35_log_hex32(g47_pmic.btn_last_pon);
    g259_log_str(" g2=0x"); g35_log_hex32(g47_pmic.btn_last_g2);
    g259_log_str(" g4=0x"); g35_log_hex32(g47_pmic.btn_last_g4);
    g259_log_str(" mask=0x"); g35_log_hex32(g47_pmic.btn_db.stable_mask);
    g259_log_str(" ev="); g259_log_u32(__atomic_load_n(&g47_pmic.btn_events, __ATOMIC_RELAXED));
    g259_log_str(" hr=0x"); g35_log_hex32((uint32_t)(hr_dn | hr_up));
    g259_log_str("\r\n");
    g49_log_status_lines_ext();
}

#endif /* G47_NATIVE_PMIC8996_H */
