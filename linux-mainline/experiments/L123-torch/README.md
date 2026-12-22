# L123-torch · 当前正式固化版（截至 2026-12-22）

Gree G0345D · Linux `7.3.8-g0345d-key1` · **已通过串口 `FASTBOOT` 全自动刷入 `boot` (`sde17`) 并冷启动验证通过**

## 已刷入分区组合
* **`boot` (`sde17`)**：`experiments/L123-torch-img/out/compact-ram.img`
  * SHA-256：`15e57d381c2979d58b6d3023c973e7c0d586ddf07a948b7d068bbc2d43e82a80`
  * `Image` SHA-256：`779d77f6332a5492a9daf797e92cd46d23a9efc05e2a94512156e08ab5c01eda`
  * `mob1.dtb` SHA-256：`ccb9ff477fcc3a87746df2304abdfc5954cf66d374fb1e396bb17821718dd9a4`
  * `debian-initrd.cpio.xz` SHA-256：`0108d8796650cdec5273bf0d17c97fb4899ca02debf9fa10b955acae3f1bd718`
* **`userdata` (`sda9`)**：`experiments/L104-clean-img/out/userdata-l104-073-lossless.sparse`
  * SHA-256：`8a7539b0d90f8930f094c71623d9bac548d01bae535c157020f4131db5fe01ef`（无损 `RAW` 打包，`Denial 0.7.3-1`）
* `recovery`、`system` 与 GPT 未改动。

## 本版已固化能力
1. **桌面与启动**：`Denial 0.7.3-1` 官方组件（`Welcome`、`Settings`、`foot`），无 GPT 测试应用，无损 `userdata` 修复 `gles-19` 段错误。
2. **外放音频（`01`）**：`adsp=running`、`H3A1R0`、`S111111`、`Speaker` 默认输出（软音量 30%）。
3. **短按熄屏 & 原生电源菜单（`06`/`07`）**：短按电源键先关背光再切 `SPLASH`（不闪跑码），亮屏先 latch 新帧再开背光；长按弹出 Denial 原生电源菜单。
4. **充电管理（`08`）**：墙充 DCP 自动 **+1.08 A**（33–35°C）；PC 回插自动升回 `500 mA`（`cmd=0a icl=26`）。
5. **闪光灯 / 手电筒（`12`）**：`/sys/class/leds/g0345d:torch` 已接入并被 Denial 系统手电筒图标自动识别（硬限流 ≤100 mA，无故障 `sts=0000000000000000`）；当前仍受 1.28 秒硬件定时限制自动熄灭。
6. **SLPI 传感器 DSP（`14`）**：启动时只读从 `/dev/sde11` 拷入 16 个 `slpi.*` 固件到 `/lib/firmware/qcom/msm8996/`，`remoteproc0`（`slpi`）与 `remoteproc1`（`adsp`）同时 **`running`**。
7. **USB 功能（`20`）**：完整 USB Host/OTG（`XHCI`/`USB_STORAGE`/`HID`）、Gadget `ConfigFS`（`ACM`/`ECM`/`RNDIS`/`NCM`/`MASS_STORAGE`/`F_FS`）与 `VFAT_FS`。
8. **串口全自动调试**：`COM31` 支持 `VIBE`、`TORCH`、`FASTBOOT`（先安全 sync/卸载并锁 `sda` 只读，再重启进 `fastboot`）。
9. **UFS 优化（`33`）**：完整保留 `L091` 优化。

## 后续待办
* `12` 手电筒常亮：继续排查 `0xd349`（当前 `0x0a`）与真 Torch 模式位（消除 1.28s 硬件定时）。
* `13` 振动马达：完整 256 字节（`0xc000..0xc0ff`）已采齐，待查 `0xc070` 未锁存的触发条件。
* `14` SLPI 传感器用户态对接、以及 `02`/`03`/`19` 麦克风、耳机、蓝牙音频路由。
