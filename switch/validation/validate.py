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
        if m >= 19:
            add("SPU_WAKE_INITIAL SPU_WAKE_COUNTS")
            add("SPU_WAKE_PARKED SPU_WAKE_UNRELATED SPU_WAKE_TARGET", 4)
            summaries += ["SPU_WAKE_ROUNDS=4/4 MFC_COMMITS=8 BROADCASTS=4 WAIT_TIMEOUTS=0 WAKE_ERRORS=0"]
        workers = 3 if m == 13 else 4 if m == 14 else 10 if m >= 19 else 6
        summaries += [f"ASYNC_ROUNDS=3/3 WORKERS={workers} LOG_ERRORS=0"]
    summaries += ["VM_SHUTDOWN=PASS FIXTURE_REMOVE=PASS boot_rc=0", FINAL[m] + "=PASS"]
    checks.update(summaries)
    return checks

def raw_info(raw):
    return {"bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest(),
            "unexpected_bytes": sum(b not in (9, 10, 13) and not 32 <= b <= 126 for b in raw),
            "nul_bytes": raw.count(b"\0"), "ends_with_newline": raw.endswith(b"\n")}

def validate(m, stdout, stderr):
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
        if re.search(r"(?:=|\s)FAIL(?:\s|$)", line) or re.search(r"\b(?:ASYNC_WORKER_TIMEOUT|CONFLICT_GATE_TIMEOUT|EVENT_GATE_TIMEOUT)\b", line):
            errors.append("failure record: " + line[:240])
    for line in errlines:
        if re.search(r"\b(?:CONFLICT_GATE_TIMEOUT|EVENT_GATE_TIMEOUT|ASYNC_WORKER_TIMEOUT)\b", line):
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
    if m >= 19:
        ordered(r"SPU_WAKE_ROUND=(\d+) PASS", list(range(4)), "SPU wake rounds")
    return {"milestone": f"M2c{m}", "result": "FAIL" if errors else "PASS",
            "logs": info, "errors": errors,
            "scope": "Log consistency only; does not attest hardware, clocks, NRO identity, or runtime correctness outside the fixture."}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("milestone", type=int, choices=sorted(FINAL))
    p.add_argument("stdout", type=Path)
    p.add_argument("stderr", type=Path)
    p.add_argument("--json", type=Path, help="optional new report file (never overwrites input)")
    a = p.parse_args()
    try:
        if a.stdout.resolve() == a.stderr.resolve():
            p.error("stdout and stderr must be different files")
        result = validate(a.milestone, a.stdout.read_bytes(), a.stderr.read_bytes())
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
