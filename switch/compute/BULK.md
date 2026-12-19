# M2c23 — bulk battery 1 (native Switch diagnostic)

**One launch, one NRO, two log files.** No retail game data or renderer;
the pinned runtime executes original synthetic PPU/SPU fixtures. No clocks
or affinity changes. Prior M2c22 commit 95d3a457f5727a642c204f7745b2fce48f4f65a8
passed all 26 triggered workflows (mixed run 47459952869), but mixed hardware
is still untested. M2c21 is the last accepted compute hardware checkpoint.

The M2c23 image combines the M2c19 selective SPU-originated MFC atomic
wake fixture with M2c20/21/22 (separate generated leaves at 0x1000,
0x1200, 0x1400; same SPU ELF extent as compute-only). Plus two new test
phases. The cumulative headless test is fail-fast; later dependent phases
are explicitly SKIP after an earlier nonfatal failure. A crash or timeout
can leave only the preceding BEGIN checkpoint; return both logs anyway.

| Phase | Battery |
|---|---|
| queues | Existing LFQueue and queue wrap, FIFO, bad-argument checks |
| taskset | Async task lifecycle, queued cancel, failure rollback, pool, parked registry, PPU32/64 and lifted reservation wakes, SPU MFC selective wake (4 rounds, 8 commits) |
| compute | 4 serial/parallel rounds, 16 SPU leaves |
| scale | 4 equal-work 1/2/3-worker rounds, 36 SPU leaves |
| mixed | 20 PPU-alone/SPU-alone/PPU+SPU modes, 40 SPU and 12 PPU leaves |
| ppu_bounds | 12 calls: 9 accepted counts (1 through 4M), 3 rejected (0, 4000001, UINT32_MAX), exact recurrence and adjacent guards |
| worker_reuse | 18 waves with rotating masks of 1/2/3 active persistent workers, 36 verified SPU leaves, 18 dormant LS/DMA sentinel checks, 12 uses per thread, clean join and drain |

Totals: 128 compute SPU leaves, 21 accepted lifted PPU compute leaves,
3 invalid PPU calls, plus the taskset and queue regressions. Counts do not
include lifted signal sender/receiver or boot leaves. No timing floor;
the persistent pool is diagnostic-only and not a new production scheduler.
Its dispatch interval includes condition wake and 1 ms completion polling;
execution envelopes exclude that polling. Do not compare dispatch ns
directly with previous worker-only times or infer physical-core placement.

## Run on hardware

1. Wait for the public M2c23 workflow to finish successfully. Download
   artifact `demonbrandt-nx-m2c23-bulk` containing
   `des_nx_bulk_m2c23.nro`, SHA256SUMS and this guide.
2. Run with title takeover and stock clocks. No game assets needed.
3. Return `sdmc:/switch/demonbrandt-boot.log` and
   `sdmc:/switch/demonbrandt-boot-stderr.log` (overwritten per launch).
4. Require all seven ordered phase BEGIN/PASS pairs, clean shutdown and
   `M2C23_BULK_RESULT=PASS`. A SKIP or missing final marker is non-pass.

Host check:

```sh
python3 switch/validation/validate.py 23 demonbrandt-boot.log demonbrandt-boot-stderr.log --build-sha <40-character-commit-sha>
```

The optional commit check compares the stamped build string; it is not
cryptographic attestation. Validator reports the observed checkpoints even
on failure, plus mixed and reuse interval metrics on complete passes.

Host-only mock regression: `bash switch/compute/host_mock/run.sh` compiles
the actual diagnostic harness using substitute recurrences and guest
memory, verifies clean reuse, injects a corruption and expects a failed
wave with all threads joined. This is **not** lifted runtime or hardware
evidence. CI/hardware for M2c23 pending at implementation time.
