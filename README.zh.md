# G0345D 的 UniXNU iPhone iOS 16.5 移植

[English](README.md) | [结构化移植记录](porting.toml) | [当前状态](docs/status.md)

目标硬件为 GREE G0345D（G3、MSM8996），目标系统为 iPhone iOS 16.5，build
20F66 / Darwin 22.5.0。这是实验性源码预发布，不是可安装的 iOS 发行版，
尚未完成完整图形界面启动。

## 最新实机里程碑：2026-12-30（R53：UI 圆形/胶囊 9-slice 抗锯齿与残影清除 + 零守护进程原生 `Clock` / `Contacts` 实机拉起）

G0345D 纯易失性内存引导（`flash: false`、XNU UFS 强制只读 `wr=0`、零 PMIC 写电压、零 GPT/分区修改）现已实现 **圆形按钮与 9-slice 胶囊抗锯齿零残影渲染**，并在零守护进程模式下从 APFS 实时拉起原厂 **`Calculator`**、**`Clock`（`MobileTimer`）** 与 **`Contacts`（`MobileAddressBook`）**：

- **UMD 圆形/胶囊 9-slice 修复（`NativeAdrenoMetal`）**：新增 `Style::circular`、无 libm 圆形抗锯齿 `coverage()`、`6/24/36/54` 顶点 `circular_shape()` 支持，并在纯色圆形/胶囊绘制前清除残留非表面 `_fragTex3`（`A8` 字形纹理），彻底消除 `Calculator` 按键与 `Display & Brightness` `UISwitch` 轨道残影（`tests/test_quads.cpp` ASan/UBSan + Mesa 全过）。
- **零守护进程四应用 APFS 物化与第二行触控**：表驱动 `kG53StagedApps[]` / `g53_stage_apfs_app()` 从 `/mnt/os/private/var/staged_system_apps/` 经 APFS + DECMPFS Zlib 实时物化 `Calculator.app`、`Compass.app`、`Contacts.app`、`MobileTimer.app`（`fw_links=21`，严禁 `PlugIns`/`XPCServices`）；新增第二行点击命令 `'8'`/`'9'`/`'0'`、自动同步 `UsbRam.c` CPG CRC 引脚（`0x4294b000U / 0xb50829eaU`）并固定第一页桌面布局。
- **实机验证（`R53a`–`R53d`，黄金镜像 `9c21b23d...`）**：`r53c` 实证 Home（`6:57` + 绿色充电 ⚡、实时模拟 `Clock` + `Contacts`）、锐利抗锯齿 `Calculator` 与零残影 `UISwitch` 轨道；`r53d` 实机拉起 **`MobileTimer[23]`**（`World Clock` + 底部 4 标签栏）与 **`Contacts[30]`**（浅色 `Back` + 圆角搜索栏胶囊），`0` panic、自动返回 `fastboot`。
- **已知非阻塞细节**：`Display & Brightness` 顶部导航栏仍为黑底；`Compass.app` 已物化（`comp_rc=0`）但被 MobileGestalt 能力校验过滤未上桌面；无 `contactsd` 故 `Contacts` 主体为空；连续多应用切换约 266–276 s 后 `backboardd` 触发 `OS_REASON_JETSAM` 并自动重启。

详见 [R53 UI 视觉精修与原生应用里程碑摘要、驱动源码、UMD 源码、测试与补丁](diagnostics/ios16-20F66-r53/README.md)。

## 既往里程碑：2026-12-30（R52：MSM8996 v3.1 四核 Kryo 4/4 全核 SMP + SPI-IPI 自动回退 + 完整 APFS 4 核基准）

G0345D 纯易失性内存引导（`flash: false`、XNU UFS 强制只读 `wr=0`、零 PMIC 写电压、零 GPT/分区修改）现已实现 **4/4 全核 Kryo（2×Silver + 2×Gold）统一 `PSET_SMP`** 稳定运行完整 iOS 16.5（`20F66`），并支持多核安全自动返回 `fastboot`：

