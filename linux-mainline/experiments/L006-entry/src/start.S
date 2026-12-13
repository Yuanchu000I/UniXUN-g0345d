// SPDX-License-Identifier: BSD-2-Clause
.section .head,"ax"
.global _start
_start:
    adr x1, _start
    b enter
    .quad 0x80000, 0x600000, 0
    .quad 0, 0, 0
    .ascii "ARM\x64"
    .long 0
.section .entry,"ax"
enter:
    // No exception vectors or stack are inherited by this probe.
    msr daifset, #15
    adr x1, _start
    mov x5, #0x80000000
    sub x5, x1, x5
    tst x1, #4095
    b.ne stop
    cmp x5, #0x200, lsl #12
    b.hi stop
    mrs x2, CurrentEL
    cmp x2, #4
    b.eq el1
    cmp x2, #8
    b.ne stop
    mrs x3, sctlr_el2
    b check
el1:
    mrs x3, sctlr_el1
check:
    // Require physical addressing and uncached data access.
    tbnz x3, #0, stop
    tbnz x3, #2, stop
    mov x5, #0x82000000
    cmp x0, x5
    b.ne stop
    add x5, x1, #0x40, lsl #12
    mov sp, x5
    bl report
    dsb sy
.global stop
stop:
    wfe
    b stop
