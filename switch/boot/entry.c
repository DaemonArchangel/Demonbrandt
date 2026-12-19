#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "boot_fixture.h"
u32 __nx_applet_type=AppletType_Application;
size_t __nx_heap_size=0;
extern int nx_synthetic_boot_main(int argc,char** argv);
extern int nx_synthetic_cleanup(void);
#ifdef NX_BULK_DIAGNOSTIC
extern int nx_ppu_bounds_test(void);
extern int nx_compute_reuse_test(void);
static void bulk_begin(const char* phase,int rc){
    printf("BULK_PHASE %s %s\n",phase,rc==0?"BEGIN":"SKIP");
}
static void bulk_end(const char* phase,int rc,int ok){
    if(rc==0)printf("BULK_PHASE %s %s\n",phase,ok?"PASS":"FAIL");
}
#else
#define bulk_begin(phase,rc) ((void)0)
#define bulk_end(phase,rc,ok) ((void)0)
#endif
#ifdef NX_COMPUTE_DIAGNOSTIC
extern int nx_compute_test(void);
#ifdef NX_COMPUTE_SCALE_DIAGNOSTIC
extern int nx_compute_scale_test(void);
#ifdef NX_COMPUTE_MIXED_DIAGNOSTIC
extern int nx_compute_mixed_test(void);
#endif
#endif
#endif
#ifdef NX_TASKSET_ASYNC_DIAGNOSTIC
extern int nx_async_taskset_test(void);
#endif
#ifdef NX_TASKSET_DIAGNOSTIC
extern int nx_taskset_test(void);
#endif
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
extern int nx_event_log_integrity(void);
#endif
#ifdef NX_QUEUE_PEER_DIAGNOSTIC
extern int nx_queue_peer_test(void);
#endif
#ifdef NX_SPURS_QUEUES_DIAGNOSTIC
extern int nx_spurs_queues_test(void);
#endif
#ifdef NX_CHECKED_HLE_DIAGNOSTIC
extern int nx_checked_hle_test(void);
#endif
#ifdef NX_SCHEDULER_DIAGNOSTIC
extern int nx_scheduler_test(void);
#endif
int main(void)
{
    const char* path="sdmc:/switch/demonbrandt-m2c3.elf";
    // Separate streams because the upstream loader changes stdout buffering.
    if(!freopen("sdmc:/switch/demonbrandt-boot.log","w",stdout))return 1;
    setvbuf(stdout,NULL,_IONBF,0);
    if(!freopen("sdmc:/switch/demonbrandt-boot-stderr.log","w",stderr)){
        puts("STDERR_OPEN=FAIL");return 1;
    }
    setvbuf(stderr,NULL,_IONBF,0);
#ifdef NX_BULK_DIAGNOSTIC
    puts("BULK_SCHEMA=1 BUILD=" NX_BULK_BUILD_SHA);
#endif
    printf("M2c3 synthetic boot; applet=%d; GCC=%s\n",(int)appletGetAppletType(),__VERSION__);
    FILE* f=fopen(path,"wb");
    if(!f){puts("FIXTURE_WRITE=FAIL");return 1;}
    size_t n=fwrite(boot_fixture,1,sizeof boot_fixture,f);
    int close_rc=fclose(f);
    if(n!=sizeof boot_fixture||close_rc){puts("FIXTURE_WRITE=FAIL");remove(path);return 1;}
    puts("FIXTURE_WRITE=PASS");
    setenv("PS3_VFS_ROOT","sdmc:/switch",1);
    setenv("PS3_BOOT_PATH","/dev_bdvd/PS3_GAME/USRDIR/EBOOT.BIN",1);
    setenv("PS3_NET_ONLINE","0",1);
    unsetenv("PSNR_SERVER");unsetenv("PS3_ARGV");
    unsetenv("PPU_GUARD_EA");unsetenv("PPU_POKE");unsetenv("PPU_POKE8");unsetenv("PPU_KEEP_EA");
    unsetenv("EXIT_AFTER_MS");unsetenv("PS3_PATCHES");
    char* av[]={(char*)"demonbrandt-boot",(char*)path,NULL};
#ifdef NX_SPURS_QUEUES_DIAGNOSTIC
    if(setenv("LIBSRE_OWN","all",1)!=0){puts("QUEUE_ENV=FAIL");remove(path);return 1;}
#endif
    int rc=nx_synthetic_boot_main(2,av);
#ifdef NX_SCHEDULER_DIAGNOSTIC
    int scheduler_ok=rc==0&&nx_scheduler_test();
    printf("SPU_SCHEDULER=%s\n",scheduler_ok?"PASS":"FAIL");
    if(!scheduler_ok)rc=1;
#endif
#ifdef NX_CHECKED_HLE_DIAGNOSTIC
    int hle_ok=rc==0&&nx_checked_hle_test();
    printf("CHECKED_HLE=%s\n",hle_ok?"PASS":"FAIL");
    if(!hle_ok)rc=1;
#endif
#ifdef NX_SPURS_QUEUES_DIAGNOSTIC
    bulk_begin("queues",rc);
    int queue_ok=rc==0&&nx_spurs_queues_test();
    printf("SPURS_QUEUES=%s\n",queue_ok?"PASS":"FAIL");
    bulk_end("queues",rc,queue_ok);
    if(!queue_ok)rc=1;
#endif
#ifdef NX_QUEUE_PEER_DIAGNOSTIC
    int peer_ok=rc==0&&nx_queue_peer_test();
    printf("SPU_QUEUE_PEER=%s\n",peer_ok?"PASS":"FAIL");
    if(!peer_ok)rc=1;
#endif
#ifdef NX_TASKSET_DIAGNOSTIC
    int taskset_ok=rc==0&&nx_taskset_test();
    printf("SPURS_TASKSET=%s\n",taskset_ok?"PASS":"FAIL");
    if(!taskset_ok)rc=1;
#endif
#ifdef NX_TASKSET_ASYNC_DIAGNOSTIC
    bulk_begin("taskset",rc);
    int async_ok=rc==0&&nx_async_taskset_test();
    printf("SPURS_TASKSET_ASYNC=%s\n",async_ok?"PASS":"FAIL");
    bulk_end("taskset",rc,async_ok);
    if(!async_ok)rc=1;
#endif
#ifdef NX_COMPUTE_DIAGNOSTIC
    bulk_begin("compute",rc);
    int compute_ok=rc==0&&nx_compute_test();
    printf("SPU_COMPUTE=%s\n",compute_ok?"PASS":"FAIL");
    bulk_end("compute",rc,compute_ok);
    if(!compute_ok)rc=1;
#ifdef NX_COMPUTE_SCALE_DIAGNOSTIC
    bulk_begin("scale",rc);
    int scale_ok=rc==0&&nx_compute_scale_test();
    printf("SPU_COMPUTE_SCALE=%s\n",scale_ok?"PASS":"FAIL");
    bulk_end("scale",rc,scale_ok);
    if(!scale_ok)rc=1;
#ifdef NX_COMPUTE_MIXED_DIAGNOSTIC
    bulk_begin("mixed",rc);
    int mixed_ok=rc==0&&nx_compute_mixed_test();
    printf("SPU_COMPUTE_MIXED=%s\n",mixed_ok?"PASS":"FAIL");
    bulk_end("mixed",rc,mixed_ok);
    if(!mixed_ok)rc=1;
#endif
#endif
#endif
#ifdef NX_BULK_DIAGNOSTIC
    bulk_begin("ppu_bounds",rc);
    int bounds_ok=rc==0&&nx_ppu_bounds_test();
    bulk_end("ppu_bounds",rc,bounds_ok);
    if(!bounds_ok)rc=1;
    bulk_begin("worker_reuse",rc);
    int reuse_ok=rc==0&&nx_compute_reuse_test();
    bulk_end("worker_reuse",rc,reuse_ok);
    if(!reuse_ok)rc=1;
#endif
    int clean=nx_synthetic_cleanup();
    int removed=remove(path)==0;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
    if(!nx_event_log_integrity())rc=1;
#endif
    printf("VM_SHUTDOWN=%s FIXTURE_REMOVE=%s boot_rc=%d\n",clean?"PASS":"FAIL",removed?"PASS":"FAIL",rc);
#if defined(NX_BULK_DIAGNOSTIC)
    printf("M2C23_BULK_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_COMPUTE_MIXED_DIAGNOSTIC)
    printf("M2C22_COMPUTE_MIXED_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_COMPUTE_SCALE_DIAGNOSTIC)
    printf("M2C21_COMPUTE_SCALE_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_COMPUTE_DIAGNOSTIC)
    printf("M2C20_COMPUTE_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_SPU_WAKE_DIAGNOSTIC)
    printf("M2C19_TASKSET_SPU_WAKE_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_PPU_LIFTED_DIAGNOSTIC)
    printf("M2C18_TASKSET_PPU_LIFTED_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_PPU_WAKE_DIAGNOSTIC)
    printf("M2C17_TASKSET_PPU_WAKE_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_PARKED_DIAGNOSTIC)
    printf("M2C16_TASKSET_PARKED_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_POOL_DIAGNOSTIC)
    printf("M2C15_TASKSET_POOL_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_LIFETIME_DIAGNOSTIC)
    printf("M2C14_TASKSET_LIFETIME_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_ASYNC_DIAGNOSTIC)
    printf("M2C13_TASKSET_ASYNC_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_TASKSET_DIAGNOSTIC)
    printf("M2C12_TASKSET_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_QUEUE_CONTENTION_DIAGNOSTIC) && defined(NX_QUEUE_EVENTS_DIAGNOSTIC)
    printf("M2C11_QUEUE_COMBINED_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_QUEUE_CONTENTION_DIAGNOSTIC)
    printf("M2C10_QUEUE_CONTENTION_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_QUEUE_EVENTS_DIAGNOSTIC)
    printf("M2C9C_QUEUE_EVENTS_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_QUEUE_PEER_DIAGNOSTIC)
    printf("M2C8_QUEUE_PEER_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_SPURS_QUEUES_DIAGNOSTIC)
    printf("M2C7_QUEUES_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_CHECKED_HLE_DIAGNOSTIC)
    printf("M2C5B_HLE_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#elif defined(NX_SCHEDULER_DIAGNOSTIC)
    printf("M2C4B_DMA_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#else
    printf("M2C3_BOOT_RESULT=%s\n",rc==0&&clean&&removed?"PASS":"FAIL");
#endif
    fflush(stdout);
#ifndef NX_QUEUE_EVENTS_DIAGNOSTIC
    fflush(stderr);
#endif
    return rc==0&&clean&&removed?0:1;
}
