/*
 * Stage R52 — Native MSM8996 v3.1 4-Core SMP Bringup Driver (G0345dCpu : IOCPU)
 *
 * Works natively with G0345D's in-kernel GICv3 (pe_fiq.c + sleh.c Group1 SGI 0 & PPI 27):
 *   1. Probes PSCI_VERSION (smc #0), PSCI_AFFINITY_INFO(0..3), and all 4 GICR frames.
 *   2. Registers cpu0 (Silver 0x0000) via ml_processor_register(), sets ml_set_max_cpus(),
 *      and verifies cpu0 Self-SGI 0 clears SIGPdisabled (fail-closed abort if SGI 0 fails!).
 *   3. Sequentially registers & wakes cpu1 (Silver 0x0001), cpu2 (Gold 0x0100), cpu3 (Gold 0x0101)
 *      via PSCI 0.2/1.0 SMC64 CPU_ON (0xC4000003) -> LowResetVectorBase -> start_cpu -> arm_init_cpu
 *      -> pe_init_fiq_secondary -> slave_main -> G0345dCpu::initCPU (Self-SGI 0) -> processor_up!
 *   4. Calls ml_cpu_init_completed(), re-verifies APC1 clock (1248 MHz) after Gold wakes up,
 *      and runs a live cross-CPU cpu_broadcast_xcall_simple() self-test across all online cores!
 */
#ifndef G52_NATIVE_SMP8996_H
#define G52_NATIVE_SMP8996_H

#include <IOKit/IOCPU.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSSymbol.h>
#include <machine/machine_routines.h>
#include "g52_smp_core.h"

extern "C" {
    extern vm_offset_t ml_static_vtop(vm_offset_t);
    extern char LowResetVectorBase[];
    extern char ResetHandlerData[];
    extern char const_boot_args[];
    extern char sysreg_restore[];
    extern char bootstrap_pagetables[];
    extern uint64_t cpu_ttep;
    extern char CpuDataEntries[];

    extern kern_return_t processor_start(processor_t);
    extern kern_return_t kernel_thread_start(void (*)(void *, wait_result_t), void *, thread_t *);
    extern void thread_deallocate(thread_t);
    extern thread_t current_thread(void);
    extern kern_return_t thread_terminate(thread_t);
    extern bool ml_cpu_signal_is_enabled(void);
    extern void ml_set_max_cpus(unsigned int);
    extern void ml_cpu_init_completed(void);
    extern int cpu_number(void);

    /* Exported from pexpert/arm/pe_fiq.c and osfmk/arm64/sleh.c */
    extern void g52_gicr_probe_all(uint64_t out_typer[4], uint32_t out_en[4]);
    extern void g52_gic_diag_boot(uint32_t out[8]);
    extern int  g52_spi_ipi_setup(uint32_t num_cpus, const uint32_t phys_ids[4], uint32_t *out_base);
    extern void g52_spi_ipi_send(uint32_t intid);
    extern volatile uint32_t g52_spi_ipi_base;
    extern volatile uint32_t g52_quiesce_for_reboot;
    extern volatile uint32_t g52_reboot_owner_cpu;
    extern volatile uint32_t g52_quiesced_mask;
    extern volatile uint64_t g52_irq_timer_cnt[4];
    extern volatile uint64_t g52_irq_sgi_cnt[4];
    extern boolean_t ml_set_interrupts_enabled(boolean_t enable);
}

struct G52PerCpuDiag {
    uint32_t phys_id;
    uint32_t seen_mpidr;
    uint32_t midr_el1;
    uint32_t ctr_el0;
    volatile uint32_t step;
    volatile int32_t  psci_rc;
    volatile int32_t  aff_info_before;
    volatile int32_t  aff_info_after;
    volatile uint64_t sgi_sent;
};

struct G52SmpState {
    volatile uint32_t initialized;
    volatile uint32_t num_cpus_dt;
    volatile uint32_t online_count;
    volatile uint32_t self_ipi_boot_ok;
    volatile uint32_t ipi_mode;
    volatile uint32_t spi_ipi_base;
    volatile int32_t  psci_version;
    volatile int32_t  psci_cpu_on_feat;
    uint32_t          gic0[8];
    uint64_t          gicr_typer[G52_MAX_CPUS];
    uint32_t          gicr_isenabler[G52_MAX_CPUS];
    volatile uint32_t xcall_mask;
    volatile uint32_t xcall_cnt;
    volatile uint32_t xcall_us;
    volatile uint32_t xcall_mpidr[G52_MAX_CPUS];
    volatile uint32_t xcall_midr[G52_MAX_CPUS];
    G52PerCpuDiag     cpu[G52_MAX_CPUS];
};

