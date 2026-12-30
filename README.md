# UniXNU on GREE G0345D

[中文说明](README.zh.md) | [Porting record](porting.toml) | [Current status](docs/status.md)

Experimental GREE G0345D (G3), Qualcomm MSM8996, targeting iPhone iOS 16.5
build 20F66 / Darwin 22.5.0.
This is an experimental source prerelease, not an installable iOS distribution
or a complete iOS UI boot.

## Current checkpoint — 2026-12-30 (R53: UI Circular/9-Slice Capsule Polish & Zero-Daemon Live-APFS `Clock` + `Contacts` Launch)

Real-hardware volatile RAM boots on G0345D (`flash: false`, strictly read-only XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT/partition edits) now render **crisp anti-aliased circular buttons and 9-slice capsules with zero ghost glyphs** and launch authentic **`Calculator`**, **`Clock` (`MobileTimer`)**, and **`Contacts` (`MobileAddressBook`)** live from APFS in zero-daemon mode:

- **UMD circular/9-slice capsule fix (`NativeAdrenoMetal`)**: Added `Style::circular`, libm-free disk AA `coverage()`, `6/24/36/54`-vertex `circular_shape()` support, and stale `_fragTex3` (`A8` glyph texture) clearing before circular/capsule solid draws, eliminating ghost glyphs on `Calculator` buttons and `Display & Brightness` `UISwitch` tracks (`tests/test_quads.cpp` ASan/UBSan + Mesa PASS).
- **Zero-daemon 4-app APFS staging & Row-2 input**: Table-driven `kG53StagedApps[]` / `g53_stage_apfs_app()` stage `Calculator.app`, `Compass.app`, `Contacts.app`, and `MobileTimer.app` live from `/mnt/os/private/var/staged_system_apps/` via APFS + DECMPFS Zlib (`fw_links=21`, blocking `PlugIns`/`XPCServices`); added Row-2 tap commands `'8'`/`'9'`/`'0'`, automated `UsbRam.c` CPG CRC pin sync (`0x4294b000U / 0xb50829eaU`), and pinned Page 1 `DefaultIconState*.plist`.
- **Verified silicon runs (`R53a`–`R53d`, golden `9c21b23d...`)**: `r53c` verified Home (`6:57` + green ⚡, live analog `Clock` + `Contacts`), crisp AA `Calculator` + pill `0`, and clean `Display & Brightness` `UISwitch` tracks; `r53d` launched **`MobileTimer[23]`** (`World Clock` + 4-tab bar) and **`Contacts[30]`** (light-mode `Back` + rounded search capsule), `0` panics, clean automatic return to `fastboot`.
- **Known non-blocking caveats**: `Display & Brightness` top nav bar remains black; `Compass.app` stages (`comp_rc=0`) but is filtered by MobileGestalt capability checks; `Contacts.app` body is intentionally empty without `contactsd`; `backboardd` respawns cleanly on `OS_REASON_JETSAM` after ~266–276 s of multi-app switching.

See the [R53 UI polish & native apps milestone summary, drivers, UMD sources, tests & patches](diagnostics/ios16-20F66-r53/README.md).

## Previous checkpoint — 2026-12-30 (R52: MSM8996 v3.1 4-Core Kryo Uniform SMP 4/4 Online + SPI-IPI + `11.6×` Faster Live-APFS `Calculator` & `2.74×` UFS 4K IOPS)

Real-hardware volatile RAM boots on G0345D (`flash: false`, strictly read-only XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT/partition edits) now run full iOS 16.5 (`20F66`) on **all 4/4 Kryo cores (2×Silver + 2×Gold) under uniform XNU `PSET_SMP`** with clean automatic return to `fastboot`:

