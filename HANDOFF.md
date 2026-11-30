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
| M1a bulk memory | CI PASS; hardware BLOCKED | a70e180a430d25b2d180e5da73fbb258f2ef1f63 / run 46353266757; loader overrides 128 MiB heap, no bulk allocation attempted |
| M1a2 heap-backed mapping | CI + hardware PASS | d5f2bf3aa683ff5d43deeb371430a8dd0ca779ca / run 46354317049; 689.9375 MiB simultaneously mapped, all sentinels/writeback/cleanup PASS |
| M1b1 protection/remap | CI + hardware PASS; direct RO/NONE unsupported | b154c41fc73006558822acd0c2b8736183b6b703 / run 46354749147; zero/guard/EA, 16 remaps and cleanup PASS; both reprotect RC 0xd401 |
| M0.2 GPU capabilities | pending | no graphics test yet |
| M1b2 bounded fault checkpoint | CI + hardware PASS | e521e81fbce2968e6f6c0523c2a44423662b4139 / run 46355193427; three precise read/write/guard faults, cleanup PASS |
| M1b3 transparent retry | CI + hardware PASS | 657c87a0262e5673cf9e65206f6fec5c312676b7 / run 46355637695; 16/16 retry, SIMD/FP, selected GPR/NZCV, data and cleanup PASS |
| M1b4 concurrent retry | CI + hardware PASS | e297a444b5644756d553c86f0a2b40e20bfeea85 / run 46356132596; 48/48, peak 3, active 0, cleanup PASS |
| M1c1 pinned VM adapter | CI + hardware PASS | de7fe38751ddf0ea6b2f47aff267a772901686ba / run 46356635148; 25 checks, 540545024 bytes backed, shutdown/reinit PASS |
| M1c2 memory syscalls | implemented; CI/hardware pending | switch/sysmem; pinned LV2 dispatch and memory modules |
| M2 runtime, M3 game boot, M4 graphics/gameplay, M5 performance | untested | no runtime/game linked |

M0.1: applet type 0, core mask 7 (cores 0–2), 3285 MiB total; used 3281.1367 MiB before/after, only 3.8633 MiB reported headroom. Default libnx heap likely explains this (confirmed source behavior, not direct heap telemetry). Seven independent 4 KiB pages at 0x10000, 0x10000000, 0x20000000, 0x30000000, 0x40000000, 0xc0000000, 0xd0000000 mapped/read/unmapped successfully. Base 0xc00000000, 4 GiB aligned. Reservation is software, not a kernel reservation. NEON endian/shuffle, TLS, two workers with 20,000 atomic increments, lock-free 32/64-bit atomics passed. No clocks/firmware logged. No full VM correctness or GPU conclusion.

## Resume plan
1. Check latest Demonbrandt Switch M1c2 memory syscalls workflow. After success download demonbrandt-nx-m1c2-sysmem; extract des_nx_sysmem.nro (possibly nested), run via title takeover at stock clocks, return sdmc:/switch/demonbrandt-sysmem.log. Require all checks and M1C2_SYSMEM_RESULT=PASS; no intentional faults. Inspect actual CI errors if failed.
2. M1c1 CI/hardware PASS: 25 individual checks, 540545024 bytes (515.50390625 MiB), full shutdown/reinit. M1c2 compiles actual pinned sys_memory.c/sys_vm.c + inline LV2 table/PPU context with build-only NX overlay, existing VM adapter; checks big-endian output, 1M/64K allocation and page info, mmapper, sys_vm, bookkeeping, forced commit failure with persistent guard and rollback. Switch-only fix for three allocation paths: hold bump lock through commit, restore both bump pointers on failure, ordinary allocation metadata/accounting only after success, reject alignment overflow. Not full boot wrapper (ppu_loader.cpp intercepts calls), actual page reclaim/aliasing, generalized concurrency, RO, game or GPU. Upstream free/unmap bookkeeping retains pages; audit budget and direct access paths before game. Next audit boot_main.cpp/ppu_loader.cpp real memory path, Clang PPU/SPU target and graphics; preserve known-good probes.
3. In parallel or next, audit exact pinned portable GPU backend features and implement asset-free NVK capability test. Confirm toolchain, WSI, shader path and memory budget. Preserve fallback deko3d option.
4. After memory/permissions strategy validated, implement actual runtime adapter and test synthetic PPU/SPU/SPURS with Clang. User-side game lift only after runtime gate. Start with one verified region/build. Optimize stock-clock workload after first gameplay.
5. Record CI and hardware results separately. Missing summary or crash is not pass. No claims of playable build until tested.

Workflow notes: devkitPro container tag latest remains floating; pin tested image digest later. Inherited desktop workflows may trigger on pushes; do not disable blindly. Preserve original M0.1 artifact.
