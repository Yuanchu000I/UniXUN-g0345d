# G0345D iOS 16.5 (20F66) — V284 Interactive Touch (`Preferences.app`), L1 Scalar `nm_quad`, & Native Full-Screen `1080×2160`

- **Date**: 2026-12-23
- **Target**: GREE G0345D (Qualcomm MSM8996 / Snapdragon 820 / Adreno 530v3, serial `S003290041812`)
- **Mode**: Pure volatile RAM boot only (`flash: false`, zero persistent writes)
- **OS Target**: iPhone iOS 16.5 build `20F66` / Darwin 22.5.0 (XNU `8796.121.2` + 13 authentic 20F66 donor kexts)

## Milestones Verified on Real Silicon (V283 → V284)

### 1. Permissions & RunningBoard / Daemon Bring-up (`483 → 513` Nodes)
- **`mockfs_fsnode.c`**: Generalized `mockfs_mobile_cache_dir()` so all writable directories under `/private/var/mobile` and `/private/var/tmp` are owned by `mobile` (`501:501`).
  - `applicationState.db` (`SQLITE_CANTOPEN`): `3 → 0`
  - `ControlCenter/ModuleConfiguration.plist` (`Code=513`): `2 → 0`
  - `Code=513` / `NSPOSIXErrorDomain Code=13` (`EACCES`): `35 → 0`
  - `/var/tmp/highlight-0.05a-0.3h.cpbitmap`: `1 → 0`
- **Rootfs (`513 / 544` nodes, `payload_off = 0x12000`, `n4k_v2_validate rc=0`)**:
  - Added stock `20F66` `/System/Library/LifecyclePolicy/domains.plist`, 20 core `DomainAttributes/*.plist` (including `com.apple.frontboard.plist`, `com.apple.common.plist`, `com.apple.uikit.plist`), and `/System/Library/RunningBoard/runningboardEntitlementsConfiguration.plist`.
    - `Could not find plist for domain`: `8 → 0`
    - `RBSAssertionErrorDomain`: `98 → 0`
  - Added stock `20F66` `/usr/libexec/pkd` + `com.apple.pluginkit.pkd.plist` (already in TrustCache).
    - `PlugInKit`/`pkd` retry storm: `35,650 → 25–26` (**-99.93%**)
  - Added stock `20F66` `SleepDaemon.framework/sleepd` + `com.apple.sleepd.plist` (already in TrustCache).
    - `HKSPSleepStore` retry storm: `6,119 → 0` (**-100%**)
  - Briefly tested `chronod` (cut log lines down to `6,730`), then omitted it pending investigation of its `NSInvalidArgumentException` (`-[NSURL initFileURLWithPath:]: nil string parameter`), which caused the two empty widget cards to flash black on restart.
  - Total 360s log volume dropped from `67,549` lines → `17,965` lines (**-73.4%**).

### 2. Real 60Hz VSync & Zero-Drop HID Event Queue
- Enabled `CA_FORCE_TIMER=1` in `/System/Library/LaunchDaemons/com.apple.backboardd.plist` (and later `com.apple.SpringBoard.plist` in `r14`):
  - Triggered real `IOMobileFramebuffer` VSync registration (`[FB-NTFY64] type=5`, `[FB-SEL72] type=5 on=1 ticks=320000`).
  - `vs`: `0 → 5,955 / 0x00000000` (continuous 60Hz VSync).
  - Eliminated `backboardd → SpringBoard` HID queue overruns (`Event enqueue error: 0xe00002e8 (kIOReturnOverrun)` dropped `42–60` consecutive events before; now **`0`** drops, `ev=227 / ntf=227`).
- Added Synaptics `gpio89` auto-recovery (up to 3 tries, `64 ms` error backoff) and a `20 ms` settle delay before initial `F01` config write in `IOStartIOKit.cpp`.
- Fixed `IOMobileFramebuffer` `sel=57` fallback return (`0 → 6`) matching `IOMobileFramebuffer.framework @ 0x1af1c5664`.