- **Auto-fallback SPI-IPI (`R52a` → `R52b`)**: Confirmed MSM8996 TZ drops `ICC_SGI1R_EL1` Self-SGI 0 (`boot_ipi=0`). Implemented two-pass `g52_spi_ipi_setup()` matching UniXNU `ArmCpu.cpp`, automatically selecting **`spi_base=636`** from `GICD_TYPER=0x007f0473` (`max_intids=640`).
- **4/4 cores `step=5` & SMP-safe reboot (`R52c`)**: Skipped duplicate `libArmCpu.a` `cpu0` registration count/`kpc_register_cpu()` in `ml_processor_register()`, promoted secondary cores to `step=5` only after verifying `sgi_rx > 0`, and added IPI core quiesce + `DWC3_DCTL.RUN_STOP` detach + pre-mapped `PS_HOLD` (with `PSCI SYSTEM_RESET` and WDT fallbacks). Verified **`[SMP-INFO] init=1 dt_cpus=4 online=4 boot_ipi=1 ipi_mode=1 spi_base=636`**, **`[SMP-XCALL] cnt=4 mask=0x0000000f`**, and `cur_cpu=3` executing live diagnostics (`538` real multi-touch events, `0` panics).
- **Apples-to-apples live-APFS benchmark (`R52d`, reusing golden `R52c` image, vs `R50c` / `R51b`)**:
  - `powerd[6]` spawn: **`118.14 s → 85.42 s → 75.48 s`** (`-36.1%` / `-11.6%`)
  - `PMIC-BTN` / `backboardd`: **`122.66 s → 88.31 s → 83.48 s`** (`-31.9%` / `-5.5%`)
  - SpringBoard first frame (`sw=1`): **`236.17 s → 190.88 s → 170.48 s`** (`-27.8%` / `-10.7%`)
  - **`Calculator[23]` cold launch**: **`+22.28 s → +12.69 s → +1.92 s`** (`11.6×` / `6.6×` faster; full UI `+3.23 s`)
  - **UFS `rand4k QD8`**: **`47.1 → 48.9 → 134.0 MB/s (32,715 IOPS)`** (`2.85×` / `2.74×`); `seq128k QD8` **`281.8 MB/s`**, `seq512k QD8` **`278.4 MB/s`** (`wr=0 err=0`)
  - Dynamic 3-domain `CpuFreq` governor (`APC0`/`APC1`/`CBF`, `mode=3 ok=12 fail=0`), live dual-APFS (`powerd[6]`, `Calculator`, `Settings`, `Display & Brightness`), PMIC WLED/Buttons/Battery, and Adreno 530v3 (`G5OK 1,1,1,1`) all verified with zero regressions.

See the [R52 4-core Kryo SMP milestone summary, drivers, test, portable tools & patches](diagnostics/ios16-20F66-r52/README.md).

## Previous checkpoint — 2026-12-26 (R35–R51: Native RO UFS 2.0 `276.8 MB/s`, SPMI PMIC Backlight/Buttons/Battery, Live Dual-APFS Userland `powerd`/`Calculator`/`Settings` & Kryo `CpuFreq`)

Real-hardware volatile RAM boots on G0345D (`flash: false`, strictly read-only XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT/partition edits) now run XNU `8796.121.2` with **16 authentic `20F66` donor kexts prelinked** (adding `apfs.kext`, `AppleEffaceableStorage`, and `AppleFSCompressionTypeZlib`), native MSM8996 storage/PMIC/clock drivers, and live dual-volume APFS userland:

