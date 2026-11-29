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

The first guarded hardware test completed with a volatile `fastboot boot`
operation. Fastboot accepted and booted the image; the device then disappeared
from the host for about 25 seconds and returned as Android ADB. It remained
online through the remaining observation window. No persistent partition was
written.

This recovery does not prove that the stage30 early watchdog fired. Its early
window is 120-second bark / 180-second bite, while the observed return was
about 25 seconds after boot. The reset or recovery cause is therefore
unresolved. XNU entry, watchdog reset reason, and iOS userspace startup remain
unverified. The sanitized structured record is in
`docs/evidence/stage30-device-test-20261130.json`.

Future hardware tests must use a volatile `fastboot boot` operation only; never
use `fastboot flash` for this candidate.