- **SPI-IPI 自动回退（`R52a` → `R52b`）**：实证 MSM8996 TZ 丢弃 `ICC_SGI1R_EL1` Self-SGI 0（`boot_ipi=0`），对标 UniXNU `ArmCpu.cpp` 实现双阶段 `g52_spi_ipi_setup()`，依据 `GICD_TYPER=0x007f0473`（`max_intids=640`）自动选中 **`spi_base=636`**。
- **4/4 全核 `step=5` 与 SMP 安全复位（`R52c`）**：在 `ml_processor_register()` 跳过内置 `libArmCpu.a` 对 `cpu0` 的重复计数与 `kpc_register_cpu()`，改为确认 `sgi_rx > 0` 后晋升 `step=5`；`'F'` 复位前通过 IPI 停核进 `wfi`、拉低 `DWC3_DCTL.RUN_STOP` 断开 USB，再执行预映射 `PS_HOLD` 复位（带 `PSCI SYSTEM_RESET` 与 WDT 回退）。实测 **`[SMP-INFO] init=1 dt_cpus=4 online=4 boot_ipi=1 ipi_mode=1 spi_base=636`**、**`[SMP-XCALL] cnt=4 mask=0x0000000f`**，`cur_cpu=3` 已在真实调度内核诊断（`538` 次实机触控，`0` panic）。
- **同口径完整 APFS 用户态 4 核基准（`R52d`，复用黄金 `R52c` 镜像，对比 `R50c` / `R51b`）**：
  - `powerd[6]` spawn：**`118.14 s → 85.42 s → 75.48 s`**（`-36.1%` / `-11.6%`）
  - `PMIC-BTN` / `backboardd`：**`122.66 s → 88.31 s → 83.48 s`**（`-31.9%` / `-5.5%`）
  - SpringBoard 首帧（`sw=1`）：**`236.17 s → 190.88 s → 170.48 s`**（`-27.8%` / `-10.7%`）
  - **`Calculator[23]` 冷启**：**`+22.28 s → +12.69 s → +1.92 s`**（**`11.6×` / `6.6×` 提速**，首帧 `+3.23 s`）
  - **UFS `rand4k QD8`**：**`47.1 → 48.9 → 134.0 MB/s (32,715 IOPS)`**（**`2.85×` / `2.74×`**）；`seq128k QD8` **`281.8 MB/s`**、`seq512k QD8` **`278.4 MB/s`**（`wr=0 err=0`）
  - 三域联动 `CpuFreq` 动态调度器（`APC0`/`APC1`/`CBF`, `mode=3 ok=12 fail=0`）、双 APFS 实时用户态（`powerd[6]` / `Calculator` / `Settings` / `Display & Brightness`）、PMIC 与 Adreno 530v3 全部零回归通过。

详见 [R52 四核 Kryo SMP 里程碑摘要、驱动源码、单元测试、便携工具与补丁](diagnostics/ios16-20F66-r52/README.md)。

## 既往里程碑：2026-12-26（R35–R51：只读 UFS 2.0 `276.8 MB/s`、SPMI PMIC 真硬件背光/按键/电池、双卷 APFS 原厂 `powerd`/`Calculator`/`Settings` 与 Kryo `CpuFreq` 调频）

G0345D 纯易失性内存引导（`flash: false`、XNU UFS 强制只读 `wr=0`、零 PMIC 写电压、零 GPT/分区修改）现已基于 XNU `8796.121.2` + **16 个原版 `20F66` donor kext 预链接**（新增 `apfs.kext`、`AppleEffaceableStorage`、`AppleFSCompressionTypeZlib`）打通原生存储、PMIC、实时双卷 APFS 用户态与 Kryo 调频：

