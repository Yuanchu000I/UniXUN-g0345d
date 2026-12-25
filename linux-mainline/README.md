# Gree G0345D · 主线 Linux (Mainline Linux)

MSM8996 (Snapdragon 820) · Linux `7.3.8-g0345d-key1` · Debian 13 (Trixie) ARM64 · Denial Mobile `0.7.6-1` · **v1.0 / 2026-12-22**

本分支保存格力 G0345D 主线 Linux 移植的板级源码、配置脚本、构建说明与分发线刷脚本。上游内核源码、厂商专有固件、设备镜像和个人敏感信息均不包含在本仓库中。

> **完整可编译内核源码树（含 commit 历史）**：https://github.com/Yuanchu000I/linux-g0345d/tree/g0345d-7.3.8 （`7.3.8-g0345d-key1`，`L123-torch` 基线，提交 `188ea5d`）

## 当前状态（v1.0）

设备已可独立冷启动进入 **Debian 13 ARM64 + Denial Mobile `0.7.6-1`** 桌面，可作为便携轻量 Linux 终端 / 桌面机使用。

| 类别 | 已验证功能 |
| --- | --- |
| 启动与存储 | 独立冷启、`userdata` (~55 GiB ext4) 持久化、UFS HS-G3、双级 Swap（2 GiB `zram0` `lzo-rle` + 3 GiB `system` 物理分区） |
| 桌面与 GPU | Denial Mobile `0.7.6-1` + `denial-plugin-manager`、Adreno 530 GPU 624 MHz 硬件加速、原生分辨率触控与手势、原生电源菜单 |
| 常用应用与中文 | `foot`、`firefox-esr`（Wayland 原生）、`pcmanfm`、`mousepad`、`galculator`、`gpicview`、`xarchiver`、`htop`、`curl`、`nano`、`fonts-wqy-zenhei`、`fcitx5` + `Rime` 简体拼音 |
| 性能与电源 | 四核 `schedutil` 动态调频、短按电源键 DPMS 熄屏/亮屏、墙充快充 (~1.08 A)、电脑 USB 500 mA 回插修复 |
| 连接与外设 | Wi-Fi、蓝牙基础 (`H3`)、TFA9890 扬声器外放 (`A1`/PulseAudio)、USB Host/OTG/HID/Storage/VFAT/ConfigFS 内核栈 (`L115-usb`)、SLPI 传感器协处理器启动 |
| 调试与分发 | `COM31` 串口调试命令（含免按键 `FASTBOOT`）、首次启动用户名与 `root` 密码交互向导 (`g0345d-firstboot`)、Windows/Linux 一键线刷脚本 |

### 已知限制
- **手电筒 (`pmic@3:0xd300`)**：可被 Denial 快捷开关识别并点亮，但硬件 Flash 模式 `0xd340` 安全计时器上限约 1.28 秒后自动熄灭（待后续切常亮模式）。
- **振动马达 (`pmic@3:0xc000`)**：驱动节点与寄存器读写已通，但 `PLAY_REG` (`0xc070`) 触发未起振。
- **传感器 (`SLPI`)**：协处理器固件已拉起并处于 `running`，用户态传感器桥接尚未接入。
- **手机专项**：蜂窝基带/通话/短信、摄像头、指纹、GPS 尚未适配。
- **系统服务**：当前桌面会话以 `root` 运行，尚未完整启用 `systemd` / `logind`；完整 `s2idle` 休眠尚未常驻接入电源菜单。

## 主要源码目录

- [`experiments/L123-torch/`](experiments/L123-torch/) — 当前已固化 `boot` 分区对应的完整板级源码与构建脚本：
  - `g0345d.c`（DRM/DPMS 与背光控制）、`pmic3.inc`（PMI8994 闪光灯与振动）、`usb.inc`（USB 充电与 PC 500 mA 回插修复）
  - `init.c`（早期 PID 1 与串口命令含 `FASTBOOT`/`VIBE`/`TORCH`）
  - `kernel.sh`、`check-config.py`、`ufs-ro.config`、`auto.sh`、`mobile.sh`、`build.py`
- [`experiments/L107-dpms/`](experiments/L107-dpms/) — 短按电源键 DPMS 熄屏/亮屏修复说明
- [`experiments/L115-usb/`](experiments/L115-usb/) — USB Host/OTG/ConfigFS/VFAT 内核栈说明与配置策略
- [`release-tools/`](release-tools/) — v1.0 分发线刷包脚本与说明（`flash.bat`、`flash.sh`、`README.md`、`SHA256SUMS.txt`）
- 历史阶段（`L006–L020`）：保留在 [`experiments/`](experiments/) 与 [`patches/`](patches/) 供追溯。patches/ 不是当前版本的完整顺序补丁集，不要把其中所有补丁一次性应用到内核树。复现 v1.0 应以 xperiments/L123-torch/kernel.sh 和 uild.py 的选择为准。patches/ 不是当前版本的完整顺序补丁集，不要把其中所有补丁一次性应用到内核树。复现 v1.0 应以 xperiments/L123-torch/kernel.sh 和 uild.py 的选择为准。

## v1.0 分发包校验值（镜像不入库，按需自行构建或通过 Release 下载）

```text
15e57d381c2979d58b6d3023c973e7c0d586ddf07a948b7d068bbc2d43e82a80  boot.img
6dcd5af0ccccdecb9267ff6c2cdf7e16b2cbde9aeec9d87a773c73e429100f7f  system-swap-3g.sparse
e982e45c11d1d0b554b7894ea95f544565681cbdd751694008a7d490f1f7fa19  userdata.sparse
```

> 仅限格力 G0345D（MSM8996）使用，刷写会覆盖 `boot`、`system`、`userdata`，不会修改 `recovery`、`modem`、`persist`、`dsp`、`fsg` 和 GPT。


