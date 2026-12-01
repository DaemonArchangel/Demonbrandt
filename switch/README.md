# Demonbrandt — Nintendo Switch bring-up

Status: M0.1 CI and Switch OLED hardware PASS. M1a CI passed but hardware bulk test was blocked by loader heap override. M1a2 CI and hardware PASS (689.9375 MiB). M1b1 CI/hardware PASS; direct reprotection unsupported. M1b2 CI/hardware PASS. M1b3 CI/hardware PASS (16/16). M1b4 CI/hardware PASS (48/48). M1c1 pinned VM integration implemented; CI/hardware pending. This is not a playable game. Read [HANDOFF.md](../HANDOFF.md) and [DEVELOPMENT.md](../DEVELOPMENT.md) for authoritative continuity.

Demonbrandt is an experimental Horizon OS / Atmosphere port of Soulbrandt (Demon's Souls, 2009).
Target: original Switch family, including OLED, stock clocks, eventual stable 30 FPS at a suitable resolution.
No Switchroot, Android or RPCS3 on the target. No copyrighted game data or generated game code in public CI.
Original game files and any derived code remain user-side. Preserve upstream MIT and third-party notices.

## Hardware test M0.1

1. Enable Actions for this fork if needed. Open Actions > Demonbrandt Switch M0.1; run manually if no push build appears.
2. Download the successful run's demonbrandt-nx-m0-1 artifact and extract des_nx_probe.nro.
3. Copy it to sdmc:/switch/des_nx_probe.nro. Launch hbmenu using application/title takeover (hold R while starting an installed title), not Album/applet mode. Use normal stock clocks.
4. Wait until the diagnostic finishes; press + to exit. Return sdmc:/switch/demonbrandt-probe.log, including failures. A failed mapping is valuable diagnostic evidence.
5. If launch crashes, report the last saved log line and Atmosphere error; do not change kernel patches or permissions just to make this test pass.

The probe tests little-endian AArch64, NEON byte operations, C++ TLS/threads/atomics, memory budget and address ranges, and a libnx software reservation for a 4 GiB-aligned 4 GiB guest range. It attempts seven independent one-page shared-memory mappings at representative PS3 guest offsets; no 4 GiB physical allocation. It checks contents and unmaps them. A PASS is not proof of full guest memory support; shared memory may be unavailable or unsuitable under the loader. No GPU, real game, exception handling or bulk mapping in this probe.

## Development gates

- M0.1: platform, address alignment, independent backing, logs; investigate actual kernel results.
- M0.2: native Vulkan/NVK capability probe, including driver features required by the pinned portable GPU backend; separate from the CPU probe. No assumption of compatibility or performance.
- M1: guest memory substrate (bulk mappings, permissions, fault strategy and physical memory budget); prove safe independent storage.
- M2: headless ps3recomp host runtime, test PPU/SPU helpers and endian/atomic/coherence/scheduling semantics on Cortex-A57. Clang musttail and ARM64 SIMD require validation.
- M3: user-side game lifting and ARM64 link (one supported retail revision initially); no public game-derived artifacts.
- M4: RSX graphics, shaders and texture transfer, then title/menu and gameplay; libnx input/audio and SD saves.
- M5: stock-clock profiling and optimization; test representative areas before claiming playability.

## Upstream baseline

Forked from JonathanDC64/Soulbrandt. Baseline parent d6ed45a2369824116533a6d10deea2ddb4c549d5.
The exact runtime dependency remains in ../ps3recomp.pin. At planning time it was JonathanDC64/ps3recomp commit 3b71de065cbc548e7356a7e685ded1249a70702a.
Relevant runtime files: runtime/memory/vm.h, runtime/ppu/tests/boot_main.cpp, runtime/spu/spu_helpers.h, runtime/platform/win32_compat.c, libs/video/rsxcore, libs/video/gpu.
Upstream docs/120-portable-renderer.md and docs/83-what-holds-the-palace-frame.md explain the portable GPU layer and CPU synchronization bottlenecks.
Keep desktop build unchanged during probes. The devkitPro GCC probe is not a decision to use GCC for the generated game; the runtime needs a separate Clang toolchain audit.

## Hardware test M1a (next)

Open Actions > Demonbrandt Switch M1a memory. After a successful run, download demonbrandt-nx-m1a-memory and extract des_nx_memory.nro to sdmc:/switch/. Run via title takeover at stock clocks. Press + after completion, return sdmc:/switch/demonbrandt-memory.log (even if failed). If crash, return last saved log line and error. No clock changes or kernel permission modifications.

M1a requests 128 MiB heap, logs any loader override, and attempts ~690 MiB simultaneous independent guest backing only if reported budget has sufficient headroom. M1A_BULK_RESULT=PASS means tested bulk mapping, sentinels, holes and cleanup pass. REPROTECTION is separate; failure/unsupported does not invalidate successful bulk mapping. No deliberate faults, no game, no GPU. M0.2 Vulkan is still pending.

## Hardware test M1a2 (next)

M1a was blocked before allocation: loader override 3439116288 bytes, reported remaining 4050944 bytes. The requested 128 MiB heap was ignored. Do not change loader settings or shrink its heap.
Open Actions > Demonbrandt Switch M1a2 heap backing, download demonbrandt-nx-m1a2-heapback after CI success, run des_nx_heapback.nro via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-heapback.log. The probe checks 4KiB and 2MiB heap-backed transfer memory mappings, then ~690MiB if small tests pass and the loader heap is >=1GiB. M1A2_RESULT=PASS is the gate; if blocked/fails send the log anyway. No deliberate faults, permissions changes, GPU or game. See HANDOFF.md.

## Hardware test M1b1 (next)
M1a2 passed on physical hardware: small and bulk mappings, sentinels, writeback and cleanup. Open Actions > Demonbrandt Switch M1b1 protection, download demonbrandt-nx-m1b1-protection after CI success, run des_nx_protection.nro via title takeover, return sdmc:/switch/demonbrandt-protection.log. Expect M1B1_RESULT=PASS, ZERO_GUARD_EA=PASS, UNMAP_REMAP=PASS. REPROTECT_RO/NONE may be UNSUPPORTED; this is a useful finding. No intentional faults or game/GPU. If crash return last line and error. No clock or kernel changes.

## Hardware test M1b2 (next)
Open Actions > Demonbrandt Switch M1b2 fault checkpoint. Download demonbrandt-nx-m1b2-fault after success, run des_nx_fault.nro via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-fault.log. Expected READ_FAULT_CHECKPOINT=PASS, WRITE_FAULT_CHECKPOINT=PASS, GUARD_FAULT_CHECKPOINT=PASS, fault_count=3, M1B2_CHECKPOINT_RESULT=PASS. This deliberately triggers three controlled data aborts on its own synthetic guest arena, uses a bounded checkpoint and explicitly retries mapped accesses. If it crashes, return last saved log line/error. No transparent retry, concurrent recovery, SIMD preservation or game/GPU test. No kernel changes.

## Hardware test M1b3 (next)
Open Actions > Demonbrandt Switch M1b3 transparent retry. Download demonbrandt-nx-m1b3-resume after successful build; run des_nx_resume.nro via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-resume.log. Intentional data aborts and resume UDF traps; expected 16 trials with retry/SIMD_FP/GPR_NZCV/data PASS and retry_count=16 cleanup=PASS, M1B3_RETRY_RESULT=PASS. If crash, return last saved line and Atmosphere error. Single-thread-only probe; no general handler, read-only enforcement, GPU or game. No loader/kernel changes.

## Hardware test M1b4 (next)
Open Actions > Demonbrandt Switch M1b4 concurrent retry. Download demonbrandt-nx-m1b4-concurrent after successful build; run des_nx_concurrent.nro via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-concurrent.log. Three workers x 16 trials, forced handler overlap; expect each worker retry/SIMD_FP/GPR_NZCV/data/faults=16, total_faults=48 peak_concurrent_handlers=3 active_after=0 cleanup=PASS and M1B4_CONCURRENT_RESULT=PASS. Intentional faults and resume traps may crash; send last saved line and Atmosphere error if so. Fixed slots and separate pages only, no same-page contention, general handler or true RO protection. No game/GPU, no kernel changes.

## Hardware test M1c1 (next)
After successful Actions > Demonbrandt Switch M1c1 pinned VM, download demonbrandt-nx-m1c1-vm, extract des_nx_vm.nro (possibly nested under demonbrandt-vm/), run via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-vm.log. Require all individual checks and M1C1_VM_RESULT=PASS. Actual pinned VM header with build-only overlay, explicit commits only; no general faults, true RO, full runtime, GPU or game. No kernel changes. See HANDOFF.md.

## Hardware test M1c2 (next)
M1c1 CI + hardware PASS, 25 checks and 515.50 MiB backed. Open Actions > Demonbrandt Switch M1c2 memory syscalls, download demonbrandt-nx-m1c2-sysmem after CI success, run des_nx_sysmem.nro via title takeover at stock clocks and send sdmc:/switch/demonbrandt-sysmem.log. Expect all individual checks and M1C2_SYSMEM_RESULT=PASS. Tests actual pinned LV2 memory modules with explicit commit and deterministic rejected commits; no deliberate faults, full boot wrapper, reclaim, GPU or game.

## Hardware test M1c3 (next)
M1c2 CI/hardware PASS (24 checks, 290.25 MiB). Open Actions > Demonbrandt Switch M1c3 ELF segment loader. After success download demonbrandt-nx-m1c3-elf, extract des_nx_elf.nro, run via title takeover at stock clocks, send sdmc:/switch/demonbrandt-elf.log. Require all checks and M1C3_ELF_RESULT=PASS. Synthetic fixture created and removed at sdmc:/switch/demonbrandt-test-elf.bin; no game files required. This is the source-derived PT_LOAD/TLS metadata core, not the full loader or game execution. 

## Hardware test M2a1 (next)
M1c3 CI/hardware PASS (14 checks). After Actions > Demonbrandt Switch M2a1 generated PPU succeeds, download demonbrandt-nx-m2a1-ppu, extract des_nx_ppu.nro and run via title takeover at stock clocks. Send sdmc:/switch/demonbrandt-ppu.log. Require PPU_CONTEXT_ABI, GENERATED_FUNCTION_TABLE, LIFTED_ARITHMETIC, LIFTED_SYSCALL, LV2_ALLOCATED_MEMORY, LIFTED_SYSCALL_FAILURE, VM_SHUTDOWN and M2A1_PPU_RESULT PASS. Synthetic fixture only, actual pinned lifter output; test-only ABI, no full boot, SPU, GPU or game.

## Hardware test M2a2 (next)
M2a1 CI/hardware PASS, 11 checks. After Actions > Demonbrandt Switch M2a2 lifted VMX succeeds, download demonbrandt-nx-m2a2-vmx, extract des_nx_vmx.nro, run via title takeover at stock clocks. Return sdmc:/switch/demonbrandt-vmx.log. Expect original PPU checks and VMX trials=32 loads=32 vperm=32 vsldoi=32 vadduwm=32 vaddfp=32, all VMX checks and M2A2_VMX_RESULT=PASS. Real pinned lifter and native sse2neon, synthetic only, no GPU/game.

## Hardware test M2b1 (next)
M2a2 CI/hardware PASS, 32/32 vector trials and prior regressions. After Actions > Demonbrandt Switch M2b1 lifted SPU DMA succeeds download demonbrandt-nx-m2b1-spu, extract des_nx_spu.nro, run via title takeover stock clocks and return sdmc:/switch/demonbrandt-spu.log. Expect 32/32 LS arithmetic/PUT/tags/mailbox/stop, commands=64 failed=0 put_hooks=32; all DMA rejection/restore checks and M2B1_SPU_RESULT=PASS. Synthetic SPU only, synchronous fast MFC engine, test channels; no complete runtime or game.

M2b1 first CI run 46359462002 failed on a test-only puts counter naming collision with stdio.h. Renamed to put_count; use latest successful M2b1 artifact, not the failed run. Test procedure and acceptance criteria unchanged.

M2b1 first hardware test: partial PASS 11/16; 64 DMA commands, 32 STOP/tag/PUT hooks, zero correct arithmetic/PUT/mailbox, hole tests failed. Fixed fixture overlap with SPU LS at 0x30000000 by moving DMA buffers to 0x40000000 and hole fixture to 0x40010000, added non-overlap and stage checks. Use newest successful M2b1 artifact; expect all original and added checks PASS. No clocks or DMA semantics changed.

## Hardware test M2b2 (next)
M2b1 corrected CI/hardware PASS, 21 checks, 64 DMA transfers. Open Actions > Demonbrandt Switch M2b2 SPU coherence. After green CI download demonbrandt-nx-m2b2-coh, extract des_nx_coh.nro, run title takeover stock clocks and return sdmc:/switch/demonbrandt-coh.log. Original SPU regression plus 16 coherence trials, all eight COH_* checks PASS, LR_events=32, M2B2_COH_RESULT=PASS. Real upstream coherence module, seeded reservations and wake callback, no actual atomic instructions or concurrent/parked worker tests, no GPU/game.

## Hardware test M2b3 (next)
M2b2 CI/hardware PASS (29 checks, 16 coherence trials, 32 LR events). Open Actions > Demonbrandt Switch M2b3 SPU atomic core, after green CI download demonbrandt-nx-m2b3-atomic, run des_nx_atomic.nro via title takeover stock clocks, return sdmc:/switch/demonbrandt-atomic.log. Require prior checks, all nine ATOMIC_* checks, atomic LR_events=48 and M2B3_ATOMIC_RESULT=PASS. Exact GETLLAR helper, source-derived locked PUTLLC/PUTLLUC core; direct command harness only, no full dispatcher/concurrency/SPURS/GPU/game.

## Hardware test M2b4 (next)
M2b3 CI/hardware PASS (38 checks, 16 atomic trials, 48 LR events). Open Actions > Demonbrandt Switch M2b4 concurrent SPU atomics. After green CI download demonbrandt-nx-m2b4-pair, run des_nx_pair.nro via title takeover stock clocks, send sdmc:/switch/demonbrandt-pair.log. Expect GETLLAR_LOCKED_MODE=PASS, prior checks, 64 wins/64 losses/64 retries, final=128, LR_events=64, barriers=384 abort=0, eight PAIR_* checks and M2B4_PAIR_RESULT=PASS. Two native workers, locked GETLLAR, stable mapping, direct source-derived commands; no complete scheduler or GPU/game.

## Hardware test M0.2 (next)
M2b4 CI/hardware PASS, 47 checks, 128 commits, no lost updates. After Actions > Demonbrandt Switch M0.2 Vulkan capabilities succeeds run des_nx_gpu.nro from demonbrandt-nx-m02-gpu via title takeover stock clocks. Return sdmc:/switch/demonbrandt-gpu.log; if failed also sdmc:/nvk_mesa.log. Expect M02_GPU_CAPS_RESULT=PASS. See switch/gpu/README.md for scope and GPL source provenance. Standalone GPU capability test, no actual game or rendering.

M0.2 initial CI run 46366418601 failed on wrong Expat package name, before compilation. Corrected switch-expat to switch-libexpat, with static library presence checks. Use newest successful M0.2 artifact; test procedure unchanged.

## Hardware test M0.3 (next)
M0.2 corrected CI/hardware PASS (16 checks, Vulkan 1.4.354, all 7 hard requirements). After Actions > Demonbrandt Switch M0.3 Vulkan HAL headless succeeds run des_nx_hal.nro from demonbrandt-nx-m03-hal, title takeover stock clocks, return sdmc:/switch/demonbrandt-hal.log. Require HAL_BUFFER_READBACK and HAL_RENDER_PIXELS PASS, 65536 bytes/1024 pixels, zero mismatches, M03_HAL_RESULT=PASS. No shader/WSI/RSX/game. See switch/hal/README.md for provenance and limits.

## Hardware test M0.4 (next)
M0.3 CI/hardware PASS, all 17 HAL gates, 65536 bytes and 1024 pixels exact. After Actions > Demonbrandt Switch M0.4 Vulkan HAL shaders succeeds run des_nx_draw.nro from demonbrandt-nx-m04-draw via title takeover stock clocks. Return sdmc:/switch/demonbrandt-draw.log. Require old regressions, DRAW_SAMPLED_PIXELS, DRAW_SWIZZLED_PIXELS, DRAW_ORIENTATION, M04_DRAW_RESULT=PASS. Actual pinned synthetic shaders and guest-style descriptor layout, no RSX compilation, WSI or game.

## Hardware test M0.5 (next)
M0.4 CI/hardware PASS (35 checks, ten fences, 512 shader pixels and orientation). After Actions > Demonbrandt Switch M0.5 combined guest VM and HAL succeeds, run des_nx_joint.nro from demonbrandt-nx-m05-joint via title takeover stock clocks. Return sdmc:/switch/demonbrandt-joint.log. Require 692 MiB guest backing, prior draw checks, 128 MiB GPU roundtrip (8 x 16 MiB), guest data/sentinels before/after teardown and M05_JOINT_RESULT=PASS. See switch/joint/README.md for scope and provenance.

## M2c1 — runtime compile frontier (next)
M0.5 CI/hardware PASS: 55 logged checks, 26 fences, 692 MiB guest, 128 MiB roundtrip exact. New workflow Demonbrandt Switch M2c1 runtime compile frontier compiles 26 real pinned boot/CPU/SPU/SPURS TUs. Report artifact demonbrandt-nx-m2c1-runtime-report; no NRO or hardware test this round. Initial compile failures expected; inspect full report and fix actual platform blockers. See switch/runtime/README.md. Prior NROs unchanged.

M2c1 first report 46698601370: 17/26 TUs compiled, 9 blocked by desktop headers. Next overlay guards Linux syscall header, provides static image-base diagnostics without symbol/path resolution, and replaces platform file mmap with bounded 64 MiB owned snapshot. No runtime linking or hardware test; check next M2c1 report.

M2c1 second compile 21/26 (run 46700443246); PPU HLE/FS/sysprx and cellSpurs now compile. Third patch adds native thread CPU ticks and stack bounds, guarded explicit stack sizing. No NRO; three desktop memory/exception files remain blockers.

M2c1 third compile 23/26 + native bridge PASS (46701051416). Fourth overlay routes actual boot/loader through sparse VM, explicit ELF/TLS/stack commits and checked guest reads. Win32 compatibility memory/exception implementation remains blocked. No new NRO or hardware test.

Fourth run 46701833769: 25/26 + native bridge PASS, both actual PPU loader and boot scaffold compiled; only win32_compat.c blocked. Fifth overlay preserves upstream pthread waitable objects and CREATE_SUSPENDED gate, native kernel memory queries, guest VM commit/protect and tracked aligned RW host allocations. Reject reserve-only/fixed host allocations, decommit, unsupported protection, live suspension/context operations, VEH registration and priority/affinity changes explicitly. No desktop signals or fake success. Compile only; unsupported API usage must be audited before link/boot; fatal exceptions remain native. No hardware result.

## M2c2 — next
Fifth CI 46702556909: all 26 TUs plus native bridge PASS, no regressions. M2c2 expands to actual upstream headless runtime/HLE library, full generated HLE NIDs, original synthetic PPC lift, real VM/DMA adapters, strict executable link against libnx. Any compile/archive/link failure remains red; report artifact only, no NRO. Optional renderer/media/UPnP/decrypt off; no title-specific glue or retail code. Audit unsupported compatibility APIs and Clang musttail before execution. Actions > Demonbrandt Switch M2c2 runtime link frontier, artifact demonbrandt-nx-m2c2-link-report. No hardware test.

M2c2 initial run 46703487968 failed before expanded compilation: Python pathlib precedence error (str has no attribute glob) in source discovery, line 41. Original 26/26 and native bridge passed again. Correct all three third-party glob expressions (AT3, Monocypher, mbedTLS) by parenthesizing the constructed Path. No changes to runtime code or strict link criteria; expanded build/link not yet reached.

M2c2 run 46703791493: 26/26 baseline + bridge PASS, 292/306 additional compile, archive PASS, strict link failed (188 parsed unresolved names). Fourteen failed TUs: SDL3 audio/pad, 4 network, fiber/ucontext, 2 mutex, RTC/timegm, 4 mbedTLS. Next overlay reuses upstream timed mutex fallback, supplies BSD socket headers, removes unused ifaddrs, Gregorian UTC conversion with validated calendar, native CSRNG entropy with error propagation, monotonic mbedTLS time, disables unused example NET/TIMING modules (TLS custom BIO remains), adds real posix_memalign. SDL3 and fiber switching deliberately outstanding; no online, TLS or hardware validation. No missing HLE definitions fabricated.

M2c2 run 46707295035: baseline 26/26 + bridge PASS, additional 304/307, archive PASS, strict link failed 60 unresolved names, all from cellAudio/cellPad/cellFiber. All 11 prior failing TUs fixed. Public pinned SDL3 docs say Switch backend separate NDA-only; use native libnx, no SDK. New audout PCM16 stereo 48k backend preserves upstream mixer/pacing; fixed 8 page-aligned 256-frame buffers, released-buffer tracking, clipping/mute, explicit service failure. Native AAPCS64 cooperative fiber assembly saves x19–30/SP/d8–15/FPCR/FPSR, per-thread scheduler, bounded stack, calls actual guest OPD dispatcher. Compile/link only, no sound/fiber hardware evidence; guest PPU TLS/context nesting and fiber scheduling semantics still need testing. cellPad SDL3 remains deliberately blocked; next native HID backend.

M2c2 run 46708936681: baseline 26/26 + bridge PASS, additional 309/310, archive PASS, strict link failed 31 parsed unresolved names all cellPad. Native audio and fibers compiled; no hardware validation. Next native Npad bridge, four slots (player1/handheld combined, players2-4), full-control layouts, physical-position mapping X/A/B/Y to triangle/circle/cross/square, Y inversion, digital ZL/ZR, upstream stick processing, raw reads, controller selection, Nintendo glyphs, guest marshalling and scripted inputs retained. No desktop keyboard/mouse, no single Joy-Con layouts, motion or vibration; sensor/actuator capability bits removed, vibration call rejected. libnx service lifetime, serialized native snapshots, upstream guest state still needs concurrency audit. No SDL or retail code. CI pending; no NRO.

M2c2 run 46711052865, job 142870308111, artifact 15522701940: all overlays applied, git diff --check rejected six whitespace-only lines generated by the capability-bit replacements in cellPad.c. Compiler/linker not reached. Correct generator to wrap complete capability terms and preserve terminators outside conditional blocks. Strict whitespace and link gates retained; prior 335/336 compile and 31 unresolved baseline unchanged.

M2c2 CI PASS 46712535806, job 142875640958, artifact 15523747105: baseline 26/26 plus native bridge PASS, additional 311/311, archive rc=0, strict executable link rc=0, 0 parsed unresolved symbols, M2C2_LINK_RESULT=PASS. M2c3 adds a separate hardware workflow and --boot mode; uses same verified runtime source collection with original 18-word PPC64 fixture and ELF OPD. Actual boot main, ELF loader, generated HLE registration, LV2 init and ppu_run; checks argc/argv, syscall348 allocation, stack, marker, BSS, allocation RW, VM cleanup and fixture removal. Suppresses background vblank/profiler workers only in one-shot overlay; clears main reservation pointer on return. No title code or assets, SPU workload, renderer, network or clocks. Logs stdout/stderr separately; NRO only if strict build green. No hardware result yet.

M2c3 first CI 46715497546 / job 142886317498 PASS (NRO packaged), hardware logs: applet=0 GCC15.2.0, FIXTURE_WRITE=PASS, [NX] low guest window audit failed, boot_rc=1, FIXTURE_REMOVE=PASS, M2C3_BOOT_RESULT=FAIL. VM init never reached, no crash or guest execution; original VM_SHUTDOWN=PASS only meant vm_base was null. Root cause of audit rejection not yet known (possible low host mapping, query/range issue); the desktop low-address assumption is not a verified Horizon invariant. Second build logs exact svcQueryMemory result/type/permissions/attributes and range; overflow-safe progress. General boot and pointer trap remain strict, one-shot fixed synthetic fixture only treats audit as informational and checks high aligned arena/zero page unmapped/main page mapped before execution. No external patch application and clear guest mutation diagnostic env vars in fixture. Cleanup now calls nx_vm_release even if vm_base cleared, verifies zero backing. No actual game input or relaxed general-boot safety. Retest both logs, stock clocks.

M2c3 hardware PASS on second attempt (5e5336c07145250696769a312a8ab5f2225ffaf4; CI 46718004865): logs confirm applet0 GCC15.2.0, low host RW region 0x173aa000 size0x100000 type11 perm3, guest base0x800000000 aligned, 268435456 initial backed bytes, arena PASS, two PT_LOAD, HLE1269 functions1, argv 0x00b00020, syscall348 64KiB at0x40000000, stack0xD0101000, stack value0x1234 marker0x5678 BSS and alloc RW PASS, shutdown and fixture removal PASS, boot_rc0. Low-host audit valid rejection, not an arena failure; general game boot still strict. M2c4 separate diagnostic actual LV2 group scheduler with four-instruction original SPU lift and two distinct LS payloads, four groups x two host workers, checks join cause/status and thread exit values, destroys group, repeats M2c3. Calls actual table via lv2_try_syscall from host harness, not lifted PPC for group operations. Diagnostic-only join lifetime correction, timeout/fail-stop, no fallback. Not full SPURS, DMA or overlap proof; GCC tailcall limitation remains. CI pending; no hardware result.

M2c4 hardware PASS (c7101df / CI 46719358358): all M2c3 checks repeated, VM base0xc00000000, HLE1269, groups0x1000..0x1003, tids0x2000..0x2007, cause2/status0 each, exit pairs 1234/1244,1334/1344,1434/1444,1534/1544 hex, 8 explicit joins and 4 destroys, shutdown/removal PASS boot_rc0. Stderr raw 6080 bytes with 681 bytes outside ASCII printable/CR/LF/TAB, interleaved with valid group_start/stop messages; exact cause unconfirmed. M2c4b extends original diagnostic with actual scheduler + full MFC GET/add7/PUT, separate mapped input/output per worker, compare all four lanes, input preservation and surrounding sentinels, same mailbox/STOP and group lifecycle. Serialize stderr formatting/writes/flush in lv2_register, spu_lifted_thread and spu_channels via dedicated logger (diagnostic overlay only), count format/write/flush failures; retest raw logs for corruption, not yet a proven fix. No game SPU images, SPURS, overlap guarantee or performance evidence. General low-address audit remains strict; actual title build and tailcall audit still outstanding. No overclock, CI pending.

## M2c4b — verified CI result (2026-12-01)
M2c4b CI PASS on 5937cfecc7e5b6077ef7462499b4ab040528a0a8 / [run 46721567455](https://github.com/DaemonArchangel/Demonbrandt/actions/runs/46721567455), job 142908081569: baseline 26/26 + NX_PLATFORM_BRIDGE PASS, additional 315/315, archive rc=0, strict executable link rc=0, zero parsed unresolved names, M2C2_LINK_RESULT=PASS. [NRO artifact 15524634681](https://github.com/DaemonArchangel/Demonbrandt/actions/runs/46721567455/artifacts/15524634681), report 15526323825. Hardware pending: run des_nx_scheduler_dma.nro via full-memory title takeover at stock clocks; return both original sdmc:/switch/demonbrandt-boot.log and demonbrandt-boot-stderr.log. Require eight SPU_DMA worker PASS lines, four SPU_GROUP PASS lines, SPU_GROUP_ROUNDS=4/4, SPU_LOG_ERRORS=0, M2C4B_DMA_RESULT=PASS, boot and cleanup PASS and boot_rc=0. Inspect raw stderr separately for nonprintable bytes/interleaving. Previous M2c4 logs are not M2c4b evidence. General low-window safety and Clang/musttail audit remain outstanding. No retail boot, full SPURS, WSI or performance evidence.

## M2c4b — hardware PASS (2026-12-01)
M2c4b hardware PASS on Switch OLED, user uploads demonbrandt-boot(4).log and demonbrandt-boot-stderr(4).log, following build 5937cfe / CI 46721567455. Stdout 1874 bytes, stderr 6080 bytes, zero bytes outside printable ASCII/CR/LF/TAB in either; stdout SHA256 f6dbc38c3b2ff70a8f4ab2148d334cc44fae1f063d724863d92a211bb47d97d7, stderr SHA256 97f45b79b389962fa36ebc6aa8db648aa22aaa6fabad43b7b4b8cb01d60519ab. Compared with previous M2c4 stderr (681 nonprintable bytes / 6080), all eight start/stop/join lines now intact; SPU_LOG_ERRORS=0. Evidence supports serialized diagnostic logging fix in this run, not proof of race freedom. GCC15.2.0, applet0, guest base 0x200000000 aligned, 268435456 initial backed bytes, 1269 HLE entries, original PPU/ELF/LV2 checks PASS. All eight DMA worker results PASS: 32/32 output lanes, input preservation and both sentinels per worker per test.c; second lane wraps 0xffffffff+7 to 6. Four groups 0x1000..0x1003, eight threads 0x2000..0x2007, join cause2/status0 each, all expected exit values, four destroys, SPU_GROUP_ROUNDS=4/4, SPU_SCHEDULER=PASS, VM_SHUTDOWN=PASS FIXTURE_REMOVE=PASS boot_rc=0, M2C4B_DMA_RESULT=PASS. Low host region 0x4296c000 size0x100000 type11 perm3 confirms desktop low-address assumption remains false. Stock clocks requested but no clock telemetry; no claim of retail boot, sustained SPURS, guaranteed overlap or performance. No raw logs committed.