- **Kryo `CpuFreq` + Dynamic Governor (`R51`, Official Order 7 `power.md`)**:
  - Read-only probe verified QFPROM `speed_bin=0`, `PM8994 S11 = 905 mV` (`OBSRVR` only — **zero PMIC voltage writes**), Kryo0/1 BHS bypass (`1/1`), locked HW-FSM PLLs, and `21/21` valid TSENS v2 die sensors (`38–41 °C`).
  - Glitch-free IRQ-masked HW-FSM switching (300 MHz AUX park + `CBF_PLL_TEST_LO BIT(16)` + fail-closed `MODE[31]` lock rollback) boosts at `t=0s` before `/sbin/launchd`: `APC0` **`883 → 1228.8 MHz (+39.1%)`**, `CBF` **`960 → 1190.4 MHz (+24.0%)`**, `APC1` **`1017 → 1248.0 MHz (+22.6%)`**, with dynamic touch/swap governor (`652.8 ↔ 1228.8 MHz`, `16/16` live transitions, `0` failures, `38.6 °C` max).
  - Measured silicon speedup (`R50 → R51`): `powerd[6]` **`118.1s → 85.4s (-27.7%)`**, SpringBoard first frame **`236.2s → 190.9s (-45.3s / -19.2%)`**, `Calculator[23]` cold launch **`+22.3s → +12.7s (-43.0%)`**, UFS `seq512k QD8` **`261.6 → 276.8 MB/s`**.
- **Live Dual-APFS Userland (`R48`–`R50`)**:
  - Non-destructive `userdata` staging (`/data/unixnu/{sysos,os}.apfs`, `2.54 + 5.24 GiB`) exposed via a strictly RO 64-bit ext4-extent parser + synthetic GPT wrapper over zero-copy UFS DMA, with live `AppleFSCompressionTypeZlib` DECMPFS decompression.
  - Early-boot `kernel_mount("apfs")` mounts `/mnt/sysos` and `/mnt/os` before `/sbin/launchd` (`sysos_rc=0 os_rc=0`), feeding a zero-unintended-daemon RO `mockfs` APFS overlay (zero `root-v283.cpg` changes, `crc=274fe968`).
  - Authentic 20F66 **`powerd[6]`** runs with zero crashes and lights up the **native green charging battery + lightning bolt ⚡** in the iOS status bar; native **`Calculator[23]`** launches live from `/mnt/os` APFS; **HID Home Button** (Consumer `0x40`) switches cleanly between apps; **`Settings → Display & Brightness` → `< Settings` Back → `General`** navigates smoothly (`TableIcon` errors `2 → 0`, `swaps=569`, `0` panics).
- **Native SPMI PMIC Arbiter v2 (`R47`, Official Orders 3/4/7)**:
  - Hard allowlist permits writes **only** to `PMI8994 WLED SINK (3:0xD9)`; all other PMIC peripherals remain strictly read-only `OBSRVR`.
  - Verified live hardware **WLED backlight** (`CoreBrightness` `brightness=512 → wled=2048 hw=1`, `ok=1 errs=0`), **4 physical buttons HID** (`PON` + `GPIO2`/`GPIO4` → `backboardd` `cli=1`), and **real battery/charger `IOPMPowerSource`** (live SOC %, mV, mA, USB state).
- **Native Strictly RO UFS 2.0 (`R39` / `R41` / `R45` / `R46`) & Adreno 530v3 Hardware Bilinear Scaling (`R40` / `R45`)**:
  - Fixed UFSHCI v1.1 `CT=0` and Kryo `CNTVCT_EL0` Erratum 1009; `DME_GET` confirmed HS-Gear 2 Rate B (`1×Tx/1×Rx`); 8-thread QD8 zero-copy DMA hits **`276.8 MB/s`** (`0` errors, `0` bounces, 3-layer hard RO enforcement); live RAM APFS `VFS_MOUNT` verified (`stage=7 rc=0 match=1`).
  - Offloaded scaled textured draws to Adreno 530v3 (`0x12a` bilinear, full-screen wallpaper gradient `1,289.83 ms → 0.00 ms`, `3.5×` faster slow-draw frames 1–10); upgraded UEFI `TailTransport.h` to multi-hole `XNZTAIL1` (`1..16` holes, 11 UEFI host tests pass).
