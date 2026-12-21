# G0345D iOS 16.5 (20F66) — V283 Full-Color Desktop, Adreno 530v3 GPU, Apple Boot Logo & 120Hz Multi-Touch

- **Date**: 2026-12-21
- **Target**: GREE G0345D (Qualcomm MSM8996 / Snapdragon 820 / Adreno 530v3, serial `S003290041812`)
- **Mode**: Pure volatile RAM boot only (`flash: false`, zero persistent writes)
- **OS Target**: iPhone iOS 16.5 build `20F66` / Darwin 22.5.0 (XNU `8796.121.2` + 13 authentic 20F66 donor kexts)

![G0345D iOS 16.5 SpringBoard desktop](stable-final.png)

## Milestones Verified on Real Silicon (V244 → V283)

### 1. Full-Color iOS 16.5 `SpringBoard` Desktop
- Fixed `QuartzCore` vertex stride (`32 → 48` bytes: `float4 pos, float4 uv, half4 color`) in `NativeAdrenoMetalA530.mm`.
- Fixed `IOSurface` `bytesPerRow` 4× stride bug (`1280 → 5120`, `1152 → 4608`) and `RGBA8 (70)` ↔ `BGRA8 (80)` channel swap in `nm_quad.hpp`.
- Fixed `SIGBUS (0x0a)` caused by NEON `ldp q`/`stp q` vectorization on unaligned `IOSurface` mappings by compiling `NativeAdrenoMetal` with `-fno-vectorize -fno-slp-vectorize`.
- Live desktop renders full-color status bar (`2:06` + low-battery icon), two rounded widget cards, `Photos` / `App Store` / `Settings` icons (`168×168`), and rounded Dock (`Phone` / `Safari` / `Messages`) with `0` crashes (`0x53454730: 0`).

### 2. Adreno 530v3 (`A5XX`) Hardware GPU Pipeline & Fast-Path
- Fixed inverted alignment check in `nm_a530_transport.inc` (`!(va & 3U)` → `(va & 3U)`), enabling `CP_MEM_WRITE` across all BOs/pages.
- Boot self-test passed pixel-for-pixel on real silicon: **`G5OK(fill=1, copy=1, blend=1, ready=1)`**.
- Removed redundant per-draw CPU guard-fill and software re-rasterize verification after `G5OK` passes (kept strict boot self-test and replaced row `memcpy` with 4-byte scalar copies to avoid `_platform_memmove` alignment faults on GPU-mapped memory):
  - Same 360s RAM boot window: log lines `74,344 → 98,653` (**+32.7%**), `DIAG swaps` `5 → 7` (**+40%**), `0` runtime bad draws (`G5ER=0`, `0x53454730=0`).
  - `CP_EXEC_CS` compute-shader bilinear scaling (`mode=5/6`) still fails boot self-test (`actual=0x00000000`) and safely falls back to CPU.

### 3. Clean Apple Boot Logo & Progress Bar
- Removed UEFI/kernel on-screen probe overlays (`v282 BLIT`, `V38 pageout`, `FRAMES`, `ENTRY PC`), `12 HANDOFF IN 1 s - PHOTO NOW` stall, `Entry.S` rainbow handoff bars, and `start.s` green marker bar.
- Replaced with a pure-black screen + centered `264×324` 4× supersampled anti-aliased white Apple logo (3.3 KB RLE header) + rounded progress bar (`18% → 24% → 30%` UEFI, `45% → 75%` kernel via `at s1e1w`-validated framebuffer writes).
- Preserved **100% of `COM43` serial logging** and `.Lv153_exception` crash bar.
- Verified live: `test_firmware.py` `11/11` pass, `DarwinEnter` pinned (`4592` B, SHA-256 `0b80c317...`), boot reaches desktop ~12s faster.

### 4. Real Hardware Synaptics DSX/RMI4 120Hz 4-Finger Multi-Touch
- Verified against device DT (`g0345d-live.dts`, `i2c@75ba000`, `gpio87/88` I2C, `gpio89` reset, `gpio125` IRQ) and added auto-probe (`syn@0x4B` and `nvt@0x62`).
- Confirmed live silicon IC is **Synaptics DSX/RMI4 @ `0x4B`** (`pdt=3`, `F34`, `F01 data=0x04 ctrl=0x0d`, `F12 data=0x06`, `dev_st=0x81`).
- Added `g248_i2c_write_reg()` (`QUP_TAG_V2_DATAWR_STOP = 0x83`), configured `F01`, removed `[TOUCH-RAW]` spam, upgraded to **4-finger multi-touch** (single 32B I2C read), fixed edge-swipe clamping (`y < inset` / `y > end_y`), and added adaptive polling (`8 ms` active / `16 ms` idle).
- Live 360s verification: **`1,875` real finger events** (`hr=0x00000000`, `0` I2C errors), `backboardd` `touchstats` confirmed **`pathsSeen: 1 2 3 4`**, `down: 156, up: 156` delivered directly to `SpringBoard.4`.

### 5. Rootfs Expansion (`483` Nodes) & App Launch Diagnosis
- Expanded MockFS v3 `root-v283.cpg` from `480 → 483` nodes (`payload_off 0x10000 → 0x11000`, within `N4K_V3_MAX_NODES = 544`, `n4k_v2_validate rc=0`) and added `/private/var/mobile/Library/{FrontBoard,SpringBoard,ControlCenter}` (`0755`).
- Verified `/Applications/Preferences.app/Preferences` (232 KB), `MobileSafari`, `MobileSlideShow`, and `AppStore` are present in rootfs and trusted in `trustcache` (`in_tc=True`).
- Measured `Settings` icon hitbox in `stable-final.png`: `x=606..750, y=756..950` (center `678, 853`), matching live taps (`x=665..742, y=791..875`).

## Open Blockers (Next Steps)
1. **Writable `/private/var/mobile/Library` overlay**: `mockfs` root is read-only — `ControlCenter/ModuleConfiguration.plist` moved from `Code=4 (ENOENT)` to `Code=513 (EPERM)`, and `/var/mobile/Library/FrontBoard/applicationState.db` still fails with SQLite error `14 (SQLITE_CANTOPEN)`.
2. **`RunningBoard` assertion domain plist**: `SpringBoard` logs `RBSAssertionErrorDomain Code=2 ("Could not find plist for domain attribute")` and `RBSRequestErrorDomain Code=5 ("Unable to execute launch request")`. Needs stock `20F66` `RunningBoardServices` domain plist so `runningboardd` can launch `Preferences.app`.
3. **`CP_EXEC_CS` compute shader bilinear scaling (`mode=5/6`)**: boot self-test returns `0x00000000` (currently falls back to CPU).
4. **Fullscreen `1080×2160` display scaling**: active scanout is `1080×1920` centered with `inset=120`.
