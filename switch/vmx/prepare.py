#!/usr/bin/env python3
"""Generate actual pinned PPU lift with extra synthetic VMX routine."""
import pathlib, struct, json, subprocess, sys
root=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve()
here=pathlib.Path(__file__).resolve().parent
subprocess.check_call([sys.executable,str(here.parent/"ppu/prepare.py"),str(root),str(out)])
base=0x30000000
original=(out/"synthetic.ppc").read_bytes()
def x(v,r,xo): return (31<<26)|(v<<21)|(r<<11)|(xo<<1)
def va(d,a,b,c,xo): return (4<<26)|(d<<21)|(a<<16)|(b<<11)|(c<<6)|xo
def vx(d,a,b,xo): return (4<<26)|(d<<21)|(a<<16)|(b<<11)|xo
words=[x(1,3,103),x(2,4,103),x(3,5,103),
       va(4,1,2,3,43),va(5,1,2,7,44),vx(6,1,2,128),vx(7,1,2,10),
       x(4,6,231),x(5,7,231),x(6,8,231),x(7,9,231),0x4e800020]
code=struct.pack(">"+"I"*len(words),*words)
# Contiguous raw input; each routine has its own explicit bounds.
start=base+len(original)
(out/"synthetic.ppc").write_bytes(original+code)
(out/"functions.json").write_text(json.dumps([{"start":base,"end":start},{"start":start,"end":start+len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/ppu_lifter.py"),str(out/"synthetic.ppc"),"--raw","--base",hex(base),"--code-end",hex(start+len(code)),"--functions",str(out/"functions.json"),"--jobs","1","--single-file","--source-name","ppu_recomp.cpp","--output",str(out)])
p=out/"ppu_recomp.cpp"
s=p.read_text()
for token in ("ppu_vperm(&ctx->vr[4]", "PPU_VSLDOI(&ctx->vr[5]", "func_%08X"%start):
    assert token in s,token
# Enforce actual native SIMD selection in this generated translation unit.
p.write_text(s+'\n#if !defined(__aarch64__) || !defined(PS3_SSE2NEON) || !defined(PPU_VMX_SSE41)\n#error Native sse2neon VMX path not selected\n#endif\n')
# Extend the prior fixture's PT_LOAD to include the second routine.
# Reconstruct bytes from the existing generated fixture to retain its OPD/data.
h=out/"fixture.h"
image=bytearray(map(int,h.read_text().split("{",1)[1].split("}",1)[0].split(",")))
image[0x100:0x100+len(original+code)]=original+code
struct.pack_into(">Q",image,64+32,len(original+code))
h.write_text("static const unsigned char fixture[] = {"+",".join(str(x) for x in image)+"};\n")
print("VMX entry 0x%08x, %d original vector routine instructions"%(start,len(words)))
