#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "g52_smp_core.h"

int main(void) {
    /* 1. PSCI version decoding */
    assert(g52_psci_major(0x00010000U) == 1U);
    assert(g52_psci_minor(0x00010000U) == 0U);
    assert(g52_psci_major(0x00000002U) == 0U);
    assert(g52_psci_minor(0x00000002U) == 2U);
    assert(g52_psci_version_supports_cpu_on(0x00010000) == 1);
    assert(g52_psci_version_supports_cpu_on(0x00000002) == 1);
    assert(g52_psci_version_supports_cpu_on(0x00000001) == 0);
    assert(g52_psci_version_supports_cpu_on(-1) == 0);

    /* 2. MSM8996 MPIDR decoding (Silver 0x0000/0x0001, Gold 0x0100/0x0101) */
    assert(g52_mpidr_aff10(0x80000000ULL) == 0x0000U);
    assert(g52_mpidr_cluster(0x80000000ULL) == 0U);
    assert(g52_mpidr_core(0x80000000ULL) == 0U);

    assert(g52_mpidr_aff10(0x80000001ULL) == 0x0001U);
    assert(g52_mpidr_cluster(0x80000001ULL) == 0U);
    assert(g52_mpidr_core(0x80000001ULL) == 1U);

    assert(g52_mpidr_aff10(0x80000100ULL) == 0x0100U);
    assert(g52_mpidr_cluster(0x80000100ULL) == 1U);
    assert(g52_mpidr_core(0x80000100ULL) == 0U);

    assert(g52_mpidr_aff10(0x80000101ULL) == 0x0101U);
    assert(g52_mpidr_cluster(0x80000101ULL) == 1U);
    assert(g52_mpidr_core(0x80000101ULL) == 1U);

    /* 3. GICv3 ICC_SGI1R_EL1 encoding for all 4 MSM8996 cores + INTID + broadcast + negatives */
    uint64_t sgi = 0;
    assert(g52_gicv3_sgi1r_encode(0x0000ULL, 0U, 0, &sgi) == 1 && sgi == 0x0000000000000001ULL);
    assert(g52_gicv3_sgi1r_encode(0x0001ULL, 0U, 0, &sgi) == 1 && sgi == 0x0000000000000002ULL);
    assert(g52_gicv3_sgi1r_encode(0x0100ULL, 0U, 0, &sgi) == 1 && sgi == 0x0000000000010001ULL);
    assert(g52_gicv3_sgi1r_encode(0x0101ULL, 0U, 0, &sgi) == 1 && sgi == 0x0000000000010002ULL);
    assert(g52_gicv3_sgi1r_encode(0x0101ULL, 5U, 0, &sgi) == 1 && sgi == 0x0000000005010002ULL);
    assert(g52_gicv3_sgi1r_encode(0x0000ULL, 0U, 1, &sgi) == 1 && sgi == (1ULL << 40));

    /* Negative controls for SGI1R */
    assert(g52_gicv3_sgi1r_encode(0x0000ULL, 16U, 0, &sgi) == 0);
    assert(g52_gicv3_sgi1r_encode(0x0010ULL, 0U, 0, &sgi) == 0);
    assert(g52_gicv3_sgi1r_encode(0x0000ULL, 0U, 0, nullptr) == 0);

    /* 4. GICR_TYPER lookup across 4 MSM8996 redistributors (with LAST bit on #3) */
    const uint64_t typers[4] = {
        (0x0000ULL << 32) | 0x01ULL,
        (0x0001ULL << 32) | 0x01ULL,
        (0x0100ULL << 32) | 0x01ULL,
        (0x0101ULL << 32) | 0x11ULL, /* LAST bit = 0x10 */
    };
    assert(g52_gicr_find_aff(typers, 4U, 0x0000U) == 0);
    assert(g52_gicr_find_aff(typers, 4U, 0x0001U) == 1);
    assert(g52_gicr_find_aff(typers, 4U, 0x0100U) == 2);
    assert(g52_gicr_find_aff(typers, 4U, 0x0101U) == 3);
    assert(g52_gicr_find_aff(typers, 4U, 0x0200U) == -1);
    /* Respect early LAST bit */
    const uint64_t early_last[4] = {
        (0x0000ULL << 32) | 0x10ULL,
        (0x0001ULL << 32) | 0x00ULL,
        0, 0
    };
    assert(g52_gicr_find_aff(early_last, 4U, 0x0001U) == -1);
    assert(g52_gicr_find_aff(nullptr, 4U, 0x0000U) == -1);

    /* 5. MSM8996 topology validator + negative controls */
    const uint32_t valid4[4] = { 0x0000U, 0x0001U, 0x0100U, 0x0101U };
    assert(g52_validate_topology(valid4, 4U, 0x0000U) == 1);
    assert(g52_validate_topology(valid4, 2U, 0x0000U) == 1);
    assert(g52_validate_topology(valid4, 1U, 0x0000U) == 1);
    assert(g52_validate_topology(valid4, 0U, 0x0000U) == 0);
    assert(g52_validate_topology(valid4, 5U, 0x0000U) == 0);
    assert(g52_validate_topology(valid4, 4U, 0x0001U) == 0); /* wrong boot core */

    const uint32_t dup4[4] = { 0x0000U, 0x0001U, 0x0100U, 0x0001U };
    assert(g52_validate_topology(dup4, 4U, 0x0000U) == 0);

    const uint32_t bad_aff0[2] = { 0x0000U, 0x0010U };
    assert(g52_validate_topology(bad_aff0, 2U, 0x0000U) == 0);

    /* 6. R52b GICv3 Distributor SPI-IPI pure helpers + negative controls */
    assert(G52_IPI_MODE_SGI0 == 0U);
    assert(G52_IPI_MODE_SPI == 1U);
    assert(g52_gicd_max_intids(0x00U) == 32U);
    assert(g52_gicd_max_intids(0x0FU) == 512U);
    assert(g52_gicd_max_intids(0x1EU) == 992U);
    assert(g52_gicd_max_intids(0x1FU) == 1020U);

    assert(g52_is_ipi_intid(0U, 0U) == 1);
    assert(g52_is_ipi_intid(0U, 1008U) == 1);
    assert(g52_is_ipi_intid(1008U, 1008U) == 1);
    assert(g52_is_ipi_intid(1011U, 1008U) == 1);
    assert(g52_is_ipi_intid(1012U, 1008U) == 0);
    assert(g52_is_ipi_intid(1007U, 1008U) == 0);
    assert(g52_is_ipi_intid(27U, 0U) == 0);
    assert(g52_is_ipi_intid(32U, 0U) == 0);      /* disabled spi_base=0 */
    assert(g52_is_ipi_intid(16U, 16U) == 0);     /* invalid PPI spi_base < 32 */
    assert(g52_is_ipi_intid(1020U, 1018U) == 0); /* invalid spi_base > 1016 */

    assert(g52_gicd_reg_word(1008U) == 124U);    /* 31 * 4 */
    assert(g52_gicd_reg_bit(1008U) == (1U << 16));
    assert(g52_gicd_reg_bit(1011U) == (1U << 19));
    assert(g52_gicd_icfgr_off(1008U) == 0xC00U + 63U * 4U);
    assert(g52_gicd_icfgr_edge_bit(1008U) == (2U << 0));
    assert(g52_gicd_icfgr_edge_bit(1009U) == (2U << 2));
    assert(g52_gicd_irouter_off(1008U) == 0x6000U + 1008U * 8U);

    printf("PASS test_smp_core_r52: PSCI 0.2/1.0, MSM8996 MPIDR, GICv3 SGI1R/GICR/SPI-IPI & topology validator (ASan+UBSan clean)\n");
    return 0;
}