- **Next planned milestone (`R52`)**: MSM8996 v3.1 4-core SMP bring-up (`cpu0..cpu3`, uniform `PSET_SMP` via PSCI `CPU_ON` + GICv3 SGI 0 IPIs).

See the [R35–R51 milestone summary, drivers, ASan/UBSan tests & patches](diagnostics/ios16-20F66-r51/README.md).

## Previous checkpoint — 2026-12-23 (V284: Live `Preferences.app` UI, Locked 60 FPS Adreno 530v3 Zero-Copy & MDP5 `BGRA8888` Scanout)

Real-hardware volatile RAM boots on G0345D (`flash: false`, zero persistent writes) now render **full-screen `1080×2160` iOS 16.5 (`20F66`) `SpringBoard` and `Preferences.app` ("Settings")** with **locked 60 FPS**, **100% Adreno 530v3 GPU zero-copy**, **MDP5 hardware `BGRA8888` double-buffered scanout**, and **zero crashes**:

- **`Preferences.app` full foreground launch & render (`r29`–`r34`, `540 / 544` nodes)**:
  - Suppressed `0x8badf00d` launch watchdog kills in XNU `bsd/kern/kern_sig.c` (`r29`) and scaled `SpringBoard` watchdogs via `-FBLaunchWatchdogScale 10` / `-FBProcessWatchdogScale 10` / `-SBDisableWatchdog YES` (`r30`), eliminating `FBProcessWatchdog` violations (`0`).
  - Symbolized `PreferencesUI+0x7f78` (`passbookSpecifier`) `NSInvalidArgumentException` via `dyld_shared_cache` (`r31b`) and staged authentic `20F66` `PreferencesUI.framework`, `Preferences.framework`, and `Settings.framework` resources (`Info.plist`, `Assets.car`, `Settings.plist`, `*.loctable`, `iconCache@2x/3x.artwork`) into `root-v283.cpg` (`r32`–`r34`, `n4k_v2_validate rc=0`).
  - Verified on real silicon (`r34_prefs_ui`): `Preferences[22]` cleanly reached `unspecified -> foreground` with **zero exceptions, zero `SIGABRT`, and zero watchdog kills**, rendering full white Settings UI (`blits=306`, `nz=2,315,264`, `ctr=0x00ffffff`, `chroma=859904`, `R27-FLIP n=288`).
- **Adreno 530v3 300 MHz GPU zero-copy & MDP5 `BGRA8888` scanout (`r24`–`r28`)**:
  - Aligned `IOSurfaceRootUserClient` `bpr` (`4320 → 4352`) for full-screen Adreno 530v3 zero-copy (`G5ZM=0`, `G5ZC=32/32`).
  - Switched MDP5 `VIG0` (`0x00900000`) to hardware `BGRA8888` double-buffered scanout at `0x84100000` / `0x84b00000` (`pitch=4352`, `fmt=0x236ff`, `pack=0x03020001`).
  - Switched Adreno 530 `GFX3D` RCG to `0x503` (`P_GPLL0 600 MHz / 2 = 300 MHz`), unlocking **locked 60 FPS** (`15–16 ms/frame`).
- **Touch, VSync & `1080×2160` native geometry (`r14`–`r22`)**: Fixed Synaptics `QUP v2` writes (`i2cerr=0`), 16.16 `IOFixed` HID fields, `IOMFBUUID` (`{nan, nan}` fix), `volatile` scalar `IOSurface` helpers (preventing `_platform_memmove` `SIGBUS`), and native `1080×2160` (`inset=0`).
- **Next**: Add `TableIconMask.png` / `TableIconOutline.png` polish, test interactive Settings submenus & scrolling, and diagnose `Spotlight` `SIGSEGV`.

See the [V284 milestone summary](diagnostics/ios16-20F66-v284/README.md).

## Previous checkpoint — 2026-12-21 (V283: Full-Color Desktop, Adreno 530v3 GPU, Apple Boot Logo & 120Hz Multi-Touch)

