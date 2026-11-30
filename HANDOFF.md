# Demonbrandt — developer handoff

Updated 2026-11-30. Read this first in a new chat, then DEVELOPMENT.md and switch/README.md. Verify current HEAD, pin and live Actions before edits. This is a technical continuity record, not a release announcement.

## Mission and maintainer standards
- Native Horizon OS / Atmosphere ARM64 NRO of Demon's Souls (PS3 2009). Primary tester: modded Switch OLED. Original Switch family target; OLED evidence is not proof for other models.
- Stable original 30 FPS at stock clocks is the aspiration and release design requirement; no mandatory or automatic overclock, sys-clk, Linux/Switchroot, Android or RPCS3 on console. Preserve visual correctness and gameplay timing; profile before optimization. Record actual clock/power mode when available, distinguish user reports from telemetry.
- Public CI is asset-free. User-side lifting/building of legally dumped game code; no game assets, keys, generated retail code or game-derived NROs in public repo/CI. Preserve upstream MIT and third-party notices. Keep desktop paths intact.
- Follow Konoko-NX and PerfectDarkZero-NX development standards: small scoped changes, exact commits and CI run IDs, user hardware logs, reproducible acceptance gates, honest limitations. Update this file and DEVELOPMENT.md every meaningful batch. Retain history and known-good artifacts. Inspect logs for private/retail data before committing.

## Baselines
- Repo https://github.com/DaemonArchangel/Demonbrandt (master).
- Soulbrandt fork baseline d6ed45a2369824116533a6d10deea2ddb4c549d5. Upstream alpha supports Windows/Linux, experimental Mac ARM64; no upstream Switch game run established.
- Actual runtime pin JonathanDC64/ps3recomp 3b71de065cbc548e7356a7e685ded1249a70702a (ps3recomp.pin). Do not replace blindly. No runtime fork yet.
- Runtime vm.h and boot_main.cpp require 4 GiB-aligned 32-bit guest arena, sparse backing, mapping/protection and fault strategy; HLE/SPU coherence and PPU stack assumptions need exact audit. sse2neon and portable renderer exist. Upstream docs/120-portable-renderer.md, docs/83-what-holds-the-palace-frame.md, docs/48-spu-ring-loops-native-plan.md.
- GCC 15.2 probe works; runtime needs separate Clang/musttail ABI audit. GPU: evaluate NVK first, deko3d fallback, no verified compatibility yet.

## Gates
| Gate | Status | Evidence |
|---|---|---|
| M0.1 CPU and sparse pages | CI + hardware PASS | 73592727f603c4f9172f8081adbd5a9bfb03f311 / run 46352382765; user demonbrandt-probe.log and readable console, + exit |
| M1a bulk memory | implemented; CI/hardware pending | switch/memory, workflow demonbrandt-memory.yml; separate reprotection diagnostic |
| M0.2 GPU capabilities | pending | no graphics test yet |
| M1b permissions/faults | pending | no deliberate faults or exception handling tested |
| M2 runtime, M3 game boot, M4 graphics/gameplay, M5 performance | untested | no runtime/game linked |

M0.1: applet type 0, core mask 7 (cores 0–2), 3285 MiB total; used 3281.1367 MiB before/after, only 3.8633 MiB reported headroom. Default libnx heap likely explains this (confirmed source behavior, not direct heap telemetry). Seven independent 4 KiB pages at 0x10000, 0x10000000, 0x20000000, 0x30000000, 0x40000000, 0xc0000000, 0xd0000000 mapped/read/unmapped successfully. Base 0xc00000000, 4 GiB aligned. Reservation is software, not a kernel reservation. NEON endian/shuffle, TLS, two workers with 20,000 atomic increments, lock-free 32/64-bit atomics passed. No clocks/firmware logged. No full VM correctness or GPU conclusion.

## Resume plan
1. Check latest Demonbrandt Switch M1a memory workflow. If green, download demonbrandt-nx-m1a-memory, copy des_nx_memory.nro to sdmc:/switch/ and run via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-memory.log; if crash, last lines/error. Require M1A_BULK_RESULT=PASS; REPROTECTION is independent and may be unsupported. No mandatory patches or overclock.
2. M1a uses a 128 MiB requested libnx heap (ignored if loader overrides heap), conservative headroom guard and five concurrent disjoint representative regions (~689.94 MiB), per-page first/last-word sentinel checks, hole and cleanup queries. Not a complete VM implementation. If blocked by budget, examine override and mapping accounting; do not force allocation. If reprotection unsupported, study PDZ M1b/M1c exception results and choose a PS3-specific approach, not blind reuse.
3. In parallel or next, audit exact pinned portable GPU backend features and implement asset-free NVK capability test. Confirm toolchain, WSI, shader path and memory budget. Preserve fallback deko3d option.
4. After memory/permissions strategy validated, implement actual runtime adapter and test synthetic PPU/SPU/SPURS with Clang. User-side game lift only after runtime gate. Start with one verified region/build. Optimize stock-clock workload after first gameplay.
5. Record CI and hardware results separately. Missing summary or crash is not pass. No claims of playable build until tested.

Workflow notes: devkitPro container tag latest remains floating; pin tested image digest later. Inherited desktop workflows may trigger on pushes; do not disable blindly. Preserve original M0.1 artifact.
