# G0345D iOS 16.5 (20F66) V223–V227 Source & Progress Snapshot

Updated: 2026-12-07. Target hardware: GREE G0345D (Qualcomm MSM8996). Target OS: iPhone iOS 16.5 (`20F66` / Darwin 22.5.0).

This directory exports the complete ordered XNU 8796.121.2 patch stack (`patches/xnu/series`) and SHA-256 `manifest.json` up through **V227** (host-built and offline-verified) with real-hardware volatile RAM boot evidence archived locally through **V226**.

All device tests use **volatile RAM boots only** (`fastboot boot` + RAM-staged CPG rootfs + `oem xnu-boot`), with zero persistent partition writes (`flash = false`) and verified automatic recovery back to stock Android after the 180-second watchdog window.

## Major Real-Hardware Milestones (V161 → V226)

1. **13 Authentic 20F66 Donor Kexts Prelinked & Active**:
   - `AppleARMPlatform`, `AppleMobileFileIntegrity` (AMFI), `ApplePMGR`, `CoreAnalyticsFamily`, `IOCryptoAcceleratorFamily`, `IOHIDFamily`, `IOReportFamily`, `IOSlowAdaptiveClockingFamily`, `IOStorageFamily`, `IOSurface`, `corecrypto`, `CoreTrust`, and `AppleImage4`.
   - Security policies (`AMFI`, `CoreTrust`, `AppleImage4`, static `TrustCache`) remain intact.
2. **Real iOS 16.5 Userland Boot via RAM-Staged MockFS v3 / CPG Root**:
   - Full ~1.09 GB RAM-staged CPG rootfs (`root-v223.cpg`, 246/256 nodes, CRC32-verified in UEFI before `ExitBootServices`).
   - `launchd` (PID 1) boots and brings up core iOS 16.5 daemons: `amfid`, `notifyd`, `configd`, `containermanagerd`, `lsd`, `keybagd`, `backboardd`, and `SpringBoard`.
3. **V218 — Native `AppleKeyStore` Attached to `gRootNub`**:
   - Resolved `MobileKeyBag` `_MKBEventsRegister` trap (`AKS R/O/C = 9 opens, 31 calls`, 0 `SIGTRAP`s, 0 `SIGABRT`s in `SpringBoard`).
4. **V220 — First Real `IOMobileFramebuffer` `SwapBegin` + `SwapEnd`**:
   - Added 14 authentic 20F66 framework `Info.plist` resources (`CoreFoundation`, `Foundation`, `UIKit`, `UIKitCore`, `CoreServices`, `CoreGraphics`, `FrontBoard`, `SpringBoard*`, `BaseBoard`, `BoardServices`).
   - `lsd` became fully alive with zero crashes; `backboardd` invoked 22 `IOMobileFramebuffer` external methods including `SwapBegin` (sel 4) and `SwapEnd` (sel 5).
5. **V223 — `SpringBoard` Alive with Zero Crashes (`SB T/A/S/N = 0000_0000_0000_000F`)**:
   - Added 12 authentic 20F66 `MobileIcons.framework` / `IconServices.framework` / `IconFoundation.framework` icon & plist resources to resolve the `+[IFImageBag defaultAppIconAssetsBag]` `NSInvalidArgumentException`.
   - **Result on real G0345D hardware**: `0` `SIGTRAP`, `0` `SIGABRT`, `0` `SIGSEGV`, **15 live processes** (`SpringBoard`, `backboardd`, `containermanagerd`, `lsd`, `keybagd`, `notifyd`, `amfid`, `configd`, etc. all alive simultaneously).
6. **V224–V225 — Live `IOSurfaceRoot` Scanner & Framebuffer Blit Pipeline**:
   - Implemented CPU blit from 20F66 `IOSurface` (`IOSurfaceRoot` array at `+192`, capacity at `+200`, lock at `+280`; `IOSurface` `IOMemoryDescriptor` at `+40`, `w/h/bpr/fmt` at `+144/+148/+152/+164`) to G0345D's `1080×1920` RGB24 UEFI framebuffer (`0x83401000`) with `dc civac` + `dsb sy`.
   - Real hardware V225 confirmed the periodic `IOSurfaceRoot` scanner ran 33 times cleanly (`cap = 512`), `Swap #1` was `backboardd`'s initial blank/clear swap (`s0..s3 = 0`, `layer_enable_mask = 0x80000007`), `RequestPowerChange(0)` was called twice, and 0 `IOSurface` objects existed yet.
7. **V226 — Root-Caused Why Rendering Hasn't Started Yet**:
   - Captured live unslid main-thread stacks of both `backboardd` and `SpringBoard` in `sleh.c`:
     - **`backboardd` main thread** (`BB CNT/TR = 0x0DA9 / -47`): completely healthy and idle in `CoreFoundation` `CFRunLoopRunSpecific` (`0x186E501C8`). 302 of 317 IOKit misses were startup `IOAcceleratorES` probes.
     - **`SpringBoard` main thread** (`SB CNT/TR = 0x22D4 / -47`): blocked indefinitely in a synchronous `Foundation` `NSXPCConnection` call (`0x18120A314`) → `libxpc` `xpc_connection_send_message_with_reply_sync` (`0x1D0D270EC`) → `libdispatch` `_dispatch_mach_send_and_wait_for_reply` (`0x18DB3DEC4`) → `mach_msg2_trap` (`0x1C1852FF0`).

## Immediate Next Step (V227 Ready for Device Test)

- **V227 (`v227-sb-blocking-xpc-xray.patch`)** is already built and offline-verified (`ALL VTABLE ABIS VERIFIED!`, `_g227_xpc` present, Mach-O byte equality passed).
- On the next volatile RAM boot, V227 will display:
  - `SpringBoard` main-thread deep stack frames `F7..F16` above `Foundation 0x18120A314`, and
  - The exact ASCII payload (`X1..X4`) of `SpringBoard`'s blocking synchronous XPC request from `osfmk/ipc/mach_msg.c`.
- Once that blocking XPC service/daemon is identified and satisfied, `SpringBoard` will unblock into `UIApplicationMain` / `UIWindow` rendering, creating live `IOSurface` backing stores that V224–V227's framebuffer blit pipeline can immediately present on the G0345D `1080×1920` display (with `QuartzCore`'s built-in `_CARenderSoftwareSetDestination` CPU path available if needed).

## Public Hygiene Note

No binaries, raw ADT blobs, original device photos, device serial numbers, credentials, or personal absolute paths are included in this repository.
