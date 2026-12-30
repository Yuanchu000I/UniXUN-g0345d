/*
 * Stage R52 — Pure C/C++17 Host-Testable Core for MSM8996 v3.1 4-Core SMP Bringup
 *
 * Verified against Gree G0345D live device tree (g0345d-live.dts):
 *   - 4 Kryo cores across 2 physical clusters (uniform XNU PSET_SMP):
 *       cpu0: MPIDR Aff1:Aff0 = 0x0000 (Silver cluster 0, boot core)
 *       cpu1: MPIDR Aff1:Aff0 = 0x0001 (Silver cluster 0)
 *       cpu2: MPIDR Aff1:Aff0 = 0x0100 (Gold   cluster 1)
 *       cpu3: MPIDR Aff1:Aff0 = 0x0101 (Gold   cluster 1)
 *   - PSCI: compatible = "arm,psci-1.0", method = "smc"
 *   - GICv3: GICD @ 0x09bc0000 (0x10000), GICR @ 0x09c00000 (0x100000, stride 0x40000)
 *            (ADT maps under /arm-io soc_base -> 0x09b60000 / 0x09ba0000 + soc_base)
 */
#ifndef G52_SMP_CORE_H
#define G52_SMP_CORE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Standard ARM PSCI 0.2 / 1.0 SMC Function IDs ---- */
#define G52_PSCI_VERSION          0x84000000ULL
#define G52_PSCI_CPU_SUSPEND_64   0xC4000001ULL
#define G52_PSCI_CPU_OFF          0x84000002ULL
#define G52_PSCI_CPU_ON_64        0xC4000003ULL
#define G52_PSCI_AFFINITY_INFO_64 0xC4000004ULL
#define G52_PSCI_FEATURES         0x8400000AULL

#define G52_PSCI_SUCCESS          (0)
#define G52_PSCI_NOT_SUPPORTED    (-1)
#define G52_PSCI_INVALID_PARAMS   (-2)
#define G52_PSCI_DENIED           (-3)
#define G52_PSCI_ALREADY_ON       (-4)
#define G52_PSCI_ON_PENDING       (-5)
#define G52_PSCI_INTERNAL_FAILURE (-6)
#define G52_PSCI_NOT_PRESENT      (-7)
#define G52_PSCI_DISABLED         (-8)
#define G52_PSCI_INVALID_ADDRESS  (-9)

#define G52_MAX_CPUS              4U
#define G52_GICR_STRIDE           0x40000ULL

/* IPI transport modes */
#define G52_IPI_MODE_SGI0         0U
#define G52_IPI_MODE_SPI          1U

/* MSM8996 expected physical MPIDR Aff1:Aff0 values */
#define G52_MPIDR_CPU0            0x0000U
#define G52_MPIDR_CPU1            0x0001U
#define G52_MPIDR_CPU2            0x0100U
#define G52_MPIDR_CPU3            0x0101U

/* Bringup progress states per logical CPU */
enum {
    G52_STEP_NONE            = 0U,
    G52_STEP_REGISTERED      = 1U,
    G52_STEP_PSCI_ISSUED     = 2U,
    G52_STEP_INITCPU_ENTERED = 3U,
    G52_STEP_SELF_IPI_SENT   = 4U,
    G52_STEP_ONLINE          = 5U,
};

static inline uint32_t g52_psci_major(uint32_t ver) {
    return (ver >> 16) & 0xFFFFU;
}

static inline uint32_t g52_psci_minor(uint32_t ver) {
    return ver & 0xFFFFU;
}

static inline int g52_psci_version_supports_cpu_on(int32_t ver) {
    if (ver < 0) return 0;
    uint32_t u = (uint32_t)ver;
    uint32_t maj = g52_psci_major(u);
    uint32_t min = g52_psci_minor(u);
    return (maj > 0U) || (maj == 0U && min >= 2U);
}

static inline uint32_t g52_mpidr_aff10(uint64_t mpidr) {
    return (uint32_t)(mpidr & 0xFFFFULL);
}

static inline uint32_t g52_mpidr_cluster(uint64_t mpidr) {
    return (uint32_t)((mpidr >> 8) & 0xFFULL);
}

static inline uint32_t g52_mpidr_core(uint64_t mpidr) {
    return (uint32_t)(mpidr & 0xFFULL);
}

static inline uint32_t g52_gicr_typer_aff10(uint64_t typer) {
    return (uint32_t)((typer >> 32) & 0xFFFFULL);
}

static inline int g52_gicr_typer_is_last(uint64_t typer) {
    return ((typer & 0x10ULL) != 0ULL) ? 1 : 0;
}

