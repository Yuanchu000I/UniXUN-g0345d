# G0345D iOS 16.5 (20F66) — V284 60Hz VSync, Zero-Drop Touch, LifecyclePolicy/pkd/sleepd & 9.27× Faster Scaling

- **Date**: 2026-12-22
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
- Enabled `CA_FORCE_TIMER=1` in `/System/Library/LaunchDaemons/com.apple.backboardd.plist`:
  - Triggered real `IOMobileFramebuffer` VSync registration (`[FB-NTFY64] type=5`, `[FB-SEL72] type=5 on=1 ticks=320000`).
  - `vs`: `0 → 5,955 / 0x00000000` (continuous 60Hz VSync).
  - Eliminated `backboardd → SpringBoard` HID queue overruns (`Event enqueue error: 0xe00002e8 (kIOReturnOverrun)` dropped `42–60` consecutive events before; now **`0`** drops, `ev=227 / ntf=227`).
- Added Synaptics `gpio89` auto-recovery (up to 3 tries, `64 ms` error backoff) and a `20 ms` settle delay before initial `F01` config write in `IOStartIOKit.cpp`.
- Fixed `IOMobileFramebuffer` `sel=57` fallback return (`0 → 6`) matching `IOMobileFramebuffer.framework @ 0x1af1c5664`.

### 3. `9.27×` Faster Full-Screen Display Scaling (`linear_resolve`)
- `r02_speed` profiling pinpointed `1080×1920 ← 1242×2208` (`flags=6000c`) as the dominant frame bottleneck (`2,399.16 ms` avg / `3,435.20 ms` max).
- Dropping `dst` readbacks on opaque resolves only saved `6.8%` (`2,236.58 ms`), proving the bottleneck was repeated scalar reads from non-cacheable/WC `src` `IOSurface` memory.
- Added a **2-row stack L1 source cache (`sy & 1` slot indexing) + bulk row `memcpy`** in `nm_quad.hpp` (verified across `144` cases / `11,043,320` reference pixels under `clang++ -O2 -fno-vectorize` and `g++ UBSAN/ASAN`):

| Build | Avg (`1080×1920 ← 1242×2208`) | Max | Speedup | Crashes (`0x53454730`) |
|---|---:|---:|---:|---:|
| `r02_speed` baseline | `2,399.16 ms` | `3,435.20 ms` | `1.00×` | `0` |
| No `dst` readback (`fastlin`) | `2,236.58 ms` | `3,221.34 ms` | `1.07×` | `0` |
| **2-row L1 source cache (`rowcache`)** | **`258.88 ms`** | **`405.32 ms`** | **`9.27×`** | **`0`** |

## Open Blockers (Next Steps)
1. **`SpringBoard` / `UIKit` userland after `UIEventFetcher`**: The entire hardware → I2C → HID → `backboardd` → `SpringBoard` Mach IPC path is now verified end-to-end (exact `+2` wakeups per tap on `com.apple.uikit.eventfetch-thread`, `mr=0x00000000`), yet taps dead-center on `Settings` (`680, 350`) still do not launch `/Applications/Preferences.app` (confirmed present in `root-v283.cpg`). Next focus is tracing `UIEventFetcher` → `UIWindow` hit-testing / `SBIconController` and the `Spotlight` (`searchScreen`) retry loop.
2. **Remaining slow CPU draws**: `1242×2208 ← 0x0 flags=60005` (`858.54 ms` avg, blended solid fill) and `flags=60004` (`121.28 ms` avg, opaque fill) still do direct `IOSurface` accesses.
3. **`chronod` widget daemon**: investigate `initFileURLWithPath: nil string parameter` crash.
4. **`CP_EXEC_CS` compute shader bilinear scaling (`mode=5/6`)** and **fullscreen `1080×2160`** (remove `inset=120`).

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
  - Eliminated `searchScreen` retry storm as the blocker for `SpringBoard` icon taps.

## Verification Artifacts (Local, Ignored by Git)
- `r12_spotlight.log`: `image_sha256: 45114d254ccfc3111d2fb9df54e2c1424933ad394395e6a157bbfae7ff7552da`, `cpg_crc32: 8059842b`, `517` nodes, `searchScreen: 0`, `Spotlight launch failed: 2`, `UIKitApplication:com.apple.Spotlight` spawned (`pid 21`), `vs=6304`.
- `r11_ev_snd.log`: `image_sha256: 7a99640291fa20e7b3babcb2cd58fb28780cf6685aac5a66afd4b90f8e8eaa37`, `[SB-EVF] rcv=13→68, snd=13→70`, `[IdleTimer]` fired on synthetic tap.
- `r09_sb_msg.log`: `image_sha256: 8d24a49c39db75d699af4cbd74cb6fa4b02a76687cf525b30ec2998cd22feaa`, `cpg_crc32: 7da2dba4`, `ev: 13→14→15→16→17 (+2/tap)`, `sz=92`, `id=0x44`, `SB#0 tid=195`.
- `r08_sb_ipc.log`: `image_sha256: 3b752df086dbca51251a61b50b973ff9480158d1cd0fcf7ab80762fdbd4f5f61`, `ev: 43→45→47 (+2/tap)`, `mr=0x00000000`.
- `r07_tap_settings.log`: `image_sha256: 88fb6a82713b6e095529b0097f3e580d6766f4d1d1585c12609540bf55a357dc`, `P1 tp=3 m=0x27 cm=0x27 r=1 t=1 id=2 b=1 c=1 di=1`.
- `r06_hidev_fix.log`, `r05_hidev_diag.log`, `r04_sb_info.log`, `r03_qupv2_swipe.log`, `v284-qupv2-surf-360s-20261222.log`, `v284-icons-only-touch-360s-20261222.log`.
- `v284-rowcache-360s-20261222.log`: `image_sha256: a90c72121a53d051debab1c6969d1d1b4fb24216c1cd3c99735604215940b197`, `cpg_crc32: b012d7a2`, `513` nodes, `0` crashes, `0` dropped events, `vs=5,955`.
- `r02_speed.log` (GPT baseline), `v284-fastlin-360s-20261222.log`, `v283-sel57-360s-20261222.log`, `v283-fbcall-diag-360s-20261222.log`, `v283-vartmp-nochrono-360s-20261222.log`, `v283-chronod-sleepd-360s-20261222.log`, `v283-pkd-touchrec-360s-20261222.log`, `v283-pkd-360s-20261222.log`, `v283-mobile-uid-rbs-360s-20261222.log`.
