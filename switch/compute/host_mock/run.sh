#!/usr/bin/env bash
# Host-only control-flow regression: never substitutes for real Switch validation.
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mock=switch/compute/host_mock
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -pthread \
    -DNX_COMPUTE_SCALE_DIAGNOSTIC -DNX_COMPUTE_MIXED_DIAGNOSTIC -DNX_BULK_DIAGNOSTIC \
    -I"$mock" switch/compute/test.c "$mock/mock.c" -o "$tmp/host_mock"
timeout 20 "$tmp/host_mock" > "$tmp/valid.log"
grep -Fx 'BULK_PPU_CASES=12/12 ACCEPTED=9 REJECTED=3' "$tmp/valid.log"
grep -Fx 'BULK_REUSE_ROUNDS=18/18 LEAVES=36 IDLE_CHECKS=18' "$tmp/valid.log"
grep -E '^BULK_REUSE_DRAIN workers=3 drain_ns=[0-9]+ uses=12/12/12 PASS$' "$tmp/valid.log"
set +e
INJECT_FAIL=1 timeout 20 "$tmp/host_mock" > "$tmp/fail.log"
rc=$?
set -e
test "$rc" -eq 1
grep -E '^BULK_REUSE_DRAIN workers=3 drain_ns=[0-9]+ uses=1/0/0 FAIL$' "$tmp/fail.log"
# Replace only the new-phase fixture records with live host harness output,
# then exercise the same parser used for hardware logs.
PYTHONPATH=switch/validation python3 - "$tmp/valid.log" <<'PY'
import sys
from pathlib import Path
from test_validate import fixture
from validate import validate

out, err = fixture(23)
lines = out.decode().splitlines()
mock = Path(sys.argv[1]).read_text().splitlines()
for phase, prefix in (("ppu_bounds","BULK_PPU_"),("worker_reuse","BULK_REUSE_")):
    first=lines.index(f"BULK_PHASE {phase} BEGIN")
    last=lines.index(f"BULK_PHASE {phase} PASS")
    lines[first+1:last]=[x for x in mock if x.startswith(prefix)]
result=validate(23,("\n".join(lines)+"\n").encode(),err)
assert result["result"]=="PASS",result["errors"]
print("Host-only mock execution and validation PASS")
PY
