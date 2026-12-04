#!/usr/bin/env python3
"""M2c17: wake parked SPUs via actual PPU conditional-store helpers.
Run after M2c16; original fixture, no game code."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b,1)
p=root/"runtime/ppu/ppu_loader.cpp"
s=p.read_text()
# Pair the external filter read with M2c16's atomic counter publication.
s=once(s,"g_spu_parked_lines[((uint32_t)(ea) >> 7) & 255u])",
       "__atomic_load_n(&g_spu_parked_lines[((uint32_t)(ea) >> 7) & 255u], __ATOMIC_ACQUIRE))")
# Drive the real helper with a scratch PPU context and valid reservation
# address, restoring the caller's TLS. This does not execute lifted PPC
# lwarx/stwcx, nor register a persistent PPU reservation.
anchor="/* SPU lock-line commits vs PPU reservations (hooks declared in spu_channels.c)."
s=once(s,anchor,"""extern "C" int nx_ppu_signal_cas(uint32_t ea,uint64_t expected,uint64_t value,unsigned width)
{
    ppu_context scratch={};
    ppu_context* saved=g_active_ctx;
    scratch.reserve_addr=ea;
    g_active_ctx=&scratch;
    int ok=width==4?ppu_stwcx32(ea,(uint32_t)expected,(uint32_t)value):
           width==8?ppu_stdcx64(ea,expected,value):0;
    g_active_ctx=saved;
    return ok;
}

"""+anchor)
p.write_text(s)
p=root/"runtime/spu/spu_workload.c"
s=p.read_text()
# Observe only successful real broadcasts in the PPU commit path. Do not
# change eligibility or inject notifications. A timeout cannot count as one.
start=s.index("void spu_taskset_ppu_committed(uint32_t ea)\n{")
end=s.index("/* WAIT_SIGNAL from the task side",start)
block=s[start:end]
block=once(block,"        pthread_cond_broadcast(&s_sig_cv);",
"""        int wake_rc=pthread_cond_broadcast(&s_sig_cv);
        extern void nx_ppu_signal_broadcast(uint32_t,int);
        nx_ppu_signal_broadcast(ea,wake_rc);""")
s=s[:start]+block+s[end:]
s=once(s,"        if (pthread_cond_timedwait(&s_sig_cv, &s_sig_lock, &ts) != 0) {",
"""        if (pthread_cond_timedwait(&s_sig_cv, &s_sig_lock, &ts) != 0) {
            extern void nx_ppu_signal_wait_timeout(void);
            nx_ppu_signal_wait_timeout();""")
p.write_text(s)
print("M2c17 PPU commit signal path and atomic filter read prepared")
