#!/usr/bin/env python3
"""Exact pinned SPU lifter and a deliberately conservative NX DMA range guard."""
import pathlib, sys, struct, subprocess
root=pathlib.Path(sys.argv[1]).resolve()
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"vm/prepare.py"),str(root)])
p=root/"runtime/spu/spu_dma.h"
s=p.read_text()
old='#include "../platform/win32_compat.h"'
assert s.count(old)==1
s=s.replace(old,'#ifdef __SWITCH__\n#include "nx_dma_range.h"\n#else\n'+old+'\n#endif')
start=s.index("static MFC_NOINLINE int mfc_ea_range_commit_slow(uint64_t ea, uint32_t size);")
end=s.index("/* MFC queue depth */",start)
s=s[:start]+"""#ifdef __SWITCH__
// Explicit commitment only. No stale 64KiB cache, no implicit allocation.
static inline int mfc_ea_range_committed(uint64_t ea, uint32_t size)
{
    return nx_dma_range_rw(ea,size);
}
#else
"""+s[start:end]+"#endif\n\n"+s[end:]
p.write_text(s)
sys.path.insert(0,str(root/"tools"))
from wrap_spu_elf import wrap
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ch(c,r): return (0x10d<<21)|(c<<7)|r
def ri10(op,i,a,t): return (op<<24)|((i&1023)<<14)|(a<<7)|t
# r5/r11 hold input/output guest EAs supplied by the test host.
# GET -> LS 0x100 -> vector add immediate 7 -> LS -> PUT -> mailbox -> STOP.
words=[il(3,0x100),il(4,0),il(6,16),il(7,2),il(8,0x40),
       ch(16,3),ch(17,4),ch(18,5),ch(19,6),ch(20,7),ch(21,8),
       il(9,0),ri10(0x34,16,9,10),ri10(0x1c,7,10,10),ri10(0x24,16,9,10),
       il(8,0x20),il(7,3),ch(18,11),ch(20,7),ch(21,8),ch(28,10),0]
code=struct.pack(">"+"I"*len(words),*words)
out=root/"nx_generated/spu"
out.mkdir(parents=True,exist_ok=True)
elf=out/"synthetic_spu.elf"
elf.write_bytes(wrap(code,base=0,entry=0,symbols=[{"name":"main","addr":0,"size":len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),"--auto-functions",str(elf),"--output",str(out)])
generated=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00000000","spu_ls_read128","spu_ls_write128","spu_ai","spu_wrch"):
    assert token in generated,token
print("Generated %d synthetic SPU instructions"%len(words))