- **Kryo `CpuFreq` 无毛刺调频与动态调度器（`R51`，官方 Order 7 `power.md`）**：
  - 只读探针实测 QFPROM `speed_bin=0`、`PM8994 S11 = 905 mV`（仅只读 `OBSRVR`，**零 PMIC 写电压**）、Kryo0/1 BHS 直通（`1/1`）、三颗 PLL 锁定 HW-FSM 模式及 `21/21` 路有效 TSENS v2 温度传感器（`38–41 °C`）。
  - 关中断 300 MHz AUX 停靠无毛刺切频（含 `CBF_PLL_TEST_LO BIT(16)` 与 500 µs `MODE[31]` 锁相回滚），在 `/sbin/launchd` 启动前（`t=0s`）将 `APC0` **`883 → 1228.8 MHz (+39.1%)`**、`CBF` **`960 → 1190.4 MHz (+24.0%)`**、`APC1` **`1017 → 1248.0 MHz (+22.6%)`**；接入触控/帧更新动态调度器（`652.8 ↔ 1228.8 MHz`，实机 **`16/16`** 次切频零失败，最高 `38.6 °C`）。
  - 实机提速（`R50 → R51`）：`powerd[6]` **`118.1s → 85.4s (-27.7%)`**、SpringBoard 首帧桌面 **`236.2s → 190.9s (-45.3s / -19.2%)`**、`Calculator[23]` 冷启 **`+22.3s → +12.7s (-43.0%)`**、UFS `seq512k QD8` **`261.6 → 276.8 MB/s`**。
- **双 20F66 真实 APFS 卷实时用户态扩展（`R48`–`R50`）**：
  - 无损在未加密 Android `userdata` 暂存 `/data/unixnu/{sysos,os}.apfs`（`2.54 + 5.24 GiB`），经纯只读 64-bit ext4-extent 解析器与内存合成 GPT 包装器走零拷贝 UFS DMA 暴露给原厂 `apfs.kext`，`AppleFSCompressionTypeZlib` 实时透明解压。
  - 早期 `kernel_mount("apfs")` 在 `/sbin/launchd` 前将 `/mnt/sysos` 与 `/mnt/os` 挂入真 XNU `mountlist`（`sysos_rc=0 os_rc=0`），接入零意外守护进程只读 `mockfs` APFS 叠加层（零 `root-v283.cpg` 改动，`crc=274fe968` 不变）。
  - 原厂 20F66 **`powerd[6]`** 零崩溃运行并点亮 iOS 状态栏 **绿色实时电量 + 充电闪电图标 ⚡**；实时从 `/mnt/os` APFS 拉起原生 **`Calculator[23]`**；**HID Home 键**（Consumer `0x40`）跨应用无缝切回桌面；**`Settings → Display & Brightness` → `< Settings` 返回 → `General`** 流畅交互（`TableIcon` 报错 `2 → 0`，`swaps=569`，`0` panic）。
- **原生 SPMI PMIC Arbiter v2（`R47`，官方 Order 3/4/7）**：
  - 硬白名单仅放行 `PMI8994 WLED SINK (3:0xD9)`，其余外设全部只读 `OBSRVR`。
  - 真机打通 **PMI8994 WLED 硬件背光**（`CoreBrightness` `512 → 2048 hw=1`，写回读自检 `ok=1 errs=0`）、**四键物理按键 HID**（Power/Vol+/Vol-/Home 接入 `backboardd` `cli=1`）与 **真实电池/充电 `IOPMPowerSource`**。
- **严格只读 UFS 2.0 驱动（`R39`/`R41`/`R45`/`R46`）与 Adreno 530v3 硬件双线性缩放（`R40`/`R45`）**：
  - 修复 UFSHCI v1.1 `CT=0` 与 Kryo `CNTVCT_EL0` Erratum 1009；`DME_GET` 实测 HS-Gear 2 Rate B；8 线程 QD8 零拷贝峰值 **`276.8 MB/s`**（三层硬只读，0 错误、0 bounce）；纯 RAM APFS 端到端 `VFS_MOUNT` 回读通过。
  - Adreno 530v3 硬件卸载双线性缩放（全屏渐变 `1,289.83 ms → 0.00 ms`，前 10 帧慢绘制提速 **`3.5×`**）；UEFI `TailTransport.h` 升级多洞 `XNZTAIL1`（11 项宿主机测试全通）。
