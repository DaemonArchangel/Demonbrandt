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
| M0.2 GPU capabilities | CI + hardware PASS | b00639b2325b8e1fbc84b0e25d42a5128d7215f5 / run 46366714264; 16 checks, all 7 hard gates |
| M0.3 Vulkan HAL headless | CI + hardware PASS | 67b84894e833d348a14a8708e9928c253e9f3f46 / run 46367462058; 17 gates, 3 fences, 65536 bytes/1024 pixels exact |
| M0.4 Vulkan HAL shaders | CI + hardware PASS | 2b06b0dcdfaa9857988b28ceec66f91de11ac537 / run 46696197150; 35 checks, 10 fences, 512 pixels + orientation |
| M0.5 combined guest VM and HAL | implemented; CI/hardware pending | switch/joint; 692 MiB guest backing, 128 MiB GPU roundtrip, previous shader regression |
| M1b2 bounded fault checkpoint | CI + hardware PASS | e521e81fbce2968e6f6c0523c2a44423662b4139 / run 46355193427; three precise read/write/guard faults, cleanup PASS |
| M1b3 transparent retry | CI + hardware PASS | 657c87a0262e5673cf9e65206f6fec5c312676b7 / run 46355637695; 16/16 retry, SIMD/FP, selected GPR/NZCV, data and cleanup PASS |
| M1b4 concurrent retry | CI + hardware PASS | e297a444b5644756d553c86f0a2b40e20bfeea85 / run 46356132596; 48/48, peak 3, active 0, cleanup PASS |
| M1c1 pinned VM adapter | CI + hardware PASS | de7fe38751ddf0ea6b2f47aff267a772901686ba / run 46356635148; 25 checks, 540545024 bytes backed, shutdown/reinit PASS |
| M1c2 memory syscalls | CI + hardware PASS | 11d766e6212ac9f3a96e96b8d1f5ddc81c2ebc8d / run 46357108507; 24 checks, 290.25 MiB, rollback PASS |
| M1c3 ELF segment core | CI + hardware PASS | d3ad7367ef6b9f50dcb8fa9d8e81d41eb8454638 / run 46357556351; all 14 checks PASS |
| M2a1 generated PPU | CI + hardware PASS | 765e5819d895ceed4f37efc29cd8831c0230681b / run 46358413956; all 11 checks PASS, nine lifted instructions |
| M2a2 lifted VMX | CI + hardware PASS | 007dd5d0eed8c395a6412f81a01db5c85d7d025b / run 46358833625; 32/32 each vector group, 17 checks PASS |
| M2b1 lifted SPU DMA | CI + hardware PASS | bb7104ae35c239f585ad0faa219f93eba5a6cd6f / run 46360476266; 21 checks, 32 trials and 64 transfers PASS |
| M2b2 SPU coherence | CI + hardware PASS | 72dd8b271b0afaf3852056df82d1985069b7f155 / run 46360963090; 29 checks, 16 trials, 32 LR events |
| M2b3 SPU atomic core | CI + hardware PASS | 5f932c86948da2eeac49744056ed7c5350835517 / run 46363741598; 38 checks, 16 trials, 48 atomic LR events |
| M2b4 concurrent SPU atomics | CI + hardware PASS | e8a383053a3d15a177a010c21868024a3371a86e / run 46365456580; 47 checks, 64 collisions, 128 commits, zero lost updates |
| M2 runtime, M3 game boot, M4 graphics/gameplay, M5 performance | untested | no runtime/game linked |

M0.1: applet type 0, core mask 7 (cores 0–2), 3285 MiB total; used 3281.1367 MiB before/after, only 3.8633 MiB reported headroom. Default libnx heap likely explains this (confirmed source behavior, not direct heap telemetry). Seven independent 4 KiB pages at 0x10000, 0x10000000, 0x20000000, 0x30000000, 0x40000000, 0xc0000000, 0xd0000000 mapped/read/unmapped successfully. Base 0xc00000000, 4 GiB aligned. Reservation is software, not a kernel reservation. NEON endian/shuffle, TLS, two workers with 20,000 atomic increments, lock-free 32/64-bit atomics passed. No clocks/firmware logged. No full VM correctness or GPU conclusion.

## Resume plan
1. M0.4 CI 46696197150 + hardware PASS, 35 checks, ten fence waits, 512/512 shader pixels within tolerance 2, centers 128/127/64/255 and 255/0/64/255, orientation correct, old 65536-byte/1024-pixel tests and teardown PASS. Next M0.5: Actions > Demonbrandt Switch M0.5 combined guest VM and HAL; after green CI run des_nx_joint.nro from demonbrandt-nx-m05-joint via title takeover stock clocks, return sdmc:/switch/demonbrandt-joint.log. Require 692 MiB backing, old draw tests, eight 16 MiB upload and readback chunks through 128 MiB GPU buffer, full guest data and sentinels before/after HAL teardown, clean VM shutdown, M05_JOINT_RESULT=PASS. Synthetic representative memory layout, not retail working set; explicit copies not host import, no concurrent guest execution/WSI/RSX or performance claims. GPL standalone combined diagnostic; review game-linked license.
2. M0.2 all seven HAL gates, M0.3 actual headless HAL, M0.4 precompiled shader/guest descriptor draws verified on hardware. M0.5 reuses unchanged VM adapter and exact-pin overlay alongside actual five HAL TUs. CPU channel dispatcher/SPURS/Clang, RSX shader translation and glslang, presentation, full boot remain. Prioritize integrated runtime over unbounded synthetic probes after combined gate. No retail data/clock changes.
3. In parallel or next, audit exact pinned portable GPU backend features and implement asset-free NVK capability test. Confirm toolchain, WSI, shader path and memory budget. Preserve fallback deko3d option.
4. After memory/permissions strategy validated, implement actual runtime adapter and test synthetic PPU/SPU/SPURS with Clang. User-side game lift only after runtime gate. Start with one verified region/build. Optimize stock-clock workload after first gameplay.
5. Record CI and hardware results separately. Missing summary or crash is not pass. No claims of playable build until tested.

Workflow notes: devkitPro container tag latest remains floating; pin tested image digest later. Inherited desktop workflows may trigger on pushes; do not disable blindly. Preserve original M0.1 artifact.
