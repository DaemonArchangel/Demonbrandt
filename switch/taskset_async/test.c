// Original asynchronous leaf, real HLE taskset syscalls and lifecycle.
#include "libs/spurs/spurs_taskset.h"
#ifdef NX_TASKSET_LIFETIME_DIAGNOSTIC
#include "libs/spurs/cellSpurs.h"
#endif
#include "runtime/spu/spu_workload.h"
#include "nx_vm.h"
#include "nx_dma_range.h"
#include "async_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef NX_TASKSET_SPU_WAKE_DIAGNOSTIC
#include <pthread.h>
#include "runtime/spu/spu_lifted_job.h"
static unsigned sender_active,sender_broadcasts,sender_errors,sender_timeouts;
static unsigned char sender_ls[SPU_LS_SIZE];
extern void spu_func_00001200(spu_context*);
#endif
enum {TS=0x00306000,ELF=0x00308000,OWNER=0x00309000,OUT=0x0030a100,TASK=3,OTHER=5};
extern void spu_func_00001000(spu_context*);
extern void spu_recomp_register(void);
extern void spu_taskset_created(uint32_t);
extern void spu_taskset_shutdown(uint32_t);
extern int spu_taskset_join(uint32_t,unsigned);
extern void spu_workload_set_dispatch_task(uint32_t,uint32_t);
extern void spu_taskset_mark_running(uint32_t,uint32_t,int);
extern void spu_taskset_signal_task(uint32_t,uint32_t);
extern unsigned nx_scheduler_log_failures(void);
static unsigned waits,done;
#ifdef NX_TASKSET_POOL_DIAGNOSTIC
#include "runtime/spu/spu_async_pool.h"
static unsigned pool_active,pool_starts,pool_reuses,pool_waits[2];
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
static unsigned ppu_broadcasts,ppu_wake_errors,ppu_wait_timeouts;
extern int nx_ppu_signal_cas(uint32_t,uint64_t,uint64_t,unsigned);
#ifdef NX_TASKSET_PPU_LIFTED_DIAGNOSTIC
static unsigned lifted_successes,lifted_rejections;
extern int nx_ppu_lifted_signal(uint32_t,uint32_t,uint64_t,unsigned,uint64_t,int);
#endif
#endif
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
static unsigned park_arrived;
extern int nx_parked_verify(uint32_t,uint32_t,uint32_t,unsigned);
#endif
enum { POOL_OTHER=67, POOL_OUT=OUT+0x80 };
int nx_async_pool_phase(void){return __atomic_load_n(&pool_active,__ATOMIC_ACQUIRE)!=0;}
void nx_async_pool_worker_started(void){if(nx_async_pool_phase())__atomic_add_fetch(&pool_starts,1,__ATOMIC_RELEASE);}
void nx_async_pool_worker_reused(void){if(nx_async_pool_phase())__atomic_add_fetch(&pool_reuses,1,__ATOMIC_RELEASE);}
extern int nx_async_pool_drain_idle(void);
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
void nx_ppu_signal_broadcast(uint32_t ea,int rc){
    if(!nx_async_pool_phase())return;
    if(rc||(ea&~127u)!=TS)__atomic_add_fetch(&ppu_wake_errors,1,__ATOMIC_RELEASE);
    else __atomic_add_fetch(&ppu_broadcasts,1,__ATOMIC_RELEASE);
}
void nx_ppu_signal_wait_timeout(void){
#ifdef NX_TASKSET_SPU_WAKE_DIAGNOSTIC
    if(__atomic_load_n(&sender_active,__ATOMIC_ACQUIRE))__atomic_add_fetch(&sender_timeouts,1,__ATOMIC_RELEASE);
#endif
    if(nx_async_pool_phase())__atomic_add_fetch(&ppu_wait_timeouts,1,__ATOMIC_RELEASE);
}
#endif
#endif
#ifdef NX_TASKSET_LIFETIME_DIAGNOSTIC
static unsigned hold_start,start_seen,release_start,reject_launch;
#endif
void nx_async_wait_enter(uint32_t ts,uint32_t id){
#ifdef NX_TASKSET_POOL_DIAGNOSTIC
    if(ts==TS&&nx_async_pool_phase()){
        if(id==TASK||id==POOL_OTHER)__atomic_add_fetch(&pool_waits[id==POOL_OTHER],1,__ATOMIC_RELEASE);
        return;
    }
#endif
    if(ts==TS&&id==TASK)__atomic_add_fetch(&waits,1,__ATOMIC_RELEASE);
}
void nx_async_worker_done(void){__atomic_add_fetch(&done,1,__ATOMIC_RELEASE);}
static int until(unsigned* p,unsigned target){
    struct timespec delay={0,1000000};
    for(unsigned i=0;i<4000;++i){
        if(__atomic_load_n(p,__ATOMIC_ACQUIRE)>=target)return 1;
        nanosleep(&delay,NULL);
    }
    return 0;
}
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
void nx_async_park_barrier(uint32_t ts,uint32_t id){
    if(ts==TS&&nx_async_pool_phase()&&(id==TASK||id==POOL_OTHER)){
        __atomic_add_fetch(&park_arrived,1,__ATOMIC_ACQ_REL);
        if(!until(&park_arrived,2))abort();
    }
}
#endif
#ifdef NX_TASKSET_LIFETIME_DIAGNOSTIC
void nx_async_before_start(uint32_t ts,uint32_t id){
    if(ts==TS&&id==TASK&&__atomic_load_n(&hold_start,__ATOMIC_ACQUIRE)){
        __atomic_store_n(&start_seen,1,__ATOMIC_RELEASE);
        if(!until(&release_start,1))abort();
    }
}
int nx_async_reject_launch(void){
    return __atomic_exchange_n(&reject_launch,0,__ATOMIC_ACQ_REL)!=0;
}
static int public_join(void){
    return cellSpursJoinTaskset((CellSpursTaskset*)(uintptr_t)TS);
}
#endif
static int check(const char* name,int ok){printf("%s=%s\n",name,ok?"PASS":"FAIL");return ok;}
static int match(uint32_t ea,unsigned char value,unsigned len){
    unsigned char b[32];if(len>sizeof b||!nx_vm_copy_from_guest(b,ea,len))return 0;
    for(unsigned i=0;i<len;++i)if(b[i]!=value)return 0;
    return 1;
}
static int marker_at(uint32_t ea){
    unsigned char b[16];
    if(!nx_vm_copy_from_guest(b,ea,16))return 0;
    for(unsigned i=0;i<16;i+=4)if(b[i]!=0||b[i+1]!=0||b[i+2]!=0x12||b[i+3]!=0x34)return 0;
    return 1;
}
static int marker(void){return marker_at(OUT);}
static int bit(unsigned off,unsigned id){return spurs_bitset_test(TS+off,id);}
#ifdef NX_TASKSET_POOL_DIAGNOSTIC
static int idle_wait(unsigned expected){
    struct timespec delay={0,1000000};
    for(unsigned i=0;i<4000;++i){
        if(spu_async_pool_idle()==(int)expected)return 1;
        nanosleep(&delay,NULL);
    }
    return 0;
}
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
static unsigned broadcasts(void){return __atomic_load_n(&ppu_broadcasts,__ATOMIC_ACQUIRE);}
static int ppu_wake(unsigned id,unsigned width){
    const unsigned bits=width*8;
    uint32_t ea=TS+CSTS_SIGNALLED+(id/bits)*width;
    uint64_t mask=UINT64_C(1)<<(bits-1-id%bits);
    unsigned before=broadcasts();
    // The target word starts clear. Deliberately mismatched expected value
    // must neither change guest state nor notify. Real CAS then publishes it.
    int failed=!nx_ppu_signal_cas(ea,mask,mask,width)&&!bit(CSTS_SIGNALLED,id)&&broadcasts()==before;
#ifdef NX_TASKSET_PPU_LIFTED_DIAGNOSTIC
    // Load-reserve a different mapped word in the same signal bitset.
    // The generated conditional store must reject this address mismatch,
    // reset its reservation, and report CR0.EQ=0 without notifying.
    uint32_t wrong=TS+CSTS_SIGNALLED+(ea==TS+CSTS_SIGNALLED?8:0);
    int rejected=nx_ppu_lifted_signal(ea,wrong,mask,width,0,0)&&
        !bit(CSTS_SIGNALLED,id)&&broadcasts()==before;
    if(rejected)++lifted_rejections;
    if(!check("LIFTED_PPU_WRONG_RESERVATION",rejected))return 0;
    int success=nx_ppu_lifted_signal(ea,ea,mask,width,0,1)&&broadcasts()==before+1;
    if(success)++lifted_successes;
    if(!check(width==4?"LIFTED_PPU_32":"LIFTED_PPU_64",success))return 0;
#else
    int success=nx_ppu_signal_cas(ea,0,mask,width)&&broadcasts()==before+1;
#endif
    return check(width==4?"PPU_WAKE_32":"PPU_WAKE_64",failed&&success);
}
#endif
static int pool_test(size_t n){
    if(!check("POOL_MAPPED",nx_dma_range_rw(POOL_OUT-16,48)))return 0;
    if(!check("POOL_INITIAL_EMPTY",spu_async_pool_idle()==0&&
        spu_taskset_join(TS,0)==0&&__atomic_load_n(&done,__ATOMIC_ACQUIRE)==4))return 0;
    __atomic_store_n(&pool_active,1,__ATOMIC_RELEASE);
    unsigned rounds=0;
    int ok=1;
    for(unsigned round=0;round<4;++round){
        // Both previous jobs are fully accounted and idle before reuse.
        spu_taskset_shutdown(TS);
        memset(vm_base+TS,0,0x2000);
        spurs_taskset_init(TS,OWNER,0,0,CSTS_STRUCT_END,0,0);
        spu_taskset_created(TS);
        const unsigned ids[2]={TASK,POOL_OTHER};
        const uint32_t dst[2]={OUT,POOL_OUT};
        const uint32_t pattern[4]={0xffffffff,0xffffffff,0xffffffff,0xffffffff};
        unsigned char buf[48];memset(buf,0xa5,sizeof buf);
        for(unsigned j=0;j<2;++j){
            const uint32_t args[4]={dst[j],0,0,0};
            if(!nx_vm_copy_to_guest(dst[j]-16,buf,sizeof buf))abort();
            spurs_taskset_add_task(TS,ids[j],ELF,0,args,pattern);
            spu_taskset_mark_running(TS,ids[j],1);
            __atomic_store_n(&pool_waits[j],0,__ATOMIC_RELEASE);
        }
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
        __atomic_store_n(&park_arrived,0,__ATOMIC_RELEASE);
#endif
        // Stagger entry to avoid conflating the independent parked-table
        // insertion race with worker reuse. Both then remain concurrently
        // alive and blocked in the actual condition-variable path.
        for(unsigned j=0;j<2;++j){
            spu_workload_set_dispatch_task(TS,ids[j]);
            if(!spu_workload_dispatch_async(vm_base+ELF,(uint32_t)n,0))abort();
#ifndef NX_TASKSET_PARKED_DIAGNOSTIC
            if(!until(&pool_waits[j],1))abort();
#endif
        }
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
        if(!until(&pool_waits[0],1)||!until(&pool_waits[1],1))abort();
#endif
        int pass=check("POOL_TWO_PARKED",spu_taskset_join(TS,0)==2&&
            spu_async_pool_idle()==0&&match(OUT,0xa5,16)&&match(POOL_OUT,0xa5,16));
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
        pass &= check("PARKED_BOTH_REGISTERED",nx_parked_verify(TS,TASK,POOL_OTHER,3)&&
            __atomic_load_n(&park_arrived,__ATOMIC_ACQUIRE)==2);
#endif
        // Alternate release order, leaving the other worker parked.
        unsigned first=round%2,second=1-first;
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
        // Commit and clear an unrelated bit on the same cache line. Neither
        // parked task has that bit; the real selective wake path must ignore it.
        unsigned before=broadcasts();
        uint32_t unrelated=TS+CSTS_SIGNALLED+4;
        int irrelevant=nx_ppu_signal_cas(unrelated,0,0x80000000u,4)&&
            bit(CSTS_SIGNALLED,32)&&broadcasts()==before&&
            nx_ppu_signal_cas(unrelated,0x80000000u,0,4)&&
            !bit(CSTS_SIGNALLED,32)&&broadcasts()==before;
        pass &= check("PPU_WAKE_UNRELATED_IGNORED",irrelevant);
        if(!ppu_wake(ids[first],4))abort();
#else
        spu_taskset_signal_task(TS,ids[first]);
#endif
        if(!idle_wait(1))abort();
        pass &= check("POOL_INDEPENDENT_WAKE",spu_taskset_join(TS,0)==1&&
            marker_at(dst[first])&&match(dst[second],0xa5,16)&&
            !bit(CSTS_ENABLED,ids[first])&&bit(CSTS_ENABLED,ids[second])&&
            !bit(CSTS_SIGNALLED,ids[first]));
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
        pass &= check("PARKED_SINGLE_REMAINS",nx_parked_verify(TS,TASK,POOL_OTHER,1u<<second));
#endif
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
        if(!ppu_wake(ids[second],8))abort();
#else
        spu_taskset_signal_task(TS,ids[second]);
#endif
        if(!idle_wait(2))abort();
        pass &= check("POOL_ROUND_JOIN",spu_taskset_join(TS,0)==0&&
            public_join()==0&&__atomic_load_n(&done,__ATOMIC_ACQUIRE)==4);
        for(unsigned j=0;j<2;++j){
            pass &= marker_at(dst[j])&&match(dst[j]-16,0xa5,16)&&match(dst[j]+16,0xa5,16)&&
                !bit(CSTS_ENABLED,ids[j])&&!bit(CSTS_READY,ids[j])&&
                !bit(CSTS_PENDING_READY,ids[j])&&!bit(CSTS_SIGNALLED,ids[j]);
        }
#ifdef NX_TASKSET_PARKED_DIAGNOSTIC
        pass &= check("PARKED_REGISTRY_EMPTY",nx_parked_verify(TS,TASK,POOL_OTHER,0));
#endif
        pass &= check("POOL_RESULT_STATE",pass);
        printf("POOL_ROUND=%u starts=%u reuses=%u idle=%d %s\n",round,
            __atomic_load_n(&pool_starts,__ATOMIC_ACQUIRE),
            __atomic_load_n(&pool_reuses,__ATOMIC_ACQUIRE),spu_async_pool_idle(),pass?"PASS":"FAIL");
        if(pass)++rounds;else {ok=0;break;}
    }
    // Single producer; all jobs joined and workers idle. Do not free guest
    // memory before both detached workers finish their pool teardown.
    if(spu_taskset_join(TS,0)!=0)abort();
    unsigned starts=__atomic_load_n(&pool_starts,__ATOMIC_ACQUIRE);
    unsigned reuses=__atomic_load_n(&pool_reuses,__ATOMIC_ACQUIRE);
    ok &= check("POOL_REUSE_COUNTS",starts==2&&reuses==6);
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
    unsigned wakes=broadcasts(),timeouts=__atomic_load_n(&ppu_wait_timeouts,__ATOMIC_ACQUIRE);
    unsigned wake_errors=__atomic_load_n(&ppu_wake_errors,__ATOMIC_ACQUIRE);
    ok &= check("PPU_WAKE_COUNTS",wakes==8&&timeouts==0&&wake_errors==0);
    printf("PPU_WAKE_BROADCASTS=%u WAIT_TIMEOUTS=%u WAKE_ERRORS=%u\n",wakes,timeouts,wake_errors);
#ifdef NX_TASKSET_PPU_LIFTED_DIAGNOSTIC
    ok &= check("LIFTED_PPU_COUNTS",lifted_successes==8&&lifted_rejections==8);
    printf("LIFTED_PPU_COMMITS=%u WRONG_RESERVATIONS=%u\n",lifted_successes,lifted_rejections);
#endif
#endif
    int drained=nx_async_pool_drain_idle();
    if(!until(&done,4+starts))abort();
    ok &= check("POOL_DRAIN",drained==2&&spu_async_pool_idle()==0&&
        __atomic_load_n(&done,__ATOMIC_ACQUIRE)==6&&public_join()==0);
    __atomic_store_n(&pool_active,0,__ATOMIC_RELEASE);
    spu_taskset_shutdown(TS);
    printf("POOL_ROUNDS=%u/4 JOBS=%u NEW_WORKERS=%u REUSES=%u DRAINED=%d\n",
        rounds,rounds*2,starts,reuses,drained);
    return ok&&rounds==4;
}
#endif
#ifdef NX_TASKSET_SPU_WAKE_DIAGNOSTIC
void nx_spu_signal_broadcast(uint32_t line,int rc){
    if(!__atomic_load_n(&sender_active,__ATOMIC_ACQUIRE))return;
    if(line!=TS||rc)__atomic_add_fetch(&sender_errors,1,__ATOMIC_RELEASE);
    else __atomic_add_fetch(&sender_broadcasts,1,__ATOMIC_RELEASE);
}
static void* sender_run(void* opaque){
    (void)opaque;
    // Actual lifted instructions with a separate SPU context and LS.
    spu_run_lifted_job(spu_func_00001200,sender_ls,TS);
    return NULL;
}
static int sender_commit(unsigned id){
    memset(sender_ls,0,sizeof sender_ls);
    sender_ls[0x200+id/8]=(unsigned char)(0x80u>>(id%8));
    memset(sender_ls+0x300,0xa5,16);
    pthread_t th;pthread_attr_t attr;
    if(pthread_attr_init(&attr))return 0;
    int rc=pthread_attr_setstacksize(&attr,2*1024*1024);
    if(!rc)rc=pthread_create(&th,&attr,sender_run,NULL);
    pthread_attr_destroy(&attr);
    if(rc)return 0;
    if(pthread_join(th,NULL))abort();
    for(unsigned i=0;i<16;i+=4)
        if(sender_ls[0x300+i]||sender_ls[0x301+i]||
            sender_ls[0x302+i]!=0x12||sender_ls[0x303+i]!=0x34)return 0;
    return 1;
}
static int sender_test(size_t n){
    if(!check("SPU_WAKE_INITIAL",spu_taskset_join(TS,0)==0&&
        __atomic_load_n(&done,__ATOMIC_ACQUIRE)==6&&nx_parked_verify(TS,TASK,POOL_OTHER,0)))return 0;
    __atomic_store_n(&sender_active,1,__ATOMIC_RELEASE);
    unsigned completed=0;
    int ok=1;
    for(unsigned i=0;i<4;++i){
        spu_taskset_shutdown(TS);
        memset(vm_base+TS,0,0x2000);
        spurs_taskset_init(TS,OWNER,0,0,CSTS_STRUCT_END,0,0);
        spu_taskset_created(TS);
        const uint32_t args[4]={OUT,0,0,0},pattern[4]={0xffffffff,0xffffffff,0xffffffff,0xffffffff};
        spurs_taskset_add_task(TS,TASK,ELF,0,args,pattern);
        unsigned char buf[48];memset(buf,0xa5,sizeof buf);
        if(!nx_vm_copy_to_guest(OUT-16,buf,sizeof buf))abort();
        __atomic_store_n(&waits,0,__ATOMIC_RELEASE);
        spu_taskset_mark_running(TS,TASK,1);
        spu_workload_set_dispatch_task(TS,TASK);
        if(!spu_workload_dispatch_async(vm_base+ELF,(uint32_t)n,0))abort();
        if(!until(&waits,1))abort();
        int pass=check("SPU_WAKE_PARKED",spu_taskset_join(TS,0)==1&&
            nx_parked_verify(TS,TASK,POOL_OTHER,1)&&match(OUT,0xa5,16));
        unsigned char before[128],after[128];
        if(!nx_vm_copy_from_guest(before,TS,128))abort();
        unsigned broadcasts_before=__atomic_load_n(&sender_broadcasts,__ATOMIC_ACQUIRE);
        // Commit an unrelated signal bit using the real MFC engine.
        if(!sender_commit(32))abort();
        before[CSTS_SIGNALLED+4]^=0x80;
        pass &= check("SPU_WAKE_UNRELATED",nx_vm_copy_from_guest(after,TS,128)&&
            !memcmp(before,after,128)&&match(OUT,0xa5,16)&&
            __atomic_load_n(&sender_broadcasts,__ATOMIC_ACQUIRE)==broadcasts_before);
        // Same sender leaf now sets the actual receiver's signal bit.
        if(!sender_commit(TASK))abort();
        if(!until(&done,7+i))abort();
        pass &= check("SPU_WAKE_TARGET",__atomic_load_n(&sender_broadcasts,__ATOMIC_ACQUIRE)==broadcasts_before+1&&
            marker()&&match(OUT-16,0xa5,16)&&match(OUT+16,0xa5,16)&&
            bit(CSTS_SIGNALLED,32)&&!bit(CSTS_SIGNALLED,TASK)&&
            !bit(CSTS_ENABLED,TASK)&&!bit(CSTS_READY,TASK)&&!bit(CSTS_PENDING_READY,TASK)&&
            spu_taskset_join(TS,0)==0&&nx_parked_verify(TS,TASK,POOL_OTHER,0));
        printf("SPU_WAKE_ROUND=%u %s\n",i,pass?"PASS":"FAIL");
        if(!pass){ok=0;break;}
        ++completed;
    }
    spu_taskset_shutdown(TS);
    __atomic_store_n(&sender_active,0,__ATOMIC_RELEASE);
    unsigned wakes=__atomic_load_n(&sender_broadcasts,__ATOMIC_ACQUIRE);
    unsigned errors=__atomic_load_n(&sender_errors,__ATOMIC_ACQUIRE);
    unsigned timeouts=__atomic_load_n(&sender_timeouts,__ATOMIC_ACQUIRE);
    ok &= check("SPU_WAKE_COUNTS",completed==4&&wakes==4&&errors==0&&timeouts==0);
    printf("SPU_WAKE_ROUNDS=%u/4 MFC_COMMITS=%u BROADCASTS=%u WAIT_TIMEOUTS=%u WAKE_ERRORS=%u\n",
        completed,completed*2,wakes,timeouts,errors);
    return ok;
}
#endif
int nx_async_taskset_test(void){
    if(!check("ASYNC_MAPPED",nx_dma_range_rw(TS,0x2000)&&nx_dma_range_rw(ELF,0x1000)&&
        nx_dma_range_rw(OWNER,0x1000)&&nx_dma_range_rw(OUT-16,48)&&sizeof async_elf<=0x1000))return 0;
    // Disable optional title-specific approximations; no fabricated signals.
    unsetenv("LBP_WS_DRAIN");unsetenv("LBP_PERSIST_LS");unsetenv("LBP_SPU_SERIAL");
    unsetenv("LBP_NO_TASKSET");unsetenv("SPURS_ROUND_NOTIFY");unsetenv("SPURS_EF_SPU_REPLY");
    if(!nx_vm_copy_to_guest(ELF,async_elf,sizeof async_elf))return 0;
    size_t n=spu_elf_image_size(vm_base+ELF,sizeof async_elf);
    if(!check("ASYNC_ELF",n>0&&n<=sizeof async_elf))return 0;
    spu_recomp_register();
    uint64_t fp=spu_workload_fingerprint(vm_base+ELF,n);
    spu_workload_register(fp,spu_func_00001000,"nx_async_task");
    if(!check("ASYNC_FINGERPRINT",spu_workload_find(fp)==spu_func_00001000))return 0;
    unsigned successes=0;
    for(unsigned mode=0;mode<3;++mode){
        // Same guest address reused only after the previous worker has
        // finished the job and pool teardown.
        spu_taskset_shutdown(TS);
        memset(vm_base+TS,0,0x2000);
        spurs_taskset_init(TS,OWNER,0,0,CSTS_STRUCT_END,0,0);
        spu_taskset_created(TS);
        const uint32_t args[4]={OUT,0,0,0},pattern[4]={0xffffffff,0xffffffff,0xffffffff,0xffffffff};
        spurs_taskset_add_task(TS,TASK,ELF,0,args,pattern);
        unsigned char buf[48];memset(buf,0xa5,sizeof buf);
        if(!nx_vm_copy_to_guest(OUT-16,buf,sizeof buf))return 0;
        __atomic_store_n(&waits,0,__ATOMIC_RELEASE);
        unsigned target=mode+1;
        if(mode==0)spu_taskset_signal_task(TS,TASK); // signal-before-wait
        spu_taskset_mark_running(TS,TASK,1);
        spu_workload_set_dispatch_task(TS,TASK);
        if(!check("ASYNC_DISPATCH",spu_workload_dispatch_async(vm_base+ELF,(uint32_t)n,0)))return 0;
        int ok=1;
        if(mode!=0){
            // The callback executes under the runtime's real signal mutex.
            // The actual signal sender acquires that same mutex.
            if(!until(&waits,1))abort();
            if(mode==1){
                unsigned prior=__atomic_load_n(&waits,__ATOMIC_ACQUIRE);
                spu_taskset_signal_task(TS,OTHER);
                if(!until(&waits,prior+1))abort();
                ok=check("ASYNC_OTHER_SIGNAL_IGNORED",match(OUT,0xa5,16)&&
                    __atomic_load_n(&done,__ATOMIC_ACQUIRE)<target&&bit(CSTS_SIGNALLED,OTHER));
                spu_taskset_signal_task(TS,TASK);
            }else{
                ok=check("ASYNC_PARKED_BEFORE_SHUTDOWN",match(OUT,0xa5,16)&&
                    __atomic_load_n(&done,__ATOMIC_ACQUIRE)<target);
                spu_taskset_shutdown(TS);
            }
        }
        // No VM cleanup or fixture reuse until worker has completed.
        if(!until(&done,target)){puts("ASYNC_WORKER_TIMEOUT");fflush(stdout);abort();}
        ok &= check("ASYNC_JOIN",spu_taskset_join(TS,1000)==0);
        ok &= check("ASYNC_SENTINELS",match(OUT-16,0xa5,16)&&match(OUT+16,0xa5,16));
        if(mode!=2){
            ok &= check("ASYNC_LEAF_RESULT",marker()&&!bit(CSTS_SIGNALLED,TASK)&&
                !bit(CSTS_ENABLED,TASK)&&!bit(CSTS_READY,TASK)&&!bit(CSTS_PENDING_READY,TASK));
            if(mode==0)ok &= check("ASYNC_LATCHED",__atomic_load_n(&waits,__ATOMIC_ACQUIRE)==0);
        }else{
            ok &= check("ASYNC_CANCELLED",match(OUT,0xa5,16));
        }
        printf("ASYNC_ROUND mode=%u waits=%u completed=%u %s\n",mode,
            __atomic_load_n(&waits,__ATOMIC_ACQUIRE),__atomic_load_n(&done,__ATOMIC_ACQUIRE),ok?"PASS":"FAIL");
        if(!ok)return 0;
        ++successes;
    }
#ifdef NX_TASKSET_LIFETIME_DIAGNOSTIC
    // Force the window between an accepted submit and job_begin. An
    // early latched signal would let the leaf write output if stale
    // generation cancellation were accidentally bypassed.
    spu_taskset_shutdown(TS);
    memset(vm_base+TS,0,0x2000);
    spurs_taskset_init(TS,OWNER,0,0,CSTS_STRUCT_END,0,0);
    spu_taskset_created(TS);
    const uint32_t args[4]={OUT,0,0,0},pattern[4]={0xffffffff,0xffffffff,0xffffffff,0xffffffff};
    spurs_taskset_add_task(TS,TASK,ELF,0,args,pattern);
    unsigned char buf[48];memset(buf,0xa5,sizeof buf);
    if(!nx_vm_copy_to_guest(OUT-16,buf,sizeof buf))return 0;
    __atomic_store_n(&waits,0,__ATOMIC_RELEASE);
    __atomic_store_n(&hold_start,1,__ATOMIC_RELEASE);
    spu_taskset_signal_task(TS,TASK);
    spu_taskset_mark_running(TS,TASK,1);
    spu_workload_set_dispatch_task(TS,TASK);
    if(!spu_workload_dispatch_async(vm_base+ELF,(uint32_t)n,0))return check("LIFETIME_SUBMIT",0);
    if(!until(&start_seen,1))abort();
    int ok=check("LIFETIME_QUEUED_VISIBLE",spu_taskset_join(TS,0)==1&&
        __atomic_load_n(&done,__ATOMIC_ACQUIRE)==3&&match(OUT,0xa5,16));
    ok &= check("LIFETIME_PUBLIC_JOIN_BUSY",(uint32_t)public_join()==(uint32_t)CELL_SPURS_TASK_ERROR_BUSY);
    spu_taskset_shutdown(TS);
    ok &= check("LIFETIME_SHUTDOWN_STILL_PENDING",spu_taskset_join(TS,0)==1);
    __atomic_store_n(&release_start,1,__ATOMIC_RELEASE);
    if(!until(&done,4))abort();
    ok &= check("LIFETIME_STALE_NEVER_RAN",match(OUT,0xa5,16)&&
        __atomic_load_n(&waits,__ATOMIC_ACQUIRE)==0&&spu_taskset_join(TS,0)==0);
    ok &= check("LIFETIME_PUBLIC_JOIN_EMPTY",public_join()==0);
    ok &= check("LIFETIME_SENTINELS",match(OUT-16,0xa5,16)&&match(OUT+16,0xa5,16));
    __atomic_store_n(&hold_start,0,__ATOMIC_RELEASE);
    // Inject a failure at actual pool entry; test caller rollback, not
    // real allocator exhaustion. Do not touch guest memory until joined.
    spu_taskset_shutdown(TS);
    memset(vm_base+TS,0,0x2000);
    spurs_taskset_init(TS,OWNER,0,0,CSTS_STRUCT_END,0,0);
    spu_taskset_created(TS);
    spurs_taskset_add_task(TS,TASK,ELF,0,args,pattern);
    spu_workload_set_dispatch_task(TS,TASK);
    __atomic_store_n(&reject_launch,1,__ATOMIC_RELEASE);
    int accepted=spu_workload_dispatch_async(vm_base+ELF,(uint32_t)n,0);
    if(accepted)abort();
    ok &= check("LIFETIME_LAUNCH_ROLLBACK",spu_taskset_join(TS,0)==0&&
        public_join()==0&&__atomic_load_n(&done,__ATOMIC_ACQUIRE)==4&&
        !__atomic_load_n(&reject_launch,__ATOMIC_ACQUIRE)&&match(OUT,0xa5,16));
    spu_taskset_shutdown(TS);
    if(!ok)return 0;
    printf("LIFETIME_QUEUED_CANCELS=1 LAUNCH_ROLLBACKS=1 WORKERS=4\n");
#endif
#ifdef NX_TASKSET_POOL_DIAGNOSTIC
    setenv("SPU_ASYNC_POOL","1",1);
#ifdef NX_TASKSET_PPU_WAKE_DIAGNOSTIC
    unsetenv("PPU_RESV_OFF");
    if(setenv("SPU_PPU_SIGNAL_WAKE","1",1))return 0;
#endif
    if(!pool_test(n))return 0;
#ifdef NX_TASKSET_SPU_WAKE_DIAGNOSTIC
    if(!sender_test(n))return 0;
#endif
#endif
    unsigned errors=nx_scheduler_log_failures();
    printf("ASYNC_ROUNDS=%u/3 WORKERS=%u LOG_ERRORS=%u\n",successes,
           __atomic_load_n(&done,__ATOMIC_ACQUIRE),errors);
    return successes==3&&errors==0;
}
