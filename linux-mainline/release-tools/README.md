# Gree G0345D 主线 Linux 线刷包（v1.0 · 2026-12-22）

基于 **Linux `7.3.8-g0345d-key1`** + **Debian 13 (Trixie) ARM64** + **Denial Mobile `0.7.6-1`**。

> **警告：仅限格力 G0345D（骁龙 820 / MSM8996）使用！**  
> 刷写会覆盖 **`boot`、`system`、`userdata`** 三个分区（不会修改 `recovery`、`modem`、`persist`、`dsp`、`fsg` 和 GPT 分区表）。请提前备份手机个人数据。

## 包含内容

| 文件 | 作用 |
|---|---|
| `boot.img` | 主线内核 `7.3.8` + `mob1.dtb` + `debian-initrd`（`L123-torch` 稳定基线） |
| `system-swap-3g.sparse` | 3 GiB 物理 Swap 分区稀疏头（`LABEL=G0345D_SWAP`，低优先级 `10`） |
| `userdata.sparse` | 无损稀疏根文件系统（~55 GiB ext4，含 Denial `0.7.6-1`、常用软件、中文输入法与首次设置向导） |
| `flash.bat` / `flash.sh` | Windows / Linux 一键线刷脚本 |
| `SHA256SUMS.txt` | 全部镜像与脚本的 SHA-256 校验值 |

### 预装功能与软件
- **桌面**：Denial Mobile `0.7.6-1`（含 Settings、Welcome、Polkit）+ `denial-plugin-manager`
- **常用应用**：`foot` 终端、`firefox-esr`（Wayland 原生）、`pcmanfm` 文件管理器、`mousepad` 文本编辑、`galculator`、`gpicview`、`xarchiver` + `unzip`、`htop`、`curl`、`nano`、`usbutils`、`xdg-utils`
- **中文与外观**：`fonts-wqy-zenhei`（文泉驿中文字体）、`adwaita-icon-theme`、`fcitx5` + `Rime` 简体拼音（`Ctrl+Space` 切换）
- **内存与存储**：UFS HS-G3，双级 Swap 共 **5 GiB**（2 GiB `zram0` `lzo-rle` 优先级 `100` + 3 GiB `system` 优先级 `10`）
- **硬件已通**：Adreno 530 GPU 624 MHz、四核 `schedutil` 调频、Wi-Fi、蓝牙基础、扬声器外放、短按电源键熄屏/亮屏、墙充快充与电脑 USB 500 mA 回插充电、USB Host/OTG/VFAT/ConfigFS 内核栈、SLPI 协处理器启动

## 刷机步骤

1. 电脑安装 `fastboot`（Windows 推荐放到 `C:\platform-tools\` 或本目录，也可加入 `PATH`）。
2. 手机关机后按住 **电源键 + 音量减** 进入 fastboot 模式，通过 USB 连接到电脑。
3. （可选）校验文件完整性，核对 `SHA256SUMS.txt`。
4. **Windows** 双击运行 `flash.bat`；**Linux/macOS** 运行 `chmod +x flash.sh && ./flash.sh`。
5. 按提示输入 `YES` 开始刷写（约 2 分钟），完成后自动重启。

## 首次启动设置（用户名与 root 密码）

首次进入桌面（约 60 秒）后，会自动弹出 **「首次设置 / First-Boot Setup」** 终端窗口：
1. 设置并确认 **`root` 密码**；
2. 输入你想要的 **普通用户名**（小写字母/数字/`_`/`-`，回车默认 `mobile`），脚本会自动创建用户并加入 `sudo`、`video`、`render`、`input`、`audio` 组，同时拷贝桌面与输入法配置；
3. 设置并确认该用户密码；
4. 完成后自动清除首次启动标记，以后随时可在应用列表打开 **首次设置向导** 或在终端输入 `g0345d-firstboot` 重新运行。

## 已知限制
- 目前作为便携 Linux 电脑/终端机可用；基带通话/短信、摄像头、指纹、GPS 尚未适配。
- 闪光灯仍会在约 1.28 秒后硬件超时熄灭；振动马达暂未出声/起振；SLPI 传感器用户态尚未接通。
- 短按电源键目前为熄屏（DPMS），完整 `s2idle` 休眠尚未常驻接入电源菜单。
- 当前以 `root` 桌面会话运行，未完整启用 `systemd` / `logind`；外接 USB OTG 键鼠/U 盘需自行实测。
- 调试串口（USB CDC `COM` 口）支持：`PING`、`STATUS`、`STAGE`、`HEALTH`、`FASTBOOT` 等命令。
