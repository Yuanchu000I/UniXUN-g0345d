# G0345D iOS 16.5 (20F66) — R53 UI Circular/9-Slice Capsule Polish & Zero-Daemon Native Apps (`Calculator`, `Clock`, `Contacts`)

- **Date**: 2026-12-30
- **Target**: GREE G0345D (Qualcomm MSM8996 v3.1 / Adreno 530v3 / PM8994 rev 2.0 / PMI8996 rev 1.1)
- **OS Target**: iPhone iOS 16.5 build `20F66` / Darwin 22.5.0 (XNU `8796.121.2` + 16 authentic 20F66 donor kexts prelinked)
- **Mode**: Pure volatile RAM boot only (`flash: false`), strictly read-only XNU UFS (`wr=0`), strictly WLED-allowlisted SPMI PMIC (`3:0xD9` only; zero PMIC voltage writes), zero GPT/partition edits, `-fno-vectorize -fno-slp-vectorize` preserved on all kernel objects.

This directory exports the updated R53 zero-daemon VFS overlay/app-staging and serial-input driver headers (`drivers/`), UMD circular/9-slice capsule sources (`umd/`), offline ASan/UBSan unit tests (`tests/`), and round-trip verified incremental patches from `r39` (`patches/`).

## Key Changes

1. **UMD `NativeAdrenoMetal` Circular/9-Slice Capsule Rendering (`umd/nm_quad.hpp`, `umd/NativeAdrenoMetalA530.mm`)**:
   - Added `Style::circular`, libm-free disk anti-aliasing `coverage()`, `circular_shape()` supporting `6/24/36/54`-vertex (9-slice capsule/rounded rect) geometry, `is_outer_corner_quad()`, and `signed_unit_bounds()`.
   - Cleared stale non-surface `_fragTex3` (`A8` glyph texture) before circular/capsule solid draws, eliminating ghost glyphs on `Calculator` buttons and `Settings -> Display & Brightness` `UISwitch` tracks.
   - Removed temporary `'RCIR'` / `'RFXD'` diagnostics; added a `v[0].color == 0xbfbfbfbfU && !style.blend` light clear (`0xfff4f4f7U`).
2. **Kernel Zero-Daemon 4-App Expansion & Row-2 Touch Commands (`drivers/g49_vfs_overlay_core.h`, `drivers/g41_native_ufs8996.h`, `drivers/g259_dwc3_serial.h`)**:
   - Table-driven `kG53StagedApps[]` and `g53_stage_apfs_app()` stage four authentic apps live from `/mnt/os/private/var/staged_system_apps/` via APFS + DECMPFS Zlib (`fw_links=21`): `Calculator.app` (`345,632 B`), `Compass.app` (`129,184 B`), `Contacts.app` (`203,488 B`), and `MobileTimer.app` (`586,464 B`), strictly blocking `PlugIns` and `XPCServices` with zero `/Applications/` wildcard.
   - Preserves `[R50-APPS]` log compatibility while emitting `[R53-APPS]`.
   - Added Row-2 synthetic touch tap commands `'8'` `(141, 550)`, `'9'` `(407, 550)`, and `'0'` `(670, 550)` (`g268_synth_mode = 10/11/12`).
3. **Build/Packaging Hygiene**:
   - Automated `UsbRam.c` CPG size/CRC32 pin sync (`0x4294b000U / 0xb50829eaU`, `540/544` nodes) inside packaging (`patches/r53_vs_r39-fw.patch`).
   - Pinned `DefaultIconState*.plist` Page 1 layout to Row 1 `[Photos, App Store, Settings, Calculator]` and Row 2 `[Clock, Compass, Contacts]`.

## Real-Silicon Verification Digests (`R53a → R53d`, Local Logs & Volatile RAM Images Excluded from Git)

All four runs reported `0` panics, `wr=0`, and clean automatic return to `fastboot`.

| Run | Log Bytes | Log `raw_sha256` | Volatile RAM `image_sha256` | Key Verified Result |
|---|---:|---|---|---|
| `r53a_ui_polish_apps` | `1,727,199` | `780fcd62998f0cff590699efb6c0afc3a7083b5e0ecc501cb0ac35201c79bf05` | `d530269d2d833492788d73974e95e3d9ecb66dbaf5fbe0379aba8f186934d43e` | `[R53-APPS]` all 4 `rc=0`, live analog `Clock` icon on Home; `'RCIR'`/`'RFXD'` identified `cnt=54` 9-slice capsules |
| `r53b_ui_polish_4apps` | `2,844,224` | `a27f252c91ca5713b5e962c511c190a5f23f4c58122ee16b518c9fc4f61833ad` | `d74c106ca190705111b0fc3aad49a4b8eb0646e02fe14a0b780056dfb78fd470` | `swaps=1363 blits=1380 merged=198`; confirmed clean AA circles & `UISwitch` tracks with zero ghost glyphs |
| `r53c_ui_polish_final` | `2,118,379` | `5cfdd258fd7cea4d1c52269d4dd14a3f2e794233d63b85170b12cb5950117bc9` | `9c21b23d31e7f5e44d652716013126976f769084784fec3127be11653986b154` | Golden image: Home (`6:57` + green ⚡, live `Clock` + `Contacts`), crisp AA `Calculator` + pill `0`, clean `Display & Brightness` `UISwitch` tracks (`swaps=336 blits=346`) |
| `r53d_live_clock_contacts` | `1,061,703` | `e81def5e63c732e3ad120da268d9aca7fa6a0b4a0e21ad54c6ef748ad241d783` | `9c21b23d31e7f5e44d652716013126976f769084784fec3127be11653986b154` | Same golden image: `'8'` launched **`MobileTimer[23]`** (`Clock.app`: `World Clock` + 4-tab bar); `'9'` launched **`Contacts[30]`** (`MobileAddressBook`: light-mode `Back` + rounded search capsule); `swaps=141 blits=150`, `0` panics |

## Known Non-Blocking Observations

1. **`Settings -> Display & Brightness` top nav bar remains black** despite the `0xbfbfbfbfU && !style.blend` clear; `UISwitch` tracks and preview cards render cleanly.
2. **`Compass.app` is staged (`comp_rc=0`) but filtered from Home Screen** by SpringBoard/MobileGestalt capability checks, so `Contacts.app` occupies Row 2 Col 2 `(407, 550)` (command `'9'`).
3. **`Contacts.app` body is intentionally empty** because `contactsd` is omitted in zero-daemon mode (`Back` + search bar capsule render without crash).
4. **`backboardd` Jetsam respawn under heavy multi-app switching**: after launching multiple apps sequentially plus Spotlight (~266–276 s), `backboardd[9]` hits `OS_REASON_JETSAM` and respawns cleanly (`Contacts[30]` exited due to `backboardd respawn`, not an app crash).

## Offline Host Verification

```sh
cd diagnostics/ios16-20F66-r53
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -Idrivers tests/test_vfs_overlay_r53.cpp -o /tmp/test_vfs_overlay_r53 && /tmp/test_vfs_overlay_r53
```

`tests/test_quads.cpp` covers `6/24/36/54`-vertex circular/9-slice capsule geometry and negative guards (verified in the UMD host harness under ASan/UBSan + Mesa comparison).

## Public Hygiene Note

No Apple/OEM binaries, raw ADT blobs, firmware `.img` files, original screenshots, device serial numbers, credentials, or local absolute paths are distributed in this repository.