Real-hardware volatile RAM boots on G0345D (`flash: false`, zero persistent
writes) now boot straight into a **full-color iOS 16.5 (`20F66`) `SpringBoard`
desktop** with a clean Apple boot logo, working **Adreno 530v3 hardware GPU**
rendering, and live **Synaptics 120Hz 4-finger multi-touch**:

- **Full-color desktop**: Fixed `QuartzCore` vertex stride (`32 → 48` B),
  `IOSurface` `bytesPerRow` 4× bug and `RGBA8 ↔ BGRA8` swap, and NEON
  `ldp q`/`stp q` `SIGBUS` (`-fno-vectorize -fno-slp-vectorize`). Renders status
  bar (`2:06`), widgets, `Photos` / `App Store` / `Settings`, and rounded Dock
  (`Phone` / `Safari` / `Messages`) with `0` crashes (`0x53454730: 0`).
- **Adreno 530v3 (`A5XX`) GPU fast-path**: Passed `G5OK(fill=1, copy=1, blend=1,
  ready=1)`. Removed redundant per-draw CPU guard-fill/verify loops after boot
  self-test using 4-byte scalar copies (`+32.7%` log throughput, `DIAG swaps`
  `5 → 7`, `0` runtime bad draws).
- **Clean Apple boot logo**: Replaced UEFI/kernel probe pages, `12s PHOTO NOW`
  stall, and rainbow bars with a pure-black screen + `264×324` anti-aliased
  white Apple logo + rounded progress bar while keeping `COM43` serial logging
  intact.
- **120Hz 4-finger multi-touch**: Configured Synaptics DSX/RMI4 @ `0x4B` via
  `g248_i2c_write_reg()`, upgraded to 4-finger 32B F12 reads, fixed edge-swipe
  clamping, and verified `1,875` real events (`pathsSeen: 1 2 3 4`, `0` I2C
  errors) delivered to `SpringBoard.4`.
- **Rootfs expanded to `483` nodes** (`payload_off 0x10000 → 0x11000`,
  `N4K_V3_MAX_NODES = 544`) with `/private/var/mobile/Library/{FrontBoard,
  SpringBoard,ControlCenter}`. Next: writable `/var/mobile/Library` overlay +
  `RunningBoard` assertion domains plist to allow `SpringBoard` to launch
  `Preferences.app`.

See the [V283 milestone summary and desktop screenshot](diagnostics/ios16-20F66-v283/README.md).

## Earlier checkpoint — 2026-12-13 (V243: First Live iOS 16.5 Pixels on G0345D)

Real-hardware volatile RAM boots on G0345D (zero persistent writes) now render
**live full-screen iOS 16.5 (`20F66`) `SpringBoard` pixels** onto the
`1080×1920` LCD via XNU `8796.121.2` + **13 authentic 20F66 donor kexts** +
MockFS v3 (`480`-node CPG RAM-root):

- **V233–V237**: Expanded MockFS v3 to `480` nodes and added authentic 20F66
  collation, `langid.inv`, `CoreMaterial` recipes/luminance map, `UIKitCore` /
  `MaterialKit` / `SpringBoard*` / `CoverSheet` `Assets.car`, and
  `AddressBookLegacy` + core UI framework plists. **`SpringBoard` reached zero
  crashes** (`T=0, A=0, S=0`, 16 live processes) and `backboardd` powered on the
  display (`RequestPowerChange(1)`).
- **V239–V240**: Raised the bounded WDT pet cap (`180s → 420s`, hardware 30s WDT
  still guarantees automatic recovery). `SpringBoard` completed launch into
  `UIApplicationMain → GSEventRunModal → CFRunLoopRunSpecific` (`72,710`
  syscalls, 0 crashes), userland created **6 real `IOSurface`s** (`kIOReturnSuccess`),
  and `IOMobileFramebuffer` received `572` calls.