static G52SmpState g52_smp = {};

static inline int64_t g52_psci_smc(uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2) {
    register uint64_t x0 __asm__("x0") = fn;
    register uint64_t x1 __asm__("x1") = a0;
    register uint64_t x2 __asm__("x2") = a1;
    register uint64_t x3 __asm__("x3") = a2;
    __asm__ volatile(
        "smc #0"
        : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
        :
        : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
          "x12", "x13", "x14", "x15", "x16", "x17", "memory"
    );
    return (int64_t)x0;
}

/* Flush lines to Point of Coherency so a secondary CPU with MMU/caches off reads exact bytes */
static void g52_clean_poc(const void *start, size_t len) {
    uint64_t ctr = 0;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uintptr_t line = (uintptr_t)4U << ((ctr >> 16) & 0xFU);
    if (line < 16U || line > 256U) line = 64U;
    uintptr_t addr = (uintptr_t)start & ~(line - 1U);
    uintptr_t end  = (uintptr_t)start + len;
    for (; addr < end; addr += line) {
        __asm__ volatile("dc civac, %0" :: "r"(addr) : "memory");
    }
    __asm__ volatile("dsb sy; isb" ::: "memory");
}

class G0345dCpu : public IOCPU {
    OSDeclareDefaultStructors(G0345dCpu)
public:
    uint32_t logicalId = 0;
    uint32_t physId    = 0;
    bool     isSecondary = false;
    const OSSymbol *cpuNameSym = nullptr;

    virtual bool initWithIds(uint32_t log_id, uint32_t phys_id, bool sec);
    void assignMachProcessor(processor_t p) { machProcessor = p; }
    virtual void initCPU(bool boot) override;
    virtual void quiesceCPU(void) override;
    virtual void haltCPU(void) override;
    virtual kern_return_t startCPU(vm_offset_t start_paddr, vm_offset_t arg_paddr) override;
    virtual void signalCPU(IOCPU *target) override;
    virtual void signalCPUDeferred(IOCPU *target) override;
    virtual void signalCPUCancel(IOCPU *target) override;
    virtual void enableCPUTimeBase(bool enabled) override;
    virtual const OSSymbol *getCPUName(void) override;
};

OSDefineMetaClassAndStructors(G0345dCpu, IOCPU)

static G0345dCpu *g52_cpu_objs[G52_MAX_CPUS] = {};

bool G0345dCpu::initWithIds(uint32_t log_id, uint32_t phys_id, bool sec) {
    if (!IOCPU::init((OSDictionary *)nullptr)) return false;
    logicalId   = log_id;
    physId      = phys_id;
    isSecondary = sec;
    cpuNameSym  = OSSymbol::withCStringNoCopy(sec ? "MSM8996 Kryo Secondary" : "MSM8996 Kryo Boot");
    setCPUNumber(log_id);
    setCPUState(sec ? kIOCPUStateUninitalized : kIOCPUStateRunning);
    return true;
}

const OSSymbol *G0345dCpu::getCPUName(void) {
    return cpuNameSym;
}

void G0345dCpu::enableCPUTimeBase(bool enabled) {
    uint64_t v = enabled ? 1ULL : 2ULL;
    __asm__ volatile("msr cntv_ctl_el0, %0; isb" :: "r"(v) : "memory");
}

void G0345dCpu::quiesceCPU(void) {
    enableCPUTimeBase(false);
    __asm__ volatile("msr icc_igrpen1_el1, xzr; dsb sy; isb" ::: "memory");
}

void G0345dCpu::haltCPU(void) {
    quiesceCPU();
    setCPUState(kIOCPUStateStopped);
    __asm__ volatile("msr daifset, #15" ::: "memory");
    for (;;) { __asm__ volatile("wfi"); }
}

