#!/usr/bin/env python3
"""Generate an original SPU queue worker, using the pinned lifter."""
import pathlib, struct, subprocess, sys
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
out=root/"nx_generated/spu"
out.mkdir(parents=True,exist_ok=True)
w=[]
branches=[]
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ch(op,c,r): return (op<<21)|(c<<7)|r
def wr(c,r): return ch(0x10d,c,r)
def rd(c,r): return ch(0x00d,c,r)
def ri(op,i,a,t): return (op<<24)|((i&1023)<<14)|(a<<7)|t
def lq(r,addr): return ri(0x34,addr//16,9,r)
def stq(r,addr): return ri(0x24,addr//16,9,r)
def emit(*words): w.extend(words)
def fail_if(r,nonzero):
    branches.append((len(w),r,0x42 if nonzero else 0x40))
    emit(0)
def transfer(ea,ls,size,cmd):
    emit(il(3,ls),il(6,size),il(7,2),il(8,cmd),
         wr(16,3),wr(17,4),wr(18,ea),wr(19,6),wr(20,7),wr(21,8))
def wait_tag():
    emit(il(8,4),wr(22,8),il(8,2),wr(23,8),rd(24,15),ri(0x7c,4,15,15))
    fail_if(15,False)
def publish(ea,mask):
    transfer(ea,0x400,128,0xd0)
    emit(rd(27,15),ri(0x7c,4,15,15))
    fail_if(15,False)
    # XOR only the modulo-eight batch count bits in the first quadword.
    emit(lq(16,0x400),(0x241<<21)|(mask<<14)|(16<<7)|16,stq(16,0x400))
    transfer(ea,0x400,128,0xb4)
    emit(rd(27,15))
    fail_if(15,True)
# Four EAs and two masks are loaded by the normal LV2 image deployment.
emit(il(9,0),il(4,0),lq(10,0x200),lq(11,0x210),lq(12,0x220),
     lq(13,0x230),lq(20,0x240),lq(21,0x250))
if "--contention" in sys.argv[2:]:
    # Reserve the LF line with three entries, let the real HLE push the
    # fourth entry, then attempt a stale store. Actual status must be 1.
    if "--events" in sys.argv[2:]:
        # Clear any previous LR edge, then enable only reservation loss.
        emit(il(26,0x400),wr(2,26),wr(1,26))
        emit(ch(0x00f,0,15))
        fail_if(15,True)
    transfer(10,0x400,128,0xd0)
    emit(rd(27,24),ri(0x7c,4,24,15))
    fail_if(15,False)
    if "--events" in sys.argv[2:]:
        # After the real HLE push, require a readable LR notification.
        # Poll first so a missing edge fails rather than blocking forever.
        emit(ch(0x00f,0,15))
        fail_if(15,False)
        emit(rd(0,15),(0x0c1<<21)|(26<<14)|(15<<7)|15)
        emit((0x241<<21)|(26<<14)|(15<<7)|15)
        fail_if(15,True)
        emit(wr(2,26),ch(0x00f,0,15))
        fail_if(15,True)
        emit(il(15,0),wr(1,15))
    emit(lq(16,0x400),(0x241<<21)|(20<<14)|(16<<7)|16,stq(16,0x400))
    transfer(10,0x400,128,0xb4)
    emit(rd(27,25),ri(0x7c,1,25,15))
    fail_if(15,False)
transfer(12,0x300,64,0x40)
wait_tag()
for addr in range(0x300,0x340,16):
    emit(lq(17,addr),ri(0x1c,7,17,17),stq(17,addr))
transfer(13,0x300,64,0x20)
wait_tag()
publish(10,20)
publish(11,21)
if "--events" in sys.argv[2:]:
    # Event request word includes the bound port, supplied by the fixture.
    emit(lq(22,0x260),il(14,0x5a5a),wr(28,14),wr(30,22),rd(29,15))
    fail_if(15,True)
emit(il(14,0x1234),wr(28,14),0x102)
failure=len(w)
emit(il(14,0x7bad),wr(28,14),0x102)
for idx,r,op in branches:
    w[idx]=(op<<23)|(((failure-idx)&0xffff)<<7)|r
code=struct.pack(">"+"I"*len(w),*w)
assert len(code)<4096
raw=out/"queue-peer.bin"
raw.write_bytes(code)
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),str(raw),
                       "--base","0x1000","--output",str(out)])
source=(out/"spu_recomp.c").read_text()
if "--contention" in sys.argv[2:]:
    # Instrument exactly the two unique atomic status reads. Do not change
    # the status, LS, reservations, or any guest instruction semantics.
    import re
    for reg,phase in ((24,1),(25,3)):
        pattern=rf"(ctx->gpr\[{reg}\] = spu_rdch_latch\(ctx, (?:MFC_RdAtomicStat|27)\);)"
        source,n=re.subn(pattern,rf"\1 nx_queue_conflict_gate({phase});",source)
        assert n==1,(reg,n)
    source="extern void nx_queue_conflict_gate(unsigned);\n"+source
    (out/"spu_recomp.c").write_text(source)
for token in ("spu_func_00001000","spu_ls_read128","spu_ls_write128","spu_wrch","spu_rdch","spu_xor","spu_ai","spu_recomp_register"):
    assert token in source,token
(out/"queue_peer_fixture.h").write_text("static const unsigned char queue_peer_code[]={"+",".join(map(str,code))+"};\n")
print("Queue peer: %d original SPU words; DMA, tag status, two atomic publications"%len(w))
