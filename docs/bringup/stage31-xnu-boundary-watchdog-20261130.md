# Stage31 XNU handoff boundary candidate

Date: 2026-11-30. Target: GREE G0345D / Qualcomm MSM8996.

Stage31 rebuilds the DEBUG companion firmware with three camera-readable
DarwinBoot checkpoints: red before the final `ExitBootServices` attempt,
yellow after `ExitBootServices` returns, and green immediately before the
`DarwinEnter` branch. The existing early APSS watchdog window remains in the
PrePi path.

The host verified volatile image is 79,945,728 bytes. The UEFI FD SHA-256 is
`1315adf4ae603cafe26f8832e8c1394b961ad91a8fa699ef864d690da16139c7`; the
image SHA-256 is
`bcfad7cb8f2ef1bd655c0e3688023f4fbbcab8a0ba17d6a7b684d84babc4db34`.
Independent readback preserved the Android-v0 container, outer DTB, 24 MiB
FAT transport area, and stage27 payload bytes. The final DarwinBoot disassembly
contains the expected marker calls at rows 1380, 1430, and 1480 in order.

The first guarded hardware test used only volatile `fastboot boot`. The image
was accepted, the device briefly disappeared, and Android ADB returned within
about 15 seconds and stayed online through the observation poll. The Android
`ro.boot.bootreason` value was `unknown`; no screen photo was received, so all
three new markers remain unobserved. This does not prove XNU entry, watchdog
triggering, or iOS userspace. The sanitized result is in
`docs/evidence/stage31-device-test-20261130.json`.

Future tests must use a volatile `fastboot boot` operation only; never use
`fastboot flash`.