void G0345dCpu::signalCPU(IOCPU *target) {
    G0345dCpu *peer = OSDynamicCast(G0345dCpu, target);
    if (!peer) return;
    uint32_t me = logicalId & 3U;
    if (__atomic_load_n(&g52_smp.ipi_mode, __ATOMIC_ACQUIRE) == G52_IPI_MODE_SPI) {
        uint32_t base = __atomic_load_n(&g52_smp.spi_ipi_base, __ATOMIC_ACQUIRE);
        if (base >= 32U && base <= 1016U) {
            __atomic_add_fetch(&g52_smp.cpu[me].sgi_sent, 1ULL, __ATOMIC_RELAXED);
            g52_spi_ipi_send(base + (peer->logicalId & 3U));
        }
        return;
    }
    uint64_t sgi = 0;
    if (!g52_gicv3_sgi1r_encode((uint64_t)peer->physId, 0U, 0, &sgi)) {
        return;
    }
    __atomic_add_fetch(&g52_smp.cpu[me].sgi_sent, 1ULL, __ATOMIC_RELAXED);
    __asm__ volatile("dsb ishst; msr icc_sgi1r_el1, %0; isb" :: "r"(sgi) : "memory");
}

void G0345dCpu::signalCPUDeferred(IOCPU *target) {
    signalCPU(target);
}

void G0345dCpu::signalCPUCancel(IOCPU * /*target*/) {
    /* Standard GICv3 has no hardware SGI cancel; harmless no-op */
}

kern_return_t G0345dCpu::startCPU(vm_offset_t /*start_paddr*/, vm_offset_t /*arg_paddr*/) {
    if (!isSecondary || logicalId >= G52_MAX_CPUS) {
        return KERN_NOT_SUPPORTED;
    }
    /* Ensure waking core (MMU/caches OFF!) reads fresh reset code, page tables & cpu_data */
    uint64_t entry = (uint64_t)ml_static_vtop((vm_offset_t)LowResetVectorBase);
    g52_clean_poc(LowResetVectorBase, 0x10000U);
    g52_clean_poc(ResetHandlerData, 0x1000U);
    g52_clean_poc(const_boot_args, 0x1000U);
    g52_clean_poc(sysreg_restore, 0x1000U);
    g52_clean_poc(&cpu_ttep, sizeof(cpu_ttep));
    struct G52CpuDataEntry {
        uint64_t paddr;
        void    *vaddr;
    };
    g52_clean_poc(CpuDataEntries, 0x1000U);
    void *target_cdp = ((const G52CpuDataEntry *)CpuDataEntries)[logicalId].vaddr;
    if (target_cdp) {
        g52_clean_poc(target_cdp, 0x4000U);
    }
    g52_clean_poc(bootstrap_pagetables, 34U * 4096U);

    __atomic_store_n(&g52_smp.cpu[logicalId].step, G52_STEP_PSCI_ISSUED, __ATOMIC_RELEASE);
    int64_t rc = g52_psci_smc(G52_PSCI_CPU_ON_64, (uint64_t)physId & 0xFF00FFFFFFULL, entry, 0ULL);
    __atomic_store_n(&g52_smp.cpu[logicalId].psci_rc, (int32_t)rc, __ATOMIC_RELEASE);
    return (rc == G52_PSCI_SUCCESS) ? KERN_SUCCESS : KERN_FAILURE;
}

void G0345dCpu::initCPU(bool /*boot*/) {
    uint64_t mpidr = 0, midr = 0, ctr = 0;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    __asm__ volatile("mrs %0, midr_el1"  : "=r"(midr));
    __asm__ volatile("mrs %0, ctr_el0"   : "=r"(ctr));
    uint32_t id = logicalId & 3U;
    g52_smp.cpu[id].seen_mpidr = (uint32_t)mpidr;
    g52_smp.cpu[id].midr_el1   = (uint32_t)midr;
    g52_smp.cpu[id].ctr_el0    = (uint32_t)ctr;
    __atomic_store_n(&g52_smp.cpu[id].step, G52_STEP_INITCPU_ENTERED, __ATOMIC_RELEASE);

    /* Ensure virtual timer is active and state is Running */
    enableCPUTimeBase(true);
    setCPUState(kIOCPUStateRunning);

    /* Self-SGI 0 clears XNU's initial SIGPdisabled flag once IRQs unmask on this core! */
    signalCPU(this);
    __atomic_store_n(&g52_smp.cpu[id].step, G52_STEP_SELF_IPI_SENT, __ATOMIC_RELEASE);
    if (isSecondary) {
        __atomic_add_fetch(&g52_smp.online_count, 1U, __ATOMIC_ACQ_REL);
    }
}

