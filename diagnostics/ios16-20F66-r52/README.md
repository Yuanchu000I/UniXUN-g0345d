# G0345D iOS 16.5 (20F66) — R52 MSM8996 v3.1 4-Core Kryo Uniform SMP, SPI-IPI & Live-APFS Benchmark

- **Date**: 2026-12-30
- **Target**: GREE G0345D (Qualcomm MSM8996 v3.1 / Adreno 530v3 / PM8994 rev 2.0 / PMI8996 rev 1.1)
- **OS Target**: iPhone iOS 16.5 build `20F66` / Darwin 22.5.0 (XNU `8796.121.2` + 16 authentic 20F66 donor kexts prelinked)
- **Mode**: Pure volatile RAM boot only (`flash: false`), strictly read-only XNU UFS (`wr=0`), strictly WLED-allowlisted SPMI PMIC (`3:0xD9` only; zero PMIC voltage writes), zero GPT/partition edits.

This directory exports the R52 4-core Kryo SMP driver headers (`drivers/`), offline ASan/UBSan unit test (`tests/`), portable ADT builder and idempotent patcher (`tools/`), and round-trip verified incremental patches from `r39` (`patches/`).

## Root-Cause Closure (`R52a → R52b → R52c → R52d`)

1. **`R52a` — Qualcomm TZ drops `ICC_SGI1R_EL1` Self-SGI 0**:
   - Real-silicon probe confirmed PSCI 1.0 `CPU_ON_64` (`0x00010000`) and all 4 GICR frames are present, but `ICC_SGI1R_EL1` Self-SGI 0 never fires (`boot_ipi=0, sgi_rx=0, sgi_tx=1`), matching UniXNU's upstream `drivers/ArmCpu/ArmCpu.cpp` workaround for Qualcomm hypervisors.
2. **`R52b` — Auto-Fallback Software-Pended SPI-IPI (3/4 Cores Online)**:
   - Added `g52_gic_diag_boot()` and two-pass `g52_spi_ipi_setup()` (Pass 1 verifies `GICD_IGROUPR` NS Group-1 readback; Pass 2 `DS=0` fallback verifies `GICD_ISENABLER` readback), scanning 4-aligned candidates down from `min(1008, g52_gicd_max_intids(GICD_TYPER) - 4)`.
   - Real silicon reported `GICD_TYPER=0x007f0473` (`ITLinesNumber=19`, `max_intids=640`), so scanning selected **`spi_base=636`** (hardcoding `1008` would have been out of range!).
   - Brought **3/4 cores online** (2 Silver + 1 Gold, `mask=0x00000007`, `cur_cpu=2`) and exposed 3 exact bugs: `cpu3` stuck at `step=0`, `cpu1/2` stuck at `step=4`, and SMP `'F'` reboot hanging USB `COM43`.
3. **`R52c` — 4/4 Cores `step=5` & SMP-Safe Reboot**:
   - **`cpu3` `step=0`**: Built-in `libArmCpu.a` (`ArmCpu::start()`) runs for `cpu0` during `PE_lockdown_iokit()` and increments `ml_processor_register()`'s static `reg_cpu_count` (`0 → 1`). Added `g52_re_register_boot` in `osfmk/arm64/machine_routines.c` to skip double-counting `reg_cpu_count` and skip duplicate `kpc_register_cpu()`.
   - **`cpu1/2` `step=4 → 5` race**: `processor_start()` returns immediately without `WAIT_FOR_START`. Removed premature `step=5` store in worker thread; boot loop promotes `step=5` only after observing `step >= G52_STEP_SELF_IPI_SENT && g52_irq_sgi_cnt[i] > 0`.
   - **SMP-safe `'F'` reboot**: Pre-maps `PS_HOLD`, quiesces non-owner cores into `wfi` via IPI (`g52_smp_quiesce_others_for_reboot()`), clears `DWC3_DCTL.RUN_STOP` to detach USB cleanly, then triggers `PS_HOLD` reset (with `PSCI SYSTEM_RESET` and APSS WDT fallbacks).
4. **`R52d` — Apples-to-Apples Full Live-APFS Benchmark on 4/4 Kryo SMP**:
   - Re-staged unmodified 20F66 `/data/unixnu/{sysos,os}.apfs` (byte-for-byte SHA-256 verified, zero `tune2fs` edits) and ran the exact `R51b` 320 s live-APFS userland cadence on the untouched `R52c` RAM image.

## Verified 4/4 Kryo SMP Counters (`R52c` & `R52d`)

- `[SMP-INFO] init=1 dt_cpus=4 online=4 boot_ipi=1 ipi_mode=1 spi_base=636 psci=0x00010000 feat=0x00000000`
- `[SMP-GIC0] grp=0x00000000 en=0x080000ff pend=0x00000000 mod=0x00000000 waker=0x00000000 dctlr=0x00000012 dtyper=0x007f0473 prio0=0x80808080`
- `[SMP-GICR] r0=0x00000000/en=0x080000ff r1=0x00000001/en=0x08000001 r2=0x00000100/en=0x08000001 r3=0x00000101/en=0x08000001`
- **`R52d` @ 315 s** (`cur_cpu=1`, `[SMP-XCALL] cnt=4 mask=0x0000000f us=48`):
  - `cpu0` (Silver `0x0000`, `midr=0x511f2112`): `step=5 rc=0 tmr=483838 sgi_rx=28179 sgi_tx=26395`
  - `cpu1` (Silver `0x0001`, `midr=0x511f2112`): `step=5 rc=0 tmr=426336 sgi_rx=24168 sgi_tx=26443`
  - `cpu2` (Gold `0x0100`, `midr=0x511f2052`): `step=5 rc=0 tmr=197200 sgi_rx=19803 sgi_tx=18862`
  - `cpu3` (Gold `0x0101`, `midr=0x511f2052`): `step=5 rc=0 tmr=100928 sgi_rx=13948 sgi_tx=14517`