- **V241–V243**: Verified `IOSurface::getMemoryDescriptor()` at offset `+56` in
  20F66 `IOSurface.kext`, wrapped `md->readBytes()` with `md->prepare()` /
  `md->complete()`, and enabled all-format blitting. Real hardware rendered
  **76 live frames** (`V243 LIVE`, `2,073,600` non-zero pixels = full
  `1080×1920`), displaying a crisp white full-screen iOS 16.5 UI canvas with 5
  centered anti-aliased `[?]` missing-glyph boxes (next: pack 20F66 `SFUI.ttf`
  system fonts in V244).

See the [V243 first live pixels milestone and 227-patch snapshot](diagnostics/ios16-20F66-v243/README.md).

## Earlier checkpoint — 2026-12-07 (V223–V227)

Real-hardware volatile RAM boots on G0345D now run XNU 8796.121.2 with **13
authentic 20F66 donor kexts prelinked** (`AMFI`, `CoreTrust`, `AppleImage4`,
`IOSurface`, `IOHIDFamily`, `corecrypto`, etc.) and a RAM-staged MockFS v3 / CPG
root filesystem:

- **V220–V223**: `launchd` (PID 1), `amfid`, `notifyd`, `configd`,
  `containermanagerd`, `lsd`, `keybagd`, `backboardd`, and **`SpringBoard` all
  run simultaneously with zero crashes** (`SB T/A/S/N = 0/0/0/15` live
  processes). `backboardd` opens `IOMobileFramebuffer` and performs its initial
  `SwapBegin`/`SwapEnd` bring-up sequence.
- **V224–V225**: Added a live `IOSurfaceRoot` scanner and CPU framebuffer blit
  path to G0345D's `1080×1920` RGB24 UEFI display. Real hardware confirmed the
  scanner runs cleanly (`cap = 512`) and `Swap #1` is `backboardd`'s initial
  blank/clear swap (`s0..s3 = 0`, `lmask = 0x80000007`).
- **V226**: Live main-thread stack X-ray showed `backboardd` is healthy and idle
  in `CoreFoundation` `CFRunLoopRunSpecific`, while `SpringBoard`'s main thread
  is blocked in a synchronous `Foundation` `NSXPCConnection` call
  (`xpc_connection_send_message_with_reply_sync` → `mach_msg2_trap`).
- **V227** (host-built and offline-verified, ready for next volatile RAM boot):
  adds `SB F7..F16` deep stack capture and `mach_msg` sync XPC payload snooping
  to identify and unblock the exact service `SpringBoard` is waiting on.

See the [V223–V227 source and progress summary](diagnostics/ios16-20F66-v227/README.md).

## Earlier XNU checkpoint — 2026-12-03 (V160)

V160's supplemental device photograph confirms execution in XNU/BSD. Timer
INTID27 entered and completed 35 sampled handler cycles; all 16 sticky
thread-call daemon checkpoints were observed. The selected thread reached the
pre-block checkpoint, but maintenance-tail checkpoints were not observed.
This does not establish a root mount, userspace, a 30-second timeout, the
exact hang/fault PC, or the cause of later Android recovery. See the
[V160 source and evidence summary](diagnostics/ios16-20F66-v160/README.md).

V160's device result is distinct from its host build and static audits. The
151-patch stack is exported as a diagnostic snapshot; the root board/profile
patch series remain empty, and no clean standard release is claimed.

## Separate USB-function checkpoint — 2026-11-30

The latest G0345D USB-function diagnostic (V115) starts, but its first EP0 OUT
`SetEpConfig` command remains active (`CMDACT=1`, `DALEPENA=0`). USB2 PHY bit 8
was already clear after `Start`; no PHY write was needed. The host did not
enumerate the function, `USB CONFIGURED` was not displayed, and no RAM test
payload was sent. This does not identify the DWC3 completion failure. See the
[sanitized V115 EP0 result](docs/bringup/usb-ep0-v115-20261129.md).