/* Helper thread wrapper so processor_start() can never permanently wedge cpu0 if a core stalls.
 * Note: R52c promotes step -> G52_STEP_ONLINE ONLY in the boot loop after observing
 * step >= G52_STEP_SELF_IPI_SENT && g52_irq_sgi_cnt[i] > 0 (since processor_start() returns
 * immediately without WAIT_FOR_START). */
static void g52_start_cpu_worker(void *arg, wait_result_t /*wr*/) {
    G0345dCpu *cpu = static_cast<G0345dCpu *>(arg);
    if (cpu && cpu->getMachProcessor() != PROCESSOR_NULL) {
        (void)processor_start(cpu->getMachProcessor());
    }
    thread_terminate(current_thread());
}

/* R52c: Quiesce all other online Kryo cores into WFI before DWC3 detach & PS_HOLD reset */
extern "C" void g52_smp_quiesce_others_for_reboot(void) {
    (void)ml_set_interrupts_enabled(FALSE);
    if (!g52_smp.initialized) {
        return;
    }
    uint32_t me = (uint32_t)cpu_number() & 3U;
    __atomic_store_n(&g52_reboot_owner_cpu, me, __ATOMIC_RELEASE);
    __atomic_store_n(&g52_quiesce_for_reboot, 1U, __ATOMIC_RELEASE);

    uint32_t expect = 0U;
    for (uint32_t i = 0U; i < G52_MAX_CPUS; ++i) {
        if (i != me && __atomic_load_n(&g52_smp.cpu[i].step, __ATOMIC_ACQUIRE) >= G52_STEP_INITCPU_ENTERED) {
            expect |= (1U << i);
        }
    }
    if (expect == 0U || !g52_cpu_objs[me]) {
        return;
    }
    for (uint32_t us = 0U; us < 50000U; ++us) {
        if ((us % 10000U) == 0U) {
            for (uint32_t i = 0U; i < G52_MAX_CPUS; ++i) {
                if (((expect & (1U << i)) != 0U) &&
                    ((__atomic_load_n(&g52_quiesced_mask, __ATOMIC_ACQUIRE) & (1U << i)) == 0U) &&
                    g52_cpu_objs[i]) {
                    g52_cpu_objs[me]->signalCPU(g52_cpu_objs[i]);
                }
            }
        }
        if ((__atomic_load_n(&g52_quiesced_mask, __ATOMIC_ACQUIRE) & expect) == expect) {
            break;
        }
        IODelay(1);
    }
}

/* R52c: PSCI SYSTEM_RESET fallback (SMC 0x84000009) */
extern "C" void g52_psci_system_reset(void) {
    (void)g52_psci_smc(0x84000009ULL, 0ULL, 0ULL, 0ULL);
}

static void g52_xcall_probe_cb(void * /*param*/) {
    int c = cpu_number();
    if (c >= 0 && c < (int)G52_MAX_CPUS) {
        uint64_t mpidr = 0, midr = 0;
        __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
        __asm__ volatile("mrs %0, midr_el1"  : "=r"(midr));
        g52_smp.xcall_mpidr[c] = (uint32_t)mpidr;
        g52_smp.xcall_midr[c]  = (uint32_t)midr;
        __atomic_fetch_or(&g52_smp.xcall_mask, (1U << (uint32_t)c), __ATOMIC_ACQ_REL);
    }
}

static void g52_run_xcall_selftest(void) {
    __atomic_store_n(&g52_smp.xcall_mask, 0U, __ATOMIC_RELEASE);
    uint64_t t0 = g51_now_us();
    unsigned int n = cpu_broadcast_xcall_simple(TRUE, g52_xcall_probe_cb, nullptr);
    uint64_t t1 = g51_now_us();
    __atomic_store_n(&g52_smp.xcall_cnt, (uint32_t)n, __ATOMIC_RELEASE);
    __atomic_store_n(&g52_smp.xcall_us, (uint32_t)((t1 >= t0) ? (t1 - t0) : 0ULL), __ATOMIC_RELEASE);
}

