#!/usr/bin/env python3
"""M2c19: selective SPU-originated atomic signal delivery."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
p=root/"runtime/spu/spu_workload.c"
s=p.read_text()
start=s.index("void spu_taskset_line_committed(uint32_t line)\n{")
end=s.index("/* A PPU store-conditional committed",start)
block=s[start:end]
old="        if (!k || (((uint32_t)(k >> 32) + CSTS_SIGNALLED) & ~127u) != line) continue;"
assert block.count(old)==1
block=block.replace(old,old+"\n        if (!spurs_bitset_test((uint32_t)(k >> 32) + CSTS_SIGNALLED, (uint32_t)k - 1u)) continue;")
old="        pthread_cond_broadcast(&s_sig_cv);"
assert block.count(old)==1
block=block.replace(old,"""        int wake_rc=pthread_cond_broadcast(&s_sig_cv);
        extern void nx_spu_signal_broadcast(uint32_t,int);
        nx_spu_signal_broadcast(line,wake_rc);""")
p.write_text(s[:start]+block+s[end:])
print("M2c19 selective SPU signal wake overlay prepared")
