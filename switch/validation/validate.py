#!/usr/bin/env python3
"""Check original Switch diagnostic log pairs. Not hardware attestation."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import sys

FINAL = {
    11: "M2C11_QUEUE_COMBINED_RESULT",
    12: "M2C12_TASKSET_RESULT",
    13: "M2C13_TASKSET_ASYNC_RESULT",
    14: "M2C14_TASKSET_LIFETIME_RESULT",
    15: "M2C15_TASKSET_POOL_RESULT",
    16: "M2C16_TASKSET_PARKED_RESULT",
    17: "M2C17_TASKSET_PPU_WAKE_RESULT",
    18: "M2C18_TASKSET_PPU_LIFTED_RESULT",
    19: "M2C19_TASKSET_SPU_WAKE_RESULT",
    20: "M2C20_COMPUTE_RESULT",
    21: "M2C21_COMPUTE_SCALE_RESULT",
    22: "M2C22_COMPUTE_MIXED_RESULT",
    23: "M2C23_BULK_RESULT",
}
COMMON = "FIXTURE_WRITE QUEUE_MAPPED QUEUE_OWN_ROUTE LF_INIT LF_REINIT LF_INVALID_INIT Q_INIT Q_INVALID_INIT LF_BAD_ARGS Q_BAD_ARGS LF_FIFO_FULL_WRAP Q_FIFO_EMPTY_WRAP QUEUE_STATS SPURS_QUEUES"
LIFETIME = "LIFETIME_QUEUED_VISIBLE LIFETIME_PUBLIC_JOIN_BUSY LIFETIME_SHUTDOWN_STILL_PENDING LIFETIME_STALE_NEVER_RAN LIFETIME_PUBLIC_JOIN_EMPTY LIFETIME_SENTINELS LIFETIME_LAUNCH_ROLLBACK"

def expected(m):
    checks = Counter({k + "=PASS": 1 for k in COMMON.split()})
    def add(names, count=1):
        checks.update({k + "=PASS": count for k in names.split()})
    summaries = ["QUEUE_ROUNDS LF=64/64 Q=64/64 payloads=512",
                 "QUEUE_STATS_RAW push=321 pop=320 again=64 slept=0/0 lost=0 signals=0"]
    if m == 11:
        add("PEER_MAPPED PEER_CODE PEER_QUEUES_INIT PEER_REGISTRY PEER_SPU_INIT EVENT_ATTACH EVENT_BINDING EVENT_DETACH SPU_QUEUE_PEER EVENT_STDERR_INTEGRITY")
        add("PEER_INPUT EVENT_BLOCKING_POP EVENT_NO_DUPLICATE CONFLICT_STALE_REJECT CONFLICT_LR_EVENT PEER_ATOMIC_LINES PEER_DMA_DATA", 8)
        summaries += ["EVENT_ROUNDS=8/8 BLOCKING_POPS=8 LOST_WAKEUPS=0",
                      "CONFLICT_ROUNDS=8/8 STALE_REJECTS=8/8 FRESH_PUBLICATIONS=16",
                      "PEER_ROUNDS=8/8 PAYLOADS=32 ATOMIC_PUBLICATIONS=16 LOG_ERRORS=0",
                      "EVENT_STDERR_WRITER flush=PASS errno=0 close=PASS errno=0"]
    elif m == 12:
        add("TASKSET_MAPPED TASK_ELF_EXTENT TASK_FINGERPRINT TASKSET_INIT_BE TASKINFO_BE TASK_SELECT_SKIP_RUNNING TASK_SELECT_EXHAUSTED SPURS_TASKSET")
        add("TASK_CONTEXT_BE", 8)
        summaries += ["TASKSET_ROUNDS=8/8 CONTEXTS=8 LIFTED_LEAVES=8"]
    else:
        add("ASYNC_MAPPED ASYNC_ELF ASYNC_FINGERPRINT ASYNC_LATCHED ASYNC_OTHER_SIGNAL_IGNORED ASYNC_PARKED_BEFORE_SHUTDOWN ASYNC_CANCELLED SPURS_TASKSET_ASYNC")
        add("ASYNC_DISPATCH ASYNC_JOIN ASYNC_SENTINELS", 3)
        add("ASYNC_LEAF_RESULT", 2)
        if m >= 14:
            add(LIFETIME)
            summaries += ["LIFETIME_QUEUED_CANCELS=1 LAUNCH_ROLLBACKS=1 WORKERS=4"]
        if m >= 15:
            add("POOL_MAPPED POOL_INITIAL_EMPTY POOL_REUSE_COUNTS POOL_DRAIN")
            add("POOL_TWO_PARKED POOL_INDEPENDENT_WAKE POOL_ROUND_JOIN POOL_RESULT_STATE", 4)
            summaries += ["POOL_ROUNDS=4/4 JOBS=8 NEW_WORKERS=2 REUSES=6 DRAINED=2"]
        if m >= 16:
            add("PARKED_BOTH_REGISTERED PARKED_SINGLE_REMAINS PARKED_REGISTRY_EMPTY", 4)
        if m >= 17:
            add("PPU_WAKE_UNRELATED_IGNORED PPU_WAKE_32 PPU_WAKE_64", 4)
            add("PPU_WAKE_COUNTS")
            summaries += ["PPU_WAKE_BROADCASTS=8 WAIT_TIMEOUTS=0 WAKE_ERRORS=0"]
        if m >= 18:
            add("LIFTED_PPU_WRONG_RESERVATION", 8)
            add("LIFTED_PPU_32 LIFTED_PPU_64", 4)
            add("LIFTED_PPU_COUNTS")
            summaries += ["LIFTED_PPU_COMMITS=8 WRONG_RESERVATIONS=8"]
        if m in (19,23):
            add("SPU_WAKE_INITIAL SPU_WAKE_COUNTS")
            add("SPU_WAKE_PARKED SPU_WAKE_UNRELATED SPU_WAKE_TARGET", 4)
            summaries += ["SPU_WAKE_ROUNDS=4/4 MFC_COMMITS=8 BROADCASTS=4 WAIT_TIMEOUTS=0 WAKE_ERRORS=0"]
        if m >= 20:
            add("COMPUTE_MAPPED SPU_COMPUTE")
            summaries += ["COMPUTE_ROUNDS=4/4 LEAVES=16 VECTOR_OPS=15360000 DMA_BYTES=2048"]
        if m >= 21:
            add("SCALE_MAPPED SPU_COMPUTE_SCALE")
            summaries += ["SCALE_ROUNDS=4/4 LEAVES=36 VECTOR_OPS=34560000 DMA_BYTES=4608"]
        if m >= 22:
            add("MIX_MAPPED SPU_COMPUTE_MIXED")
            summaries += ["MIX_ROUNDS=4/4 SPU_LEAVES=40 PPU_LEAVES=12 SPU_VECTOR_OPS=38400000 PPU_SCALAR_OPS=192000000"]
        if m == 23:
            add("BULK_REUSE_MAPPED")
            summaries += ["BULK_PPU_CASES=12/12 ACCEPTED=9 REJECTED=3",
                          "BULK_REUSE_ROUNDS=18/18 LEAVES=36 IDLE_CHECKS=18"]
        workers = 3 if m == 13 else 4 if m == 14 else 10 if m in (19,23) else 6
        summaries += [f"ASYNC_ROUNDS=3/3 WORKERS={workers} LOG_ERRORS=0"]
    summaries += ["VM_SHUTDOWN=PASS FIXTURE_REMOVE=PASS boot_rc=0", FINAL[m] + "=PASS"]
    checks.update(summaries)
    return checks

def raw_info(raw):
    return {"bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest(),
            "unexpected_bytes": sum(b not in (9, 10, 13) and not 32 <= b <= 126 for b in raw),
            "nul_bytes": raw.count(b"\0"), "ends_with_newline": raw.endswith(b"\n")}

def validate(m, stdout, stderr, build_sha=None):
    if m not in FINAL:
        raise ValueError("unsupported milestone")
    errors = []
    info = {name: raw_info(raw) for name, raw in (("stdout", stdout), ("stderr", stderr))}
    for name, data in info.items():
        if not data["bytes"] or data["unexpected_bytes"] or not data["ends_with_newline"]:
            errors.append(f"{name}: empty, non-ASCII/control bytes, or incomplete final line")
    lines = stdout.decode("ascii", errors="replace").splitlines()
    errlines = stderr.decode("ascii", errors="replace").splitlines()
    counts = Counter(lines)
    for line, n in expected(m).items():
        if counts[line] != n:
            errors.append(f"{line}: expected {n}, observed {counts[line]}")
    finals = [line for line in lines if re.fullmatch(r"M2C[0-9A-Z_]+_RESULT=.*", line)]
    if finals != [FINAL[m] + "=PASS"]:
        errors.append("missing, duplicate, foreign or failed terminal marker")
    if not lines or lines[-1] != FINAL[m] + "=PASS":
        errors.append("terminal marker is not the final stdout line")
    if len(lines) < 2 or lines[-2] != "VM_SHUTDOWN=PASS FIXTURE_REMOVE=PASS boot_rc=0":
        errors.append("cleanup line missing immediately before terminal marker")
    for line in lines:
        if re.search(r"(?:=|\s)FAIL(?:\s|$)", line) or re.search(r"\b(?:ASYNC_WORKER_TIMEOUT|CONFLICT_GATE_TIMEOUT|EVENT_GATE_TIMEOUT|COMPUTE_GATE_TIMEOUT)\b", line):
            errors.append("failure record: " + line[:240])
    for line in errlines:
        if re.search(r"\b(?:CONFLICT_GATE_TIMEOUT|EVENT_GATE_TIMEOUT|COMPUTE_GATE_TIMEOUT|ASYNC_WORKER_TIMEOUT)\b", line):
            errors.append("stderr gate timeout: " + line[:240])
    def ordered(pattern, wanted, label):
        matches = [re.fullmatch(pattern, line) for line in lines]
        actual = [int(x.group(1)) for x in matches if x]
        if actual != wanted:
            errors.append(f"{label}: expected {wanted}, observed {actual}")
    if m == 11:
        ordered(r"PEER_ROUND (\d+) gid=[0-9a-f]+ exit=00001234 lf=[04]/[04] q=[04]/[04] PASS", list(range(8)), "peer rounds")
        rec = r"EVENT_RECEIVED eq=\d+ source=ffffffff53505501 tid=([0-9a-f]+) port=[0-9a-f]+ data=5a5a PASS"
        events = [x.group(1) for line in lines if (x := re.fullmatch(rec, line))]
        if len(events) != 8 or len(set(events)) != 8:
            errors.append("expected eight distinct event thread IDs")
        if counts[f"EVENT_STDERR bytes={len(stderr)} bad=0 receives=8 stops=8 joins=8 overlong=0 logger_errors=0"] != 1:
            errors.append("device readback summary does not match supplied stderr")
        for prefix in ("[NX SPU] joined tid=",):
            if sum(line.startswith(prefix) for line in errlines) != 8:
                errors.append(f"stderr: expected eight {prefix} records")
    elif m == 12:
        ordered(r"TASK_LEAF id=(\d+) r3=[0-9a-f]{8} r4=[0-9a-f]{8} pattern=[0-9a-f/]+ PASS",
                [127,0,31,32,63,64,95,96], "task IDs")
    else:
        ordered(r"ASYNC_ROUND mode=(\d+) waits=\d+ completed=\d+ PASS", [0,1,2], "async rounds")
        if m >= 15:
            ordered(r"POOL_ROUND=(\d+) starts=2 reuses=\d+ idle=2 PASS", [0,1,2,3], "pool rounds")
            for i in range(4):
                line = f"POOL_ROUND={i} starts=2 reuses={2*i} idle=2 PASS"
                if counts[line] != 1:
                    errors.append("pool reuse progression: " + line)
    if m in (19,23):
        ordered(r"SPU_WAKE_ROUND=(\d+) PASS", list(range(4)), "SPU wake rounds")
    profile = None
    if m >= 20:
        profile = compute_profile(lines, errors)
    scale = scale_profile(lines, errors) if m >= 21 else None
    mixed = mixed_profile(lines, errors) if m >= 22 else None
    bulk = bulk_profile(lines, errors, build_sha) if m == 23 else None
    result = {"milestone": f"M2c{m}", "result": "FAIL" if errors else "PASS",
            "logs": info, "errors": errors,
            "scope": "Log consistency only; does not attest hardware, clocks, NRO identity, or runtime correctness outside the fixture."}
    if m == 23:
        # Even incomplete runs report observed phase checkpoints for triage.
        result["bulk_phases"] = [line for line in lines if line.startswith("BULK_PHASE ")]
        result["bulk_build"] = next((line.split("BUILD=",1)[1] for line in lines
                                     if re.fullmatch(r"BULK_SCHEMA=1 BUILD=(?:[0-9a-f]{40}|local)",line)),None)
    if bulk is not None and not errors:
        result["bulk_profile"] = bulk
    if profile is not None and not errors:
        result["compute_profile"] = profile
    if scale is not None and not errors:
        result["scale_profile"] = scale
    if mixed is not None and not errors:
        result["mixed_profile"] = mixed
    return result

def compute_profile(lines, errors):
    """Check exactly the current M2c20 formats and arithmetic invariants."""
    pairs, rounds, totals, events = {}, {}, [], []
    for line in lines:
        if line.startswith("COMPUTE_PAIR "):
            m = re.fullmatch(r"COMPUTE_PAIR round=(\d+) mode=(serial|parallel) worker0_ns=(\d+) worker1_ns=(\d+) PASS", line)
            if not m:
                errors.append("malformed compute pair")
                continue
            i, mode, a, b = m.groups()
            key = (int(i), mode)
            if key in pairs:
                errors.append("duplicate compute pair: " + str(key))
            pairs[key] = int(a), int(b)
            events.append(("pair", *key))
        elif line.startswith("COMPUTE_ROUND="):
            m = re.fullmatch(r"COMPUTE_ROUND=(\d+) serial_ns=(\d+) parallel_ns=(\d+) overlap_ns=(\d+) PASS", line)
            if not m:
                errors.append("malformed compute round")
                continue
            i, s, p, o = map(int, m.groups())
            if i in rounds:
                errors.append("duplicate compute round")
            rounds[i] = s, p, o
            events.append(("round", i))
        elif line.startswith("COMPUTE_PROFILE "):
            m = re.fullmatch(r"COMPUTE_PROFILE serial_ns=(\d+) parallel_ns=(\d+) overlap_rounds=(\d+)/4", line)
            if not m:
                errors.append("malformed compute aggregate")
                continue
            totals.append(tuple(map(int, m.groups())))
            events.append(("aggregate",))
    want = []
    for i in range(4):
        modes = ("serial", "parallel") if i % 2 == 0 else ("parallel", "serial")
        want.extend(("pair", i, mode) for mode in modes)
        want.append(("round", i))
    want.append(("aggregate",))
    if events != want:
        errors.append("compute records missing, duplicated, foreign or out of order")
        return None
    for i in range(4):
        s, p, o = rounds[i]
        sa, sb = pairs[i, "serial"]
        pa, pb = pairs[i, "parallel"]
        if min(sa, sb, pa, pb, s, p) <= 0 or s != sa + sb:
            errors.append(f"round {i}: invalid serial durations")
        # Envelope is at least the longer worker interval. When overlapping,
        # union length = sum - overlap. With no overlap a gap is possible.
        if p < max(pa, pb) or not 0 <= o <= min(pa, pb):
            errors.append(f"round {i}: impossible parallel envelope or overlap")
        if (o and p != pa + pb - o) or (not o and p < pa + pb):
            errors.append(f"round {i}: inconsistent interval arithmetic")
    s = sum(r[0] for r in rounds.values())
    p = sum(r[1] for r in rounds.values())
    o = sum(r[2] > 0 for r in rounds.values())
    if totals != [(s, p, o)]:
        errors.append("compute aggregate does not match rounds")
    if errors:
        return None
    # Each mode executes eight leaves, 960000 vector ops per leaf.
    # These are wrapper-inclusive effective rates, not peak CPU throughput.
    return {"serial_ns": s, "parallel_ns": p, "overlap_rounds": o,
            "serial_to_parallel_ratio": s / p,
            "serial_vector_ops_per_second": 7680000 * 1e9 / s,
            "parallel_vector_ops_per_second": 7680000 * 1e9 / p,
            "rounds": [{"round": i, "serial_ns": r[0], "parallel_ns": r[1],
                        "overlap_ns": r[2], "ratio": r[0] / r[1]}
                       for i, r in sorted(rounds.items())],
            "scope": "Synthetic wrapper-inclusive intervals; overlap is not proof of simultaneous physical-core execution."}

def records(lines, prefixes):
    """Return just the structured records, preserving emission order."""
    return iter(line for line in lines if line.startswith(prefixes))

def take(stream, pattern, errors):
    line = next(stream, "")
    m = re.fullmatch(pattern, line)
    if not m:
        errors.append("expected " + pattern + "; got " + line[:240])
        raise ValueError("invalid timing record")
    return tuple(map(int, m.groups()))

def scale_profile(lines, errors):
    stream = records(lines, ("SCALE_JOB ", "SCALE_WAVE ", "SCALE_ROUND=", "SCALE_PROFILE "))
    totals = [0, 0, 0]
    rows = []
    try:
        for r in range(16, 20):
            sums = [0, 0, 0]
            for step in range(3):
                mode = 1 + (r - 16 + step) % 3
                for wave, offset in enumerate(range(0, 3, mode)):
                    n = min(mode, 3-offset)
                    intervals = []
                    for j in range(offset, offset+n):
                        start, end = take(stream, rf"SCALE_JOB round={r} mode={mode} wave={wave} id={j} start_ns=(\d+) end_ns=(\d+) PASS", errors)
                        if end <= start:
                            errors.append("nonpositive scale job duration")
                        intervals.append((start, end))
                    envelope, common = take(stream, rf"SCALE_WAVE round={r} mode={mode} wave={wave} jobs={n} envelope_ns=(\d+) common_ns=(\d+) PASS", errors)
                    if min(x[0] for x in intervals) != 0 or envelope != max(x[1] for x in intervals) or common != max(0, min(x[1] for x in intervals)-max(x[0] for x in intervals)):
                        errors.append("inconsistent scale wave intervals")
                    sums[mode-1] += envelope
            got = take(stream, rf"SCALE_ROUND={r} one_ns=(\d+) two_ns=(\d+) three_ns=(\d+) PASS", errors)
            if tuple(sums) != got:
                errors.append("scale round sum mismatch")
            totals = [a+b for a,b in zip(totals,sums)]
            rows.append({"round": r, "one_ns": sums[0], "two_ns": sums[1], "three_ns": sums[2]})
        if take(stream, r"SCALE_PROFILE one_ns=(\d+) two_ns=(\d+) three_ns=(\d+)", errors) != tuple(totals):
            errors.append("scale aggregate mismatch")
        if next(stream, None) is not None:
            errors.append("extra scale timing record")
    except ValueError:
        return None
    if errors or min(totals) <= 0:
        if min(totals) <= 0:
            errors.append("nonpositive scale aggregate")
        return None
    return {"rounds": rows, "total_ns": totals,
            "speedup": [totals[0]/x for x in totals],
            "batch_efficiency": [totals[0]/x/ideal for x,ideal in zip(totals,(1,1.5,3))],
            "vector_ops_per_second": [11520000*1e9/x for x in totals]}

def mixed_profile(lines, errors):
    stream = records(lines, ("MIX_PPU ", "MIX_SPU ", "MIX_MODE ", "MIX_ROUND="))
    rows = []
    try:
        for r in range(32, 36):
            for step in range(5):
                mode = (r-32+step)%5
                n = (0,2,3,2,3)[mode]
                p = int(mode in (0,3,4))
                intervals = []
                pd = 0
                if p:
                    start,end = take(stream, rf"MIX_PPU round={r} mode={mode} start_ns=(\d+) end_ns=(\d+) PASS", errors)
                    if end <= start:
                        errors.append("nonpositive PPU duration")
                    pd = end-start
                    intervals.append((start,end))
                sd = []
                for j in range(n):
                    start,end = take(stream, rf"MIX_SPU round={r} mode={mode} id={j} start_ns=(\d+) end_ns=(\d+) PASS", errors)
                    if end <= start:
                        errors.append("nonpositive SPU duration")
                    sd.append(end-start)
                    intervals.append((start,end))
                elapsed, ppu = take(stream, rf"MIX_MODE round={r} mode={mode} spu={n} ppu={p} elapsed_ns=(\d+) ppu_ns=(\d+) PASS", errors)
                if elapsed != max(x[1] for x in intervals) or ppu != pd:
                    errors.append("mixed mode interval mismatch")
                rows.append({"round":r,"mode":mode,"elapsed_ns":elapsed,
                             "ppu_ns":pd,"spu_ns":sd,
                             "common_ns":max(0,min(x[1] for x in intervals)-max(x[0] for x in intervals))})
            take(stream, rf"MIX_ROUND={r} PASS", errors)
        if next(stream,None) is not None:
            errors.append("extra mixed timing record")
    except ValueError:
        return None
    if errors:
        return None
    modes = {}
    for mode in range(5):
        subset = [x for x in rows if x["mode"]==mode]
        modes[mode] = {"mean_elapsed_ns":sum(x["elapsed_ns"] for x in subset)/4,
                       "mean_ppu_ns":sum(x["ppu_ns"] for x in subset)/4,
                       "mean_spu_ns":sum(sum(x["spu_ns"]) for x in subset)/max(1,sum(len(x["spu_ns"]) for x in subset))}
    return {"rounds": rows, "modes": modes,
            "ppu_slowdown_two":modes[3]["mean_ppu_ns"]/modes[0]["mean_ppu_ns"],
            "ppu_slowdown_three":modes[4]["mean_ppu_ns"]/modes[0]["mean_ppu_ns"],
            "spu_slowdown_two":modes[3]["mean_spu_ns"]/modes[1]["mean_spu_ns"],
            "spu_slowdown_three":modes[4]["mean_spu_ns"]/modes[2]["mean_spu_ns"],
            "scope":"Synthetic elapsed intervals; no affinity or retail frame-time attestation."}

BULK_PHASES = ("queues","taskset","compute","scale","mixed","ppu_bounds","worker_reuse")
BULK_PPU_COUNTS = (0,1,2,3,31,32,255,256,4096,4000000,4000001,4294967295)

def bulk_profile(lines, errors, build_sha=None):
    builds = [line for line in lines if line.startswith("BULK_SCHEMA")]
    if len(builds)!=1 or not re.fullmatch(r"BULK_SCHEMA=1 BUILD=(?:[0-9a-f]{40}|local)",builds[0]) or not lines or lines[0]!=builds[0]:
        errors.append("missing, malformed, duplicated or misplaced bulk build record")
    elif build_sha is not None and builds[0] != "BULK_SCHEMA=1 BUILD="+build_sha:
        errors.append("bulk build does not match expected commit")
    phase_records = [x for x in lines if x.startswith("BULK_PHASE ")]
    wanted = [f"BULK_PHASE {p} {state}" for p in BULK_PHASES for state in ("BEGIN","PASS")]
    if phase_records != wanted:
        errors.append("bulk phases missing, duplicated, failed or out of order")
    else:
        required = ("SPURS_QUEUES=PASS","SPURS_TASKSET_ASYNC=PASS","SPU_COMPUTE=PASS",
                    "SPU_COMPUTE_SCALE=PASS","SPU_COMPUTE_MIXED=PASS",
                    "BULK_PPU_CASES=12/12 ACCEPTED=9 REJECTED=3",
                    "BULK_REUSE_ROUNDS=18/18 LEAVES=36 IDLE_CHECKS=18")
        for phase,marker in zip(BULK_PHASES,required):
            start = lines.index(f"BULK_PHASE {phase} BEGIN")
            end = lines.index(f"BULK_PHASE {phase} PASS")
            if marker not in lines[start+1:end]:
                errors.append(f"bulk phase {phase}: completion marker outside phase")
    stream = records(lines, ("BULK_PPU_CASE ", "BULK_REUSE_START ", "BULK_REUSE_JOB ",
                             "BULK_REUSE_IDLE ", "BULK_REUSE_WAVE=", "BULK_REUSE_DRAIN "))
    rows=[]
    uses=[0,0,0]
    try:
        for i,count in enumerate(BULK_PPU_COUNTS):
            valid=int(0<count<=4000000)
            take(stream,rf"BULK_PPU_CASE id={i} iterations={count} accepted={valid} PASS",errors)
        startup,=take(stream,r"BULK_REUSE_START workers=3 ready_ns=(\d+) PASS",errors)
        if startup<=0:
            errors.append("nonpositive worker startup")
        for w in range(18):
            n=1+w%3
            first=(w//3)%3
            mask=sum(1<<((first+i)%3) for i in range(n))
            intervals=[]
            for j in range(3):
                if mask>>j&1:
                    start,end=take(stream,rf"BULK_REUSE_JOB wave={w} id={j} start_ns=(\d+) end_ns=(\d+) PASS",errors)
                    if end<=start:
                        errors.append("nonpositive reused worker execution")
                    intervals.append((start,end))
                    uses[j]+=1
                else:
                    take(stream,rf"BULK_REUSE_IDLE wave={w} id={j} PASS",errors)
            elapsed,=take(stream,rf"BULK_REUSE_WAVE={w} mask={mask} active={n} elapsed_ns=(\d+) PASS",errors)
            if elapsed<=0 or elapsed<max(x[1] for x in intervals):
                errors.append("reused worker lies outside dispatch interval")
            rows.append({"wave":w,"active":n,"mask":mask,"elapsed_ns":elapsed,
                         "execution_envelope_ns":max(x[1] for x in intervals)-min(x[0] for x in intervals)})
        drain,a,b,c=take(stream,r"BULK_REUSE_DRAIN workers=3 drain_ns=(\d+) uses=(\d+)/(\d+)/(\d+) PASS",errors)
        if drain<=0 or [a,b,c]!=uses or uses!=[12,12,12]:
            errors.append("worker drain or reuse count mismatch")
        if next(stream,None) is not None:
            errors.append("extra bulk timing record")
    except ValueError:
        return None
    if errors:
        return None
    return {"ppu_boundary_cases":12,"persistent_worker_uses":uses,"startup_ns":startup,
            "drain_ns":drain,"waves":rows,
            "mean_dispatch_ns_by_active_workers":{n:sum(x["elapsed_ns"] for x in rows if x["active"]==n)/6 for n in (1,2,3)},
            "scope":"Dispatch includes wake and completion polling; execution envelope excludes polling. Test-only worker policy."}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("milestone", type=int, choices=sorted(FINAL))
    p.add_argument("stdout", type=Path)
    p.add_argument("stderr", type=Path)
    p.add_argument("--json", type=Path, help="optional new report file (never overwrites input)")
    p.add_argument("--build-sha", help="expected M2c23 build commit (optional)")
    a = p.parse_args()
    if a.build_sha is not None and (a.milestone != 23 or not re.fullmatch(r"[0-9a-f]{40}",a.build_sha)):
        p.error("--build-sha requires milestone 23 and a 40-character lowercase Git SHA")
    try:
        if a.stdout.resolve() == a.stderr.resolve():
            p.error("stdout and stderr must be different files")
        result = validate(a.milestone, a.stdout.read_bytes(), a.stderr.read_bytes(), a.build_sha)
        report = json.dumps(result, indent=2) + "\n"
        if a.json:
            with a.json.open("x", encoding="utf-8") as f:
                f.write(report)
        sys.stdout.write(report)
        return 0 if result["result"] == "PASS" else 1
    except OSError as e:
        print(f"Log validation I/O error: {e}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
