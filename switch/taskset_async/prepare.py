#!/usr/bin/env python3
"""Original async SPURS leaf and diagnostic observation hooks."""
import pathlib,struct,subprocess,sys,re
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def replace(p,a,b):
    s=p.read_text()
    assert s.count(a)==1,(str(p),a,s.count(a))
    p.write_text(s.replace(a,b,1))
p=root/"runtime/spu/spu_workload.c"
# Observe the real condition wait, while its mutex is held.
replace(p,"        if (pthread_cond_timedwait(&s_sig_cv, &s_sig_lock, &ts) != 0) {",
"""        extern void nx_async_wait_enter(uint32_t, uint32_t);
        nx_async_wait_enter(taskset_ea, taskId);
        if (pthread_cond_timedwait(&s_sig_cv, &s_sig_lock, &ts) != 0) {""")
# Scoped small fixture: no idle retained worker, explicit completion after
# async_run_one has finished its job, stack-range cleanup, and pool teardown.
replace(p,"spu_async_pool_start(spu_async_run_one, j, j->image_id == 22)",
          "spu_async_pool_start(spu_async_run_one, j, 1)")
p=root/"runtime/spu/spu_async_pool.c"
replace(p,"#define SPU_ASYNC_STACK     (256u << 20)","#define SPU_ASYNC_STACK     (2u << 20)")
replace(p,"    free(w);\n    return 0;\n}",
"""    free(w);
    extern void nx_async_worker_done(void);
    nx_async_worker_done();
    return 0;
}""")
# Avoid the upstream silent retry with an unverified default stack.
p=root/"runtime/platform/plat_posix.c"
replace(p,"    return stack_reserve != 0 && start_detached(fn, arg, 0);","    return 0;")
# All concurrent diagnostic stderr writes use the same existing logger.
for rel in ("runtime/spu/spu_workload.c","runtime/spu/spu_channels.c"):
    p=root/rel
    s=p.read_text()
    # scheduler prepare already wraps spu_channels.c if invoked.
    if "extern int nx_scheduler_log(" not in s:
        anchor="#include <stdio.h>"
        assert s.count(anchor)==1,rel
        s=s.replace(anchor,anchor+"\nextern int nx_scheduler_log(const char*,...) __attribute__((format(printf,1,2)));\nextern int nx_scheduler_flush(void);")
    s=re.sub(r"fprintf\s*\(\s*stderr\s*,\s*","nx_scheduler_log(",s)
    s=re.sub(r"fflush\s*\(\s*stderr\s*\)","nx_scheduler_flush()",s)
    p.write_text(s)
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ri(op,i,a,t): return (op<<24)|((i&1023)<<14)|(a<<7)|t
def wr(c,r): return (0x10d<<21)|(c<<7)|r
def rd(c,r): return (0x00d<<21)|(c<<7)|r
def bisl(r,a): return (0x1a9<<21)|(a<<7)|r
w=[ri(0x1c,0,3,20),il(2,0xa70),il(3,2),bisl(0,2)]
# On successful WAIT_SIGNAL return, the guest itself writes a completion
# quadword to its TaskInfo argument EA via the normal MFC engine.
fail=[]
def branch_nonzero(r):
    fail.append((len(w),r,0x42));w.append(0)
branch_nonzero(3)
w += [il(9,0),il(10,0x1234),ri(0x24,0x30,9,10),
      il(11,0x300),il(12,16),il(13,2),il(14,0x20),
      wr(16,11),wr(17,9),wr(18,20),wr(19,12),wr(20,13),wr(21,14),
      il(15,4),wr(22,15),il(15,2),wr(23,15),rd(24,15),
      ri(0x7c,4,15,15)]
