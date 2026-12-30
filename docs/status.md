# G0345D port status

Updated 2026-12-30. Target: GREE G0345D / MSM8996, iPhone iOS 16.5 build
20F66 / Darwin 22.5.0.

## R53 UI Polish & Zero-Daemon Native Apps (`Clock`, `Contacts`) checkpoint: 2026-12-30

Volatile RAM boots on G0345D (`flash: false`, strictly RO XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT edits) now render crisp anti-aliased circular/capsule controls with zero ghost glyphs and launch authentic `Calculator`, `Clock` (`MobileTimer`), and `Contacts` (`MobileAddressBook`) live from APFS in zero-daemon mode:

- **UMD circular/9-slice capsule fix (`nm_quad.hpp`, `NativeAdrenoMetalA530.mm`)**: Added `Style::circular`, libm-free disk AA `coverage()`, `circular_shape()` supporting `6/24/36/54`-vertex 9-slice capsules, and stale `_fragTex3` (`A8` glyph texture) clearing before circular/capsule solid draws, eliminating ghost glyphs on `Calculator` buttons and `Settings -> Display & Brightness` `UISwitch` tracks.
- **Zero-daemon 4-app APFS staging & Row-2 touch**: Table-driven `kG53StagedApps[]` and `g53_stage_apfs_app()` stage `Calculator.app`, `Compass.app`, `Contacts.app`, and `MobileTimer.app` live via APFS + DECMPFS Zlib (`fw_links=21`, blocking `PlugIns`/`XPCServices`, zero `/Applications/` wildcard); added Row-2 tap commands `'8'`/`'9'`/`'0'`, automated `UsbRam.c` CPG CRC pin sync (`0x4294b000U / 0xb50829eaU`), and pinned Page 1 `DefaultIconState*.plist`.
- **Verified silicon runs (`R53a`–`R53d`, golden `9c21b23d...`)**: `r53c` verified Home (live analog `Clock` + `Contacts`), crisp AA `Calculator`, and clean `Display & Brightness` `UISwitch` tracks; `r53d` launched **`MobileTimer[23]`** (`World Clock` + 4-tab bar) and **`Contacts[30]`** (light-mode `Back` + rounded search capsule) with `swaps=141 blits=150`, `0` panics, and clean return to `fastboot`.
- **Known non-blocking observations**: `Display & Brightness` top nav bar remains black despite `0xbfbfbfbfU && !style.blend` clear; `Compass.app` stages (`comp_rc=0`) but is filtered from Home Screen by SpringBoard/MobileGestalt capability checks; `Contacts.app` body is intentionally empty without `contactsd`; `backboardd[9]` hits `OS_REASON_JETSAM` and respawns cleanly after ~266–276 s of multi-app switching.
- See [R53 UI polish & native apps summary, drivers, UMD sources, tests & patches](../diagnostics/ios16-20F66-r53/README.md).

## R52 4-Core Kryo SMP (`cpu0..cpu3`) & Live-APFS Benchmark checkpoint: 2026-12-30

Volatile RAM boots on G0345D (`flash: false`, strictly RO XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT edits) now run full iOS 16.5 (`20F66`) on **4/4 Kryo cores (2×Silver + 2×Gold) under uniform XNU `PSET_SMP`**:

- **Auto-fallback SPI-IPI (`R52a`–`R52b`)**: Confirmed MSM8996 TZ drops `ICC_SGI1R_EL1` Self-SGI 0 (`boot_ipi=0`). Implemented two-pass `g52_spi_ipi_setup()` matching UniXNU `ArmCpu.cpp`, automatically selecting **`spi_base=636`** from `GICD_TYPER=0x007f0473` (`max_intids=640`).
- **4/4 cores `step=5` & SMP-safe reboot (`R52c`)**: Added `g52_re_register_boot` in `ml_processor_register()` to skip duplicate `libArmCpu.a` `cpu0` registration count/`kpc_register_cpu()`, promoted secondary cores to `step=5` only after verifying `sgi_rx > 0`, and added IPI core quiesce + `DWC3_DCTL.RUN_STOP` detach + pre-mapped `PS_HOLD` (with `PSCI SYSTEM_RESET` and WDT fallbacks). Verified `[SMP-INFO] init=1 dt_cpus=4 online=4 boot_ipi=1 ipi_mode=1 spi_base=636`, `[SMP-XCALL] cnt=4 mask=0x0000000f`, `cur_cpu=3`, `538` real multi-touch events, `0` panics, and clean automatic return to `fastboot`.
- **Apples-to-apples live-APFS benchmark (`R52d`, vs `R50c` / `R51b`)**: `powerd[6]` **`118.14s → 85.42s → 75.48s`**, `PMIC-BTN` **`122.66s → 88.31s → 83.48s`**, SpringBoard first frame **`236.17s → 190.88s → 170.48s`**, **`Calculator[23]` cold launch `+22.28s → +12.69s → +1.92s` (`11.6×` / `6.6×`)**, UFS `rand4k QD8` **`47.1 → 48.9 → 134.0 MB/s (32,715 IOPS, 2.74×)`**, `seq128k QD8` **`281.8 MB/s`**, `seq512k QD8` **`278.4 MB/s`**, 3-domain dynamic `CpuFreq` governor `mode=3 ok=12 fail=0`, zero regressions across PMIC/APFS/Adreno 530v3/UI.
- See [R52 4-core Kryo SMP summary, drivers, test, tools & patches](../diagnostics/ios16-20F66-r52/README.md).

