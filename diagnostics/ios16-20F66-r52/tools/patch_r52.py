#!/usr/bin/env python3
"""Idempotent Stage R52 patcher: MSM8996 v3.1 4-core Kryo uniform SMP (MAX_CPUS=4)."""
import argparse
from pathlib import Path
import re

XNU = None
BOARD_PY = None


def replace_once(path: Path, old: str, new: str, marker: str):
    text = path.read_text(encoding="utf-8")
    if marker in text:
        print(f"SKIP (already patched): {path.name} [{marker}]")
        return
    cnt = text.count(old)
    assert cnt == 1, f"{path}: expected 1 match for marker={marker!r}, got {cnt}"
    path.write_text(text.replace(old, new, 1), encoding="utf-8")
    print(f"PATCHED: {path.name} [{marker}]")


def patch_board_config():
    p = XNU / "pexpert/pexpert/arm64/board_config.h"
    replace_once(
        p,
        "#define MAX_CPUS                       1 /* Stage 1: boot CPU only */",
        "#define MAX_CPUS                       4 /* R52: MSM8996 v3.1 4-core Kryo uniform SMP */",
        "R52: MSM8996 v3.1 4-core Kryo uniform SMP",
    )
    txt = p.read_text(encoding="utf-8")
    # Safety check: verify HAS_CLUSTER is NOT defined under MSM8996
    m = re.search(r"#ifdef ARM64_BOARD_CONFIG_MSM8996(.*?)#endif", txt, re.S)
    assert m, "Missing ARM64_BOARD_CONFIG_MSM8996 block"
    blk = m.group(1)
    assert "HAS_CLUSTER" not in blk, "FATAL: HAS_CLUSTER must NOT be defined on MSM8996!"
    assert "MAX_CPU_CLUSTERS               1" in blk, "Expected MAX_CPU_CLUSTERS=1"


def patch_msm8996_h():
    p = XNU / "pexpert/pexpert/arm64/MSM8996.h"
    replace_once(
        p,
        "#define GICR_ISENABLER0                           0x10100",
        "#define GICR_ISENABLER0                           0x10100\n"
        "#define GICR_ICENABLER0                           0x10180\n"
        "#define GICR_ICPENDR0                             0x10280\n"
        "#define GICR_IGRPMODR0                            0x10D00",
        "GICR_IGRPMODR0",
    )


def patch_start_s():
    p = XNU / "osfmk/arm64/start.s"
    replace_once(
        p,
        "#if HAS_CLUSTER\n\tand\t\tx0, x15, #0xFFFF",
        "#if HAS_CLUSTER || defined(MSM8996)\n\tand\t\tx0, x15, #0xFFFF",
        "#if HAS_CLUSTER || defined(MSM8996)",
    )
    # Safety check: CPU_OVRD block stays guarded strictly by #if HAS_CLUSTER
    txt = p.read_text(encoding="utf-8")
    assert "#if HAS_CLUSTER\n\t// Unmask external IRQs" in txt, "CPU_OVRD guard changed unexpectedly!"


def patch_pe_identify_machine():
    p = XNU / "pexpert/arm/pe_identify_machine.c"
    text = p.read_text(encoding="utf-8")
    if "g52_pe_init_boot_done" in text:
        print(f"SKIP (already patched): {p.name} [g52_pe_init_boot_done]")
        return

    old1 = """PE_init_cpu(void)
{
\tg0345d_trace("V32 PE_init_cpu body");
\tif (bootarg_stop_clocks) {
\t\tg0345d_trace("V32 stop clocks enter");
\t\tpe_run_debug_command(enable_stop_clocks);
\t\tg0345d_trace("V32 stop clocks returned");
\t}

\tg0345d_trace("V32 pe_init_fiq call enter");
\tpe_init_fiq();
\tg0345d_trace("V32 pe_init_fiq call returned");
}"""

    new1 = """static volatile uint32_t g52_pe_init_boot_done = 0;

void
PE_init_cpu(void)
{
\tconst int g52_is_boot = (__atomic_exchange_n(&g52_pe_init_boot_done, 1U, __ATOMIC_ACQ_REL) == 0U);
\tif (g52_is_boot) { g0345d_trace("V32 PE_init_cpu body"); }
\tif (bootarg_stop_clocks) {
\t\tif (g52_is_boot) { g0345d_trace("V32 stop clocks enter"); }
\t\tpe_run_debug_command(enable_stop_clocks);
\t\tif (g52_is_boot) { g0345d_trace("V32 stop clocks returned"); }
\t}

\tif (g52_is_boot) { g0345d_trace("V32 pe_init_fiq call enter"); }
\tpe_init_fiq();
\tif (g52_is_boot) { g0345d_trace("V32 pe_init_fiq call returned"); }
}"""

    old1_sig = "void\n" + old1
    assert text.count(old1_sig) == 1, "pe_identify_machine.c DEV PE_init_cpu mismatch"
    text = text.replace(old1_sig, new1, 1)

    old2 = """void
PE_init_cpu(void)
{
\tg0345d_trace("V32 PE_init_cpu body");
\tg0345d_trace("V32 pe_init_fiq call enter");
\tpe_init_fiq();
\tg0345d_trace("V32 pe_init_fiq call returned");
}"""

    new2 = """static volatile uint32_t g52_pe_init_boot_done = 0;

void
PE_init_cpu(void)
{
\tconst int g52_is_boot = (__atomic_exchange_n(&g52_pe_init_boot_done, 1U, __ATOMIC_ACQ_REL) == 0U);
\tif (g52_is_boot) { g0345d_trace("V32 PE_init_cpu body"); }
\tif (g52_is_boot) { g0345d_trace("V32 pe_init_fiq call enter"); }
\tpe_init_fiq();
\tif (g52_is_boot) { g0345d_trace("V32 pe_init_fiq call returned"); }
}"""
    assert text.count(old2) == 1, "pe_identify_machine.c non-DEV PE_init_cpu mismatch"
    text = text.replace(old2, new2, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_pe_init_boot_done]")