fail.append((len(w),15,0x40));w.append(0)
# Actual HLE EXIT via indirect taskset syscall branch.
w += [il(2,0xa70),il(3,0),bisl(0,2),0x102]
failure=len(w);w.append(0x102)
for i,r,op in fail:w[i]=(op<<23)|(((failure-i)&0xffff)<<7)|r
symbols=[{"name":"main","addr":0x1000,"size":4*len(w)}]
if "--spu-wake" in sys.argv[2:]:
    # Independent original sender at LS 0x1200. r3 = taskset EA;
    # LS 0x200 = XOR mask for signal quadword; LS 0x300 = completion.
    sender=[il(9,0),ri(0x34,0x20,9,20)]
    def atomic(cmd):
        sender.extend([il(10,0x400),il(11,128),il(12,2),il(13,cmd),
            wr(16,10),wr(17,9),wr(18,3),wr(19,11),wr(20,12),wr(21,13),rd(27,15)])
    atomic(0xd0)
    sender.append(ri(0x7c,4,15,15))
    fail1=len(sender);sender.append(0)
    sender.extend([ri(0x34,0x44,9,16),(0x241<<21)|(20<<14)|(16<<7)|16,
                   ri(0x24,0x44,9,16)])
    atomic(0xb4)
    fail2=len(sender);sender.append(0)
    sender.extend([il(17,0x1234),ri(0x24,0x30,9,17),0x102])
    bad=len(sender);sender.append(0x102)
    sender[fail1]=(0x40<<23)|(((bad-fail1)&0xffff)<<7)|15
    sender[fail2]=(0x42<<23)|(((bad-fail2)&0xffff)<<7)|15
    assert len(w)<=0x200//4
    w.extend([0x40200000]*(0x200//4-len(w))) # unreachable padding
    w.extend(sender)
    symbols.append({"name":"nx_sender","addr":0x1200,"size":4*len(sender)})
if "--compute" in sys.argv[2:]:
    # Four independent vectors, two coupled add/XOR recurrences.
    # r3 = input EA; output is input+128. One bounded DMA GET/PUT each.
    compute=[il(9,0),ri(0x1c,128,3,21)]
    failures=[]
    def dma(ea,cmd):
        compute.extend([il(10,0x400),il(11,64),il(12,2),il(13,cmd),
            wr(16,10),wr(17,9),wr(18,ea),wr(19,11),wr(20,12),wr(21,13),
            il(15,4),wr(22,15),il(15,2),wr(23,15),rd(24,15),ri(0x7c,4,15,15)])
        failures.append(len(compute));compute.append(0)
    def rr(op,t,x,y):return (op<<21)|(y<<14)|(x<<7)|t
    dma(3,0x40)
    compute.extend([ri(0x34,0x40+i,9,16+i) for i in range(4)])
    compute.append(il(7,30000))
    loop=len(compute)
    for _ in range(8):
        compute.extend([rr(0x0c0,16,16,17),rr(0x241,17,17,16),
                        rr(0x0c0,18,18,19),rr(0x241,19,19,18)])
    compute.append(ri(0x1c,-1,7,7))
    compute.append((0x42<<23)|(((loop-len(compute))&0xffff)<<7)|7)
    compute.extend([ri(0x24,0x40+i,9,16+i) for i in range(4)])
    dma(21,0x20)
    compute.extend([il(17,0x1234),ri(0x24,0x30,9,17),0x102])
    bad=len(compute);compute.append(0x102)
    for i in failures:compute[i]=(0x40<<23)|(((bad-i)&0xffff)<<7)|15
    assert len(w)<=0x400//4
    w.extend([0x40200000]*(0x400//4-len(w)))
    w.extend(compute)
    symbols.append({"name":"nx_compute","addr":0x1400,"size":4*len(compute)})
code=struct.pack(">"+"I"*len(w),*w)
sys.path.insert(0,str(root/"tools"))
from wrap_spu_elf import wrap
out=root/"nx_generated/spu";out.mkdir(parents=True,exist_ok=True)
elf=wrap(code,base=0x1000,entry=0x1000,symbols=symbols)
path=out/"async_task.elf";path.write_bytes(elf)
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),"--auto-functions",str(path),"--output",str(out)])
src=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00001000","spu_indirect_branch","spu_call_done","spu_wrch","spu_rdch","spu_recomp_register"):
    assert token in src,token
if "--spu-wake" in sys.argv[2:]:
    for token in ("spu_func_00001200","spu_xor","spu_ls_read128","spu_ls_write128"):
        assert token in src,token
if "--compute" in sys.argv[2:]:
    for token in ("spu_func_00001400","spu_a(","spu_xor","spu_ls_read128","spu_ls_write128"):
        assert token in src,token
(out/"async_fixture.h").write_text("static const unsigned char async_elf[]={"+",".join(map(str,elf))+"};\n")
print("M2c13 original WAIT_SIGNAL/EXIT leaf and bounded worker overlay ready")