## R35–R51 Native UFS 2.0, SPMI PMIC, Live Dual-APFS Userland & Kryo `CpuFreq` checkpoint: 2026-12-26

Volatile RAM boots on G0345D (`flash: false`, strictly RO XNU UFS `wr=0`, zero PMIC voltage writes, zero GPT edits) now run XNU `8796.121.2` with **16 authentic `20F66` donor kexts prelinked** (adding `apfs.kext`, `AppleEffaceableStorage`, and `AppleFSCompressionTypeZlib`):

- **Kryo `CpuFreq` + Dynamic Governor (`R51`)**: Read-only QFPROM `bin=0`, `PM8994 S11 = 905 mV` (`OBSRVR` only), Kryo0/1 BHS bypass (`1/1`), `21/21` valid TSENS v2 die sensors (`38–41 °C`). Early-boot glitch-free HW-FSM scaling boosts `APC0` `883 → 1228.8 MHz (+39.1%)`, `CBF` `960 → 1190.4 MHz (+24.0%)`, `APC1` `1017 → 1248.0 MHz (+22.6%)` before `/sbin/launchd`, cutting SpringBoard first frame **`236.2s → 190.9s (-45.3s / -19.2%)`**, `powerd[6]` **`118.1s → 85.4s (-27.7%)`**, and `Calculator[23]` **`+22.3s → +12.7s (-43.0%)`** (`16/16` live transitions, `0` fail, `38.6 °C` max).
- **Live Dual-APFS Userland (`R48`–`R50`)**: Non-destructive `/data/unixnu/{sysos,os}.apfs` on `userdata` via strictly RO 64-bit ext4-extent parser + synthetic GPT wrapper over zero-copy UFS DMA; early-boot `kernel_mount("apfs")` mounts `/mnt/sysos` and `/mnt/os` before `/sbin/launchd` (`sysos_rc=0 os_rc=0`) with DECMPFS Zlib transparency; zero-unintended-daemon RO `mockfs` APFS overlay runs authentic **`powerd[6]`** (lighting up native green charging battery ⚡), launches **`Calculator[23]`** live from APFS, supports **HID Home Button** cross-app switching, and navigates **`Settings → Display & Brightness → < Back → General`** (`TableIcon=0`, `swaps=569`, `0` panics, zero `root-v283.cpg` changes).
- **Native SPMI PMIC Arbiter v2 (`R47`)**: Strict `PMI8994 WLED SINK (3:0xD9)` write-only allowlist (`EE=0`); verified hardware WLED backlight (`CoreBrightness` `512 → 2048 hw=1`, `ok=1`), 4 physical buttons HID (`backboardd` `cli=1`), and real battery/charger `IOPMPowerSource`.
- **Native Strictly RO UFS 2.0 (`R39`–`R46`) & Adreno 530v3 Hardware Bilinear Scaling (`R40`–`R45`)**: UFSHCI v1.1 `CT=0` + Kryo `CNTVCT_EL0` Erratum 1009 immunity; `DME_GET` HS-Gear 2 Rate B; 8-thread QD8 zero-copy DMA **`276.8 MB/s`** (`0` errors, `0` bounces); multi-hole `XNZTAIL1` UEFI transport (11 host tests pass); Adreno 530v3 hardware bilinear scaling cuts full-screen gradient from `1,289.83 ms → 0.00 ms` (`3.5×` faster frames 1–10).
- **Next (`R52`)**: MSM8996 v3.1 4-core SMP bring-up (`cpu0..cpu3`, PSCI `CPU_ON` + GICv3 SGI 0 IPIs).
- See [R35–R51 milestone summary, drivers, tests & patches](../diagnostics/ios16-20F66-r51/README.md).