- **下一计划里程碑（`R52`）**：MSM8996 v3.1 四核 SMP 启核（`cpu0..cpu3`，PSCI `CPU_ON` + GICv3 SGI 0 IPI，统一 `PSET_SMP`）。

详见 [R35–R51 里程碑摘要、驱动源码、ASan/UBSan 测试与补丁](diagnostics/ios16-20F66-r51/README.md)。

## 既往里程碑：2026-12-23（V284：`Preferences.app` 完整进前台渲染、Adreno 530v3 锁 60 FPS 零拷贝与 MDP5 `BGRA8888` 硬件双缓冲）

G0345D 纯易失性内存引导（`flash: false`，零分区写入）现已实现 **全屏 `1080×2160` iOS 16.5（`20F66`）`SpringBoard` 与 `Preferences.app`（「设置」）完整渲染**，达成 **锁定 60 FPS**、**100% Adreno 530v3 GPU 零拷贝**、**MDP5 硬件 `BGRA8888` 双缓冲直出** 与 **零崩溃**：

- **`Preferences.app` 完整进前台渲染（`r29`–`r34`，`540 / 544` 节点）**：
  - 在 XNU `bsd/kern/kern_sig.c` 中拦截 `0x8badf00d` 看门狗强杀（`r29`），并在 `com.apple.SpringBoard.plist` 中追加 `-FBLaunchWatchdogScale 10` / `-FBProcessWatchdogScale 10` / `-SBDisableWatchdog YES`（`r30`），`FBProcessWatchdog` 违例清零。
  - 离线反查 `dyld_shared_cache` 定位 `PreferencesUI+0x7f78`（`passbookSpecifier`）`NSInvalidArgumentException`（`r31b`），从原版 `20F66` 提取 `PreferencesUI`/`Preferences`/`Settings` 框架的 `Info.plist`、`Assets.car`、`Settings.plist`、`*.loctable` 与 `iconCache@2x/3x.artwork` 合入 `root-v283.cpg`（`r32`–`r34`，通过 `n4k_v2_validate rc=0`）。
  - 实机 `r34_prefs_ui` 验证通过：`Preferences[22]` 从 `unspecified -> foreground` 后**全程存活、零异常、零 `SIGABRT`、零看门狗杀进程**，成功渲染设置白底与彩色图标（`blits=306`、`nz=2,315,264`、`ctr=0x00ffffff`、`chroma=859904`、`R27-FLIP n=288`）。
- **Adreno 530v3 300 MHz 零拷贝与 MDP5 `BGRA8888` 硬件双缓冲（`r24`–`r28`）**：
  - 对齐 `IOSurfaceRootUserClient` `bpr`（`4320 → 4352`），打通全屏 Adreno 530v3 GPU 零拷贝（`G5ZM=0`、`G5ZC=32/32`）。
  - 切换 MDP5 `VIG0`（`0x00900000`）为 `BGRA8888` 硬件双缓冲直出（`0x84100000` / `0x84b00000`，`pitch=4352`，`fmt=0x236ff`，`pack=0x03020001`）。
  - Adreno 530 `GFX3D` RCG 切至 `0x503`（`P_GPLL0 600 MHz / 2 = 300 MHz`），稳定 **锁定 60 FPS**（`15–16 ms/frame`）。
- **触控、VSync 与原生 `1080×2160`（`r14`–`r22`）**：修复 Synaptics `QUP v2` 写入（`i2cerr=0`）、16.16 `IOFixed` 触控字段、`IOMFBUUID`（消除 `{nan, nan}`）、`volatile` 标量 `IOSurface` 读写（消除 `_platform_memmove` `SIGBUS`）及原生 `1080×2160`（`inset=0`）。
- **下一步**：补齐 `TableIconMask.png` / `TableIconOutline.png` 图标蒙版细节、验证「设置」子菜单滚动交互，并排查 `Spotlight` 的 `SIGSEGV`。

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
