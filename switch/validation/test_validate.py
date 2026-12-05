"""Synthetic log-only tests; these are not Switch hardware evidence."""
import unittest
from validate import expected, validate, FINAL

def fixture(m):
    lines = list(expected(m).elements())
    end = lines[-2:]
    lines = lines[:-2]
    err = b"synthetic test-only stderr\n"
    if m == 11:
        err = b"".join(f"[NX SPU] joined tid={i}\n".encode() for i in range(8))
        lines += [f"EVENT_STDERR bytes={len(err)} bad=0 receives=8 stops=8 joins=8 overlong=0 logger_errors=0"]
        for i in range(8):
            q = 4 if i%2==0 else 0
            lines += [f"PEER_ROUND {i} gid={4096+i:08x} exit=00001234 lf={q}/{q} q={q}/{q} PASS",
                      f"EVENT_RECEIVED eq=1 source=ffffffff53505501 tid={8192+i:x} port=1000000000 data=5a5a PASS"]
    elif m == 12:
        lines += [f"TASK_LEAF id={i} r3=00000000 r4=00000000 pattern=00000000/00000000/00000000/00000000 PASS" for i in [127,0,31,32,63,64,95,96]]
    else:
        lines += [f"ASYNC_ROUND mode={i} waits={i} completed={i+1} PASS" for i in range(3)]
        if m >= 15:
            lines += [f"POOL_ROUND={i} starts=2 reuses={i*2} idle=2 PASS" for i in range(4)]
    if m == 19:
        lines += [f"SPU_WAKE_ROUND={i} PASS" for i in range(4)]
    if m >= 20:
        for i in range(4):
            pair_s = f"COMPUTE_PAIR round={i} mode=serial worker0_ns=100 worker1_ns=120 PASS"
            pair_p = f"COMPUTE_PAIR round={i} mode=parallel worker0_ns=110 worker1_ns=130 PASS"
            lines += [pair_s, pair_p] if i % 2 == 0 else [pair_p, pair_s]
            lines += [f"COMPUTE_ROUND={i} serial_ns=220 parallel_ns=150 overlap_ns=90 PASS"]
        lines += ["COMPUTE_PROFILE serial_ns=880 parallel_ns=600 overlap_rounds=4/4"]
    if m >= 21:
        for r in range(16,20):
            for step in range(3):
                mode=1+(r-16+step)%3
                for wave,offset in enumerate(range(0,3,mode)):
                    n=min(mode,3-offset)
                    for j in range(offset,offset+n):
                        lines += [f"SCALE_JOB round={r} mode={mode} wave={wave} id={j} start_ns=0 end_ns=100 PASS"]
                    lines += [f"SCALE_WAVE round={r} mode={mode} wave={wave} jobs={n} envelope_ns=100 common_ns=100 PASS"]
            lines += [f"SCALE_ROUND={r} one_ns=300 two_ns=200 three_ns=100 PASS"]
        lines += ["SCALE_PROFILE one_ns=1200 two_ns=800 three_ns=400"]
    if m >= 22:
        for r in range(32,36):
            for step in range(5):
                mode=(r-32+step)%5
                n=(0,2,3,2,3)[mode]
                p=int(mode in (0,3,4))
                if p:
                    lines += [f"MIX_PPU round={r} mode={mode} start_ns=0 end_ns=100 PASS"]
                for j in range(n):
                    lines += [f"MIX_SPU round={r} mode={mode} id={j} start_ns=0 end_ns=100 PASS"]
                lines += [f"MIX_MODE round={r} mode={mode} spu={n} ppu={p} elapsed_ns=100 ppu_ns={p*100} PASS"]
            lines += [f"MIX_ROUND={r} PASS"]
    return ("\n".join(lines+end)+"\n").encode(), err