## V284 live `Preferences.app` ("Settings"), locked 60 FPS Adreno 530v3 GPU & MDP5 BGRA8888 checkpoint: 2026-12-23

- **Live `Preferences.app` foreground with zero crashes (`r31b`–`r34`)**:
  - Expanded stderr logger `g259_note_user_stdio` in `bsd/kern/sys_generic.c`
    (`256 → 2048` B) and symbolized the full 52-frame `First throw call stack`
    (`DSC slide = 0x166a0000`), pinpointing `PreferencesUI+0x7f78`
    (`passbookSpecifier`) returning `nil` for `objects[0]`.
  - Fixed `com.apple.Preferences.plist` mode `0644 → 0444` (`mockfs_rootv2.h:141`
    enforces `0444`/`0555`; gated by `verify_root_v283.py` `n4k_v2_validate rc=0`),
    eliminating the `objects[0]` crash (`r32b_prefs_ui`).
  - Staged authentic `20F66` `PreferencesUI` / `Preferences` / `Settings`
    resources from `096-04088-077.dmg` (`r33_prefs_ui`), then added
    `iconCache@3x.artwork` (`3,204,930` B), `iconCache@2x.artwork` (`1,441,484` B),
    and `PreferencesUI.framework/Localizable.loctable` (`1,211` B) in
    `r34_prefs_ui` (`540 / 544` nodes, `cpg_crc32=3ba37146`).
  - **Real silicon `r34_prefs_ui.log` verified**: `Preferences[22]` cleanly
    transitioned `unspecified -> foreground` (L8345) and stayed alive with
    **zero `NSInvalidArgumentException`, zero `SIGABRT`, and zero watchdog
    kills** (only 2 non-fatal `TableIconMask.png` / `TableIconOutline.png`
    warnings). `FB-BLIT` L10921: `blits=306 wh=1080x2160 bpr=4352 nz=2315264 ctr=0x00ffffff sid=3 inset=0 chroma=859904 hash=faca2c99`.
- **Locked 60 FPS GPU & MDP5 hardware scanout (`r24`–`r30b`)**:
  - 100% full-screen Adreno 530v3 GPU zero-copy (`bpr=4352`, `G5ZM=0`,
    `G5ZC=32/32`) with `GFX3D` RCG raised to `0x503` (300 MHz, `15–16 ms/frame`).
  - MDP5 `VIG0` (`0x00900000`) hardware `BGRA8888` double-buffered scanout at
    `0x84100000` / `0x84b00000` (`R27-FLIP n=288`, `pitch=4352`).
  - `bsd/kern/kern_sig.c` `R29-WD-GUARD` suppressed `0x8badf00d` kills and
    `com.apple.SpringBoard.plist` (`-FBLaunchWatchdogScale 10`,
    `-FBProcessWatchdogScale 10`, `-SBDisableWatchdog YES`) eliminated
    `FBProcessWatchdog` violations (`0`).
- **Permissions, daemons, touch & native `1080×2160` (`r14`–`r22`)**:
  - Writable `/private/var/mobile` and `/private/var/tmp` (`501:501`),
    `CA_FORCE_TIMER=1` 60Hz VSync (`vs=6,409`), Synaptics `QUP v2` zero-error
    multi-touch (`i2cerr=0`), removed custom `IOMFBUUID` to fix `{nan, nan}`
    coordinates, scalar WC `IOSurface` I/O, and native `1080×2160` (`inset=0`).
- **Next**: Fix non-fatal `TableIconMask.png` / `TableIconOutline.png` assets,
  live manual finger touch testing in `Settings` submenus, and monitor the
  remaining `4` free MockFS nodes (`540 / 544`).
- See [V284 milestone summary](../diagnostics/ios16-20F66-v284/README.md).

## V283 desktop, Adreno 530v3 GPU, boot logo & touch checkpoint: 2026-12-21

- **Full-color `SpringBoard` desktop**: status bar (`2:06`), widget cards,
  `Photos` / `App Store` / `Settings`, and Dock (`Phone` / `Safari` /
  `Messages`), zero crashes (`0x53454730: 0`).
- **Adreno 530v3 (`A5XX`) GPU**: `G5OK(1,1,1,1)` verified on real silicon;
  GPU fast-path removes redundant per-draw CPU verify loops (`+32.7%` throughput,
  `DIAG swaps` `5 → 7`, `0` runtime bad draws).
- **Apple boot logo**: replaced all UEFI/kernel probe screens, 12s hold, and
  rainbow bars with black background + `264×324` anti-aliased white Apple logo +
  rounded progress bar (`COM43` serial logging preserved).
