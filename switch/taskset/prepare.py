#!/usr/bin/env python3
"""Original task ABI probe and scoped PM pattern preservation fix."""
import pathlib,struct,subprocess,sys
root=pathlib.Path(sys.argv[1]).resolve()
pin="3b71de065cbc548e7356a7e685ded1249a70702a"
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()==pin
p=root/"libs/spurs/spurs_pm.c"
s=p.read_text()
old="        static int s_force = -1;\n"
assert s.count(old)==1
s=s.replace(old,"""        uint32_t p2 = ((uint32_t)_lp[8] << 24) | ((uint32_t)_lp[9] << 16) |
                      ((uint32_t)_lp[10] << 8) | (uint32_t)_lp[11];
        uint32_t p3 = ((uint32_t)_lp[12] << 24) | ((uint32_t)_lp[13] << 16) |
                      ((uint32_t)_lp[14] << 8) | (uint32_t)_lp[15];
"""+old)
assert s.count("(p0 == 0 && p1 == 0)")==1
p.write_text(s.replace("(p0 == 0 && p1 == 0)","((p0 | p1 | p2 | p3) == 0)"))
# A leaf with no task-specific imports, preserving observable r3/r4 and
# two context quadwords into otherwise unused LS. No host writes to results.
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ri(op,i,a,t): return (op<<24)|((i&1023)<<14)|(a<<7)|t
w=[il(9,0),ri(0x24,0x30,9,3),ri(0x24,0x31,9,4),
   il(10,0x2700),ri(0x34,0x0d,10,11),ri(0x24,0x32,9,11),
   ri(0x34,0x0a,10,12),ri(0x24,0x33,9,12),
   il(13,0x1234),ri(0x24,0x34,9,13),0x102]
code=struct.pack(">"+"I"*len(w),*w)
sys.path.insert(0,str(root/"tools"))
from wrap_spu_elf import wrap
out=root/"nx_generated/spu"
out.mkdir(parents=True,exist_ok=True)
elf=wrap(code,base=0x1000,entry=0x1000,
         symbols=[{"name":"main","addr":0x1000,"size":len(code)}])
path=out/"taskset_probe.elf"
path.write_bytes(elf)
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),
                       "--auto-functions",str(path),"--output",str(out)])
src=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00001000","spu_ls_read128","spu_ls_write128","spu_recomp_register"):
    assert token in src,token
(out/"taskset_fixture.h").write_text("static const unsigned char taskset_elf[]={"+",".join(map(str,elf))+"};\n")
print("M2c12 original task probe and full-128-bit pattern fix prepared")
