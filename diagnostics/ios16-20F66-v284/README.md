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
1. **Touch interaction on `SpringBoard`**: Touch events are now delivered cleanly (`0` drops, `60Hz` VSync, `pathsSeen: 1 2`), yet taps/swipes still leave the desktop visually static and do not launch `Preferences.app`. Next focus is tracing why `SpringBoard` does not react to delivered touch events (hit-testing / `UIKit` gesture dispatch / `SBApplicationController`).
2. **Remaining slow CPU draws**: `1242×2208 ← 0x0 flags=60005` (`858.54 ms` avg, blended solid fill) and `flags=60004` (`121.28 ms` avg, opaque fill) still do direct `IOSurface` accesses.
3. **`chronod` widget daemon**: investigate `initFileURLWithPath: nil string parameter` crash.
4. **`CP_EXEC_CS` compute shader bilinear scaling (`mode=5/6`)** and **fullscreen `1080×2160`** (remove `inset=120`).

## Verification Artifacts (Local, Ignored by Git)
- `v284-rowcache-360s-20261222.log`: `image_sha256: a90c72121a53d051debab1c6969d1d1b4fb24216c1cd3c99735604215940b197`, `cpg_crc32: b012d7a2`, `513` nodes, `0` crashes, `0` dropped events, `vs=5,955`.
- `r02_speed.log` (GPT baseline), `v284-fastlin-360s-20261222.log`, `v283-sel57-360s-20261222.log`, `v283-fbcall-diag-360s-20261222.log`, `v283-vartmp-nochrono-360s-20261222.log`, `v283-chronod-sleepd-360s-20261222.log`, `v283-pkd-touchrec-360s-20261222.log`, `v283-pkd-360s-20261222.log`, `v283-mobile-uid-rbs-360s-20261222.log`.