- **120Hz 4-finger multi-touch**: `syn@0x4B` (`F01` configured, 32B multi-touch
  read, edge-swipe clamping), `1,875` real events (`pathsSeen: 1 2 3 4`, `0` I2C
  errors) delivered to `SpringBoard.4`.
- **Rootfs `483` nodes**: expanded `payload_off 0x10000 → 0x11000` (within
  `N4K_V3_MAX_NODES = 544`), added `/private/var/mobile/Library/{FrontBoard,
  SpringBoard,ControlCenter}`. Next: writable overlay for `applicationState.db`
  and `RunningBoard` assertion domains plist.
- See [V283 milestone summary](../diagnostics/ios16-20F66-v283/README.md).

## V223–V227 userland & compositor checkpoint: 2026-12-07

Volatile RAM boots on G0345D now execute XNU 8796.121.2 with 13 authentic
20F66 donor kexts prelinked and a RAM-staged MockFS v3 / CPG root filesystem:

- **V223**: `SpringBoard`, `backboardd`, `containermanagerd`, `lsd`, `keybagd`,
  `notifyd`, `amfid`, and `configd` all run simultaneously with **zero crashes**
  (`0` `SIGTRAP`, `0` `SIGABRT`, `0` `SIGSEGV`, 15 live processes).
- **V224–V225**: Live `IOSurfaceRoot` scanner (`cap = 512`) and `1080×1920`
  RGB24 framebuffer CPU blit pipeline verified on hardware; `Swap #1` confirmed
  as `backboardd`'s initial blank/clear swap.
- **V226**: Main-thread unslid stack capture confirmed `backboardd` is idle in
  `CoreFoundation` `CFRunLoopRunSpecific`, while `SpringBoard` is blocked in a
  synchronous `Foundation` `NSXPCConnection` call (`mach_msg2_trap`).
- **V227**: Host-built and offline-verified (`SB F7..F16` + sync XPC payload
  snooper), ready for the next volatile RAM boot.
- See the [sanitized V223–V227 source and progress export](../diagnostics/ios16-20F66-v227/README.md).

## V160 XNU checkpoint: 2026-12-03

The supplemental photograph shows XNU/BSD execution, timer INTID27 handler
entry and return, 35 sampled timer entries/completions, and all 16 sticky
thread-call daemon checkpoints. The selected thread reached a pre-block
checkpoint; maintenance-tail checkpoints 0..5 were not observed. The reused
WAIT494 display is not a fault PC. Root mount, userspace, a 30-second timeout,
the exact hang/fault PC and the later Android recovery cause remain unknown.
See the [sanitized V160 result and patch export](../diagnostics/ios16-20F66-v160/README.md).

The published source snapshot excludes the photo and build artifacts. Host
build/static checks and device observation are separate evidence. The inherited
diagnostic record checker failed on string-valued evidence in both its V159
baseline and V160 candidate; no pass is claimed. Root board/profile patch
series remain empty, and no clean standard release is claimed.

## Companion firmware checkpoint: stage30

The local companion firmware tree now has a host verified G0345D stage30
candidate with an early APSS watchdog recovery window in the actual PrePi entry
path. The first guarded volatile boot accepted the image, dropped the USB
connection for about 25 seconds, and returned to Android ADB for the rest of
the observation window. The [stage30 report](bringup/stage30-early-watchdog-20261130.md)
and [structured device record](evidence/stage30-device-test-20261130.json)
preserve the evidence boundary. The 25-second recovery is earlier than the
120/180-second stage30 watchdog window, so its cause remains unresolved; XNU
entry, watchdog reset reason, and iOS userspace are still unverified.

## Next companion firmware checkpoint: stage31

Stage31 is a host verified follow-up that adds three framebuffer checkpoints to
the DarwinBoot handoff path: before the final ExitBootServices attempt, after
ExitBootServices returns, and immediately before DarwinEnter. Its guarded
volatile boot returned to Android ADB within about 15 seconds and stayed online,
but no screen photo was received and `ro.boot.bootreason` was `unknown`. The
[stage31 report](bringup/stage31-xnu-boundary-watchdog-20261130.md) and
[sanitized device record](evidence/stage31-device-test-20261130.json) preserve
the evidence boundary. XNU entry, watchdog triggering, and iOS userspace
remain unverified.

## Earlier Stage 5 and USB checkpoints

