# G0345D iOS 16.5 (20F66) — V243 First Live Pixels Milestone

- **Date**: 2026-12-13
- **Target**: GREE G0345D (Qualcomm MSM8996), pure volatile RAM boot (zero persistent writes)
- **OS Target**: iPhone iOS 16.5 build `20F66` / Darwin 22.5.0 (XNU `8796.121.2` + 13 prelinked authentic 20F66 donor kexts)
- **XNU Patch Count**: `227` patches in `patches/xnu/series`

## Summary of Progress (V228 → V243)

1. **V233–V237 (Zero-Crash SpringBoard Bring-Up)**:
   - Bumped MockFS v3 `N4K_V2_MAX_NODES` from `256` to `480` (still fits in 1 CPG metadata block).
   - Added authentic 20F66 `UIKitCore` localized collation plist, `/usr/share/langid/langid.inv`, `CoreMaterial` recipes & `luminanceColorMap.png`, `UIKitCore`/`MaterialKit`/`SpringBoard*`/`CoverSheet` `Assets.car`, and `AddressBookLegacy` + core UI framework plists (`352/480` nodes).
   - **V237 milestone**: `SpringBoard` achieved **zero crashes** (`T=0, A=0, S=0`, 16 live processes) and `backboardd` powered on the display (`RequestPowerChange(1)`).
2. **V238–V240 (Full SpringBoard Launch & First Real `IOSurface`s)**:
   - V239 proved `SpringBoard` was still actively launching (`+83` syscalls/0.5s) when the 180s WDT pet cap fired.
   - V240 raised the bounded WDT pet cap to `420s` (hardware 30s WDT still guarantees automatic recovery): `SpringBoard` completed launch into `UIApplicationMain` → `GSEventRunModal` → `CFRunLoopRunSpecific` (`72,710` syscalls, 0 crashes), userland created **6 real `IOSurface`s** (`1242×160` etc., all `kIOReturnSuccess`), and `IOMobileFramebuffer` received `572` calls.
3. **V241–V243 (First Live iOS 16.5 Pixels on G0345D Display)**:
   - V241 + 20F66 `IOSurface.kext` disassembly proved `IOSurface::getMemoryDescriptor()` is at offset `+56` (not `+40`), while both `SpringBoard` (`87,906` syscalls) and `backboardd` (`11,420` `IOMobileFramebuffer` calls) ran actively together.
   - V242 confirmed `+56` returns the real `IOGeneralMemoryDescriptor *` (`IOGMD: not wired`).
   - **V243**: Wrapped `md->readBytes()` with `md->prepare()` / `md->complete()` and added all-format (`1/2/4` bpp + horizontal fit) blitting. Real hardware rendered **76 live frames** (`V243 LIVE`, `2,073,600` non-zero pixels = full `1080×1920` display), showing a crisp white full-screen iOS 16.5 UI canvas with 5 centered anti-aliased `[?]` missing-glyph boxes (awaiting `/System/Library/Fonts/Core/SFUI.ttf` in V244).

## Next Step (V244)
- Pack authentic 20F66 system fonts (`/System/Library/Fonts/Core/SFUI.ttf` + `CoreText` font configuration plists) into MockFS so real Apple San Francisco typography replaces the `[?]` fallback boxes.
