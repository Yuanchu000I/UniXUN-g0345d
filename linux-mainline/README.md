# GREE G0345D · 主线 Linux

MSM8996 · Linux 7.3.8 · Debian 13.8 arm64 · L020 / 2026-12-13

This branch contains the device-specific Linux sources and UEFI changes. Single-core RAM boot reached Debian userspace on hardware. Sustained SMP resets remain unresolved. The upstream kernel, vendor firmware, device images and private evidence are excluded.

## 当前进度

实机通过原厂引导程序、EDK2 和 Linux EFI stub 进入内存中的 Debian，simplefb 显示 1080 × 2160，行跨度 3240 字节。诊断 PID 1 自动打印结果。看到 Shell 提示符不代表已有交互输入。暂用 maxcpus=1。未启用 Linux USB、网络或块设备。

| 阶段 | 实机观察 |
| --- | --- |
| L006–L008 | 确认启动内存布局，处理 RAM 盘与显示缓冲区重叠，单核进入 Debian |
| L009–L012 | 多核配置下出现复位，延迟上线 CPU 1 成功后仍重启 |
| L013–L014 | 双核运行约 5 或 10 秒后恢复单核，后续心跳正常 |
| L015–L016 | 四核执行掩码 0F。分别在 +15s 和 +30s 上线，末帧约 +34s 和 +49s，随后重启 |
| L017 | 四核约 15 秒后恢复单核，心跳超过 +90s |
| L018 | 仅增加 CPU 1 仍然复位。末帧时间不能确定复位时刻或原因 |
| L019 | 单核枚举版本，仅离线验证 |
| L020 | 实机两次枚举均显示 APCS、RPM proc、GLINK RPM、SMD RPM、RPM clock 和 GCC 各绑定一个设备，心跳 +95s，uptime 100s |

L020 的 RPM 调压器驱动绑定数为 0，尚未配置 PM8994 供电节点。GCC 有 sync_state pending 消息。下一步核实 [USB 与 PHY 关系](experiments/L020-probe/usb-dt.json) 和电源依赖。没有验证 USB 枚举或供电。上表来自本地实验记录，发布分支本身没有上机测试。

## 源码入口

- [Linux 源码锁定记录](sources.lock) 和 [板级补丁](patches/0001-arm64-dts-qcom-add-gree-g0345d.patch)
- [内核配置](experiments/L020-probe/kernel.config)、[简单帧缓冲区覆盖](configs/l003-simplefb.dtso)、[PID 1](debian/init-l020.c)
- [EFI 启动](experiments/L020-probe/src/Launch.c)、[固件校验](experiments/L020-probe/src/Check.c) 和 [UEFI 补丁](patches/uefi)
- [诊断迭代](debian)、[实验源码](experiments)、[离线工具](scripts)

## 内核构建

在 Linux 文件系统工作目录内，准备与 sources.lock 一致的干净 linux-7.3.8 源码，先核对上游签名和摘要。使用 Bash、Make、AArch64 GCC、binutils、dtc、fdtoverlay、flex、bison、bc 和内核构建依赖。从本目录执行一次板级补丁。

```bash
export LINUX_WORK="$HOME/g0345d-linux-work"
patch -d "$LINUX_WORK/linux-7.3.8" -p1 < patches/0001-arm64-dts-qcom-add-gree-g0345d.patch
bash scripts/kernel-l020.sh "$LINUX_WORK/l020"
```

输出 Image、kernel.config、simplefb.dtbo 和 l003.dtb。板级描述仅适用于实验启动链。裸板 DTB 不能替代引导阶段的内存保留和启动参数交接。

## 重现边界

Debian 基础层锁定于 debian/sources.lock。build-debian-rootfs.py 生成基础归档。build-l020-initramfs.py 需要校验匹配的 L002 XZ 归档。fat-l020.py 在 24 MiB FAT 内保留压缩配置。相关摘要用于识别构建差异。

固件脚本保留实验流程，依赖外部 EDK2 源码快照、配套工具和 L006 私有输入。公开版已替换本机路径，构建记录及二进制哈希可能变化。缺少对应输入时校验会停止。没有发布可刷写包或真机发送脚本。虚拟机测试需要 QEMU、AArch64 EFI、Pillow 和 Unicorn，虚拟平台无法验证手机电源和时钟。请勿将混合版本固件用于实机。

原始设备照片、序列号、厂商二进制和缓存不随源码发布。各源文件和上游项目的许可声明继续适用。