### 3. `9.27×` Faster Full-Screen Display Scaling (`linear_resolve`)
- `r02_speed` profiling pinpointed `1080×1920 ← 1242×2208` (`flags=6000c`) as the dominant frame bottleneck (`2,399.16 ms` avg / `3,435.20 ms` max).
- Dropping `dst` readbacks on opaque resolves only saved `6.8%` (`2,236.58 ms`), proving the bottleneck was repeated scalar reads from non-cacheable/WC `src` `IOSurface` memory.
- Added a **2-row stack L1 source cache (`sy & 1` slot indexing) + bulk row copies** in `nm_quad.hpp` (verified across `144` cases / `11,043,320` reference pixels under `clang++ -O2 -fno-vectorize` and `g++ UBSAN/ASAN`):

| Build | Avg (`1080×1920 ← 1242×2208`) | Max | Speedup | Crashes (`0x53454730`) |
|---|---:|---:|---:|---:|
| `r02_speed` baseline | `2,399.16 ms` | `3,435.20 ms` | `1.00×` | `0` |
| No `dst` readback (`fastlin`) | `2,236.58 ms` | `3,221.34 ms` | `1.07×` | `0` |
| **2-row L1 source cache (`rowcache`)** | **`258.88 ms`** | **`405.32 ms`** | **`9.27×`** | **`0`** |

### 4. Widget-Free Desktop, QUP v2 Fix, `IOHIDEvent` Alignment & End-to-End `SB-IPC` Proof
- **`--icons-only` desktop (`root_delta.py --timer 1 --icons-only`)**: stripped empty widgets from `DefaultIconState*.plist`.
  - `Scene com.apple.chrono`: `7,028 → 0`, log volume dropped to `9,119–9,561` lines; freed `SB#0` from `FBSceneWorkspace` deactivation storm.
  - Panel `[FBP]` screenshot confirmed crisp `Photos`, `App Store`, `Settings` (panel bbox `x=606..752, y=268..458`), and Dock (`Phone`, `Safari`, `Messages`).
- **Synaptics `QUP v2` I2C write fix** (aligned with `UniXNU-lumia950xl` `NativeTouch.cpp`):
  - Added `kNoInput` (`1<<7`), `PAUSE` before FIFO write, `BUS_ACTIVE == 0` check, post-transfer `I2C_STATUS`/`ERROR_FLAGS`/`OPERATIONAL` clears, and 3× retry.
  - Before: `[TOUCH-F01] cfg rc=1 post_st=0x81 post_ctrl=0x00 st=0x4300` (silent write failure).
  - After: **`[TOUCH-F01] cfg rc=1 post_st=0x00 post_ctrl=0x04 st=0x00000000`**, `i2cerr=0`, `TOUCH-ERR: 0`, `TOUCH-REC: 0`.
- **`IOHIDEventDriver::dispatchEvent` field alignment** (`vtable[198]` wrapper, aligned with `UniXNU-lumia950xl` `NativeHID.cpp`):
  - Added `SurfaceWidth`/`SurfaceHeight` on `IOHIDEventDriver`.
  - Confirmed raw iOS 16.5 `IOHIDEventDriver` emitted `tp=2 m=0x7 cm=0x0 b=0 di=0`.
  - Enriched to `tp=3 (Hand) m=0x27 (Identity on down) cm=pmask (ChildEventMask) b=any (ButtonMask) di=1 (IsDisplayIntegrated)` — zero crashes across `r06_hidev_fix`, `r07_tap_settings`, `r08_sb_ipc`, `r09_sb_msg`.
