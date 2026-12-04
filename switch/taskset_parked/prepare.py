#!/usr/bin/env python3
"""M2c16: synchronized parked registry, deterministic simultaneous entry."""
import pathlib,sys,subprocess
root=pathlib.Path(sys.argv[1]).resolve()
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()=="3b71de065cbc548e7356a7e685ded1249a70702a"
def once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b,1)
p=root/"runtime/spu/spu_workload.c"
s=p.read_text()
start=s.index("void spu_taskset_parked_add(uint32_t taskset_ea, uint32_t taskId, uint32_t wait_obj)\n{")
end=s.index("/* Event bits owed to a task",start)
s=s[:start]+"""/* Protect key/object publication together. Never hold the registry mutex
 * across a signal callback or the signal condition-variable lock. */
static pthread_mutex_t nx_parked_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t nx_parked_read(unsigned i, uint32_t* obj) {
    pthread_mutex_lock(&nx_parked_lock);
    uint64_t key=s_parked[i];
    if(obj)*obj=s_parked_obj[i];
    pthread_mutex_unlock(&nx_parked_lock);
    return key;
}
void spu_taskset_parked_add(uint32_t taskset_ea, uint32_t taskId, uint32_t wait_obj)
{
    extern void nx_async_park_barrier(uint32_t,uint32_t);
    nx_async_park_barrier(taskset_ea,taskId);
    uint64_t key=((uint64_t)taskset_ea<<32)|(uint64_t)(taskId+1);
    pthread_mutex_lock(&nx_parked_lock);
    int free_slot=-1;
    for(int i=0;i<SPU_PARKED_MAX;++i){
        if(s_parked[i]==key){pthread_mutex_unlock(&nx_parked_lock);abort();}
        if(!s_parked[i]&&free_slot<0)free_slot=i;
    }
    if(free_slot<0){pthread_mutex_unlock(&nx_parked_lock);abort();}
    __atomic_add_fetch(&g_spu_parked_lines[parked_line_slot(taskset_ea)],1,__ATOMIC_RELEASE);
    s_parked_obj[free_slot]=wait_obj;
    s_parked[free_slot]=key;
    pthread_mutex_unlock(&nx_parked_lock);
}
void spu_taskset_parked_del(uint32_t taskset_ea,uint32_t taskId)
{
    uint64_t key=((uint64_t)taskset_ea<<32)|(uint64_t)(taskId+1);
    pthread_mutex_lock(&nx_parked_lock);
    for(int i=0;i<SPU_PARKED_MAX;++i){
        if(s_parked[i]!=key)continue;
        s_parked[i]=0;s_parked_obj[i]=0;
        __atomic_sub_fetch(&g_spu_parked_lines[parked_line_slot(taskset_ea)],1,__ATOMIC_RELEASE);
        pthread_mutex_unlock(&nx_parked_lock);return;
    }
    pthread_mutex_unlock(&nx_parked_lock);abort();
}
/* Test oracle: count exact task registrations and the hashed line filter
 * while updates are excluded. No mutation of guest task state. */
int nx_parked_verify(uint32_t ts,uint32_t a,uint32_t b,unsigned mask){
    unsigned na=0,nb=0,total=0;
    pthread_mutex_lock(&nx_parked_lock);
    for(int i=0;i<SPU_PARKED_MAX;++i){
        uint64_t k=s_parked[i];
        if(!k)continue;
        ++total;
        if((uint32_t)(k>>32)!=ts)continue;
        if((uint32_t)k==a+1)++na;
        if((uint32_t)k==b+1)++nb;
    }
    int ok=na==(mask&1u?1u:0u)&&nb==(mask&2u?1u:0u)&&total==na+nb&&
        __atomic_load_n(&g_spu_parked_lines[parked_line_slot(ts)],__ATOMIC_ACQUIRE)==(long)(na+nb);
    pthread_mutex_unlock(&nx_parked_lock);
    return ok;
}

"""+s[end:]
s=once(s,"        uint64_t k = s_parked[i];\n        if (!k || (uint32_t)(k >> 32) != taskset_ea) continue;\n        if (wait_obj && s_parked_obj[i] && s_parked_obj[i] != wait_obj) continue;",
"""        uint32_t obj;
        uint64_t k=nx_parked_read(i,&obj);
        if (!k || (uint32_t)(k >> 32) != taskset_ea) continue;
        if (wait_obj && obj && obj != wait_obj) continue;""")
assert s.count("const uint64_t k = s_parked[i];")==2
s=s.replace("const uint64_t k = s_parked[i];","const uint64_t k=nx_parked_read(i,NULL);")
s=once(s,"if (!g_spu_parked_lines[(line >> 7) & 255u]) return;","if (!__atomic_load_n(&g_spu_parked_lines[(line >> 7) & 255u],__ATOMIC_ACQUIRE)) return;")
old="if (s_parked[k] && (uint32_t)(s_parked[k] >> 32) == taskset_ea) parked++;"
assert s.count(old)==2
s=s.replace(old,"{ uint64_t key=nx_parked_read(k,NULL); if(key&&(uint32_t)(key>>32)==taskset_ea) parked++; }")
p.write_text(s)
print("M2c16 synchronized parked registry prepared")
