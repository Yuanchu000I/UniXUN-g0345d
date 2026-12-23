# G0345D 的 UniXNU iPhone iOS 16.5 移植

[English](README.md) | [结构化移植记录](porting.toml) | [当前状态](docs/status.md)

目标硬件为 GREE G0345D（G3、MSM8996），目标系统为 iPhone iOS 16.5，build
20F66 / Darwin 22.5.0。这是实验性源码预发布，不是可安装的 iOS 发行版，
尚未完成完整图形界面启动。

## 最新实机里程碑：2026-12-23（V284：触控拉起 `Preferences.app`、L1 标量 `nm_quad` 优化与原生 `1080×2160` 全屏）

G0345D 纯易失性内存引导（`flash: false`，零分区写入）已完成 **原生 `1:1` 无黑边 `1080×2160` 全屏显示**、**`SpringBoard` 触控点击拉起 `com.apple.Preferences`**、**60Hz 真 VSync**、**HID 零丢包投递** 与 **L1 缓存 `volatile` 标量 `IOSurface` 渲染优化**：

- **触控坐标修复与拉起 `Preferences.app`（`r14`–`r17`）**：修复 Synaptics `QUP v2` 写入（`i2cerr=0`），对齐 `IOHIDEventDriver::dispatchEvent` 字段（保留 16.16 `IOFixed` X/Y），并移除内置屏自定义 `IOMFBUUID` 使 `backboardd` 的 `isMainDisplayUUID(nil)` 校验通过——彻底消除 `{nan, nan}` 坐标，点击图标成功拉起 `UIKitApplication:com.apple.Preferences`（`0` 崩溃）。
- **`nm_quad.hpp` L1 缓存与 `volatile` 标量 `IOSurface` I/O（`r18`–`r21`）**：新增 2 行 L1 `src` + 1 行 L1 `dst` 缓存及 `__attribute__((noinline))` `volatile uint32_t` `load_row_scalar()`/`store_row_scalar()`，避免 `clang++ -O2` 将循环降级为 `_platform_memmove` 触发 WC 内存 `SIGBUS`；实机 `swaps` 翻倍（`23 → 51`，`0` 崩溃，`208` 组宿主用例逐像素比对通过）。
- **原生 `1:1` 全屏 `1080×2160`（`r22`）**：将 `IOMobileFramebuffer` 高度由 `1920 → 2160`（`inset=0`），彻底绕过 iPhone Plus `1242×2208` 下采样（`flags=0x06000c` `9 → 0`，日志再降 `-42%` 至 `5,350` 行，`vs=6,409/0x00000000`，核心 `0` 崩溃，点击正常拉起 `com.apple.Preferences`）。
- **权限、守护进程与 60Hz VSync（`517 / 544` 节点）**：`/private/var/mobile` 与 `/private/var/tmp` 可写目录归属 `501:501`（`SQLITE_CANTOPEN`/`EACCES` 清零）；补齐原版 `20F66` `LifecyclePolicy`/`RunningBoard` 域策略 plist、`pkd`、`sleepd` 与 `Spotlight.app`；开启 `CA_FORCE_TIMER=1` 点亮 60Hz VSync 并清零 `kIOReturnOverrun` 丢包。
- **下一步**：真机手指直接滑动桌面与点击 `Settings` 子菜单验证、将 `load_row_scalar`/`store_row_scalar` 升级为 64 位对齐 `volatile uint64_t` 读写，并优化剩余 `flags=0x060008` / `0x060005` 绘制耗时。

详见 [V284 里程碑摘要](diagnostics/ios16-20F66-v284/README.md)。

## 既往里程碑：2026-12-21（V283：彩色桌面、Adreno 530v3 GPU、Apple 开机 Logo 与 120Hz 四指触控）

G0345D 纯易失性内存引导（`flash: false`，零分区写入）现已直接显示 **iOS 16.5（20F66）彩色 `SpringBoard` 桌面**，配备纯净 Apple 开机动画、**Adreno 530v3 硬件 GPU 渲染**和 **Synaptics 120Hz 四指多点触控**：

