# Stage30 early watchdog recovery candidate

Date: 2026-11-30. Target: GREE G0345D / Qualcomm MSM8996.

The local companion firmware tree was rebuilt with the APSS watchdog lifecycle
placed in the actual MSM8996 `ArmPlatformPkg/PrePi` entry path. The early path
clears the inherited watchdog state, writes the reset register, arms a wide
120-second bark / 180-second bite recovery window, and then continues through
the existing relocation path. The later DarwinBoot handoff still uses its
separate short watchdog window.

The host-only stage30 image was 79,945,728 bytes. Its UEFI FD digest was
`637e99cc30ad344bfe415915661e7784d71c9853f44ed1d5daf0c1caaed6dae6`; the
volatile container digest was
`ecc8ac36786bc8023275f69c468c3adbfd85efaaa9ee55de4e4cd7bf825d3d87`.
Independent readback preserved the Android-v0 container, outer DTB, 24 MiB FAT
transport area, and the stage27 payload bytes. Final PrePi disassembly contains
the expected watchdog MMIO sequence before relocation.

This is a host verification record only. No firmware image or raw device data
is published here. The device test has not been completed: XNU entry, watchdog
reset, Android recovery, and iOS userspace startup remain unverified. Any
future hardware test must use a volatile `fastboot boot` operation only; never
use `fastboot flash` for this candidate.
