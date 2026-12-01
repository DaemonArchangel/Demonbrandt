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
# il r9,0; lqd r10,0x100(r9); wrch SPU_WrOutMbox,r10; stop 0x102.
words=[(0x81<<23)|9,(0x34<<24)|(16<<14)|(9<<7)|10,(0x10d<<21)|(28<<7)|10,0x102]
code=struct.pack(">IIII",*words)
out=root/"nx_generated/spu";out.mkdir(parents=True,exist_ok=True)
elf=out/"scheduler_spu.elf"
elf.write_bytes(wrap(code,base=0x1000,entry=0x1000,symbols=[{"name":"main","addr":0x1000,"size":len(code)}]))
subprocess.check_call([sys.executable,str(root/"tools/spu_lifter.py"),"--auto-functions",str(elf),"--output",str(out)])
source=(out/"spu_recomp.c").read_text()
for token in ("spu_func_00001000","spu_ls_read128","spu_wrch","spu_recomp_register"):
    assert token in source,token
(out/"scheduler_fixture.h").write_text("static const unsigned char scheduler_spu_code[]={"+",".join(map(str,code))+"};\n")
print("M2c4 original SPU lift and diagnostic worker lifetime correction applied.")
