#!/usr/bin/env python3
"""M2c22 original lifted PPU compute invocation; diagnostic only."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
p=root/"runtime/ppu/ppu_loader.cpp"
s=p.read_text()
anchor="/* SPU lock-line commits vs PPU reservations (hooks declared in spu_channels.c)."
assert s.count(anchor)==1
s=s.replace(anchor,"""void func_000100A0(ppu_context*);
extern "C" int nx_ppu_compute(uint64_t* v,uint32_t iterations)
{
    if(!iterations||iterations>4000000u)return 0;
    ppu_context scratch={};
    ppu_context* saved=g_active_ctx;
    for(unsigned i=0;i<4;++i)scratch.gpr[4+i]=v[i];
    scratch.gpr[8]=iterations;
    g_active_ctx=&scratch;
    func_000100A0(&scratch);
    g_active_ctx=saved;
    for(unsigned i=0;i<4;++i)v[i]=scratch.gpr[4+i];
    return scratch.gpr[8]==0&&scratch.crf[0]==2;
}

"""+anchor)
p.write_text(s)
print("M2c22 lifted PPC compute leaf invocation prepared")