- **彩色桌面**：修复 `QuartzCore` 顶点步长（`32 → 48` B）、`IOSurface` `bytesPerRow` 4 倍偏差、`RGBA8 ↔ BGRA8` 通道交换及 NEON `ldp q`/`stp q` `SIGBUS`（`-fno-vectorize -fno-slp-vectorize`）。状态栏（`2:06`）、小组件、`Photos`/`App Store`/`Settings` 和圆角 Dock（`Phone`/`Safari`/`Messages`）零崩溃正常显示。
- **Adreno 530v3 (`A5XX`) GPU 快速路径**：真机通过 `G5OK(fill=1, copy=1, blend=1, ready=1)`；保留开机自检严格比对、移除运行时每帧冗余 CPU guard 填充与逐像素回读比对（4 字节标量拷贝），同 360s 窗口日志吞吐 `+32.7%`，`DIAG swaps` `5 → 7`，运行时 0 错误。
- **纯净 Apple 开机 Logo**：移除 UEFI/内核探针页、`12s PHOTO NOW` 停顿与彩虹条，替换为纯黑背景 + `264×324` 抗锯齿白色 Apple Logo + 圆角进度条（`COM43` 串口日志 100% 保留）。
- **120Hz 四指真多点触控**：新增 `g248_i2c_write_reg()` 唤醒/配置 `syn@0x4B`，升级为 32B 单次 I2C 读取 4 指槽位，修复边缘起手滑动被丢弃的问题；实测上报 **`1,875` 个真实事件**（`pathsSeen: 1 2 3 4`，0 I2C 错误），全部投递给 `SpringBoard.4`。
- **根文件系统扩表至 `483` 节点**（`payload_off 0x10000 → 0x11000`，内核上限 `544`），补齐 `/private/var/mobile/Library/{FrontBoard,SpringBoard,ControlCenter}`。下一步：将 `/var/mobile/Library` 接到可写内存层并补齐 `RunningBoard` 断言域 plist，以打通点击拉起 `Preferences.app`。

详见 [V283 里程碑摘要与实机截图](diagnostics/ios16-20F66-v283/README.md)。

## 既往里程碑：2026-12-13（V243：G0345D 首次点亮真实 iOS 16.5 实机画面！）

G0345D 纯易失性内存引导（零分区写入，XNU `8796.121.2` + **13 个原版 20F66 donor kext** + MockFS v3 `480` 节点 CPG 内存根文件系统）已实现 **iOS 16.5（20F66）`SpringBoard` 满屏实时像素直出**：

- **V233–V237**：MockFS v3 扩容至 `480` 节点，补齐原版 20F66 排序字典、`langid.inv`、`CoreMaterial` 材质配方与亮度图、`UIKitCore`/`MaterialKit`/`SpringBoard*`/`CoverSheet` `Assets.car` 及 `AddressBookLegacy` 等框架配置；**`SpringBoard` 首次实现零崩溃存活**（`T=0, A=0, S=0`，16 个存活进程），`backboardd` 触发显示上电（`RequestPowerChange(1)`）。
- **V239–V240**：有界看门狗上限放宽至 `420s`（硬件 30s WDT 仍保证自动恢复原厂 Android）后，`SpringBoard` 完整跑完启动并进入 `UIApplicationMain → GSEventRunModal → CFRunLoopRunSpecific`（`72,710` 次系统调用、零崩溃），用户态首次成功创建 **6 个真实 `IOSurface`**，`IOMobileFramebuffer` 交互达 `572` 次。
- **V241–V243**：反汇编 20F66 `IOSurface.kext` 实锤 `IOMemoryDescriptor *` 偏移为 `+56`，补上 `md->prepare()` / `md->complete()` 并支持全格式像素直出。实机成功刷新 **76 帧实时画面**（`V243 LIVE`，`2,073,600` 非零像素 = `1080×1920` 满屏），显示清晰锐利的 iOS 16.5 白色界面与居中 5 个抗锯齿 `[?]` 缺字框（下一步 V244 补齐原版 20F66 `SFUI.ttf` 系统字体）。

详见 [V243 首次实机亮屏里程碑与 227 补丁源码快照](diagnostics/ios16-20F66-v243/README.md)。

## 既往里程碑：2026-12-07（V223–V227）

G0345D 纯易失性内存引导（`fastboot boot` + RAM CPG 根文件系统 + `oem xnu-boot`，零分区写入）已基于 XNU 8796.121.2 + **13 个原版 20F66 donor kext**（`AMFI`、`CoreTrust`、`AppleImage4`、`IOSurface`、`IOHIDFamily`、`corecrypto` 等）打通完整核心用户态：

- **V220–V223**：`launchd`（PID 1）、`amfid`、`notifyd`、`configd`、`containermanagerd`、`lsd`、`keybagd`、`backboardd` 与 **`SpringBoard` 全部零崩溃同时存活**（`SB T/A/S/N = 0/0/0/15` 个存活进程），`backboardd` 已成功打开 `IOMobileFramebuffer` 并执行首次 `SwapBegin`/`SwapEnd`。
- **V224–V225**：新增 `IOSurfaceRoot` 实时扫描与 `1080×1920` RGB24 UEFI 帧缓冲 CPU Blit 管线；实机确认扫描器稳定运行（`cap = 512`），第 1 次 `SwapEnd` 为 `backboardd` 的初始化清屏空帧（`s0..s3 = 0`，`lmask = 0x80000007`）。
- **V226**：实时抓出双进程主线程去滑移调用栈——`backboardd` 主线程已健康进入 `CoreFoundation` `CFRunLoopRunSpecific` 待命，而 `SpringBoard` 主线程阻塞在一次 `Foundation` `NSXPCConnection` 同步调用（`xpc_connection_send_message_with_reply_sync` → `mach_msg2_trap`）。
- **V227**（已完成离线编译与校验，待下次纯内存实机测试）：新增 `SpringBoard` 深层栈 `F7..F16` 与 `mach_msg` 同步 XPC 负载窃听，用于定位并打通 `SpringBoard` 等待的目标服务，推进到首帧 UI 渲染。

