#!/usr/bin/env python3
"""M2c4 diagnostic-only worker lifetime correction and original SPU lift."""
import pathlib,sys,struct,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
p=root/"runtime/syscalls/lv2_register.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
once("    int                 running;\n    spu_ppu_fallback_fn", "    int                 running;\n    int nx_join_pending;\n    spu_ppu_fallback_fn")
once("                spu_spawn_host_thread(&t->host_thread, spu_exec_thread_proc, t);",'''                pthread_attr_t attr;
                int rc=pthread_attr_init(&attr);
                if(rc){fprintf(stderr,"[NX SPU] attr init rc=%d\\n",rc);abort();}
                rc=pthread_attr_setstacksize(&attr,spu_host_stack_bytes());
                if(!rc)rc=pthread_create(&t->host_thread,&attr,spu_exec_thread_proc,t);
                pthread_attr_destroy(&attr);
                if(rc){fprintf(stderr,"[NX SPU] create rc=%d\\n",rc);abort();}
                t->nx_join_pending=1;''')
once("            if (t->running) {\n#ifdef _WIN32\n                if (t->finish_event)",'''            if (t->nx_join_pending) {
                struct timespec deadline;
                if(clock_gettime(CLOCK_REALTIME,&deadline)!=0)abort();
                deadline.tv_sec+=10;
                pthread_mutex_lock(&t->finish_event.mu);
                while(!t->finish_event.done){
                    int rc=pthread_cond_timedwait(&t->finish_event.cv,&t->finish_event.mu,&deadline);
                    if(rc){fprintf(stderr,"[NX SPU] completion wait failed rc=%d\\n",rc);fflush(stderr);abort();}
                }
                pthread_mutex_unlock(&t->finish_event.mu);
                if(pthread_join(t->host_thread,NULL)!=0)abort();
                pthread_mutex_destroy(&t->finish_event.mu);
                pthread_cond_destroy(&t->finish_event.cv);
                t->nx_join_pending=0;
                fprintf(stderr,"[NX SPU] joined tid=0x%X\\n",t->tid);
            } else if (t->running) {
#ifdef _WIN32
                if (t->finish_event)''')
once("    t->exit_status = r.exit_status;\n    if (r.group_exit)", "    t->exit_status = r.faulted ? -1 : r.exit_status;\n    if (r.group_exit)")
once("        void* user = NULL;\n        spu_ppu_fallback_fn fb = spu_lookup_ppu_fallback",'''        fprintf(stderr,"[NX SPU] diagnostic requires lifted worker; unavailable entry or allocation failure\\n");
        fflush(stderr);abort();
        void* user = NULL;
        spu_ppu_fallback_fn fb = spu_lookup_ppu_fallback''')
p.write_text(s)
sys.path.insert(0,str(root/"tools"))
from wrap_spu_elf import wrap
# Separate LS descriptors give each worker its own input/output EAs.
# This is the earlier hardware-proven GET/add/PUT sequence, now run through
# the actual scheduler and full channel dispatcher, then mailbox/STOP 0x102.
def il(r,v): return (0x81<<23)|((v&0xffff)<<7)|r
def ch(c,r): return (0x10d<<21)|(c<<7)|r
def ri10(op,i,a,t): return (op<<24)|((i&1023)<<14)|(a<<7)|t
words=[il(9,0),ri10(0x34,32,9,5),ri10(0x34,33,9,11),
       il(3,0x100),il(4,0),il(6,16),il(7,2),il(8,0x40),
       ch(16,3),ch(17,4),ch(18,5),ch(19,6),ch(20,7),ch(21,8),
       ri10(0x34,16,9,10),ri10(0x1c,7,10,10),ri10(0x24,16,9,10),
       il(8,0x20),il(7,3),ch(18,11),ch(20,7),ch(21,8),
       ch(28,10),0x102]
code=struct.pack(">"+"I"*len(words),*words)
out=root/"nx_generated/spu";out.mkdir(parents=True,exist_ok=True)
elf=out/"scheduler_spu.elf"
elf.write_bytes(wrap(code,base=0x1000,entry=0x1000,symbols=[{"name":"main","addr":0x1000,"size":len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),"--auto-functions",str(elf),"--output",str(out)])
source=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00001000","spu_ls_read128","spu_wrch","spu_recomp_register"):
    assert token in source,token
(out/"scheduler_fixture.h").write_text("static const unsigned char scheduler_spu_code[]={"+",".join(map(str,code))+"};\n")
print("M2c4 original SPU lift and diagnostic worker lifetime correction applied.")

# Diagnostic-only serialized stderr. No claim yet that stdio was the cause.
# Patch the three active runtime TUs, including actual channel diagnostics.
import re
for rel in ("runtime/syscalls/lv2_register.c","runtime/spu/spu_lifted_thread.c","runtime/spu/spu_channels.c"):
    file=root/rel
    src=file.read_text()
    anchor="#include <stdio.h>"
    assert src.count(anchor)==1,(rel,src.count(anchor))
    src=src.replace(anchor,anchor+'\nextern int nx_scheduler_log(const char*,...) __attribute__((format(printf,1,2)));\nextern int nx_scheduler_flush(void);',1)
    src,n=re.subn(r'fprintf\s*\(\s*stderr\s*,\s*','nx_scheduler_log(',src)
    assert n>0,rel
    src=re.sub(r'fflush\s*\(\s*stderr\s*\)','nx_scheduler_flush()',src)
    file.write_text(src)
    print("M2c4b serialized stderr",rel,n)