- **All subsystems healthy (`0` panics, `returned_to_fastboot: true`)**:
  - `CpuFreq` dynamic governor across all 3 domains (`APC0`/`APC1`/`CBF`): `lo_est=649 / hi_est=1228`, `mode=3 ok=12 fail=0 ups=4 downs=5 therm=0`, `S11=905 mV` RO, `21/21` TSENS.
  - Dual APFS live mount: `[R49-MOUNT] ran=1 sysos_rc=0 os_rc=0 overlay=1 powerd_lnk=0 pw_magic=0xfeedfacf`, `[R50-APPS] calc_rc=0 calc_sz=345632 calc_magic=0xfeedfacf fw_links=21`.
  - `PMIC` (`apids=14/14`, WLED `ok=1`, Buttons `ud=1 ed=1 cli=1`, `soc=71% vbat=4038mV usb=1 chg=1`), `Adreno 530v3` (`G5OK 1,1,1,1`), all 10 UFS media `wr=0 err=0`.
  - Visual check: Home (4 icons + green 71% charging battery), `Calculator`, `Settings`, and `Display & Brightness` match `R51b` pixel-for-pixel.

## Apples-to-Apples Live-APFS Benchmark (`R50c → R51b → R52d`)

| Metric | `R50c` (1×Silver 883 MHz) | `R51b` (1×Silver 1228 MHz) | **`R52d` (4/4 Kryo 1228/1248 MHz)** | vs `R50c` / `R51b` |
|---|---:|---:|---:|---:|
| `powerd[6]` spawn | `118.14 s` | `85.42 s` | **`75.48 s`** | `-36.1%` / `-11.6%` |
| `PMIC-BTN` / `backboardd` | `122.66 s` | `88.31 s` | **`83.48 s`** | `-31.9%` / `-5.5%` |
| SpringBoard first frame (`sw=1`) | `236.17 s` | `190.88 s` | **`170.48 s`** | `-27.8%` / `-10.7%` |
| `Calculator[23]` cold launch | `+22.28 s` | `+12.69 s` | **`+1.92 s`** (UI `+3.23 s`) | **`11.6×` / `6.6×`** |
| UFS `rand4k QD8` | `47.1 MB/s (11,519 IOPS)` | `48.9 MB/s (11,946 IOPS)` | **`134.0 MB/s (32,715 IOPS)`** | **`2.85×` / `2.74×`** |
| UFS `seq128k QD8` | `254.0 MB/s` | `258.8 MB/s` | **`281.8 MB/s (2,150 IOPS)`** | `+10.9%` / `+8.9%` |
| UFS `seq512k QD8` | `261.6 MB/s` | `276.8 MB/s` | **`278.4 MB/s (531 IOPS)`** | `+6.4%` / `+0.6%` |

## Offline Host Verification

```sh
cd diagnostics/ios16-20F66-r52
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -Idrivers tests/test_smp_core_r52.cpp -o /tmp/test_smp_core_r52 && /tmp/test_smp_core_r52
```

Portable tools:
- `python3 tools/build_smp_adt_r52.py --in <r51-single-cpu.adt> --out <r52-4cpu.adt>`
- `python3 tools/patch_r52.py --xnu <xnu-8796.121.2-worktree>` (idempotent double-pass verified)

## Real-Silicon Verification Digests (Local Logs & Volatile RAM Images, Excluded from Git)

| Run | Log Bytes | Log `raw_sha256` | Volatile RAM `image_sha256` | Key Verified Result |
|---|---:|---|---|---|
| `r52a_live_grab` | `229,732` | `46b8fc7af5625e3b5b16b9c561b3255960d2ef71355ea4f18d9cb4b1cfb1dc4f` | `n/a (manual grab)` | PSCI 1.0 + 4 GICR frames confirmed; Self-SGI 0 dropped (`boot_ipi=0`) |
| `r52b_4core_smp_verify` | `1,092,908` | `240b8f9cb95a43e42ec22fae5a9e036a04610dc7d92eae8478f83f6254a80188` | `ab4eaf0ce9073b06c215566cabd24f8e6262ccb5a501a1d38d7888e8365f7274` | SPI-IPI fallback (`spi_base=636`) brings 3/4 cores online (`mask=0x7`) |
| `r52c_4core_smp_verify` | `1,741,569` | `e0be35380e5a2980970f4b23e185a570c7900acf45ef9213cc027a5a07dac5eb` | `17c512c7bd92c0bd62a395b94c3696920deba8c3d38fdda120fdca2f590dea94` | 4/4 cores `step=5` (`mask=0xf, cur_cpu=3`), 538 touches, auto fastboot return |
| `r52d_4core_live_apfs_bench` | `1,986,444` | `0fe9b8dd1421800f5f17a32759ac3f0033048ffdb6a8926c057849bd5a1fd491` | `17c512c7bd92c0bd62a395b94c3696920deba8c3d38fdda120fdca2f590dea94` | 4/4 SMP + live dual-APFS (`Calculator +1.92s`, `rand4k QD8 134 MB/s`, `0` panics) |

## Public Hygiene Note

No Apple/OEM binaries, raw ADT blobs, firmware `.img` files, original screenshots, device serial numbers, credentials, or local absolute paths are distributed in this repository.
