# G0345D device repository

Read README.md, porting.toml, docs/status.md, docs/firmware-dependency.md and
source-pins.toml before changing this port. Follow the official device, records,
packaging and UEFI guides linked from README.md.

- Target: GREE G0345D / msm8996 / iPhone iOS 16.5-20F66, experimental.
- Current diagnostics: diagnostics/ios16-20F66-v160, 151 ordered patches
  against XNU 8796.121.2. The 46-patch diagnostics/ios16-20F66 export is an
  earlier immutable snapshot. Root XNU 8796.101.5 is a separate proposal;
  board patch_series and root patches/xnu/series must remain empty.
- iPadOS 17 work is abandoned. Its 51 retired root patches and M42/M71 evidence
  belong to historical commit 53ce24cd0e727914f4e25f32b44815cd00885774.
  Keep the historical source-snapshot hash manifest unchanged.
- Current evidence reaches XNU/BSD, with repeated timer INTID27 completion and
  thread-call daemon progress; selected-thread blocking was reached, but
  maintenance-tail checkpoints were not observed. Root mount/userspace,
  timeout, exact hang/fault PC and Android recovery cause remain unverified.
  Stage 5 is incomplete; do not claim full iOS boot.
- Separate USB-function evidence (V115, 2026-11-29) shows the first EP0 OUT
  SetEpConfig command still active with DALEPENA=0 even though USB2 PHY bit 8
  was clear after Start. No enumeration or RAM receive succeeded. Continue
  from frozen V115 with read-only command/core-state capture; do not add
  KEEP_CONNECT, RUN_STOP, PHY or other connection writes without new evidence.
  Never send RAM data unless the device explicitly shows USB CONFIGURED.
- Source publication does not authorize builds, image generation, device reboot
  or tests. Future authorized tests use fastboot boot only; never flash.
- Preserve FD base 0x91700000 and size 0x600000, kernel_size 54773873 and fixed
  container layout. Preserve initialization, the WFE algorithm and UBSAN.
- Preserve exact diagnostic patch order and inherited names/symbols. Do not
  apply this stack through the unrelated root profile or apply a patch twice.
- Record changed code paths and findings/evidence in porting.toml. Never label
  linked scaffolds as functional drivers or claim a complete iOS boot.
- scripts/package.sh is the unchanged official template. Legacy firmware work
  belongs in a companion repository; clean end-to-end reproduction is pending.
- Never publish proprietary images, binaries, raw ADT, device seeds, serials,
  private keys, original photographs, local absolute paths, caches or outputs.
  Publish sanitized derived summaries rather than copying private reports.
- Run python3 scripts/check-repository.py and git diff --check after edits;
  use --base with a real committed base for changed-area validation.
- Do not reset/clean original worktrees or invent hardware-tested commits.
  Historical logs predate this curated repository revision.