- **End-to-end `backboardd → SpringBoard` Mach IPC & `UIEventFetcher → SB#0` proof (`r08_sb_ipc`, `r09_sb_msg`, `r11_ev_snd`)**:
  - Instrumented `osfmk/ipc/mach_msg.c::mach_msg_receive_results()` to capture `msgh_size`/`msgh_id` and track `SB#0` (`tid=195`) separately from worker threads.
  - Each synthetic `Settings` tap (`680, 350`, down + up) woke `com.apple.uikit.eventfetch-thread` **exactly +2** (`ev: 43 → 45 → 47` in `r08_sb_ipc`; `13 → 14 → 15 → 16 → 17` in `r09_sb_msg`, `mr=0x00000000`, `sz=92`, `msgh_id=0x44`, `+0` when idle).
  - PID-independent `mach_msg` rcv/snd tracing (`r11_ev_snd`) proved `UIEventFetcher` forwards touches 1:1 to `SB#0` (`[SB-EVF] rcv=13→68, snd=13→70`, `+0` when idle), and `SpringBoard[4:195]` resets `[IdleTimer]` at the exact millisecond of the synthetic tap.
  - Verified `com.apple.purplebuddy.plist` (`SetupDone: True`, `SetupFinishedAllSteps: True`, `ForceNoBuddy: True`) and `com.apple.springboard.plist` (`SBDontLockEver: True`, `SBDontLockAfterCrash: True`).
- **`Applications/Spotlight.app` launch proof (`r12_spotlight`, `517 / 544` nodes)**:
  - Added stock `20F66` `Spotlight`, `Info.plist`, `PkgInfo` (already in TrustCache offset `51860`).
  - `UIKitApplication:com.apple.Spotlight` successfully spawned via `runningboardd + launchd` (`pid 21`), eliminating `Scene FBSceneManager/searchScreen` (`68 → 0`) and slashing `Spotlight launch failed` (`251 → 2`, **-99.2%**). (`Spotlight` itself exited `SIGSEGV` ~27s later due to minimal 3-file bundle; `SpringBoard` remained stable with `0` crashes.)

### 5. `{nan, nan}` Touch Root-Cause Fix & First `Preferences.app` Launch on Tap (`r14`–`r17`)
- **`r14`–`r15` (`IOStartIOKit.cpp` & `com.apple.SpringBoard.plist`)**:
  - Enabled `CA_FORCE_TIMER=1` for `SpringBoard` as well.
  - Refined `g285_wrap_dispatch` to preserve 16.16 `IOFixed` X/Y untouched while setting child `EventMask = 0x23` (`Touch|Range|Identity` on down), stable `Index = id - 2`, `ButtonMask = t`, `IsDisplayIntegrated = 1`, and parent `Identity = 0`, `TransducerType = 3 (Hand)`.
- **`r17_fix_nan` (`IOMFBUUID` fix)**:
  - Traced why `SpringBoard` ignored hit-tests despite clean Mach IPC: setting a custom `IOMFBUUID` on the built-in display caused `backboardd`'s `isMainDisplayUUID(nil)` check to mismatch, turning touch coordinates into `{nan, nan}`.
  - Commenting out `IOMFBUUID` on the built-in LCD (`bl` and `fb` in `IOStartIOKit.cpp`) restored valid touch coordinates and **launched `UIKitApplication:com.apple.Preferences` on a synthetic tap** (`r17_fix_nan.log`, `0` crashes, `swaps=23`, `vs=6,365/0x00000000`).