static void g52_smp_log_diag(bool run_xcall) {
    if (run_xcall && g52_smp.initialized && g52_smp.self_ipi_boot_ok) {
        g52_run_xcall_selftest();
    }
    g52_gicr_probe_all(g52_smp.gicr_typer, g52_smp.gicr_isenabler);

    g259_log_str("[SMP-INFO] init="); g259_log_u32(g52_smp.initialized);
    g259_log_str(" dt_cpus="); g259_log_u32(g52_smp.num_cpus_dt);
    g259_log_str(" online="); g259_log_u32(__atomic_load_n(&g52_smp.online_count, __ATOMIC_ACQUIRE));
    g259_log_str(" boot_ipi="); g259_log_u32(g52_smp.self_ipi_boot_ok);
    g259_log_str(" ipi_mode="); g259_log_u32(__atomic_load_n(&g52_smp.ipi_mode, __ATOMIC_ACQUIRE));
    g259_log_str(" spi_base="); g259_log_u32(__atomic_load_n(&g52_smp.spi_ipi_base, __ATOMIC_ACQUIRE));
    g259_log_str(" psci=0x"); g35_log_hex32((uint32_t)g52_smp.psci_version);
    g259_log_str(" feat=0x"); g35_log_hex32((uint32_t)g52_smp.psci_cpu_on_feat);
    g259_log_str("\r\n");

    g259_log_str("[SMP-GIC0] grp=0x"); g35_log_hex32(g52_smp.gic0[0]);
    g259_log_str(" en=0x"); g35_log_hex32(g52_smp.gic0[1]);
    g259_log_str(" pend=0x"); g35_log_hex32(g52_smp.gic0[2]);
    g259_log_str(" mod=0x"); g35_log_hex32(g52_smp.gic0[3]);
    g259_log_str(" waker=0x"); g35_log_hex32(g52_smp.gic0[4]);
    g259_log_str(" dctlr=0x"); g35_log_hex32(g52_smp.gic0[5]);
    g259_log_str(" dtyper=0x"); g35_log_hex32(g52_smp.gic0[6]);
    g259_log_str(" prio0=0x"); g35_log_hex32(g52_smp.gic0[7]);
    g259_log_str("\r\n");

    g259_log_str("[SMP-GICR]");
    for (uint32_t i = 0; i < G52_MAX_CPUS; ++i) {
        g259_log_str(" r"); g259_log_u32(i);
        g259_log_str("=0x"); g35_log_hex32(g52_gicr_typer_aff10(g52_smp.gicr_typer[i]));
        g259_log_str("/en=0x"); g35_log_hex32(g52_smp.gicr_isenabler[i]);
    }
    g259_log_str("\r\n");

    for (uint32_t i = 0; i < g52_smp.num_cpus_dt && i < G52_MAX_CPUS; ++i) {
        const G52PerCpuDiag &d = g52_smp.cpu[i];
        g259_log_str("[SMP-CPU"); g259_log_u32(i);
        g259_log_str("] phys=0x"); g35_log_hex32(d.phys_id);
        g259_log_str(" seen=0x"); g35_log_hex32(d.seen_mpidr);
        g259_log_str(" midr=0x"); g35_log_hex32(d.midr_el1);
        g259_log_str(" step="); g259_log_u32(__atomic_load_n(&d.step, __ATOMIC_ACQUIRE));
        g259_log_str(" rc=");
        int32_t rc = __atomic_load_n(&d.psci_rc, __ATOMIC_ACQUIRE);
        if (rc < 0) { g259_log_str("-"); g259_log_u32((uint32_t)(-rc)); }
        else { g259_log_u32((uint32_t)rc); }
        g259_log_str(" tmr="); g259_log_u32((uint32_t)__atomic_load_n(&g52_irq_timer_cnt[i], __ATOMIC_RELAXED));
        g259_log_str(" sgi_rx="); g259_log_u32((uint32_t)__atomic_load_n(&g52_irq_sgi_cnt[i], __ATOMIC_RELAXED));
        g259_log_str(" sgi_tx="); g259_log_u32((uint32_t)__atomic_load_n(&d.sgi_sent, __ATOMIC_RELAXED));
        g259_log_str("\r\n");
    }

    g259_log_str("[SMP-XCALL] cnt="); g259_log_u32(__atomic_load_n(&g52_smp.xcall_cnt, __ATOMIC_ACQUIRE));
    g259_log_str(" mask=0x"); g35_log_hex32(__atomic_load_n(&g52_smp.xcall_mask, __ATOMIC_ACQUIRE));
    g259_log_str(" us="); g259_log_u32(__atomic_load_n(&g52_smp.xcall_us, __ATOMIC_ACQUIRE));
    g259_log_str(" cur_cpu="); g259_log_u32((uint32_t)cpu_number());
    g259_log_str("\r\n");
}