/*
 * Encode ARMv8 GICv3 ICC_SGI1R_EL1 for targeted or broadcast SGI delivery:
 *   [55:48] Aff3, [40] IRM, [39:32] Aff2, [27:24] INTID, [23:16] Aff1, [15:0] TargetList
 * Returns 1 on valid input (writing *out_sgi1r), 0 on invalid intid/aff0/null pointer.
 */
static inline int g52_gicv3_sgi1r_encode(uint64_t target_mpidr,
                                         uint32_t intid,
                                         int irm_others,
                                         uint64_t *out_sgi1r) {
    if (!out_sgi1r || intid >= 16U) {
        return 0;
    }
    if (irm_others) {
        *out_sgi1r = (1ULL << 40) | ((uint64_t)(intid & 0xFU) << 24);
        return 1;
    }
    uint64_t aff0 = target_mpidr & 0xFFULL;
    if (aff0 >= 16ULL) {
        return 0;
    }
    uint64_t aff1 = (target_mpidr >> 8) & 0xFFULL;
    uint64_t aff2 = (target_mpidr >> 16) & 0xFFULL;
    uint64_t aff3 = (target_mpidr >> 32) & 0xFFULL;
    *out_sgi1r = (aff3 << 48) |
                 (aff2 << 32) |
                 ((uint64_t)(intid & 0xFU) << 24) |
                 (aff1 << 16) |
                 (1ULL << aff0);
    return 1;
}

/*
 * Pure helper to locate a core's redistributor index in an array of GICR_TYPER values.
 * Returns index 0..count-1 if matched, or -1 if not found (respecting LAST bit).
 */
static inline int g52_gicr_find_aff(const uint64_t *typers, size_t count, uint32_t target_aff10) {
    if (!typers || count == 0U) return -1;
    for (size_t i = 0; i < count; ++i) {
        if (g52_gicr_typer_aff10(typers[i]) == (target_aff10 & 0xFFFFU)) {
            return (int)i;
        }
        if (g52_gicr_typer_is_last(typers[i])) {
            break;
        }
    }
    return -1;
}

/*
 * Validate an MSM8996 topology phys_id table:
 *   - 1 <= num_cpus <= G52_MAX_CPUS
 *   - cpu 0 must be boot_aff10
 *   - all phys_ids unique and valid MSM8996 Aff0 < 16
 */
static inline int g52_validate_topology(const uint32_t *phys_ids,
                                        uint32_t num_cpus,
                                        uint32_t boot_aff10) {
    if (!phys_ids || num_cpus == 0U || num_cpus > G52_MAX_CPUS) {
        return 0;
    }
    if ((phys_ids[0] & 0xFFFFU) != (boot_aff10 & 0xFFFFU)) {
        return 0;
    }
    for (uint32_t i = 0; i < num_cpus; ++i) {
        uint32_t a = phys_ids[i] & 0xFFFFU;
        if ((a & 0xFFU) >= 16U) return 0;
        for (uint32_t j = i + 1U; j < num_cpus; ++j) {
            if ((phys_ids[j] & 0xFFFFU) == a) {
                return 0;
            }
        }
    }
    return 1;
}

/*
 * GICv3 Distributor (GICD) SPI-IPI pure address/bit helpers (ARM IHI 0069).
 * Matches UniXNU ArmCpu.cpp fallback for Qualcomm TZ hypervisors that drop ICC_SGI1R_EL1.
 */
static inline uint32_t g52_gicd_max_intids(uint32_t gicd_typer) {
    uint32_t max_lines = 32U * ((gicd_typer & 0x1FU) + 1U);
    return (max_lines > 1020U) ? 1020U : max_lines;
}

static inline int g52_is_ipi_intid(uint32_t intid, uint32_t spi_base) {
    if (intid == 0U) {
        return 1;
    }
    if (spi_base >= 32U && spi_base <= 1016U &&
        intid >= spi_base && intid < (spi_base + G52_MAX_CPUS)) {
        return 1;
    }
    return 0;
}

static inline uint32_t g52_gicd_reg_word(uint32_t intid) {
    return (intid / 32U) * 4U;
}

static inline uint32_t g52_gicd_reg_bit(uint32_t intid) {
    return 1U << (intid & 31U);
}

static inline uint32_t g52_gicd_icfgr_off(uint32_t intid) {
    return 0xC00U + (intid / 16U) * 4U;
}

static inline uint32_t g52_gicd_icfgr_edge_bit(uint32_t intid) {
    return 2U << ((intid & 15U) * 2U);
}

static inline uint32_t g52_gicd_irouter_off(uint32_t intid) {
    return 0x6000U + intid * 8U;
}

#ifdef __cplusplus
}
#endif

#endif /* G52_SMP_CORE_H */