def patch_pe_fiq():
    p = XNU / "pexpert/arm/pe_fiq.c"
    text = p.read_text(encoding="utf-8")
    if "pe_init_fiq_secondary" in text:
        print(f"SKIP (already patched): {p.name} [pe_init_fiq_secondary]")
        return

    # 1. Atomic CAS on g181_wdt_last_cnt inside g181_wdt_pet()
    old_wdt = """\t/* Pet at most once every 2 seconds (well inside 28s bark / 30s bite). */
\tif ((now - g181_wdt_last_cnt) < freq * 2ULL) {
\t\treturn;
\t}
\tg181_wdt_last_cnt = now;
\t*(volatile uint32_t *)(va + 0x04) = 1U;"""

    new_wdt = """\t/* Pet at most once every 2 seconds (well inside 28s bark / 30s bite). */
\tuint64_t last = __atomic_load_n(&g181_wdt_last_cnt, __ATOMIC_ACQUIRE);
\tif ((now - last) < freq * 2ULL) {
\t\treturn;
\t}
\tif (!__atomic_compare_exchange_n(&g181_wdt_last_cnt, &last, now,
\t    false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
\t\treturn;
\t}
\t*(volatile uint32_t *)(va + 0x04) = 1U;"""
    assert text.count(old_wdt) == 1, "pe_fiq.c g181_wdt_pet mismatch"
    text = text.replace(old_wdt, new_wdt, 1)

    # 2. Insert g52_gicr_probe_all() and pe_init_fiq_secondary() right before pe_init_fiq()
    old_entry = """void
pe_init_fiq()
{
\tint error;
\tDTEntry entry;
\tg0345d_trace("V32 pe_init_fiq body");"""

    new_entry = """/* R52: Export GICR_TYPER & GICR_ISENABLER0 across all redistributors for diagnostics */
void
g52_gicr_probe_all(uint64_t out_typer[4], uint32_t out_en[4])
{
\tif (!out_typer || !out_en) {
\t\treturn;
\t}
\tfor (unsigned int i = 0U; i < 4U; i++) {
\t\tout_typer[i] = 0ULL;
\t\tout_en[i] = 0U;
\t}
\tif (!__atomic_load_n(&gicd_base, __ATOMIC_ACQUIRE) || !gicr_base || !gicr_size) {
\t\treturn;
\t}
\tunsigned int idx = 0U;
\tfor (vm_offset_t offset = 0; offset < gicr_size && idx < 4U; offset += GICR_PE_SIZE, idx++) {
\t\tvm_offset_t pe = gicr_base + offset;
\t\tuint64_t typer = _gic_read64(pe + GICR_TYPER);
\t\tout_typer[idx] = typer;
\t\tout_en[idx] = _gic_read32(pe + GICR_ISENABLER0);
\t\tif (typer & GICR_TYPER_LAST) {
\t\t\tbreak;
\t\t}
\t}
}

/* R52: Secondary CPU GICv3 init (ZERO FB writes, ZERO SecureDT, ZERO GICD writes) */
static void
pe_init_fiq_secondary(void)
{
\tvm_offset_t gicr_pe_base = find_gicr_pe_base();

\tgicr_write32(GICR_ICENABLER0, 0xFFFFFFFFU);
\tg0345d_gic_wait(gicr_pe_base, GICR_CTLR_RWP, "R52 sec ICENABLER RWP");
\tgicr_write32(GICR_ICPENDR0, 0xFFFFFFFFU);
\tgicr_write32(GICR_IGROUPR0, 0xFFFFFFFFU);
\tgicr_write32(GICR_IGRPMODR0, 0x00000000U);
\tfor (unsigned int i = 0U; i < 8U; i++) {
\t\tgicr_write32(GICR_IPRIORITYR0 + i * 4U, 0xA0A0A0A0U);
\t}
\t__asm__ volatile("dsb sy" ::: "memory");
\tgicr_write32(GICR_ISENABLER0, (1U << 27) | (1U << 0));
\tg0345d_gic_wait(gicr_pe_base, GICR_CTLR_RWP, "R52 sec ISENABLER RWP");

\tuint64_t icc_sre = __builtin_arm_rsr64("ICC_SRE_EL1");
\t__builtin_arm_wsr64("ICC_SRE_EL1", icc_sre | ICC_SRE_SRE);
\t__builtin_arm_isb(ISB_SY);
\t__builtin_arm_wsr64("ICC_BPR1_EL1", 0);
\t__builtin_arm_isb(ISB_SY);
\t__builtin_arm_wsr64("ICC_PMR_EL1", 0xFF);
\t__builtin_arm_isb(ISB_SY);
\tuint64_t ctlr = __builtin_arm_rsr64("ICC_CTLR_EL1");
\t__builtin_arm_wsr64("ICC_CTLR_EL1", ctlr & ~ICC_CTLR_EOIMODE);
\t__builtin_arm_isb(ISB_SY);
\t__builtin_arm_wsr64("ICC_IGRPEN1_EL1", 1);
\t__builtin_arm_isb(ISB_SY);
}

void
pe_init_fiq()
{
\t/* R52: Fast path for secondary CPUs once boot core published GICD/GICR */
\tif (__atomic_load_n(&gicd_base, __ATOMIC_ACQUIRE) != 0) {
\t\tpe_init_fiq_secondary();
\t\treturn;
\t}
\tint error;
\tDTEntry entry;
\tg0345d_trace("V32 pe_init_fiq body");"""
    assert text.count(old_entry) == 1, "pe_fiq.c pe_init_fiq entry mismatch"
    text = text.replace(old_entry, new_entry, 1)

    # 3. Release-publish gicd_base ONLY AFTER gicr_base and gicr_size are ready
    old_map = """\t\t// Find GICD base address
\t\tg0345d_trace("V32 GICD map enter");
\t\tgicd_base = ml_io_map(soc_base_phys + gicd_base_prop, gicd_size_prop);
\t\tg0345d_trace("V32 GICD map returned");

\t\tif (!gicd_base) {
\t\t\tpanic("%s: cannot map GICD region", __func__);
\t\t}

\t\t// Find GICR base address
\t\tg0345d_trace("V32 GICR map enter");
\t\tgicr_base = ml_io_map(soc_base_phys + gicr_base_prop, gicr_size_prop);
\t\tg0345d_trace("V32 GICR map returned");

\t\tif (!gicr_base) {
\t\t\tpanic("%s: cannot map GICR region", __func__);
\t\t}

\t\tgicr_size = gicr_size_prop;"""

    new_map = """\t\t// Find GICD base address (defer publishing gicd_base until gicr_base/gicr_size are set)
\t\tg0345d_trace("V32 GICD map enter");
\t\tvm_offset_t gicd_va = ml_io_map(soc_base_phys + gicd_base_prop, gicd_size_prop);
\t\tg0345d_trace("V32 GICD map returned");

\t\tif (!gicd_va) {
\t\t\tpanic("%s: cannot map GICD region", __func__);
\t\t}

\t\t// Find GICR base address
\t\tg0345d_trace("V32 GICR map enter");
\t\tgicr_base = ml_io_map(soc_base_phys + gicr_base_prop, gicr_size_prop);
\t\tg0345d_trace("V32 GICR map returned");

\t\tif (!gicr_base) {
\t\t\tpanic("%s: cannot map GICR region", __func__);
\t\t}

\t\tgicr_size = gicr_size_prop;
\t\t__atomic_store_n(&gicd_base, gicd_va, __ATOMIC_RELEASE);"""
    assert text.count(old_map) == 1, "pe_fiq.c map publish mismatch"
    text = text.replace(old_map, new_map, 1)

    # 4. Enable both PPI 27 AND SGI 0 on boot CPU (clear enable/pending, Group1 NS, uniform 0xA0 priority)
    old_grp = """\tgicr_write32(GICR_IGROUPR0, 0xFFFFFFFFU);
\t__asm__ volatile("dsb sy" ::: "memory");"""
    new_grp = """\tgicr_write32(GICR_ICENABLER0, 0xFFFFFFFFU);
\tg0345d_gic_wait(gicr_pe_base, GICR_CTLR_RWP, "R52 boot ICENABLER RWP");
\tgicr_write32(GICR_ICPENDR0, 0xFFFFFFFFU);
\tgicr_write32(GICR_IGROUPR0, 0xFFFFFFFFU);
\tgicr_write32(GICR_IGRPMODR0, 0x00000000U);
\t__asm__ volatile("dsb sy" ::: "memory");"""
    assert text.count(old_grp) == 1, "pe_fiq.c GICR_IGROUPR0 mismatch"
    text = text.replace(old_grp, new_grp, 1)

    old_en = """\tuint32_t priority = gicr_read32(GICR_IPRIORITYR0 + 24U);
\tpriority = (priority & 0x00FFFFFFU) | 0xA0000000U;
\tgicr_write32(GICR_IPRIORITYR0 + 24U, priority);
\t__asm__ volatile("dsb sy" ::: "memory");
\tg0345d_gic_value("PRIORITY27", gicr_read32(GICR_IPRIORITYR0 + 24U), 6);
\tg0345d_trace("V35 PPI27 enable enter");
\tgicr_write32(GICR_ISENABLER0, 1U << 27);
\tg0345d_gic_wait(gicr_pe_base, GICR_CTLR_RWP, "V35 GICR RWP timeout");
\tuint32_t enabled = gicr_read32(GICR_ISENABLER0);
\tg0345d_gic_value("ISENABLER", enabled, 7);
\tif (!(enabled & (1U << 27))) {
\t\tg0345d_trace("V35 PPI27 enable failed");
\t\tpanic("G0345D: PPI27 did not enable");
\t}"""

    new_en = """\tfor (unsigned int i = 0U; i < 8U; i++) {
\t\tgicr_write32(GICR_IPRIORITYR0 + i * 4U, 0xA0A0A0A0U);
\t}
\t__asm__ volatile("dsb sy" ::: "memory");
\tg0345d_gic_value("PRIORITY27", gicr_read32(GICR_IPRIORITYR0 + 24U), 6);
\tg0345d_trace("V35 PPI27+SGI0 enable enter");
\tgicr_write32(GICR_ISENABLER0, (1U << 27) | (1U << 0));
\tg0345d_gic_wait(gicr_pe_base, GICR_CTLR_RWP, "V35 GICR RWP timeout");
\tuint32_t enabled = gicr_read32(GICR_ISENABLER0);
\tg0345d_gic_value("ISENABLER", enabled, 7);
\tif ((enabled & ((1U << 27) | (1U << 0))) != ((1U << 27) | (1U << 0))) {
\t\tg0345d_trace("V35 PPI27+SGI0 enable failed");
\t\tpanic("G0345D: PPI27/SGI0 did not enable");
\t}"""
    assert text.count(old_en) == 1, "pe_fiq.c PPI27 enable mismatch"
    text = text.replace(old_en, new_en, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [pe_init_fiq_secondary + SGI0 + atomic WDT + g52_gicr_probe_all]")


def patch_sleh_c():
    p = XNU / "osfmk/arm64/sleh.c"
    text = p.read_text(encoding="utf-8")
    if "g52_irq_sgi_cnt" in text:
        if "extern void cpu_signal_handler(void);" not in text:
            old_decl = "volatile uint64_t g52_irq_timer_cnt[4] = {0};"
            assert text.count(old_decl) == 1, "sleh.c g52_irq_timer_cnt decl mismatch"
            text = text.replace(old_decl, "extern void cpu_signal_handler(void);\n" + old_decl, 1)
            p.write_text(text, encoding="utf-8")
            print(f"PATCHED: {p.name} [extern cpu_signal_handler]")
        else:
            print(f"SKIP (already patched): {p.name} [g52_irq_sgi_cnt]")
        return

    old_hdr = "static uint32_t g0345d_root_irq_claimed;\nvoid\nsleh_irq(arm_saved_state_t *state)"
    new_hdr = (
        "static uint32_t g0345d_root_irq_claimed;\n"
        "extern void cpu_signal_handler(void);\n"
        "volatile uint64_t g52_irq_timer_cnt[4] = {0};\n"
        "volatile uint64_t g52_irq_sgi_cnt[4] = {0};\n"
        "void\nsleh_irq(arm_saved_state_t *state)"
    )
    assert text.count(old_hdr) == 1, "sleh.c header mismatch"
    text = text.replace(old_hdr, new_hdr, 1)

    old_body = """\tstatic unsigned int first_irq, first_timer;
\tif (!first_irq && !g0345d_progress_active()) {
\t\tfirst_irq = 1;
\t\tg0345d_gic_value("FIRST IAR1", iar, 26);
\t\tg0345d_trace("V35 first Group1 IRQ");
\t}
\tconst boolean_t root_timer = g0345d_root_sleep_event != 0 && intid == 27U;
\tunsigned int type = (intid == 27U) ? DBG_INTR_TYPE_TIMER : DBG_INTR_TYPE_OTHER;
\tsleh_interrupt_handler_prologue(state, type);/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(3U); }/*V85_END*/
\tif (intid == 27U) {
\t\tcdp->cpu_decrementer = -1;
\t\tINTERRUPT_MASKED_DEBUG_START(rtclock_intr, DBG_INTR_TYPE_TIMER);
\t\tif (root_timer) { g0345d_root_live_event(1U, 0U); }
\t\tif (root_irq) { g0345d_root_irq_stage(0x602U, intid); }
\t\t/*V85_BEGIN*/if (irq_probe) { g0345d_irq_probe_stage(0x10U); } /*V85_END*/rtclock_intr(TRUE);
\t\tif (root_irq) { g0345d_root_irq_stage(0x603U, intid); }/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(0x20U); }/*V85_END*/
\t\tINTERRUPT_MASKED_DEBUG_END();
\t} else if (intid >= 32U && cdp->interrupt_handler != NULL) {"""

    new_body = """\tstatic unsigned int first_irq, first_timer;
\tif (cdp->cpu_number == 0 && !g0345d_progress_active() &&
\t    os_atomic_cmpxchg(&first_irq, 0U, 1U, relaxed)) {
\t\tg0345d_gic_value("FIRST IAR1", iar, 26);
\t\tg0345d_trace("V35 first Group1 IRQ");
\t}
\tconst boolean_t root_timer = g0345d_root_sleep_event != 0 && intid == 27U;
\tunsigned int type = (intid == 27U) ? DBG_INTR_TYPE_TIMER :
\t    ((intid == 0U) ? DBG_INTR_TYPE_IPI : DBG_INTR_TYPE_OTHER);
\tboolean_t eoi_done = FALSE;
\tsleh_interrupt_handler_prologue(state, type);/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(3U); }/*V85_END*/
\tif (intid == 27U) {
\t\t__atomic_add_fetch(&g52_irq_timer_cnt[(uint32_t)cdp->cpu_number & 3U], 1ULL, __ATOMIC_RELAXED);
\t\tcdp->cpu_decrementer = -1;
\t\tINTERRUPT_MASKED_DEBUG_START(rtclock_intr, DBG_INTR_TYPE_TIMER);
\t\tif (root_timer) { g0345d_root_live_event(1U, 0U); }
\t\tif (root_irq) { g0345d_root_irq_stage(0x602U, intid); }
\t\t/*V85_BEGIN*/if (irq_probe) { g0345d_irq_probe_stage(0x10U); } /*V85_END*/rtclock_intr(TRUE);
\t\tif (root_irq) { g0345d_root_irq_stage(0x603U, intid); }/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(0x20U); }/*V85_END*/
\t\tINTERRUPT_MASKED_DEBUG_END();
\t} else if (intid == 0U) {
\t\t__atomic_add_fetch(&g52_irq_sgi_cnt[(uint32_t)cdp->cpu_number & 3U], 1ULL, __ATOMIC_RELAXED);
\t\t/* Edge-triggered SGI 0: EOI BEFORE cpu_signal_handler() so re-sent IPIs are never lost! */
\t\t__asm__ volatile("dsb sy" ::: "memory");
\t\t__builtin_arm_wsr64("ICC_EOIR1_EL1", iar);
\t\t__builtin_arm_isb(ISB_SY);
\t\teoi_done = TRUE;
\t\tINTERRUPT_MASKED_DEBUG_START(cpu_signal_handler, DBG_INTR_TYPE_IPI);
\t\tcpu_signal_handler();
\t\tINTERRUPT_MASKED_DEBUG_END();
\t} else if (intid >= 32U && cdp->interrupt_handler != NULL) {"""
    assert text.count(old_body) == 1, "sleh.c dispatch mismatch"
    text = text.replace(old_body, new_body, 1)

    old_tail = """\t__asm__ volatile("dsb sy" ::: "memory");
\t__builtin_arm_wsr64("ICC_EOIR1_EL1", iar);
\t__builtin_arm_isb(ISB_SY);/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(0x30U); }/*V85_END*/
\tif (root_irq) { g0345d_root_irq_stage(0x604U, intid); }
\tif (intid == 27U && !first_timer && !g0345d_progress_active()) {
\t\tfirst_timer = 1;
\t\tg0345d_gic_value("TIMER EOI DONE", 1, 27);
\t\tg0345d_trace("V35 timer IRQ EOI returned");
\t}
\tif (!os_atomic_load(&g104_fault_claim, acquire) && !os_atomic_load(&g103.panic_claim, acquire)) {
\t\tg181_wdt_pet();
\t}
\tg0345d_progress_irq_done(iar);"""

    new_tail = """\tif (!eoi_done) {
\t\t__asm__ volatile("dsb sy" ::: "memory");
\t\t__builtin_arm_wsr64("ICC_EOIR1_EL1", iar);
\t\t__builtin_arm_isb(ISB_SY);
\t}/*V85_BEGIN*/ if (irq_probe) { g0345d_irq_probe_stage(0x30U); }/*V85_END*/
\tif (root_irq) { g0345d_root_irq_stage(0x604U, intid); }
\tif (intid == 27U && cdp->cpu_number == 0 && !g0345d_progress_active() &&
\t    os_atomic_cmpxchg(&first_timer, 0U, 1U, relaxed)) {
\t\tg0345d_gic_value("TIMER EOI DONE", 1, 27);
\t\tg0345d_trace("V35 timer IRQ EOI returned");
\t}
\tif (cdp->cpu_number == 0) {
\t\tif (!os_atomic_load(&g104_fault_claim, acquire) && !os_atomic_load(&g103.panic_claim, acquire)) {
\t\t\tg181_wdt_pet();
\t\t}
\t\tg0345d_progress_irq_done(iar);
\t}"""
    assert text.count(old_tail) == 1, "sleh.c tail mismatch"
    text = text.replace(old_tail, new_tail, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [SGI0 pre-dispatch EOI + per-core counters + cpu0 guards]")


def patch_startup_c():
    p = XNU / "osfmk/kern/startup.c"
    text = p.read_text(encoding="utf-8")
    if "g52_smp_early_boot_init" in text:
        print(f"SKIP (already patched): {p.name} [g52_smp_early_boot_init]")
        return

    old_ext = "extern void g0345d_boot_step(unsigned int, boolean_t);"
    new_ext = old_ext + "\nextern void g52_smp_early_boot_init(void);"
    assert text.count(old_ext) == 1, "startup.c extern mismatch"
    text = text.replace(old_ext, new_ext, 1)

    old_call = """\tg0345d_boot_step(12U, FALSE);
\tthread_bind(PROCESSOR_NULL);
\tg0345d_boot_step(12U, TRUE);"""
    new_call = """\tg0345d_boot_step(12U, FALSE);
\tthread_bind(PROCESSOR_NULL);
\tg0345d_boot_step(12U, TRUE);

#if defined(MSM8996) && MAX_CPUS > 1
\tg52_smp_early_boot_init();
#endif"""
    assert text.count(old_call) == 1, "startup.c call site mismatch"
    text = text.replace(old_call, new_call, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_smp_early_boot_init]")


def patch_g259():
    p = XNU / "iokit/Kernel/g259_dwc3_serial.h"
    text = p.read_text(encoding="utf-8")
    if "g52_want_smp_diag" in text:
        print(f"SKIP (already patched): {p.name} [g52_want_smp_diag]")
        return

    old_flag = "static volatile uint32_t g51_want_cpufreq_diag = 0;"
    new_flag = old_flag + "\nstatic volatile uint32_t g52_want_smp_diag = 0;"
    assert text.count(old_flag) == 1, "g259 flag mismatch"
    text = text.replace(old_flag, new_flag, 1)

    old_log = """static char g259_log_buf[G259_LOG_SIZE];
static volatile uint32_t g259_log_head = 0;
static volatile uint32_t g259_log_tail = 0;

extern "C" void
g259_usb_log_putc(char c)
{
    uint32_t h = __atomic_fetch_add(&g259_log_head, 1U, __ATOMIC_RELAXED);
    g259_log_buf[h & G259_LOG_MASK] = c;
    /* If ring wraps past tail, advance tail so reader always sees newest 256 KB */
    uint32_t t = __atomic_load_n(&g259_log_tail, __ATOMIC_RELAXED);
    if ((h + 1U - t) >= G259_LOG_SIZE) {
        __atomic_compare_exchange_n(&g259_log_tail, &t, h + 1U - (G259_LOG_SIZE - 1024U),
            true, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    }
}

extern "C" void
g259_usb_log_write(const char *buf, size_t len)
{
    if (!buf || len == 0) return;
    if (len > 2048U) len = 2048U;
    for (size_t i = 0; i < len; i++) {
        g259_usb_log_putc(buf[i]);
    }
}"""

    new_log = """static char g259_log_buf[G259_LOG_SIZE];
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
}"""
    assert text.count(old_log) == 1, "g259 log ring mismatch"
    text = text.replace(old_log, new_log, 1)

    old_cmd = """                    } else if (ch == 'C') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g51_want_cpufreq_diag, 1U, __ATOMIC_RELEASE);"""
    new_cmd = old_cmd + """
                    } else if (ch == 'X') {
                        g35_rx_cmds++;
                        g35_rx_bytes += rlen;
                        __atomic_store_n(&g52_want_smp_diag, 1U, __ATOMIC_RELEASE);"""
    assert text.count(old_cmd) == 1, "g259 RX cmd mismatch"
    text = text.replace(old_cmd, new_cmd, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [IRQ-masked log spinlock + 'X' SMP cmd]")


def patch_g47():
    p = XNU / "iokit/Kernel/g47_native_pmic8996.h"
    text = p.read_text(encoding="utf-8")
    if "g47_lock_irq" in text:
        print(f"SKIP (already patched): {p.name} [g47_lock_irq]")
        return

    old_lock = """static inline void g47_lock(void) {
    while (__atomic_exchange_n(&g47_pmic.lock, 1U, __ATOMIC_ACQUIRE) != 0U) {
        asm volatile("yield" ::: "memory");
    }
}
static inline void g47_unlock(void) {
    __atomic_store_n(&g47_pmic.lock, 0U, __ATOMIC_RELEASE);
}"""

    new_lock = """extern "C" boolean_t ml_set_interrupts_enabled(boolean_t enable);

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
}"""
    assert text.count(old_lock) == 1, "g47 lock mismatch"
    text = text.replace(old_lock, new_lock, 1)

    assert text.count("    g47_lock();\n") == 2, "g47_lock() call count mismatch"
    assert text.count("    g47_unlock();\n") == 2, "g47_unlock() call count mismatch"
    text = text.replace("    g47_lock();\n", "    boolean_t g47_prev_irq = g47_lock_irq();\n")
    text = text.replace("    g47_unlock();\n", "    g47_unlock_irq(g47_prev_irq);\n")

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g47_lock_irq / g47_unlock_irq]")


def patch_g51():
    p = XNU / "iokit/Kernel/g51_native_cpufreq8996.h"
    text = p.read_text(encoding="utf-8")
    if "g51_cpufreq_reverify_after_smp" in text:
        print(f"SKIP (already patched): {p.name} [g51_cpufreq_reverify_after_smp]")
        return

    old_now = """static inline uint64_t g51_now_ms(void) {
    uint64_t t = 0, ns = 0;
    clock_get_uptime(&t);
    absolutetime_to_nanoseconds(t, &ns);
    return ns / 1000000ULL;
}"""
    new_now = old_now + """

static inline uint64_t g51_now_us(void) {
    uint64_t t = 0, ns = 0;
    clock_get_uptime(&t);
    absolutetime_to_nanoseconds(t, &ns);
    return ns / 1000ULL;
}"""
    assert text.count(old_now) == 1, "g51_now_ms mismatch"
    text = text.replace(old_now, new_now, 1)

    old_apply = """static bool g51_apply_opps(G51OppEntry pwr_opp, G51OppEntry cbf_opp, bool also_apc1) {"""
    new_apply = """static bool g51_apply_opps(G51OppEntry pwr_opp, G51OppEntry cbf_opp, bool also_apc1, uint32_t apc1_cap_hz = 0U) {"""
    assert text.count(old_apply) == 1, "g51_apply_opps sig mismatch"
    text = text.replace(old_apply, new_apply, 1)

    old_apc1_sel = """        G51OppEntry perf_opp = g51_select_safe_opp(kG51PerfclOpps,
            sizeof(kG51PerfclOpps)/sizeof(kG51PerfclOpps[0]),
            g51_cpu.speed_bin, eff1, 0U, tmax, 0U);"""
    new_apc1_sel = """        G51OppEntry perf_opp = g51_select_safe_opp(kG51PerfclOpps,
            sizeof(kG51PerfclOpps)/sizeof(kG51PerfclOpps[0]),
            g51_cpu.speed_bin, eff1, 0U, tmax, apc1_cap_hz);"""
    assert text.count(old_apc1_sel) == 1, "g51 apc1_sel mismatch"
    text = text.replace(old_apc1_sel, new_apc1_sel, 1)

    # SMP-aware selftest: scale APC1 alongside APC0+CBF so Gold cores match benchmark
    old_st_lo = "        bool ok_lo = g51_apply_opps(low_p, low_c, false);"
    new_st_lo = "        bool ok_lo = g51_apply_opps(low_p, low_c, true, 652800000U);"
    old_st_hi = "        bool ok_hi = g51_apply_opps(high_p, high_c, false);"
    new_st_hi = "        bool ok_hi = g51_apply_opps(high_p, high_c, true, 0U);"
    assert text.count(old_st_lo) == 1 and text.count(old_st_hi) == 1, "g51 selftest mismatch"
    text = text.replace(old_st_lo, new_st_lo, 1).replace(old_st_hi, new_st_hi, 1)

    # SMP-aware dynamic governor: scale APC1 down on IDLE and back up to Nominal on boost
    old_gov = "        if (g51_apply_opps(gd.pwrcl, gd.cbf, false)) {"
    new_gov = "        uint32_t apc1_cap = (gd.mode == G51_GOV_IDLE) ? 652800000U : 0U;\n        if (g51_apply_opps(gd.pwrcl, gd.cbf, true, apc1_cap)) {"
    assert text.count(old_gov) == 1, "g51 gov tick mismatch"
    text = text.replace(old_gov, new_gov, 1)

    # Add g51_cpufreq_reverify_after_smp() right before #endif
    old_end = "#endif /* G51_NATIVE_CPUFREQ8996_H */"
    new_end = """/* R52: Re-verify/re-boost APC1 (Gold) after PSCI CPU_ON in case TZ reset APC1_MUX */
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

#endif /* G51_NATIVE_CPUFREQ8996_H */"""
    assert text.count(old_end) == 1, "g51 endif mismatch"
    text = text.replace(old_end, new_end, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g51_now_us + SMP APC1 scaling + g51_cpufreq_reverify_after_smp]")


def patch_iostart():
    p = XNU / "iokit/Kernel/IOStartIOKit.cpp"
    text = p.read_text(encoding="utf-8")
    if "g52_native_smp8996.h" in text:
        print(f"SKIP (already patched): {p.name} [g52_native_smp8996.h]")
        return

    old_inc = """#include "g51_native_cpufreq8996.h"
extern "C" void g51_cpufreq_early_boot_init(void) { g51_cpufreq_init(); }"""
    new_inc = old_inc + """
#include "g52_native_smp8996.h"
extern "C" void g52_smp_early_boot_init(void) { g52_smp_early_boot_init_impl(); }"""
    assert text.count(old_inc) == 1, "IOStartIOKit include mismatch"
    text = text.replace(old_inc, new_inc, 1)

    old_diag = """    if (__atomic_exchange_n(&g47_pmic_want_diag, 0U, __ATOMIC_ACQ_REL) != 0U) {
        g47_pmic_run_console_diag();
        g51_cpufreq_log_diag(false);
    }
    if (__atomic_exchange_n(&g51_want_cpufreq_diag, 0U, __ATOMIC_ACQ_REL) != 0U) {
        g51_cpufreq_log_diag(true);
    }"""
    new_diag = """    if (__atomic_exchange_n(&g47_pmic_want_diag, 0U, __ATOMIC_ACQ_REL) != 0U) {
        g47_pmic_run_console_diag();
        g51_cpufreq_log_diag(false);
        g52_smp_log_diag(false);
    }
    if (__atomic_exchange_n(&g51_want_cpufreq_diag, 0U, __ATOMIC_ACQ_REL) != 0U) {
        g51_cpufreq_log_diag(true);
    }
    if (__atomic_exchange_n(&g52_want_smp_diag, 0U, __ATOMIC_ACQ_REL) != 0U) {
        g52_smp_log_diag(true);
    }"""
    assert text.count(old_diag) == 1, "IOStartIOKit diag hook mismatch"
    text = text.replace(old_diag, new_diag, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_native_smp8996.h + 'X' + 'B' hook]")


def patch_board_py():
    text = BOARD_PY.read_text(encoding="utf-8")
    if "SMP-(?:INFO|GICR|CPU[0-3]|XCALL)" in text or "SMP-(?:INFO|GIC0|GICR|CPU[0-3]|XCALL)" in text:
        print(f"SKIP (already patched): {BOARD_PY.name} [SMP trace]")
        return

    old_ev = "m=re.fullmatch('([0-9]+)([DQSTMUBC1234567])',tok)"
    new_ev = "m=re.fullmatch('([0-9]+)([DQSTMUBCX1234567])',tok)"
    assert text.count(old_ev) == 1, "board.py event regex mismatch"
    text = text.replace(old_ev, new_ev, 1)

    old_tr = "CPUFREQ-(?:INFO|APC0|APC1|VREG|THERM|PLAN|SET|GOV)|"
    new_tr = old_tr + "SMP-(?:INFO|GICR|CPU[0-3]|XCALL)|"
    assert text.count(old_tr) == 1, "board.py trace regex mismatch"
    text = text.replace(old_tr, new_tr, 1)

    old_cmd = "('Q','S','T','D','M','U','B','C','F','1','2','3','4','5','6','7')"
    new_cmd = "('Q','S','T','D','M','U','B','C','X','F','1','2','3','4','5','6','7')"
    assert text.count(old_cmd) == 1, "board.py cmd tuple mismatch"
    text = text.replace(old_cmd, new_cmd, 1)

    old_tx = "('Q','S','T','D','M','U','B','C','1','2','3','4','5','6','7')"
    new_tx = "('Q','S','T','D','M','U','B','C','X','1','2','3','4','5','6','7')"
    assert text.count(old_tx) == 1, "board.py tx tuple mismatch"
    text = text.replace(old_tx, new_tx, 1)

    BOARD_PY.write_text(text, encoding="utf-8")
    print(f"PATCHED: {BOARD_PY.name} ['X' cmd + SMP trace regex]")


def patch_pe_fiq_r52b():
    p = XNU / "pexpert/arm/pe_fiq.c"
    text = p.read_text(encoding="utf-8")
    if "g52_spi_ipi_setup" in text:
        print(f"SKIP (already patched): {p.name} [g52_spi_ipi_setup]")
        return

    old_w32 = """static void
_gic_write32(vm_offset_t addr, uint32_t value)
{
\t*((volatile uint32_t *) addr) = value;
}"""
    new_w32 = old_w32 + """

static void
_gic_write64(vm_offset_t addr, uint64_t value)
{
\t*((volatile uint64_t *) addr) = value;
}"""
    assert text.count(old_w32) == 1, "pe_fiq.c _gic_write32 mismatch"
    text = text.replace(old_w32, new_w32, 1)

    old_sec = "/* R52: Secondary CPU GICv3 init (ZERO FB writes, ZERO SecureDT, ZERO GICD writes) */"
    new_helpers = """/* R52b: Bounded non-panicking GICD RWP poll */
static int
g52_gicd_wait_rwp_bounded(void)
{
\t__asm__ volatile("dsb sy" ::: "memory");
\tfor (unsigned int attempt = 0U; attempt < 200000U; attempt++) {
\t\tif ((gicd_read32(GICD_CTLR) & GICD_CTLR_RWP) == 0U) {
\t\t\t__asm__ volatile("dsb sy" ::: "memory");
\t\t\treturn 0;
\t\t}
\t}
\treturn -1;
}

/* R52b: Snapshot cpu0 GICR + GICD registers for boot diagnostics */
void
g52_gic_diag_boot(uint32_t out[8])
{
\tif (!out) {
\t\treturn;
\t}
\tfor (unsigned int i = 0U; i < 8U; i++) {
\t\tout[i] = 0U;
\t}
\tif (!__atomic_load_n(&gicd_base, __ATOMIC_ACQUIRE) || !gicr_base || !gicr_size) {
\t\treturn;
\t}
\tvm_offset_t gicr_pe_base = find_gicr_pe_base();
\tout[0] = gicr_read32(GICR_IGROUPR0);
\tout[1] = gicr_read32(GICR_ISENABLER0);
\tout[2] = gicr_read32(0x10200U); /* GICR_ISPENDR0 */
\tout[3] = gicr_read32(GICR_IGRPMODR0);
\tout[4] = gicr_read32(GICR_WAKER);
\tout[5] = gicd_read32(GICD_CTLR);
\tout[6] = gicd_read32(0x0004U);  /* GICD_TYPER */
\tout[7] = gicr_read32(GICR_IPRIORITYR0);
}

/*
 * R52b: Allocate and configure 4 contiguous NS Group-1 edge-triggered SPIs for IPI
 * (matching UniXNU ArmCpu.cpp workaround for Qualcomm TZ dropping ICC_SGI1R_EL1).
 */
int
g52_spi_ipi_setup(uint32_t num_cpus, const uint32_t phys_ids[4], uint32_t *out_base)
{
\tif (!out_base || !phys_ids || num_cpus == 0U || num_cpus > 4U) {
\t\treturn -1;
\t}
\t*out_base = 0U;
\tif (!__atomic_load_n(&gicd_base, __ATOMIC_ACQUIRE)) {
\t\treturn -1;
\t}
\tuint32_t typer = gicd_read32(0x0004U); /* GICD_TYPER */
\tuint32_t max_lines = 32U * ((typer & 0x1FU) + 1U);
\tuint32_t max_intids = (max_lines > 1020U) ? 1020U : max_lines;
\tif (max_intids < 68U) {
\t\treturn -1;
\t}
\tuint32_t start = ((max_intids - 4U) > 1008U) ? 1008U : ((max_intids - 4U) & ~3U);
\tuint32_t chosen = 0U;

\t/* Pass 1: prefer unused 4-aligned bank where IGROUPR reads back Group-1 NS */
\tfor (uint32_t cand = start; cand >= 64U; cand -= 4U) {
\t\tuint32_t word = (cand / 32U) * 4U;
\t\tuint32_t shift = cand & 31U;
\t\tuint32_t mask4 = 0xFU << shift;
\t\tif ((gicd_read32(0x100U + word) & mask4) != 0U) {
\t\t\tcontinue;
\t\t}
\t\tuint32_t orig_grp = gicd_read32(0x080U + word);
\t\tuint32_t orig_mod = gicd_read32(0xD00U + word);
\t\tgicd_write32(0x080U + word, orig_grp | mask4);
\t\tgicd_write32(0xD00U + word, orig_mod & ~mask4);
\t\t__asm__ volatile("dsb sy" ::: "memory");
\t\tif ((gicd_read32(0x080U + word) & mask4) == mask4) {
\t\t\tchosen = cand;
\t\t\tbreak;
\t\t}
\t\tgicd_write32(0x080U + word, orig_grp);
\t\tgicd_write32(0xD00U + word, orig_mod);
\t\t__asm__ volatile("dsb sy" ::: "memory");
\t}

\t/* Pass 2: DS=0 fallback (IGROUPR may be RAZ/WI to NS; verify via ISENABLER readback) */
\tif (chosen < 64U) {
\t\tfor (uint32_t cand = start; cand >= 64U; cand -= 4U) {
\t\t\tuint32_t word = (cand / 32U) * 4U;
\t\t\tuint32_t shift = cand & 31U;
\t\t\tuint32_t mask4 = 0xFU << shift;
\t\t\tif ((gicd_read32(0x100U + word) & mask4) != 0U) {
\t\t\t\tcontinue;
\t\t\t}
\t\t\tgicd_write32(0x100U + word, mask4);
\t\t\tif (g52_gicd_wait_rwp_bounded() != 0) {
\t\t\t\treturn -1;
\t\t\t}
\t\t\tuint32_t rb = gicd_read32(0x100U + word);
\t\t\tgicd_write32(0x180U + word, mask4);
\t\t\t(void)g52_gicd_wait_rwp_bounded();
\t\t\tif ((rb & mask4) == mask4) {
\t\t\t\tchosen = cand;
\t\t\t\tbreak;
\t\t\t}
\t\t}
\t}
\tif (chosen < 64U) {
\t\treturn -1;
\t}

\tfor (uint32_t c = 0U; c < num_cpus; c++) {
\t\tuint32_t id = chosen + c;
\t\tuint32_t word = (id / 32U) * 4U;
\t\tuint32_t bit = 1U << (id & 31U);

\t\tgicd_write32(0x180U + word, bit); /* GICD_ICENABLER */
\t\tif (g52_gicd_wait_rwp_bounded() != 0) {
\t\t\treturn -1;
\t\t}
\t\tgicd_write32(0x280U + word, bit); /* GICD_ICPENDR */

\t\tuint32_t grp = gicd_read32(0x080U + word);
\t\tgicd_write32(0x080U + word, grp | bit);
\t\tuint32_t mod = gicd_read32(0xD00U + word);
\t\tgicd_write32(0xD00U + word, mod & ~bit);

\t\t/* Edge-triggered: ICFGR[2*k+1:2*k] = 0b10 */
\t\tuint32_t cfg_off = 0xC00U + (id / 16U) * 4U;
\t\tuint32_t cfg_shift = (id & 15U) * 2U;
\t\tuint32_t cfg = gicd_read32(cfg_off);
\t\tcfg = (cfg & ~(3U << cfg_shift)) | (2U << cfg_shift);
\t\tgicd_write32(cfg_off, cfg);

\t\t/* Priority 0x80 via aligned 32-bit RMW */
\t\tuint32_t prio_off = 0x400U + (id & ~3U);
\t\tuint32_t prio_shift = (id & 3U) * 8U;
\t\tuint32_t prio = gicd_read32(prio_off);
\t\tprio = (prio & ~(0xFFU << prio_shift)) | (0x80U << prio_shift);
\t\tgicd_write32(prio_off, prio);

\t\t/* Route SPI directly to target core affinity */
\t\tuint64_t router = (uint64_t)(phys_ids[c] & 0xFF00FFFFFFULL);
\t\t_gic_write64(gicd_base + 0x6000U + (vm_offset_t)id * 8U, router);
\t\t__asm__ volatile("dsb sy" ::: "memory");

\t\tgicd_write32(0x100U + word, bit); /* GICD_ISENABLER */
\t\tif (g52_gicd_wait_rwp_bounded() != 0) {
\t\t\treturn -1;
\t\t}
\t\tif ((gicd_read32(0x100U + word) & bit) == 0U) {
\t\t\treturn -1;
\t\t}
\t}
\t*out_base = chosen;
\treturn 0;
}

void
g52_spi_ipi_send(uint32_t intid)
{
\tif (intid < 32U || intid >= 1020U || !__atomic_load_n(&gicd_base, __ATOMIC_ACQUIRE)) {
\t\treturn;
\t}
\tuint32_t word = (intid / 32U) * 4U;
\tuint32_t bit = 1U << (intid & 31U);
\t__asm__ volatile("dsb ishst" ::: "memory");
\tgicd_write32(0x200U + word, bit); /* GICD_ISPENDR */
\t__asm__ volatile("dsb sy" ::: "memory");
}

""" + old_sec
    assert text.count(old_sec) == 1, "pe_fiq.c pe_init_fiq_secondary comment mismatch"
    text = text.replace(old_sec, new_helpers, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_gic_diag_boot + g52_spi_ipi_setup + g52_spi_ipi_send]")


def patch_sleh_r52b():
    p = XNU / "osfmk/arm64/sleh.c"
    text = p.read_text(encoding="utf-8")
    if "g52_spi_ipi_base" in text:
        print(f"SKIP (already patched): {p.name} [g52_spi_ipi_base]")
        return

    old_cnt = "volatile uint64_t g52_irq_sgi_cnt[4] = {0};"
    new_cnt = old_cnt + "\nvolatile uint32_t g52_spi_ipi_base = 0;"
    assert text.count(old_cnt) == 1, "sleh.c g52_irq_sgi_cnt mismatch"
    text = text.replace(old_cnt, new_cnt, 1)

    old_type = """\tconst boolean_t root_timer = g0345d_root_sleep_event != 0 && intid == 27U;
\tunsigned int type = (intid == 27U) ? DBG_INTR_TYPE_TIMER :
\t    ((intid == 0U) ? DBG_INTR_TYPE_IPI : DBG_INTR_TYPE_OTHER);"""
    new_type = """\tconst boolean_t root_timer = g0345d_root_sleep_event != 0 && intid == 27U;
\tconst uint32_t spi_base = __atomic_load_n(&g52_spi_ipi_base, __ATOMIC_ACQUIRE);
\tconst boolean_t is_ipi = (intid == 0U) ||
\t    (spi_base >= 32U && spi_base <= 1016U && intid >= spi_base && intid < spi_base + 4U);
\tunsigned int type = (intid == 27U) ? DBG_INTR_TYPE_TIMER :
\t    (is_ipi ? DBG_INTR_TYPE_IPI : DBG_INTR_TYPE_OTHER);"""
    assert text.count(old_type) == 1, "sleh.c type mismatch"
    text = text.replace(old_type, new_type, 1)

    old_branch = "\t} else if (intid == 0U) {"
    new_branch = "\t} else if (is_ipi) {"
    assert text.count(old_branch) == 1, "sleh.c ipi branch mismatch"
    text = text.replace(old_branch, new_branch, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_spi_ipi_base + is_ipi]")


def patch_board_py_r52b():
    text = BOARD_PY.read_text(encoding="utf-8")
    changed = False
    if "SMP-(?:INFO|GIC0|GICR|CPU[0-3]|XCALL)" not in text:
        old_tr = "SMP-(?:INFO|GICR|CPU[0-3]|XCALL)"
        assert text.count(old_tr) == 1, "board.py SMP trace regex mismatch"
        text = text.replace(old_tr, "SMP-(?:INFO|GIC0|GICR|CPU[0-3]|XCALL)", 1)
        changed = True
    if "com43_open_retry" not in text:
        old_open = """            rc.until(rc.port_ready,95,'G0345D COM43')
            with rc.serial.Serial('COM43',115200,timeout=0.08,write_timeout=1.5) as sp:"""
        new_open = """            rc.until(rc.port_ready,95,'G0345D COM43')
            sp_handle=None # com43_open_retry
            for _attempt in range(15):
                try:
                    sp_handle=rc.serial.Serial('COM43',115200,timeout=0.08,write_timeout=1.5)
                    break
                except (rc.serial.SerialException,OSError):
                    if _attempt==14:raise
                    time.sleep(0.2)
            with sp_handle as sp:"""
        assert text.count(old_open) == 1, "board.py COM43 open mismatch"
        text = text.replace(old_open, new_open, 1)
        changed = True
    if changed:
        BOARD_PY.write_text(text, encoding="utf-8")
        print(f"PATCHED: {BOARD_PY.name} [GIC0 + com43_open_retry]")
    else:
        print(f"SKIP (already patched): {BOARD_PY.name} [GIC0 + com43_open_retry]")


def patch_machine_routines_r52c():
    p = XNU / "osfmk/arm64/machine_routines.c"
    text = p.read_text(encoding="utf-8")
    if "g52_re_register_boot" in text:
        print(f"SKIP (already patched): {p.name} [g52_re_register_boot]")
        return

    old_cnt = """\tif ((unsigned)OSIncrementAtomic((SInt32*)&reg_cpu_count) >= topology_info.num_cpus) {
\t\treturn KERN_FAILURE;
\t}"""
    new_cnt = """\tboolean_t g52_re_register_boot = FALSE;
#if defined(MSM8996) && MAX_CPUS > 1
\tg52_re_register_boot = (in_processor_info->log_id == (uint32_t)ml_get_boot_cpu_number()) && (BootCpuData.cpu_id != NULL);
#endif
\tif (!g52_re_register_boot && (unsigned)OSIncrementAtomic((SInt32*)&reg_cpu_count) >= topology_info.num_cpus) {
\t\treturn KERN_FAILURE;
\t}"""
    assert text.count(old_cnt) == 1, "machine_routines.c reg_cpu_count mismatch"
    text = text.replace(old_cnt, new_cnt, 1)

    old_kpc = """#if KPC
\tif (kpc_register_cpu(this_cpu_datap) != TRUE) {
\t\tgoto processor_register_error;
\t}
#endif /* KPC */"""
    new_kpc = """#if KPC
\tif (!g52_re_register_boot && kpc_register_cpu(this_cpu_datap) != TRUE) {
\t\tgoto processor_register_error;
\t}
#endif /* KPC */"""
    assert text.count(old_kpc) == 1, "machine_routines.c kpc_register_cpu mismatch"
    text = text.replace(old_kpc, new_kpc, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_re_register_boot]")


def patch_sleh_r52c():
    p = XNU / "osfmk/arm64/sleh.c"
    text = p.read_text(encoding="utf-8")
    if "g52_quiesce_for_reboot" in text:
        print(f"SKIP (already patched): {p.name} [g52_quiesce_for_reboot]")
        return

    old_spi = "volatile uint32_t g52_spi_ipi_base = 0;"
    new_spi = old_spi + (
        "\nvolatile uint32_t g52_quiesce_for_reboot = 0;"
        "\nvolatile uint32_t g52_reboot_owner_cpu = 0xFFFFFFFFU;"
        "\nvolatile uint32_t g52_quiesced_mask = 0;"
    )
    assert text.count(old_spi) == 1, "sleh.c g52_spi_ipi_base mismatch"
    text = text.replace(old_spi, new_spi, 1)

    old_spurious = """\tif (intid >= 1020U && intid <= 1023U) {
/*V87_BEGIN*/\t\tg0345d_irq_window_end(irq_window);/*V87_END*/\t\t/*V85_BEGIN*/if (irq_probe) { g0345d_irq_probe_end(0xf0U); } /*V85_END*/return;
\t}"""
    new_spurious = old_spurious + """
\tif (__atomic_load_n(&g52_quiesce_for_reboot, __ATOMIC_ACQUIRE) != 0U &&
\t    (uint32_t)cdp->cpu_number != __atomic_load_n(&g52_reboot_owner_cpu, __ATOMIC_ACQUIRE)) {
\t\t__asm__ volatile("dsb sy" ::: "memory");
\t\t__builtin_arm_wsr64("ICC_EOIR1_EL1", iar);
\t\t__builtin_arm_wsr64("ICC_IGRPEN1_EL1", 0);
\t\t__builtin_arm_isb(ISB_SY);
\t\t__asm__ volatile("msr daifset, #15" ::: "memory");
\t\t__atomic_fetch_or(&g52_quiesced_mask, 1U << ((uint32_t)cdp->cpu_number & 3U), __ATOMIC_ACQ_REL);
\t\tfor (;;) { __asm__ volatile("wfi"); }
\t}"""
    assert text.count(old_spurious) == 1, "sleh.c spurious guard mismatch"
    text = text.replace(old_spurious, new_spurious, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_quiesce_for_reboot]")


def patch_g259_r52c():
    p = XNU / "iokit/Kernel/g259_dwc3_serial.h"
    text = p.read_text(encoding="utf-8")
    if "g52_smp_quiesce_others_for_reboot" in text:
        print(f"SKIP (already patched): {p.name} [g52_smp_quiesce_others_for_reboot]")
        return

    old_decl = 'extern "C" void g282_set_pon_bootloader_mode(void);'
    new_decl = old_decl + """
extern "C" void g52_smp_quiesce_others_for_reboot(void);
extern "C" void g52_psci_system_reset(void);
static volatile uint32_t *g282_pshold_va = nullptr;"""
    assert text.count(old_decl) == 1, "g259 decl mismatch"
    text = text.replace(old_decl, new_decl, 1)

    old_f = """                        g282_use_pshold = 1U;
                        g268_reboot_ticks = 120U; /* ~0.5s so USB log flushes */"""
    new_f = """                        if (!g282_pshold_va) {
                            g282_pshold_va = (volatile uint32_t *)ml_io_map(0x004AB000UL, 0x1000UL);
                        }
                        g282_use_pshold = 1U;
                        g268_reboot_ticks = 150U; /* ~0.6s so USB log flushes */"""
    assert text.count(old_f) == 1, "g259 F handler mismatch"
    text = text.replace(old_f, new_f, 1)

    old_exec = """        if (g268_reboot_ticks == 0U) {
            if (g282_use_pshold) {
                volatile uint32_t *pshold = (volatile uint32_t *)ml_io_map(0x004AB000UL, 0x1000UL);
                if (pshold) {
                    *pshold = 0x00000000U;
                    __asm__ volatile("dsb sy" ::: "memory");
                    IODelay(200000);
                }
            }
            uint64_t wva = __atomic_exchange_n(&g181_wdt_va, 0ULL, __ATOMIC_ACQ_REL);
            if (wva) {
                *(volatile uint32_t *)(wva + 0x10) = 0x200U;
                *(volatile uint32_t *)(wva + 0x14) = 0x400U;
                *(volatile uint32_t *)(wva + 0x04) = 1U;
                *(volatile uint32_t *)(wva + 0x08) = 1U;
                __asm__ volatile("dsb sy" ::: "memory");
            }
        }"""

    new_exec = """        if (g268_reboot_ticks == 0U) {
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
        }"""
    assert text.count(old_exec) == 1, "g259 reboot exec mismatch"
    text = text.replace(old_exec, new_exec, 1)

    p.write_text(text, encoding="utf-8")
    print(f"PATCHED: {p.name} [g52_smp_quiesce_others_for_reboot + DWC3 detach + PSCI reset]")


def main():
    global XNU, BOARD_PY
    ap = argparse.ArgumentParser(description='Idempotent R52/R52b/R52c MSM8996 4-core SMP patcher')
    ap.add_argument('--xnu', required=True, help='Path to XNU 8796.121.2 source worktree')
    ap.add_argument('--board', default='', help='Optional path to board.py console script')
    args = ap.parse_args()
    XNU = Path(args.xnu)
    BOARD_PY = Path(args.board) if args.board else None
    patch_board_config()
    patch_msm8996_h()
    patch_start_s()
    patch_pe_identify_machine()
    patch_pe_fiq()
    patch_sleh_c()
    patch_startup_c()
    patch_g259()
    patch_g47()
    patch_g51()
    patch_iostart()
    if BOARD_PY is not None:
        patch_board_py()
    patch_pe_fiq_r52b()
    patch_sleh_r52b()
    if BOARD_PY is not None:
        patch_board_py_r52b()
    patch_machine_routines_r52c()
    patch_sleh_r52c()
    patch_g259_r52c()
    print("ALL R52/R52b/R52c PATCHES APPLIED & VERIFIED IDEMPOTENTLY!")


if __name__ == "__main__":
    main()
