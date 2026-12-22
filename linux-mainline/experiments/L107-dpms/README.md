# L107-dpms · 正式桌面 + 原生电源菜单 + 外放音频 + 短按熄屏背光修复

2026-12-21 · Gree G0345D · Linux `7.3.8-g0345d-key1` · **已刷入 `boot` (`sde17`) 并冷启动验证通过**

## 已刷入组合
* `boot` (`sde17`)：`experiments/L107-dpms-img/out/compact-ram.img`
  * SHA-256：`2ab0acbe4c23744ca275c23f2c63d8af9456fc2ce7737559395854e4246d32f4`
  * `Image` SHA-256：`4288e6c50d8be4e504267c52dbcec485617fa973badb786b113d25e4123be6db`
  * `mob1.dtb` SHA-256：`678a00b9bb0702a215c85cab36bff3e39b8430a1cd3b32dcc3dacb9b571e08ba`
* `userdata` (`sda9`)：`experiments/L104-clean-img/out/userdata-l104-073-lossless.sparse`
  * SHA-256：`8a7539b0d90f8930f094c71623d9bac548d01bae535c157020f4131db5fe01ef`
  * 无损 sparse 打包（513,385 个已分配块全部为 `RAW`，仅跳过 13,942,858 个空闲块），含 `Denial 0.7.3-1`、`a530v3_gpmu.fw2`、`scale=DSI-1,2.75`、`/usr/sbin/seatd`、`/pool`、`/touch`。
* `recovery`、`system` 与 GPT 未改动。

## 本轮解决的四个关键问题
1. **`userdata` 段错误根因**：此前 `img2simg` 把已分配全零块编成 `DONT_CARE`，刷写后保留 UFS 旧数据导致 `deniald`（`0.7.3-1` 与 `0.7.6-1` 均如此）在 `gles-19` 段错误；改为无损 `RAW` sparse 并补齐缺失板级文件后通过。
2. **原生电源菜单与无 GPT 测试应用**：`L105-native` 移除 `/key`（`EVIOCGRAB`）与 `power-ui.sh`，将 `pm8941_pwrkey` 交给 `seat0`，移除所有 `g3-*.desktop`，桌面仅保留官方 `Welcome`、`Settings`、`foot`。
3. **桌面内 TFA9890 外放音频（`A0 → A1`、`S111111`）**：
   * `L106-audio` 补齐 5 个缺失内核配置：`CONFIG_QRTR=y`、`CONFIG_QRTR_SMD=y`、`CONFIG_QCOM_Q6V5_PAS=y`、`CONFIG_RPMSG_QCOM_GLINK_SMEM=y`、`CONFIG_QCOM_PD_MAPPER=y`。
   * `mobile.sh` 的 `LD_LIBRARY_PATH` 补上 `/run/svc/mods`（解决 `module-alsa-sink.so` 找不到 `libalsa-util.so`）。
   * 实测 `P2 adsp_state=running`、`P2 audio sink=Speaker vol=30%`、`H3A1R0`、`S111111`。
4. **短按电源键不熄屏而闪跑码**：`L107-dpms/g0345d.c` 新增 `bl_set()`：
   * `hide()` 先调用 `backlight_disable(g0345d-dcs)` 再 `restore_at("disable")`；
   * `show()` 先完成新帧 latch 再 `backlight_enable(g0345d-dcs)`；
   * `rescue()` 恢复背光以便排障。
   * 实测两次 DPMS 均记录 `restore=0 disable light=0`，唤醒恢复 `b64` 与 `flip fb=41 rc=0 live=fb`。

## 实机数据快照（2026-12-21）
* 冷启动：`display-10-3890250-1593600-2150400-624000000-...-S111111`，约 57 秒进桌面。
* 熄屏 USB2 SDP 500 mA：`+100 ~ +189 mA Charging`（`3.964V`，`66%`，`34.0°C`）。
* 亮屏 USB2 SDP 500 mA：`-167 ~ -433 mA Discharging`。
* 待推进：原生 `s2idle` 按键唤醒验证、SMBCHG 充电器类型只读识别（`DCP`/`CDP` 后再开放高电流）。
