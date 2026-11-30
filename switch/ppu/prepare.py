#!/usr/bin/env python3
"""Create original synthetic PPC64 input and run the exact pinned lifter."""
import pathlib, struct, json, subprocess, sys
root=pathlib.Path(sys.argv[1]).resolve()
out=pathlib.Path(sys.argv[2]).resolve()
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"elf/prepare.py"),str(root),str(out)])
# lwz r6,0(r3); addi r6,r6,7; stw r6,0(r5);
# lis r3,1; li r4,0x200; addi r5,r5,4; li r11,348; sc; blr
words=[0x80c30000,0x38c60007,0x90c50000,0x3c600001,0x38800200,0x38a50004,0x3960015c,0x44000002,0x4e800020]
code=struct.pack(">"+"I"*len(words),*words)
base=0x30000000
data=0x30002000
(out/"synthetic.ppc").write_bytes(code)
(out/"functions.json").write_text(json.dumps([{"start":base,"end":base+len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/ppu_lifter.py"),str(out/"synthetic.ppc"),"--raw","--base",hex(base),"--code-end",hex(base+len(code)),"--functions",str(out/"functions.json"),"--jobs","1","--single-file","--source-name","ppu_recomp.cpp","--output",str(out)])
source=(out/"ppu_recomp.cpp").read_text()
assert "func_30000000" in source and "lv2_syscall(ctx)" in source
# A source-generated big-endian ELF with the same code and a two-word OPD.
image=bytearray(0x300)
image[:7]=b"\x7fELF\x02\x02\x01"
struct.pack_into(">HHIQQQIHHHHHH",image,16,2,21,1,data,64,0,0,64,56,2,0,0,0)
struct.pack_into(">IIQQQQQQ",image,64,1,5,0x100,base,base,len(code),0x1000,0x100)
struct.pack_into(">IIQQQQQQ",image,120,1,6,0x200,data,data,12,0x1000,0x100)
image[0x100:0x100+len(code)]=code
struct.pack_into(">III",image,0x200,base,data+0x100,42)
(out/"fixture.h").write_text("static const unsigned char fixture[] = {"+",".join(str(x) for x in image)+"};\n")
print("Synthetic PPC64 lift and ELF generated; no game data.")
