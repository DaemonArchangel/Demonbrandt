# Demonbrandt — chronological engineering log

Read HANDOFF.md for current state and next action. Append entries for each meaningful batch, do not erase earlier evidence. Date: 2026-11-30.

## M0.1 — initial platform probe
- Baseline d6ed45a2369824116533a6d10deea2ddb4c549d5 (Soulbrandt fork). Runtime pin JonathanDC64/ps3recomp 3b71de065cbc548e7356a7e685ded1249a70702a.
- Implementation 73592727f603c4f9172f8081adbd5a9bfb03f311, CI [46352382765](https://github.com/DaemonArchangel/Demonbrandt/actions/runs/46352382765) confirmed success. Artifact demonbrandt-nx-m0-1 / des_nx_probe.nro.
- No desktop or game code changed. C++23 devkitPro GCC, libnx console, NEON, TLS, threads, atomic operations and software reservation/independent SharedMem mapping probes.

## M0.1 — physical hardware report
User uploaded demonbrandt-probe.log and reported readable text, smooth test and + exit. Switch OLED (primary device per project context); clocks and firmware not independently logged.
- Compiler 15.2.0, applet_type=0, SD_log=PASS, all info query RCs zero.
- total_memory=0xcd500000 (3285 MiB); used before/after=0xcd123000 (3281.1367 MiB); remaining 0x3dd000 (3.8633 MiB).
- allowed_cores=0x7; ASLR base=0x08000000 size=0xff8000000; alias base=0x300200000 size=0x180000000; heap base=0x7ca000000 size=0x200000000 (virtual region, not committed RAM); system resource total/used 0.
- NEON endian/shuffle PASS; TLS/threads/atomic PASS count=20000; atomic32/64 lockfree=1; CPU_RESULT=PASS.
- raw=0xbf80a5000 aligned_guest_base=0xc00000000 span=0x100000000; GUEST_RESERVE=PASS. Seven queried offsets (0x10000,0x10000000,0x20000000,0x30000000,0x40000000,0xc0000000,0xd0000000) unmapped before test. Shared memory hints=1. All seven independent create/map and unmap RCs zero; contents PASS, GUEST_BACKING=PASS, GUEST_CLEANUP=PASS; M0_1_RESULT=PASS.
- No net change in reported process usage; not proof of leak-free long runs. No bulk backing, permissions/faults, PPU/SPU runtime, game or GPU tested.
- Reviewed libnx nx/source/runtime/init.c: default __nx_heap_size=0 allocates nearly all available memory using svcSetHeapSize unless loader supplies heap override. Likely accounts for near-full used counter; direct heap telemetry not captured. This is an inference, not physical OOM.

## M1a — bulk memory probe and documentation
- User requested persistent development/handoff documentation. Adopt HANDOFF.md + DEVELOPMENT.md as in PDZ, with stock-clock/reproducibility policy from Konoko-NX DEVELOPMENT_HANDOFF.md; root README points to Switch docs, switch/README contains tester instructions.
- Move bulk memory ahead of GPU probe to resolve budget uncertainty. M0.2 GPU remains independent and pending. Separate NRO preserves known-good M0.1.
- Configure 128 MiB libnx heap via strong __nx_heap_size; log loader heap override. Guard with at least 64 MiB remaining beyond mapping demand; fail without allocations if insufficient. No kernel permission changes or unsafe syscalls required.
- Reserve aligned virtual arena, map five separate SharedMem regions: 2 MiB HLE sample at 0x20000000, 16 MiB stack sample at 0xd0000000, 160 MiB sysmem sample at 0x40000000, 256 MiB RSX local at 0xc0000000 and 255.9375 MiB main at 0x10000. Total 689.9375 MiB; main sample ends at 0x10000000 to avoid overlapping RSX. This is deliberately not exact complete runtime layout. Touch and verify first/last words of every page after all mappings coexist. Check representative holes and unmap/close/query. Log reported budget at each stage. Test one page read-only and restore using svcSetMemoryPermission if hinted; never deliberately fault and never write after protection attempt. Report separately from bulk gate; rejection is useful evidence.
- New workflow Demonbrandt Switch M1a memory, artifact demonbrandt-nx-m1a-memory, des_nx_memory.nro, log sdmc:/switch/demonbrandt-memory.log. CI/hardware results pending at entry. No game or GPU linked; no claims of stock-clock FPS.
- Next: check CI, analyze hardware log, choose VM allocation and exception strategy from actual results. Record precise commit/run and conclusions. See HANDOFF.md.

## M1a — hardware result (2026-11-30)
- Implementation a70e180a430d25b2d180e5da73fbb258f2ef1f63; CI run [46353266757](https://github.com/DaemonArchangel/Demonbrandt/actions/runs/46353266757) confirmed success.
- User log demonbrandt-memory.log: GCC 15.2.0, applet=0, SD log PASS. requested_heap=134217728; override=1; override_size=3439116288. total=3444572160, used=3440521216, remaining=4050944, both info RCs zero. BULK_BLOCKED: insufficient reported budget; no allocations attempted. M1A_BULK_RESULT=FAIL, no reprotection tested. Not a kernel allocation rejection or game failure.
- libnx nx/source/runtime/init.c prioritizes envHasHeapOverride over __nx_heap_size. switchbrew/nx-hbloader source/main.c setupHbHeap allocates near maximum; EntryType_OverrideHeap supplies remaining heap after NRO. Do not shrink loader-owned heap; may disrupt NRO/loader.
- M1a2 hypothesis: reuse allocated heap pages via transfer memory. Reviewed Atmosphere libmesosphere kern_k_transfer_memory.cpp and svc/kern_svc_transfer_memory.cpp: owner permission must equal requested mapping permission, destination mapped RW, unmap before close. This is source-based inference, not hardware proof. libnx SVC IDs 0x15/0x51/0x52; check loader hints.
- New separate probe uses page-aligned memalign heap allocations; touches and maps small 4KiB + 2MiB first, checks data at guest mapping, writes unique per-page values, validates holes, unmaps/closes, verifies owner data before free. If small succeeds and override >=1GiB, same ~689.94 MiB five-region test. Checks return codes and permissions, no intentional fault, never frees backing after failed unmap/close. Reported process used is logged but not gate for already allocated heap. No game or GPU. M1a2 CI/hardware pending. If transfer map rejected, investigate alternative stack alias or translation; no mandatory permission modifications.

## M1a2 — hardware result (2026-11-30)
- Commit d5f2bf3aa683ff5d43deeb371430a8dd0ca779ca; CI [46354317049](https://github.com/DaemonArchangel/Demonbrandt/actions/runs/46354317049) confirmed success.
- User demonbrandt-heapback.log: compiler 15.2.0, applet 0, loader heap override 3439116288 bytes; process total 3444572160, used 3440521216 unchanged at all sampled points. Aligned arena 0xd00000000, syscall hints 1/1/1. 4KiB and 2MiB small transfer maps succeeded; TRANSFER_SMALL=PASS.
- Five simultaneous bulk regions: HLE 2 MiB, stack 16 MiB, sysmem 160 MiB, RSX local 256 MiB, main 255.9375 MiB; total 689.9375 MiB (176624 pages). All create/map/unmap/close RCs zero; type 14 (transfer memory), permission 3 (RW). All per-page endpoint contents independent, owner writeback PASS after unmap/close, sampled holes unmapped, cleanup PASS. TRANSFER_BULK=PASS, M1A2_RESULT=PASS.
- Candidate heap-backed transfer mapping validated on tested hardware. No extra reported used bytes; still occupies existing heap. Not proof of all access patterns, arbitrary subrange mapping, GPU import, protection, faults, full VM or performance.
## M1b1 — protection and remapping
- Reviewed pinned vm.h vm_commit/vm_protect/vm_stack_allocate and boot_main.cpp around lines 2552–2782. boot_main maps full flat guest span, explicitly notes page-zero writes and low-32-bit GUEST_EA conversion. M1a2 did not test page zero. POSIX path uses mmap; Windows demand commits 64KiB blocks. Need distinguish lazy backing, true guard protection, invalid guest pointer policy.
- Add separate asset-free switch/protection probe. Four individually transfer-backed pages at 0, 0x40000000, 0x40001000, 0xd0001000; guard at 0xd0000000. Verify low32 EA, independent data; attempt direct RO/NONE changes on one page if hinted, query and restore RW before any data access. Rejected protection is diagnostic; unexpected changed state fails. 16 unmap/remap cycles on same transfer handle, verify adjacent page untouched and contents retained, then unmap/close/verify owner/free. No deliberate faults, no kernel patches. Cannot prove subrange protection inside bulk mapping or fault recovery. CI/hardware pending.
- Next: analyze actual result, design PS3-specific protection and fault approach; GPU capability probe remains separate. Preserve known-good M1a2. Update HANDOFF.md and switch/README.md.