class ValidationTests(unittest.TestCase):
    def test_all_profiles(self):
        for m in FINAL:
            with self.subTest(m=m):
                self.assertEqual(validate(m,*fixture(m))["result"],"PASS")
    def test_missing_check(self):
        out,err=fixture(16)
        self.assertEqual(validate(16,out.replace(b"PARKED_REGISTRY_EMPTY=PASS\n",b"",1),err)["result"],"FAIL")
    def test_binary(self):
        out,err=fixture(13)
        self.assertEqual(validate(13,out,err+b"\0\xff\n")["result"],"FAIL")
    def test_truncated(self):
        out,err=fixture(14)
        self.assertEqual(validate(14,out[:-1],err)["result"],"FAIL")
    def test_wrong_milestone(self):
        self.assertEqual(validate(16,*fixture(15))["result"],"FAIL")
    def test_duplicate_marker(self):
        out,err=fixture(15)
        self.assertEqual(validate(15,out+b"M2C15_TASKSET_POOL_RESULT=PASS\n",err)["result"],"FAIL")
    def test_fail_then_pass(self):
        out,err=fixture(12)
        self.assertEqual(validate(12,b"TASKINFO_BE=FAIL\n"+out,err)["result"],"FAIL")
    def test_readback_mismatch(self):
        out,err=fixture(11)
        self.assertEqual(validate(11,out,err+b"extra\n")["result"],"FAIL")
    def test_reuse_progression(self):
        out,err=fixture(16)
        self.assertEqual(validate(16,out.replace(b"reuses=4 idle=2",b"reuses=3 idle=2"),err)["result"],"FAIL")
    def test_missing_lifted_rejection(self):
        out,err=fixture(18)
        self.assertEqual(validate(18,out.replace(b"LIFTED_PPU_WRONG_RESERVATION=PASS\n",b"",1),err)["result"],"FAIL")
    def test_ppu_timeout(self):
        out,err=fixture(17)
        self.assertEqual(validate(17,out.replace(b"WAIT_TIMEOUTS=0",b"WAIT_TIMEOUTS=1"),err)["result"],"FAIL")
    def test_spu_extra_broadcast(self):
        out,err=fixture(19)
        self.assertEqual(validate(19,out.replace(b"MFC_COMMITS=8 BROADCASTS=4",b"MFC_COMMITS=8 BROADCASTS=5"),err)["result"],"FAIL")
    def test_compute_metrics(self):
        result = validate(20, *fixture(20))
        self.assertAlmostEqual(result["compute_profile"]["serial_to_parallel_ratio"], 880/600)
    def test_compute_bad_overlap(self):
        out,err=fixture(20)
        self.assertEqual(validate(20,out.replace(b"overlap_ns=90",b"overlap_ns=91",1),err)["result"],"FAIL")
    def test_compute_bad_aggregate(self):
        out,err=fixture(20)
        self.assertEqual(validate(20,out.replace(b"serial_ns=880",b"serial_ns=881"),err)["result"],"FAIL")
    def test_compute_missing_pair(self):
        out,err=fixture(20)
        self.assertEqual(validate(20,out.replace(b"COMPUTE_PAIR round=0 mode=serial worker0_ns=100 worker1_ns=120 PASS\n",b""),err)["result"],"FAIL")
    def test_compute_no_overlap_valid(self):
        out,err=fixture(20)
        out=out.replace(b"parallel_ns=150 overlap_ns=90",b"parallel_ns=250 overlap_ns=0")
        out=out.replace(b"parallel_ns=600 overlap_rounds=4/4",b"parallel_ns=1000 overlap_rounds=0/4")
        self.assertEqual(validate(20,out,err)["result"],"PASS")
    def test_compute_reject_zero(self):
        out,err=fixture(20)
        self.assertEqual(validate(20,out.replace(b"worker0_ns=100",b"worker0_ns=0",1),err)["result"],"FAIL")
    def test_scale_metrics(self):
        p=validate(21,*fixture(21))["scale_profile"]
        self.assertEqual(p["speedup"],[1,1.5,3])
    def test_scale_bad_wave(self):
        out,err=fixture(21)
        self.assertEqual(validate(21,out.replace(b"common_ns=100",b"common_ns=99",1),err)["result"],"FAIL")
    def test_scale_bad_aggregate(self):
        out,err=fixture(21)
        self.assertEqual(validate(21,out.replace(b"one_ns=1200",b"one_ns=1201"),err)["result"],"FAIL")
    def test_mixed_metrics(self):
        p=validate(22,*fixture(22))["mixed_profile"]
        self.assertEqual(p["ppu_slowdown_two"],1)
        self.assertEqual(p["spu_slowdown_three"],1)
    def test_mixed_bad_elapsed(self):
        out,err=fixture(22)
        self.assertEqual(validate(22,out.replace(b"elapsed_ns=100",b"elapsed_ns=101",1),err)["result"],"FAIL")
    def test_mixed_wrong_worker(self):
        out,err=fixture(22)
        self.assertEqual(validate(22,out.replace(b"MIX_SPU round=32 mode=1 id=0",b"MIX_SPU round=32 mode=1 id=2",1),err)["result"],"FAIL")
    def test_mixed_missing_round(self):
        out,err=fixture(22)
        self.assertEqual(validate(22,out.replace(b"MIX_ROUND=33 PASS\n",b""),err)["result"],"FAIL")
    def test_wrong_order(self):
        out,err=fixture(12)
        self.assertEqual(validate(12,out.replace(b"TASK_LEAF id=127 ",b"TASK_LEAF id=0 "),err)["result"],"FAIL")

if __name__ == "__main__":
    unittest.main()
