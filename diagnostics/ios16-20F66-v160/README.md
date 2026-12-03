# G0345D iOS 16.5 diagnostic export: V160

This directory preserves the ordered XNU source patches used for the V160
G0345D/MSM8996 diagnostic build. It is a later snapshot than
[`diagnostics/ios16-20F66`](../ios16-20F66/README.md), whose 46-patch manifest
and historical bytes remain unchanged.

## Source identity

- Target: GREE G0345D / MSM8996, iPhone iOS 16.5 build 20F66 / Darwin 22.5.0.
- XNU: 8796.121.2, source revision
  `c54f35ca767986246321eb901baf8f5ff7923f6a`.
- Ordered patch count: 151. `patches/xnu/series` is authoritative; `manifest.json`
  pins its bytes and every exported patch by size and SHA-256.
- Build scope: native-only XNU diagnostic; prelink skipped; no 20F66 donor
  kexts. This stack is not installed into the root board or OS proposal series.

## V160 observation

The supplemental device photograph dated 2026-12-03 shows XNU/BSD execution.
The first root-period timer interrupt is INTID27; the encoded C-handler
checkpoint is `0x606`, indicating the handler epilogue returned. The sampled
daemon/timer cell is `FFFF000023000023`: all 16 sticky daemon checkpoints and
35 timer entries plus 35 completions were observed. This establishes repeated
timer dispatch/completion in the sample and daemon/group-scan/wait-assert
progress. The selected thread reached a pre-block checkpoint. Maintenance-tail
checkpoints 0..5 were not observed.

The displayed wait address resolves to `_thread_call_daemon_continue` in the
consumed Mach-O, but is a reused pre-continuation branch checkpoint, not a
fault address. The photo does not establish a 30-second timeout, root mount,
userspace, the exact hang/fault PC, or the cause of later Android recovery.
The original photo and binaries are intentionally not included; this text is a
derived summary, not a substitute for those private inputs.

The accompanying host build, final image readback, linked-source audits and
image identities were checked in the local V160 work session. Those artifacts
are not distributed here. The inherited structured diagnostic checker failed
on a string-valued evidence item in both the V159 baseline and V160 candidate;
it is not represented as passing. No clean-checkout standard release or full
iOS boot is claimed.

## Integrity check

From this directory, run:

```sh
python3 -c 'import hashlib,json,pathlib; p=pathlib.Path("."); m=json.loads((p/"manifest.json").read_text()); assert len(m["ordered_patches"])==151; assert (p/"patches/xnu/series").read_text().splitlines()==m["ordered_patches"]; [(lambda b,e: (None if len(b)==e["bytes"] and hashlib.sha256(b).hexdigest()==e["sha256"] else (_ for _ in ()).throw(ValueError("hash mismatch"))))((p/n).read_bytes(),e) for n,e in m["files"].items()]; print("V160 export integrity passed")'
```

This checks the exported text snapshot only. It does not fetch sources, apply
the patches, compile XNU, package firmware, or operate a device. Firmware,
images, raw ADT, local overrides, original photographs, identifiers, seeds,
credentials and private reports are excluded.
