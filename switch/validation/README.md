# Hardware log validation (M2c11–M2c16)

Run on your PC with Python 3.10+ (no extra packages):
```sh
python3 switch/validation/validate.py 16 demonbrandt-boot.log demonbrandt-boot-stderr.log --json m2c16-report.json
```

Run each diagnostic separately through title takeover at stock clocks. Copy both original SD files before launching the next NRO: filenames are overwritten. Keep the NRO SHA256SUMS and its exact CI artifact ID alongside your raw logs. A checker PASS is not a substitute for inspecting hardware behavior, provenance, and unexpected stderr messages. Exit status 0=consistent, 1=validation failed, 2=I/O or argument error. Existing JSON files are never overwritten.

| Milestone | Successful run | Artifact |
|---|---:|---:|
| M2c11 | 47379744390 | 15862837356 |
| M2c12 | 47379744323 | 15861939177 |
| M2c13 | 47379744318 | 15862979083 |
| M2c14 | 47382150470 | 15865286213 |
| M2c15 | 47385962396 | 15866708153 |
| M2c16 | 47389275761 | 15869990989 |

Unit tests use fabricated **test-only** records. They are not hardware results. The checker assumes the existing diagnostic print formats; report mismatches rather than relaxing the assertions without inspecting the actual source and bytes.

## M2c11–M2c16 hardware acceptance (2026-12-04)

All six user-tagged Switch hardware log pairs independently inspected and accepted within their respective fixture scopes. Every run GCC15.2.0 applet0, HLE1269, 268435456 backed bytes, original M2c7 queue regression 512 payloads PASS, VM_SHUTDOWN=PASS FIXTURE_REMOVE=PASS boot_rc=0, exact terminal marker PASS. All twelve raw files have zero unexpected nonprintable bytes, zero NULs, and final newline. No raw logs committed. Sizes and SHA256 below, filenames demonbrandt-boot_m2cNN.log and demonbrandt-boot-stderr_m2cNN.log. CI artifact IDs correspond to previously instructed downloads; logs do not themselves attest binary identity or clock telemetry.

| Milestone | stdout bytes | stdout SHA256 | stderr bytes | stderr SHA256 |
|---|---:|---|---:|---|
| M2c11 | 4089 | 21b2bec70c22368fe7e77d1a6674eb06d99a7d2f3fc5cc7bf957d7b106b644ab | 9648 | fb65e6aea1a7462fa3654f5f082bc9e82f5a75ac5cfe28ec4753c5438f713d7e |
| M2c12 | 2220 | 773bce2b9fee18cafabea87e28f661468e23565fd4542b394a6a09639f96e730 | 1090 | 26db61458ebb1b2827030ff6a399c77cb5cf3178149830dff5e173c4b0faebc8 |
| M2c13 | 1699 | 8255f5fb43f3fdf05326b9d6e80dde3a5e5b032a3efbdd12a321a4a77706b73a | 2817 | 4300c15e95bad89be5f0b2d2be155c34d998ea9301183549f1ff8fe0ea8176e1 |
| M2c14 | 2142 | 645233a886d06f12f6659a518e1dd0219d2b52e0958805664b586d34343f140b | 3436 | 4a7c9832884039793bfbf693b2ef8631da359e09b13c0e03648724d565249935 |
| M2c15 | 3014 | b1c2771906597230feddd4dd9ed0be45b1a92d03f01f43ea3c2cf5360621da0a | 8869 | 9630f669b396ac51699174facd2f69bd90639afccf83c18cbb007ca68767cb97 |
| M2c16 | 3344 | b7a2e1d6197ef9e906e66d08c0e70cfdfd373b75ad1d0498aef2d4e07ad7e4b5 | 8870 | 46c8a99fdc38b02fec5eaa647212e3dbc10e93680ab5510fc2aa411cca52d57d |

M2c11 (CI run 47379744390 artifact 15862837356): base0x600000000; eight LR poll/read/ack and stale reject PASS, eight blocking events source ffffffff53505501 tids2000–2007 port1000000000 data5a5a, 32 payloads,16 publications, zero lost wakeups, eight complete receive/stop/join/destroy records, readback length9648 exact, writer flush/close PASS errno0.
M2c12 (47379744323 / 15861939177): base0xa00000000; eight task contexts and lifted leaves, order127,0,31,32,63,64,95,96, lower-half-only patterns preserved (127,63,64), absent pattern all-ones fallback, r3/r4 and sentinel checks PASS.
M2c13 (47379744318 / 15862979083): base0x800000000; prelatched wait0, unrelated signal then correct signal waits2, shutdown cancellation waits1, completed1/2/3, three workers, two actual DMA completions, no output after cancel.
M2c14 (47382150470 / 15865286213): base0x200000000; original three cases PASS, queued job visible before start, public join busy at diagnostic25ms, stale cancellation before execution, injected launch rollback, four worker completions.
M2c15 (47385962396 / 15866708153): base0x200000000; four dual-park rounds, independent wake/joins and marker/sentinels PASS, two pooled workers for eight jobs, six reuses (0/2/4/6), drained2, six total worker completions.
M2c16 (47389275761 / 15869990989): base0x500000000; all prior cases PASS plus four each dual registration, single remaining and registry empty checks, same worker reuse/drain totals. Concurrent registration accepted, not simultaneous heavy computation.
All six low host windows remain non-clear: respective first mapped regions 0x167e7000 (RW type11),0x21800000 (RX type3),0x61600000 (RX type3),0x3c499000 (RW type11),0x3a200000 (RX type3),0x32315000 (RW type11). Preserve general retail guard. M2c16 latest accepted hardware milestone; no backlog from M2c11–16. No proof of full policy modules, unrestricted concurrency, graphics integration, retail boot or frame rate. Host log checker CI run 47390382658 job145241829058 PASS (10 synthetic tests); independent raw-byte and marker/counter verification performed, not claiming direct execution of repo checker against real logs.