The separate USB-function diagnostic V115 starts but its first EP0 OUT
`SetEpConfig` command remains active, with `DALEPENA=0`. USB2 PHY bit 8 was
clear after `Start`; the host did not enumerate the function and no RAM data
was sent. This does not explain the DWC3 command stall and does not advance
XNU Stage 5. See the [V115 EP0 summary](bringup/usb-ep0-v115-20261129.md).

The official seven-stage process remains in Stage 5 (kernel entry through
platform expert). The current V160 result extends observed execution beyond
the earlier WFE checkpoint into timer/daemon activity, but Stage 5 remains
incomplete; Stage 6 storage/root and Stage 7 userland are unreached.
Local V-number iteration labels are not official stage numbers.

The latest v9 white entry band and red classifier slot support real timebase=0,
quotient=0 and index=0xffffffff at audited pixel stores before the original
shift. They do not prove final DSB, subsequent shift/UBSAN, trap PC, precise
zero-clock cause, function return or stability. Image association lacks an
independent full-image transfer digest. See the
[derived v9/v10 summary](bringup/stage5-wfe-v10-20261121.md).

v10 changes only nine ADT u64 fields (ten bytes), uses
arm-io/ranges=(0,0x60000,0x9fa0000), and preserves every physical address and
length of seven exported reg ranges. Real 19.2MHz, low-address hardware, WFE
and UBSAN remain. It reuses the exact v9 kernel; there was no XNU rebuild or
47th patch. Independent FAT/ADT and Windows fixed-envelope/FD/OEM DTB,
boot-ID and decompression checks passed. Finalization is
ready-for-temporary-device-test. **v10 has not been device-tested**.

| Artifact identity only; binaries excluded | Bytes | SHA-256 |
| --- | ---: | --- |
| v10 image | 79,945,728 | 409f9bf8517294aeca48c5e0401195c19dbf3c75eb36995cea24e81c7e0c173e |
| v9 kernel reused by v10 | 17,961,240 | af1550fdd5e219d54cb49e7a4806dcbfb8ef3778c03b381d4c88647355b94ab2 |

## Source qualification

The [diagnostic export](../diagnostics/ios16-20F66/README.md) publishes the exact
46-patch source series, tools and derived summaries. Private frozen receipts
retain original contents; the curated publication commit is not misrepresented
as the historical build commit. The isolated diagnostic record checker retained
exit 1 with only device.soc must match board.toml; not all official checks passed.

Root XNU 8796.101.5 remains an independent proposal, not the source of v9/v10.
Board and profile patch lists are empty. Component hashes, kernelcache/prelink
inputs and ABI compatibility remain unresolved. The root checker verifies
applicable historical inputs and delegates current integrity to check_export.py;
it does not build a kernel.

| Area | Established scope | Still missing |
| --- | --- | --- |
| Configuration | G0345D identity, separate profile proposal and exact diagnostic export | Complete clean iOS integration |
| Firmware/loader | Prior UEFI/menu/payload/DarwinBoot handoff evidence | Complete companion delta and standard release integration |
| CPU | WFE classifier stores after early PE return | Hardware clock result, timer/IRQ/IPI, secondary cores and sustained scheduling |
| Memory | Bounded framebuffer mapping; preserved seven MMIO physical ranges | Full VM, DMA and SMMU qualification |
| Display | Direct RGB888 diagnostic stores visible | Native presentation, brightness and GPU submission |
| Storage | NativeUfs8996 scaffold selected | Physical transfers, GPT/LUN, APFS/root/Data validation |
| Input/GPU | BLSP/Adreno530 scaffolds selected | Touch reports, GPU submission/fences and frontend |
| Network/cellular/audio/power | Future work recorded | Functional validation |
| Packaging | v10 host FAT/ADT and container audits | Clean standard release with lawful inputs |

## Retired history and verification language

iPadOS 17 work is abandoned. M42/v185 and M71/v213 observations belong to
iPadOS 17.7.11 / XNU 10063.141.1; they never qualify the iOS target. The 51 root
patches were hash-checked against the unchanged historical manifest and removed;
[history remains available](ipados17-abandoned.md).
Earlier [entry](bringup/stage4-entry-20261120.md),
[CPU/bootstrap](bringup/stage5-cpu-mmu-20261120.md) and
[post-MMU](bringup/stage5-postmmu-20261120.md) pages are dated checkpoints whose
then-current next steps are superseded by the v9/v10 summary.

porting.toml uses implemented/planned states. Passing the local record-schema
checker with the pinned fork catalog is not stock upstream catalog acceptance,
hardware certification or a clean release. Original photos, raw ADT, binaries,
seeds, serials, private reports and local absolute paths are excluded. Future
authorized tests use temporary fastboot boot only and never flash partitions.