static void g52_smp_early_boot_init_impl(void) {
    if (__atomic_exchange_n(&g52_smp.initialized, 1U, __ATOMIC_ACQ_REL) != 0U) {
        return;
    }

    const ml_topology_info_t *topo = ml_get_topology_info();
    if (!topo || topo->num_cpus == 0U) {
        return;
    }
    uint32_t ncpus = (topo->num_cpus > G52_MAX_CPUS) ? G52_MAX_CPUS : topo->num_cpus;
    g52_smp.num_cpus_dt = ncpus;

    uint32_t phys_ids[G52_MAX_CPUS] = {};
    for (uint32_t i = 0; i < ncpus; ++i) {
        phys_ids[i] = topo->cpus[i].phys_id;
        g52_smp.cpu[i].phys_id = phys_ids[i];
    }

    /* 1. Probe live PSCI version, CPU_ON feature, and all 4 GICR frames */
    g52_smp.psci_version = (int32_t)g52_psci_smc(G52_PSCI_VERSION, 0ULL, 0ULL, 0ULL);
    if (g52_smp.psci_version >= 0x10000) {
        g52_smp.psci_cpu_on_feat = (int32_t)g52_psci_smc(G52_PSCI_FEATURES, G52_PSCI_CPU_ON_64, 0ULL, 0ULL);
    } else {
        g52_smp.psci_cpu_on_feat = 0;
    }
    g52_gicr_probe_all(g52_smp.gicr_typer, g52_smp.gicr_isenabler);

    uint64_t boot_mpidr = 0, boot_midr = 0, boot_ctr = 0;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(boot_mpidr));
    __asm__ volatile("mrs %0, midr_el1"  : "=r"(boot_midr));
    __asm__ volatile("mrs %0, ctr_el0"   : "=r"(boot_ctr));
    g52_smp.cpu[0].seen_mpidr = (uint32_t)boot_mpidr;
    g52_smp.cpu[0].midr_el1   = (uint32_t)boot_midr;
    g52_smp.cpu[0].ctr_el0    = (uint32_t)boot_ctr;

    /* 2. Register cpu0 (boot core) via ml_processor_register() + ml_set_max_cpus() */
    G0345dCpu *cpu0 = new G0345dCpu;
    if (!cpu0 || !cpu0->initWithIds(0U, phys_ids[0], false)) {
        if (cpu0) cpu0->release();
        return;
    }
    g52_cpu_objs[0] = cpu0;

    ml_processor_info_t pinfo = {};
    pinfo.cpu_id       = (cpu_id_t)cpu0;
    pinfo.phys_id      = phys_ids[0];
    pinfo.log_id       = 0U;
    pinfo.cluster_id   = topo->cpus[0].cluster_id;
    pinfo.cluster_type = topo->cpus[0].cluster_type;

    processor_t mach_p0 = PROCESSOR_NULL;
    ipi_handler_t ipi_h = nullptr;
    perfmon_interrupt_handler_func pmi_h = nullptr;
    if (ml_processor_register(&pinfo, &mach_p0, &ipi_h, &pmi_h) != KERN_SUCCESS) {
        return;
    }
    cpu0->assignMachProcessor(mach_p0);
    __atomic_store_n(&g52_smp.cpu[0].step, G52_STEP_REGISTERED, __ATOMIC_RELEASE);
    ml_set_max_cpus(ncpus);
    __atomic_store_n(&g52_smp.online_count, 1U, __ATOMIC_RELEASE);

    /* 3. Snapshot cpu0/GICD state and verify cpu0 Self-IPI (SGI 0, auto-fallback to SPI-IPI) */
    g52_gic_diag_boot(g52_smp.gic0);

    cpu0->signalCPU(cpu0);
    for (uint32_t tries = 0U; tries < 5000U; ++tries) {
        if (ml_cpu_signal_is_enabled() &&
            __atomic_load_n(&g52_irq_sgi_cnt[0], __ATOMIC_ACQUIRE) > 0ULL) {
            g52_smp.self_ipi_boot_ok = 1U;
            __atomic_store_n(&g52_smp.cpu[0].step, G52_STEP_ONLINE, __ATOMIC_RELEASE);
            break;
        }
        IODelay(1);
    }

    if (!g52_smp.self_ipi_boot_ok && ncpus > 0U) {
        uint32_t spi_base = 0U;
        if (g52_spi_ipi_setup(ncpus, phys_ids, &spi_base) == 0 && spi_base >= 32U) {
            __atomic_store_n(&g52_spi_ipi_base, spi_base, __ATOMIC_RELEASE);
            __atomic_store_n(&g52_smp.spi_ipi_base, spi_base, __ATOMIC_RELEASE);
            __atomic_store_n(&g52_smp.ipi_mode, G52_IPI_MODE_SPI, __ATOMIC_RELEASE);
            cpu0->signalCPU(cpu0);
            for (uint32_t tries = 0U; tries < 5000U; ++tries) {
                if (ml_cpu_signal_is_enabled() &&
                    __atomic_load_n(&g52_irq_sgi_cnt[0], __ATOMIC_ACQUIRE) > 0ULL) {
                    g52_smp.self_ipi_boot_ok = 1U;
                    __atomic_store_n(&g52_smp.cpu[0].step, G52_STEP_ONLINE, __ATOMIC_RELEASE);
                    break;
                }
                IODelay(1);
            }
        }
    }

    if (!g52_smp.self_ipi_boot_ok ||
        !g52_psci_version_supports_cpu_on(g52_smp.psci_version) ||
        !g52_validate_topology(phys_ids, ncpus, g52_mpidr_aff10(boot_mpidr)) ||
        ncpus <= 1U) {
        g52_smp_log_diag(false);
        return;
    }

    /* 4. Sequentially register & start secondary cores (cpu1 Silver -> cpu2 Gold -> cpu3 Gold) */
    for (uint32_t i = 1U; i < ncpus; ++i) {
        g52_smp.cpu[i].aff_info_before = (int32_t)g52_psci_smc(
            G52_PSCI_AFFINITY_INFO_64, (uint64_t)phys_ids[i], 0ULL, 0ULL);

        G0345dCpu *sec = new G0345dCpu;
        if (!sec || !sec->initWithIds(i, phys_ids[i], true)) {
            if (sec) sec->release();
            continue;
        }
        g52_cpu_objs[i] = sec;

        ml_processor_info_t sinfo = {};
        sinfo.cpu_id       = (cpu_id_t)sec;
        sinfo.phys_id      = phys_ids[i];
        sinfo.log_id       = i;
        sinfo.cluster_id   = topo->cpus[i].cluster_id;
        sinfo.cluster_type = topo->cpus[i].cluster_type;

        processor_t mach_ps = PROCESSOR_NULL;
        ipi_handler_t sipi = nullptr;
        perfmon_interrupt_handler_func spmi = nullptr;
        if (ml_processor_register(&sinfo, &mach_ps, &sipi, &spmi) != KERN_SUCCESS) {
            continue;
        }
        sec->assignMachProcessor(mach_ps);
        __atomic_store_n(&g52_smp.cpu[i].step, G52_STEP_REGISTERED, __ATOMIC_RELEASE);

        thread_t th = THREAD_NULL;
        if (kernel_thread_start(g52_start_cpu_worker, sec, &th) == KERN_SUCCESS) {
            thread_deallocate(th);
        }

        /* Bounded 300 ms wait for this secondary core to finish initCPU & handle its Self-IPI */
        for (uint32_t ms = 0U; ms < 300U; ++ms) {
            if (__atomic_load_n(&g52_smp.cpu[i].step, __ATOMIC_ACQUIRE) >= G52_STEP_SELF_IPI_SENT &&
                __atomic_load_n(&g52_irq_sgi_cnt[i], __ATOMIC_ACQUIRE) > 0ULL) {
                __atomic_store_n(&g52_smp.cpu[i].step, G52_STEP_ONLINE, __ATOMIC_RELEASE);
                break;
            }
            IOSleep(1);
        }
        g52_smp.cpu[i].aff_info_after = (int32_t)g52_psci_smc(
            G52_PSCI_AFFINITY_INFO_64, (uint64_t)phys_ids[i], 0ULL, 0ULL);
    }

    ml_cpu_init_completed();

    /* Re-verify APC1 (Gold) clock in case Qualcomm TZ reset APC1 MUX during Gold cluster power-up! */
    g51_cpufreq_reverify_after_smp();

    /* Live cross-CPU broadcast IPI self-test proving every online core executes kernel code */
    g52_smp_log_diag(true);
}

#endif /* G52_NATIVE_SMP8996_H */
