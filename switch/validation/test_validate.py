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
    if m >= 19:
        lines += [f"SPU_WAKE_ROUND={i} PASS" for i in range(4)]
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
    def test_wrong_order(self):
        out,err=fixture(12)
        self.assertEqual(validate(12,out.replace(b"TASK_LEAF id=127 ",b"TASK_LEAF id=0 "),err)["result"],"FAIL")

if __name__ == "__main__":
    unittest.main()
