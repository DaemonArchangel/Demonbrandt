// Asset-free PM/context gate, synchronous lifted leaf ABI on a joined host thread.
#include "libs/spurs/spurs_taskset.h"
#include "runtime/spu/spu_lifted_job.h"
#include "runtime/spu/spu_workload.h"
#include "nx_dma_range.h"
#include "nx_vm.h"
#include "taskset_fixture.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { TS=0x00306000, ELF=0x00308000, OWNER=0x00309000 };
static const unsigned ids[]={0,31,32,63,64,95,96,127};
static unsigned char ls[SPU_LS_SIZE];
extern void spu_func_00001000(spu_context*);
extern void spu_recomp_register(void);
static int check(const char* n,int ok){printf("%s=%s\n",n,ok?"PASS":"FAIL");return ok;}
static uint32_t be32(const unsigned char* p){
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static uint64_t be64(const unsigned char* p){return ((uint64_t)be32(p)<<32)|be32(p+4);}
static int words(const unsigned char* p,const uint32_t* v,unsigned n){
    for(unsigned i=0;i<n;++i)if(be32(p+4*i)!=v[i])return 0;
    return 1;
}
static void bit(unsigned char* p,unsigned id,int on){
    unsigned char m=(unsigned char)(0x80u>>(id%8));
    if(on)p[id/8]|=m;else p[id/8]&=(unsigned char)~m;
}
static void arg_for(unsigned id,uint32_t v[4]){
    v[0]=0x11220000u|id;v[1]=0x87654321u-id;
    v[2]=0x80000000u|id;v[3]=0xffffffffu-id;
}
static void pattern_for(unsigned i,uint32_t p[4]){
    memset(p,0,16);
    // Include absent, upper-half-only and lower-half-only patterns.
    if(i)p[(i-1)%4]=0x80000001u^(i<<8);
}
struct job {spu_lifted_entry_fn fn;int rc;};
static void* run(void* opaque){
    struct job* j=opaque;
    j->rc=spu_run_lifted_job_abi(j->fn,ls,0,0,1,NULL,NULL);
    return NULL;
}
static int run_leaf(spu_lifted_entry_fn fn){
    pthread_t th;pthread_attr_t attr;
    struct job j={fn,-1};
    if(pthread_attr_init(&attr))return 0;
    int rc=pthread_attr_setstacksize(&attr,2*1024*1024);
    if(!rc)rc=pthread_create(&th,&attr,run,&j);
    pthread_attr_destroy(&attr);
    if(rc){printf("TASK_THREAD_CREATE rc=%d\n",rc);return 0;}
    if(pthread_join(th,NULL))abort();
    // The upstream wrapper returns zero even on a halt; the guest-written
    // marker and full result bytes below are the acceptance oracle.
    return j.rc==0;
}
int nx_taskset_test(void){
    if(!check("TASKSET_MAPPED",nx_dma_range_rw(TS,0x2000)&&nx_dma_range_rw(ELF,0x1000)&&
            nx_dma_range_rw(OWNER,0x1000)&&sizeof taskset_elf<=0x1000))return 0;
    memset(vm_base+TS,0,0x2000);
    if(!nx_vm_copy_to_guest(ELF,taskset_elf,sizeof taskset_elf))return 0;
    const uint8_t* image=vm_base+ELF;
    size_t n=spu_elf_image_size(image,sizeof taskset_elf);
    if(!check("TASK_ELF_EXTENT",n>0&&n<=sizeof taskset_elf))return 0;
    spu_recomp_register();
    uint64_t fp=spu_workload_fingerprint(image,n);
    spu_workload_register(fp,spu_func_00001000,"nx_taskset_probe");
    spu_lifted_entry_fn fn=spu_workload_find(fp);
    if(!check("TASK_FINGERPRINT",fn==spu_func_00001000))return 0;
    const uint64_t args=0x1020304050607080ULL;
    spurs_taskset_init(TS,OWNER,args,7,CSTS_STRUCT_END,3,5);
    spurs_taskset_set_exit_handler(TS,0x0000000012345678ULL);
    unsigned char zero[96]={0},ready[16]={0},running[16]={0},enabled[16]={0};
    int ok=memcmp(vm_base+TS,zero,sizeof zero)==0&&
       be64(vm_base+TS+CSTS_SPURS)==OWNER&&be64(vm_base+TS+CSTS_ARGS)==args&&
       be32(vm_base+TS+CSTS_WID)==7&&be64(vm_base+TS+CSTS_X78)==0x12345678ULL&&
       be32(vm_base+TS+CSTS_SIZE_FIELD)==CSTS_STRUCT_END&&
       be32(vm_base+TS+CSTS_EVENT_FLAG_ID1)==3&&be32(vm_base+TS+CSTS_EVENT_FLAG_ID2)==5;
    if(!check("TASKSET_INIT_BE",ok))return 0;
    for(unsigned i=0;i<8;++i){
        unsigned id=ids[i];uint32_t a[4],p[4];arg_for(id,a);pattern_for(i,p);
        spurs_taskset_add_task(TS,id,ELF|1,0x0030a000ULL+i*128,a,p);
        bit(ready,id,1);bit(enabled,id,1);
        uint32_t ti=spurs_taskset_taskinfo_ea(TS,id);
        if(ti!=TS+0x80+48*id||!words(vm_base+ti+TI_ARGS,a,4)||
           be64(vm_base+ti+TI_ELF)!=(ELF|1)||be64(vm_base+ti+TI_CONTEXT)!=0x0030a000ULL+i*128||
           !words(vm_base+ti+TI_LS_PATTERN,p,4))return check("TASKINFO_BE",0);
    }
    if(!check("TASKINFO_BE",memcmp(vm_base+TS+CSTS_READY,ready,16)==0&&
          memcmp(vm_base+TS+CSTS_ENABLED,enabled,16)==0))return 0;
    // Exercise selection when a ready bit is present on a running task.
    spurs_bitset_set(TS+CSTS_RUNNING,31);
    ok=spurs_pm_select_task(TS,0)==32;
    spurs_bitset_clear(TS+CSTS_RUNNING,31);
    if(!check("TASK_SELECT_SKIP_RUNNING",ok&&spurs_pm_select_task(TS,0)==31))return 0;
    vm_write32(TS+0x70,0x0102037e);
    unsigned last=126,completed=0;
    for(unsigned j=0;j<8;++j){
        unsigned i=(j+7)%8,id=ids[i];
        if(spurs_pm_select_task(TS,last)!=(int)id)return check("TASK_SELECT_ORDER",0);
        spurs_pm_mark_running(TS,id);
        bit(ready,id,0);bit(running,id,1);
        if(memcmp(vm_base+TS+CSTS_READY,ready,16)||memcmp(vm_base+TS+CSTS_RUNNING,running,16)||
           memcmp(vm_base+TS+CSTS_ENABLED,enabled,16)||
           be32(vm_base+TS+0x70)!=(0x01020300u|id))return check("TASK_STATE_TRANSITION",0);
        memset(ls,0,sizeof ls);
        uint32_t entry=0;
        if(!spu_elf_load_to_ls(image,n,ls,&entry)||entry!=0x1000)return check("TASK_ELF_LOAD",0);
        uint64_t selected=spurs_pm_build_context(ls,TS,id,2,6);
        uint32_t a[4],p[4];arg_for(id,a);pattern_for(i,p);
        if(i==0)for(unsigned k=0;k<4;++k)p[k]=0xffffffffu;
        uint32_t ti=spurs_taskset_taskinfo_ea(TS,id);
        ok=selected==(ELF|1)&&!memcmp(ls+STC_BASE,vm_base+TS,128)&&
            !memcmp(ls+STC_TEMP_TASKINFO,vm_base+ti,32)&&
            words(ls+STC_TEMP_TASKINFO+TI_LS_PATTERN,p,4)&&
            be64(ls+STC_TASKSET_PTR)==TS&&be32(ls+STC_KERNEL_MGMT_ADDR)==0x100&&
            be32(ls+STC_SYSCALL_ADDR)==0xa70&&be32(ls+STC_SPU_NUM)==2&&
            be32(ls+STC_DMA_TAG_ID)==6&&be32(ls+STC_TASK_ID)==id&&
            be32(ls+STC_TASKSET_MGMT_ADDR)==STC_BASE&&be64(ls+0x1c0)==OWNER&&
            ls[0x1e4]=='T'&&ls[0x1e5]=='K';
        if(!check("TASK_CONTEXT_BE",ok))return 0;
        const uint32_t r4[4]={0x10203040,0x50607080,0,OWNER};
        unsigned char expect[16];memcpy(expect,ls+0x27d0,16);
        memset(ls+0x2f0,0xa5,16);memset(ls+0x350,0xa5,16);
        memset(ls+0x300,0x5a,80);
        ok=run_leaf(fn)&&words(ls+0x300,a,4)&&words(ls+0x310,r4,4)&&
            !memcmp(ls+0x320,expect,16)&&words(ls+0x330,p,4)&&be32(ls+0x340)==0x1234;
        for(unsigned k=0;k<16;++k)ok=ok&&ls[0x2f0+k]==0xa5&&ls[0x350+k]==0xa5;
        printf("TASK_LEAF id=%u r3=%08x r4=%08x pattern=%08x/%08x/%08x/%08x %s\n",
            id,be32(ls+0x300),be32(ls+0x310),p[0],p[1],p[2],p[3],ok?"PASS":"FAIL");
        if(!ok)return 0;
        ++completed;last=id;
    }
    ok=spurs_pm_select_task(TS,last)==-1;
    if(!check("TASK_SELECT_EXHAUSTED",ok))return 0;
    printf("TASKSET_ROUNDS=%u/8 CONTEXTS=%u LIFTED_LEAVES=%u\n",completed,completed,completed);
    return completed==8;
}