详见 [V223–V227 源码与进展摘要](diagnostics/ios16-20F66-v227/README.md)。

## 既往 XNU 诊断：2026-12-03（V160）

V160 补充设备照片确认已执行到 XNU/BSD。timer INTID27 的处理函数进入并完成了
采样到的 35 轮；16 个 sticky thread-call daemon 检查点均曾到达。线程已到达
block 前检查点，但没有观察到 maintenance-tail 检查点。这不证明 root 已挂载、
用户态已启动、已等待 30 秒、故障 PC 的具体位置，或之后恢复 Android 的原因。
详见 [V160 源码和证据摘要](diagnostics/ios16-20F66-v160/README.md)。

设备结果与 V160 的主机编译、静态审计分别记录。151 补丁仅作为诊断快照导出；
根 board/profile patch series 仍为空，也不宣称标准干净发布已完成。

## USB 功能诊断：2026-11-30

最新 G0345D USB 功能诊断 V115 可以启动，但首个 EP0 OUT
`SetEpConfig` 命令持续处于 active（`CMDACT=1`、`DALEPENA=0`）。`Start` 后
USB2 PHY bit 8 已清零，本次无需写 PHY。主机没有枚举该 USB 功能，设备未显示
`USB CONFIGURED`，因此没有发送 RAM 测试数据。现有结果尚未查明 DWC3 命令未完成
的原因。见[脱敏的 V115 EP0 记录](docs/bringup/usb-ep0-v115-20261129.md)。

这次 USB 功能诊断与 XNU 启动阶段分开记录，不代表官方阶段 5 有进展。固件镜像和
原始测试照片不纳入本源码发布。

## XNU 阶段边界：2026-11-21

官方阶段 5（内核入口到平台专家）仍在进行，细分在早期 PE 初始化返回后的
WFE/时钟初始化。UEFI、菜单、payload 与 DarwinBoot 交接已有既往证据；
阶段 5 整体未完成，阶段 6 存储/根卷和阶段 7 用户态尚未到达。

v9 白色 WFE 入口带和红色分类槽结合已审计机器码，支持真实 timebase=0、
quotient=0、index=0xffffffff，并到达原 shift 前的分类像素 stores。它不证明
末尾 DSB、后续 shift/UBSAN、异常 PC、具体零时钟根因、函数返回或稳定性。
照片缺少独立整镜像传输摘要；菜单和倒计时为保留像素。

v10 精确复用 v9 内核，仅对 ADT 的 9 个 u64 字段（实际 10 字节）做隔离的
MSM8996 64 KiB SoC 窗口适配。7 个 reg 的真实物理地址及长度、真实 19.2MHz、
WFE 算法与 UBSAN 均保留。独立 FAT/ADT 审计及 Windows 核验通过，finalization
为 ready-for-temporary-device-test；**v10 尚未实机测试**。
见[脱敏的 v9/v10 摘要](docs/bringup/stage5-wfe-v10-20261121.md)。

## 源码与复现范围

- [diagnostics/ios16-20F66](diagnostics/ios16-20F66/README.md) 保存精确的 46 补丁
  源码、工具、pins、manifest 与脱敏派生摘要。
- 根 [iOS profile](docs/os-profile-proposal/ios-16.5-20F66/) 仍为独立的 XNU
  8796.101.5 提案，**不是 v9/v10 的构建输入**。board 和 profile patch_series
  保持空；空列表本身不能阻止 CLI 编译未打补丁内核。
- 旧 iPadOS 17 路线已废弃。根 patches/xnu/series 清空，51 个旧补丁经哈希
  核对后删除；[旧 main 提交保留历史](docs/ipados17-abandoned.md)。
- iPhone10,3 仅为系统 donor 身份，不改变目标硬件。20F66 kernelcache/prelink
  输入及组件 ABI 兼容性未解决；UFS、BLSP、Adreno 仍为探测脚手架。
- 完整干净构建仍缺 companion firmware delta 与合法 Apple/OEM 外部输入，
  历史封装工具不是已验证的标准 iOS 发布流水线。

## 离线检查

~~~sh
python3 scripts/check-repository.py
python3 diagnostics/ios16-20F66/check_export.py
git diff --check
~~~

检查源码完整性、哈希、记录归属与公开卫生，不证明内核编译、驱动功能、
实机稳定性或 iOS 用户态。详见[发布限制](docs/publication.md)。

本仓不发布二进制、原始 ADT、原始照片、设备序列号/种子、凭据、个人绝对路径
或私有原始报告。硬件测试需单独授权，仅允许临时 fastboot boot，禁止刷分区。
