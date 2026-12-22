# L115-usb · 正式固化版（截至 2026-12-21）

Gree G0345D · Linux `7.3.8-g0345d-key1` · **已刷入 `boot` (`sde17`) 并冷启动验证通过**

## 已刷入分区组合
* **`boot` (`sde17`)**：`experiments/L115-usb-img/out/compact-ram.img`
  * SHA-256：`165229bbba5e3705487bdd12c75320f96c9dfca02f59c5198fa4c15c44e2bb2e`
  * `Image` SHA-256：`afa49a70b237539d324063ff4ab5909fa262796f9f0f2a1a777c3ab711587195`
  * `mob1.dtb` SHA-256：`f4800d8f49a6e18ac964d688d623f260f6f29cf81eeb9fdb11205ba523d5a888`
  * `debian-initrd.cpio.xz` SHA-256：`bd4e385fc375aea33c8987d25736c5b8956257699d2189e074d752e89f8f3098`
* **`userdata` (`sda9`)**：`experiments/L104-clean-img/out/userdata-l104-073-lossless.sparse`
  * SHA-256：`8a7539b0d90f8930f094c71623d9bac548d01bae535c157020f4131db5fe01ef`（无损 `RAW` 打包，`Denial 0.7.3-1`）
* `recovery`、`system` 与 GPT 未改动。

## 本版已合入并实机验证
1. **桌面与启动**：`Denial 0.7.3-1` 官方组件（`Welcome`、`Settings`、`foot`），无 GPT 测试应用，无损 `userdata` 修复 `gles-19` 段错误。
2. **外放音频（`01`）**：`adsp_state=running`、`H3A1R0`、`S111111`、`Speaker` 默认输出（软音量 30%）。
3. **短按熄屏 & 原生电源菜单（`06`/`07`）**：短按电源键先关背光再切 `SPLASH`（不再闪跑码），亮屏先 latch 再开背光；长按弹出 Denial 原生电源菜单。
4. **充电管理（`08`）**：墙充 DCP 自动 **+1.08 A**（33–35°C）；`L109-replug` 修复墙充拔回 PC 卡在 100 mA 的问题，自动升回 `500 mA`（`cmd=0a icl=26`）。
5. **闪光灯 / 手电筒（`12`）**：`/sys/class/leds/g0345d:torch`（硬限流 ≤100 mA），已实机点亮。
6. **USB 功能（`20`）**：编译入完整 USB Host/OTG（`USB`、`XHCI_HCD`、`USB_STORAGE`、`HID`/`HID_GENERIC`/`USB_HID`/`USB_HIDDEV`）、Gadget `ConfigFS`（`SERIAL`/`ACM`/`ECM`/`RNDIS`/`NCM`/`MASS_STORAGE`/`F_FS`）与 `VFAT_FS`；保持 `g_serial`（`COM31`）与 `VIBE`/`TORCH` 串口直控指令正常。
7. **UFS 优化（`33`）**：完整保留 `L091` 优化。
8. **14 SLPI 传感器前置就绪**：`VFAT_FS=y` 已从 `/dev/sde11`（只读）确认全部 16 个 `slpi.b00..b14` + `slpi.mdt` 固件（约 3.7 MB）。

## 待推进
* `14` SLPI 传感器：启动时只读拷 `slpi*` 到 `/lib/firmware/qcom/msm8996/` 并启用 `remoteproc@1c00000`。
* `13` 振动马达：读取 `0xc000..0xc07f` 完整寄存器窗口定位 `0xc070` 未锁存原因。
* `02`/`03`/`19` 麦克风、耳机与蓝牙音频路由。