## M2c20 profiling

Use `python3 switch/validation/validate.py 20 stdout.log stderr.log --json m2c20-report.json`. M2c20 is based on M2c18, not M2c19. Report includes per-round and aggregate serial/parallel duration ratios and effective vector operations per second. Both modes execute 7,680,000 vector operations. Timing is wrapper-inclusive, not pure ALU throughput. Zero overlap and slower concurrent execution are valid measurements, not correctness failures. Do not infer core affinity or game FPS from this fixture.

## M2c19 hardware PASS / M2c20 CI PASS (2026-12-04)

User-supplied demonbrandt-boot(20261204-183922).log 4645 bytes SHA256 212731889860b8e3229ea26a212012684d10d4c801e91be0d8c6d2a91c19c71d; demonbrandt-boot-stderr(20261204-183922).log 10461 bytes SHA256 398106abcd39f4e761273cbc4a2ed06c19f3c3f6d4b89b002a9327a0979bc197. Raw Python inspection: both zero unexpected bytes, zero NUL, newline terminated. GCC15.2 applet0 base0xd00000000 backed268435456 HLE1269 functions3. All M2c18 queue/async/lifetime/registry/PPU wake checks retained. Four each SPU_WAKE_PARKED/UNRELATED/TARGET PASS; 8 actual MFC commits,4 broadcasts,0 wait timeouts,0 wake errors; 10 worker completions, log errors0; clean VM/fixture shutdown boot_rc0, exact M2C19 terminal PASS. Stderr 15 WAIT_SIGNAL entries and 15 async returns, 11 explicit EXIT log records (do not require one per return; output/state checks authoritative). Low-window first mapped region 0x341df000 size0x100000 type11 perm3; retail guard required. Matching CI run47394763749 job145257243331 NRO15872577817 report15872307964. No hardware clock or binary identity attestation. Latest accepted hardware rung M2c19. M2c20 commit1bf6b45595ae761c2856821082425266cce780db all 23 triggered workflows PASS; run47395770408 job145260763921 NRO15874460294 report15873426205; hardware pending.

M2c20 host validator now uses M2c18 baseline (not M2c19), checks exact compute counts and record order, positive durations, serial sums, parallel envelope/overlap invariants, aggregate consistency, and produces wrapper-inclusive effective vector throughput and serial/concurrent ratios. No minimum speedup/overlap threshold. Six new synthetic unit tests (19 total); CI pending. No NRO changes, no runtime changes or clocks changes. Prioritize measured compute results before choosing optimization or larger workload.

## M2c22 CI correction and profile validation (2026-12-04)

Commit 4c5cbbc421ac2fc7c3ee36b6852b2bd263cf9663: 24/25 workflows PASS, M2c22 run47407236453 job145300939646 failed at generated source assertion "func_000100a0" before strict link. Pinned ppu_lifter.py names functions with :08X, so correct symbol is func_000100A0; fixed assertion and C++ declaration/call. No checks removed or changes to PPC instruction bytes. Prior M2c21 hardware acceptance remains valid. M2c22 hardware not yet attempted.

Host validator profiles21/22 now retain M2c20 checks and enforce exact ordered scale job/wave/round and mixed PPU/SPU/mode/round records, positive durations, envelope/intersection and aggregate consistency. Report scale speedups, batch efficiency, effective rates and matched-mode mixed latency ratios. Seven added synthetic tests (26 total). No minimum speedup/overlap threshold or physical-core attestation. M2c22 and validator CI pending. No production runtime changes or clocks changes.

### M2c23 bulk battery 1

Run `python3 switch/validation/validate.py 23 stdout.log stderr.log --build-sha <commit>`
(optional 40-character lowercase commit). Requires all M2c19 and M2c20–22
checks together, seven ordered phase checkpoints, the exact 12 PPU
boundary records and 18 persistent-worker waves with rotated masks,
36 active and 18 dormant checks, per-worker intervals, three drains/12
uses per thread and clean VM teardown. The build stamp is advisory.
Incomplete logs retain observed phase checkpoints in the JSON report.
Eight synthetic regression tests added (34 total); the separate host-only
C mock tests real harness control flow and deliberate failure cleanup.