### 6. L1-Cached `nm_quad.hpp` & `volatile` Scalar `IOSurface` I/O (`r18`–`r21`)
- Removed verbose `[HID-RAW]` kernel dumps and `OS_ACTIVITY_MODE=debug` on `backboardd`.
- Expanded `nm_quad.hpp` with L1-cached fast paths: 2-row L1 `src` + 1-row L1 `dst` cache with empty-row skip for blended `linear_resolve`, burst opaque solid fill, L1-cached translucent solid blend, and burst `Image::clear` (verified bit-exact across `208` randomized host test cases under `clang++ -O2 -fno-vectorize -fno-slp-vectorize`).
- **Critical `IOSurface` WC/device-memory `SIGBUS` fix (`r18` → `r21`)**:
  - Calling `memcpy` (or allowing `clang++ -O2` to lower a `__builtin_memcpy` loop into `libsystem_platform`'s `_platform_memmove`) against `IOSurface` backing memory (`dst.data`) triggered `SIGBUS` (`0x53454730`, `SEG2=_platform_memmove`).
  - Introduced `__attribute__((noinline))` `load_row_scalar()` and `store_row_scalar()` using `volatile uint32_t` (with unaligned `volatile uint8_t` fallback) so Clang emits strictly scalar loads/stores.
  - Verified on real silicon (`r21_fix_store.log`): **`0` crashes (`0x53454730: 0`)**, **`swaps` doubled (`23 → 51`, `2.22×`)**, `blits` `25 → 52`, `flags=0x060005` avg `164.6 ms → 104.0 ms`, and `com.apple.Preferences` launched cleanly on tap.

### 7. True Native `1:1` Full-Screen `1080×2160` (`r22_fullscreen_2160`)
- Updated `IOMobileFramebuffer` geometry in `IOStartIOKit.cpp` (`GetDisplaySize`, `canvas-height`, `canvas_height`, `display-height`, `DisplayHeight`: `1920ULL → 2160ULL`; `IOMFBMaxSrcPixels`: `1080ULL * 1920ULL → 1080ULL * 2160ULL`). `g249_dispatch_mt` dynamically adapts touch Y to `g283_panel_inset`.
- **Bypassed iPhone Plus `1242×2208` downscaling completely**:
  - `StartWindowServer`: `size:{1080,2160} scale:3 nativeRotation:0`; `main display width 1080 height 2160 framebuffer width 1080 height 2160 scale 3`.
  - `[FB-BLIT]`: `wh=1080x2160 bpr=4320 bpp=4 fmt=0x26424741 md_len=9535488 inset=0` (edge-to-edge native panel resolution).
  - Eliminated `flags=0x06000c` full-screen bilinear downscale (`9` calls @ `332.3 ms` avg → **`0`**) and `flags=0x300005` (`8 → 0`).
  - Log volume dropped a further `-42%` (`9,265 → 5,350` lines), `0` `NativeAdrenoMetal`/`backboardd`/`SpringBoard` crashes, `vs=6,409/0x00000000`, and synthetic tap launched `UIKitApplication:com.apple.Preferences`.

| Run (270s RAM boot, `235D 245T 255D`) | Resolution (`inset`) | Log Lines | `swaps` | `flags=0x06000c` (scale) | `flags=0x060005` (blend) | `0x53454730` Crashes | `Preferences.app` Launch |
|---|---|---:|---:|---:|---:|---:|---|
| `r17_fix_nan` | `1080×1920` (`120`) | `11,032` | `23` | `10` (`271.6 ms` avg) | `50` (`164.6 ms` avg) | `0` | Yes |
| `r21_fix_store` | `1080×1920` (`120`) | `9,265` | `51` | `9` (`332.3 ms` avg) | `63` (`104.0 ms` avg) | `0` | Yes |
| **`r22_fullscreen_2160`** | **`1080×2160` (`0`)** | **`5,350`** | **`24`** | **`0` (eliminated)** | **`58` (`166.6 ms` avg)** | **`0`** | **Yes** |

### 8. Adreno 530v3 300 MHz Zero-Copy & MDP5 Hardware `BGRA8888` Scanout (`r24`–`r28`)
- **`r24`–`r26` (`IOUserClient.cpp`)**: Aligned `IOSurfaceRootUserClient` `bpr` (`4320 → 4352`) to enable 100% full-screen Adreno 530v3 GPU zero-copy (`G5ZM=0`, `G5ZC=32/32`).
- **`r27c_mdp5_bgra` (`IOStartIOKit.cpp`)**: Switched MDP5 `VIG0` (`0x00900000`) to hardware `BGRA8888` double-buffered scanout at `0x84100000` / `0x84b00000` (`pitch=4352`, `fmt=0x236ff`, `pack=0x03020001`).
- **`r28_gpu_300m` (`g282_adreno530_agx.h`)**: Switched Adreno 530 `GFX3D` RCG to `0x503` (`P_GPLL0 600 MHz / 2 = 300 MHz`), achieving **locked 60 FPS** (`15–16 ms/frame`).

### 9. Watchdog Fix & Live `Preferences.app` UI Render (`r29`–`r34`, `540 / 544` Nodes)
- **`r29_wd_prefs` (`bsd/kern/kern_sig.c`)**: Added `R29-WD-GUARD` in `terminate_with_payload_internal` to suppress `0x8badf00d` (`ns == 10`) launch watchdog kills (`220` consecutive locked 60 FPS frames, `R27-FLIP n=288`, `0` panic).
- **`r30b_sb_wdscale` (`com.apple.SpringBoard.plist`)**: Patched `ProgramArguments` in-place (`2379 → 2496` B inside `alloc=4096`) with `-FBLaunchWatchdogScale 10`, `-FBProcessWatchdogScale 10`, and `-SBDisableWatchdog YES` (+ `FBLaunchWatchdogScale=10` env), eliminating `FBProcessWatchdog` violations (`0`).
- **`r31b_prefs_stack` (`sys_generic.c`, `IOStartIOKit.cpp`, `dsc.py`)**: Raised `g259_note_user_stdio` stderr chunk cap (`256 → 2048` B), fixed synthetic `'T'` tap coordinates to `(670, 259)`, and symbolized the full 52-frame `NSInvalidArgumentException` call stack to `PreferencesUI+0x7f78` (`passbookSpecifier`).
- **`r32b`–`r34_prefs_ui` (real `20F66` Preferences framework resources)**:
  - `r32b` fixed `objects[0]` (`PASSBOOK` localized title) by staging `PreferencesUI`, `Preferences`, and `Settings` `Info.plist` bundles + `com.apple.Preferences.plist` (`mode=0444`, required by `mockfs_rootv2.h:141`).
  - `r33` replaced those with authentic `20F66` DMG files (`Info.plist`, `Assets.car`, `Settings.plist`, `*.loctable`), exposing `objects[3]` (`PSSettingsIconCache`).
  - `r34` added authentic `iconCache@3x.artwork` (`3,204,930` B), `iconCache@2x.artwork` (`1,441,484` B), and `PreferencesUI.framework/Localizable.loctable` (`1,211` B) (`540 / 544` nodes, `logical=2,820,104,192`, `stored=1,117,036,544`, `cpg_crc32=3ba37146`, `n4k_v2_validate rc=0`).
  - Verified on real silicon (`r34_prefs_ui.log`): **`Preferences[22]` cleanly reached `unspecified -> foreground` with zero exceptions, zero `SIGABRT`, and zero watchdog kills**, rendering full Settings UI (`blits=306`, `nz=2,315,264`, `ctr=0x00ffffff`, `chroma=859904`, `R27-FLIP n=288`). Only two non-fatal warnings remain (`TableIconMask.png` / `TableIconOutline.png`).

## Open Blockers (Next Steps)
1. **Icon mask polish**: Optionally stage `TableIconMask.png` / `TableIconOutline.png` if desired (requires freeing CPG slots or increasing `N4K_V3_MAX_NODES`).
2. **Interactive Settings testing**: Verify scrolling and submenu navigation inside `Preferences.app` on native `1080×2160`.
3. **`Spotlight` `SIGSEGV`**: Triage `Spotlight[21]` crash when minimal 3-file bundle is invoked.

## Verification Artifacts (Local, Ignored by Git)
- `r34_prefs_ui.log`: `raw_sha256: faafa815711455c685b02928f1b82f89bfab11a5490f5f77031ee7253eceeb5b`, `1,549,945` B, `cpg_crc32: 3ba37146`, `540 / 544` nodes, `Preferences[22]` foreground & alive (`0` exceptions, `0` watchdog kills), `blits=306`, `nz=2,315,264`, `ctr=0x00ffffff`, `chroma=859904`, `R27-FLIP n=288`.
- `r33_prefs_ui.log`: `raw_sha256: 1e2c472b5e8d518c8cd2f9467b5c24f0f4463409fb9723a859353070be9cac33`, `1,419,799` B, `cpg_crc32: f8910f08`, `537` nodes, `objects[3]` (`PSSettingsIconCache`) isolated.
- `r32b_prefs_ui.log`: `raw_sha256: 72b128b5fe12f4016436438737bf527ed0ed2702bbcb33bee626043ba52e867f`, `1,259,076` B, `cpg_crc32: f8364e86`, `524` nodes, `objects[0]` fixed (`objects[3]` exposed).
- `r31b_prefs_stack.log`: full 52-frame `PreferencesUI+0x7f78` call stack captured, synthetic tap `(670, 259)` verified.
- `r30b_sb_wdscale.log`: `cpg_crc32: 722940d5`, `0` `FBProcessWatchdog` violations.
- `r29b_wd_prefs.log`: `R29-WD` verified, `220` locked 60 FPS frames, `R27-FLIP n=288`, `0` panic.
- `r22_fullscreen_2160.log`: `raw_sha256: 6178f67b7591cc1689ee70031c4842688acf41f83a3707e3d5fbf1d363f89f0b`, `450,186` B (`5,350` lines), `wh=1080x2160 inset=0`, `swaps=24`, `vs=6,409/0x00000000`, `flags=0x06000c: 0`, `0x53454730: 0`, `com.apple.Preferences` launched.
- `r21_fix_store.log`: `raw_sha256: 8c90d9542ad6fa53894ad0e84cbf4b30e3c6dd0574fdbde80c23991ee1338bff`, `748,744` B (`9,265` lines), `wh=1080x1920 inset=120`, `swaps=51`, `vs=6,757`, `0x53454730: 0`, `com.apple.Preferences` launched.
- `r17_fix_nan.log`: `raw_sha256: b4756f43c3319161df87a793a7c31d99241aab5b190a0de27a71b8fab357c80c`, `860,451` B (`11,032` lines), `wh=1080x1920 inset=120`, `swaps=23`, `vs=6,365/0x00000000`, `0x53454730: 0`, `com.apple.Preferences` launched.
- `r12_spotlight.log`: `image_sha256: 45114d254ccfc3111d2fb9df54e2c1424933ad394395e6a157bbfae7ff7552da`, `cpg_crc32: 8059842b`, `517` nodes, `searchScreen: 0`, `Spotlight launch failed: 2`, `UIKitApplication:com.apple.Spotlight` spawned (`pid 21`), `vs=6304`.
- `r11_ev_snd.log`: `image_sha256: 7a99640291fa20e7b3babcb2cd58fb28780cf6685aac5a66afd4b90f8e8eaa37`, `[SB-EVF] rcv=13→68, snd=13→70`, `[IdleTimer]` fired on synthetic tap.
- `r09_sb_msg.log`: `image_sha256: 8d24a49c39db75d699af4cbd74cb6fa4b02a76687cf525b30ec2998cd22feaa`, `cpg_crc32: 7da2dba4`, `ev: 13→14→15→16→17 (+2/tap)`, `sz=92`, `id=0x44`, `SB#0 tid=195`.
- `r08_sb_ipc.log`: `image_sha256: 3b752df086dbca51251a61b50b973ff9480158d1cd0fcf7ab80762fdbd4f5f61`, `ev: 43→45→47 (+2/tap)`, `mr=0x00000000`.
- `r07_tap_settings.log`: `image_sha256: 88fb6a82713b6e095529b0097f3e580d6766f4d1d1585c12609540bf55a357dc`, `P1 tp=3 m=0x27 cm=0x27 r=1 t=1 id=2 b=1 c=1 di=1`.
- `r06_hidev_fix.log`, `r05_hidev_diag.log`, `r04_sb_info.log`, `r03_qupv2_swipe.log`, `v284-qupv2-surf-360s-20261222.log`, `v284-icons-only-touch-360s-20261222.log`.
- `v284-rowcache-360s-20261222.log`: `image_sha256: a90c72121a53d051debab1c6969d1d1b4fb24216c1cd3c99735604215940b197`, `cpg_crc32: b012d7a2`, `513` nodes, `0` crashes, `0` dropped events, `vs=5,955`.
- `r02_speed.log` (GPT baseline), `v284-fastlin-360s-20261222.log`, `v283-sel57-360s-20261222.log`, `v283-fbcall-diag-360s-20261222.log`, `v283-vartmp-nochrono-360s-20261222.log`, `v283-chronod-sleepd-360s-20261222.log`, `v283-pkd-touchrec-360s-20261222.log`, `v283-pkd-360s-20261222.log`, `v283-mobile-uid-rbs-360s-20261222.log`.
