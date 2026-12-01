#!/usr/bin/env python3
"""Extend the original M2c4b fixture with a bounded indirect dispatch chain."""
import json,pathlib,re,struct,subprocess,sys
root=pathlib.Path(sys.argv[1]).resolve()
pin="3b71de065cbc548e7356a7e685ded1249a70702a"
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()==pin
# Run after scheduler/prepare.py: retain the original DMA and join tests.
out=root/"nx_generated/spu"
header=out/"scheduler_fixture.h"
m=re.fullmatch(r"static const unsigned char scheduler_spu_code\[\]=\{([0-9,]+)\};\s*",header.read_text())
assert m
original=bytes(map(int,m.group(1).split(",")))
assert len(original)%4==0
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ai(t,a,i): return (0x1c<<24)|((i&1023)<<14)|(a<<7)|t
def bi(a): return (0x1a8<<21)|(a<<7)
def brz(r,disp): return (0x40<<23)|((disp&0xffff)<<7)|r
# 1000: counter=30000, target=1010, indirect branch.
# 1010: decrement, if zero branch to 1020, otherwise indirect branch to 1010.
# Padding is unreachable. 1020 onwards: unchanged DMA + mailbox + STOP.
prefix=[il(20,30000),il(21,0x1010),bi(21),il(24,0),
        ai(20,20,-1),brz(20,3),bi(21),il(24,0)]
code=struct.pack(">8I",*prefix)+original
assert len(code)<=0x100 # guest fixture slot before descriptor at base+0x200
raw=out/"stress.spu.bin";raw.write_bytes(code)
bounds=out/"stress-functions.json"
bounds.write_text(json.dumps([{"start":0x1000,"end":0x1010},
                              {"start":0x1010,"end":0x1020},
                              {"start":0x1020,"end":0x1000+len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),str(raw),
    "--base","0x1000","--functions",str(bounds),"--output",str(out)])
source=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00001000","spu_func_00001010","spu_func_00001020","spu_ls_read128","spu_wrch","spu_recomp_register"):
    assert token in source,token
assert source.count("g_spu_trampoline_fn = spu_indirect_branch; return;")>=2
header.write_text("static const unsigned char scheduler_spu_code[]={"+",".join(map(str,code))+"};\n")
# Per-host-thread measurements of actual resolver entry stack pointer.
# Guard against unexpected stack growth before a stack overflow can occur.
p=root/"runtime/spu/spu_channels.c"
s=p.read_text()
anchor="void spu_indirect_branch(spu_context* ctx)\n{"
assert s.count(anchor)==1
s=s.replace(anchor,'''static SPU_THREAD_LOCAL uintptr_t nx_stress_first_sp;
static SPU_THREAD_LOCAL unsigned nx_stress_hits, nx_stress_peak;
void nx_stress_reset(void)
{
    nx_stress_first_sp=0;nx_stress_hits=nx_stress_peak=0;
}
int nx_stress_result(unsigned* hits,unsigned* peak)
{
    *hits=nx_stress_hits;*peak=nx_stress_peak;
    return nx_stress_hits==30000 && nx_stress_peak<=4096;
}
void spu_indirect_branch(spu_context* ctx)
{
    if((ctx->pc & SPU_LS_MASK)==0x1010u){
        uintptr_t sp;
        __asm__ volatile("mov %0, sp" : "=r"(sp));
        if(!nx_stress_hits)nx_stress_first_sp=sp;
        uintptr_t delta=sp>nx_stress_first_sp?sp-nx_stress_first_sp:nx_stress_first_sp-sp;
        ++nx_stress_hits;
        if(delta>nx_stress_peak)nx_stress_peak=(unsigned)delta;
        if(delta>4096 || nx_stress_hits>30000){
            nx_scheduler_log("[NX SPU stress] unexpected chain tid=%x hits=%u delta=%llu\\n",
                ctx->spu_id,nx_stress_hits,(unsigned long long)delta);
            abort();
        }
    }''',1)
p.write_text(s)
p=root/"runtime/spu/spu_lifted_thread.c"
s=p.read_text()
anchor="    spu_run_with_halt(spu_indirect_branch, ctx);"
assert s.count(anchor)==1
s=s.replace(anchor,'''    extern void nx_stress_reset(void);
    extern int nx_stress_result(unsigned*,unsigned*);
    nx_stress_reset();
    spu_run_with_halt(spu_indirect_branch, ctx);
    unsigned hits=0,peak=0;
    int chain_ok=nx_stress_result(&hits,&peak);
    nx_scheduler_log("SPU_CHAIN tid=0x%X dispatches=%u stack_delta=%u %s\\n",
        ctx->spu_id,hits,peak,chain_ok?"PASS":"FAIL");''',1)
anchor="    spu_mfc_release(ctx);"
assert s.count(anchor)==1
s=s.replace(anchor,"    if(!chain_ok)r.faulted=1;\n"+anchor,1)
p.write_text(s)
print("M2c6 original 30000-hop indirect SPU loop; generated trampoline assertions and stack probe applied.")