This USB-function test is separate from XNU bring-up and does not advance the
official Stage 5 checkpoint below. The V115 firmware image and original test
photo are intentionally not part of this source publication.

## Earlier XNU checkpoint — 2026-11-21

Official Stage 5 (kernel entry through platform expert) remains in progress,
after early PE return and within WFE/clock initialization. Earlier evidence
supports firmware, menu, payload and DarwinBoot handoff. Stage 6 storage/root
and Stage 7 userland have not been reached.

The latest v9 white WFE entry band and red classifier slot, together with
audited machine code, support real timebase=0, quotient=0 and index=0xffffffff
at pixel stores before the original shift. They do not identify a trap PC,
establish the precise zero-clock cause, prove the final DSB or subsequent
shift/UBSAN path, or establish function return or stability.

v10 reuses the exact v9 kernel and changes only nine ADT u64 fields (ten bytes)
for an isolated MSM8996 64 KiB SoC window adaptation. All seven register ranges
retain their physical addresses and lengths; real 19.2MHz, WFE and UBSAN remain.
Independent FAT/ADT and Windows checks passed. Finalization is
ready-for-temporary-device-test; **v10 has not been device-tested**. See the
[derived v9/v10 summary](docs/bringup/stage5-wfe-v10-20261121.md).

## Sources and readiness

- [diagnostics/ios16-20F66](diagnostics/ios16-20F66/README.md) contains the exact
  46-patch source series, public tools, pins, manifests and sanitized summaries.
- The V160 build-tool delta is pinned to `Yuanchu000I/UniXNU` commit
  `32c313bd7e5fd2d30ff10b96160d94194629cdc3`; its ArmCpu submodule is pinned
  to `Yuanchu000I/ArmCpu` commit `6e835013609aa9ae74b00a61d2b5d0170b7b2c60`.
  These preserve the reviewed source snapshot, not a clean standard release.
- [The root iOS profile](docs/os-profile-proposal/ios-16.5-20F66/) remains a
  separate XNU 8796.101.5 proposal. It did not build v9/v10. Board and profile
  patch lists remain empty; that does not prevent an unpatched CLI build.
- Root patches/xnu/series is empty. The 51 iPadOS 17 patches were retired after
  hash verification; [immutable history remains](docs/ipados17-abandoned.md).
- iPhone10,3 is an OS donor identity, not the target board. Full 20F66
  kernelcache/prelink inputs and component ABI compatibility remain unresolved.
  UFS/BLSP/Adreno selections are probe scaffolds.
- Clean end-to-end reproduction still requires the complete companion firmware
  delta and lawful Apple/OEM inputs. Historical scripts are not a qualified
  standard iOS release recipe.

## Offline validation

~~~sh
python3 scripts/check-repository.py
python3 diagnostics/ios16-20F66/check_export.py
git diff --check
~~~

These source and record checks do not compile a kernel, test a device, qualify
drivers or demonstrate iOS userland. See [publication limits](docs/publication.md).

## Official guides

- [Device format](https://github.com/UniXNU/UniXNU/blob/21d683dff61c66f219f03ab9d8b9249026514788/docs/porting/device-repository.md)
- [Porting records](https://github.com/UniXNU/UniXNU/blob/21d683dff61c66f219f03ab9d8b9249026514788/docs/porting/records.md)
- [Packaging](https://github.com/UniXNU/UniXNU/blob/21d683dff61c66f219f03ab9d8b9249026514788/docs/porting/packaging.md)
- [UEFI separation](https://github.com/UniXNU/UniXNU/blob/21d683dff61c66f219f03ab9d8b9249026514788/docs/porting/uefi-firmware.md)

No binaries, raw ADT, original photos, identifiers/seeds, credentials, private
reports or local absolute paths are distributed. Hardware tests require
separate authorization and may use temporary fastboot boot only.
