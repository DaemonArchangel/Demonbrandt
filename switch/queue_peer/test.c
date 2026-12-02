// M2c8: real LV2 worker and original lifted SPU queue peer.
// The PPU-side HLE calls are made with a synthetic context, as in M2c7.
#include "runtime/syscalls/sys_memory.h"
#include "libs/spurs/spurs_queues.h"
#include "nx_dma_range.h"
#include "queue_peer_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
#include <time.h>
extern int nx_scheduler_log(const char*,...) __attribute__((format(printf,1,2)));
extern int nx_scheduler_flush(void);
static unsigned conflict_phase;
static void conflict_wait(unsigned want){
    struct timespec delay={0,1000000};
    for(unsigned i=0;i<3000;++i){
        if(__atomic_load_n(&conflict_phase,__ATOMIC_ACQUIRE)==want)return;
        nanosleep(&delay,NULL);
    }
    nx_scheduler_log("CONFLICT_GATE_TIMEOUT want=%u actual=%u\n",want,
        __atomic_load_n(&conflict_phase,__ATOMIC_ACQUIRE));
    nx_scheduler_flush();abort();
}
static void conflict_set(unsigned phase){
    __atomic_store_n(&conflict_phase,phase,__ATOMIC_RELEASE);
}
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
void nx_event_peer_gate(void);
#endif
void nx_queue_conflict_gate(unsigned phase){
    conflict_set(phase);
    conflict_wait(phase+1);
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
    // The host first completes both conflict handshakes, then enters
    // the blocking pop. Do not gate the worker at initial entry.
    if(phase==3)nx_event_peer_gate();
#endif
}
#endif
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
#include "runtime/syscalls/sys_event.h"
#include <time.h>
#include <errno.h>
extern int nx_scheduler_log(const char*,...) __attribute__((format(printf,1,2)));
extern int nx_scheduler_flush(void);
#endif
enum { BASE=0x00302000, LF=BASE, Q=BASE+0x80, LB=BASE+0x100,
       QB=BASE+0x200, SRC=BASE+0x300, DST=BASE+0x340, OWNER=BASE+0x400,
       GROUP=BASE+0x500, TID=GROUP+4, CAUSE=GROUP+8, STATUS=GROUP+12,
       EXIT=GROUP+16, IMG=BASE+0x600, SEG=IMG+16, DESC=BASE+0x700,
       SP=BASE+0xe00, CODE=0x00304000 };
extern void ps3_hle_call(uint32_t,ppu_context*);
extern int lv2_try_syscall(ppu_context*);
extern void spu_recomp_register(void);
extern int spu_have_function(uint32_t);
extern unsigned nx_scheduler_log_failures(void);
static int check(const char* name,int ok){
    printf("%s=%s\n",name,ok?"PASS":"FAIL");return ok;
}
static int hle(uint32_t nid,uint32_t want,uint32_t a,uint32_t b,uint32_t c,
               uint32_t d,uint32_t e,uint32_t f,uint32_t g){
    ppu_context ctx={0};ctx.thread_id=1;ctx.gpr[1]=SP;
    ctx.gpr[2]=0x123456789abcdef0ULL;
    ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=c;ctx.gpr[6]=d;
    ctx.gpr[7]=e;ctx.gpr[8]=f;ctx.gpr[9]=g;
    ps3_hle_call(nid,&ctx);
    int ok=ctx.gpr[3]==(uint64_t)(int64_t)(int32_t)want&&
        ctx.gpr[2]==0x123456789abcdef0ULL&&sq_rd64(SP+0x28)==ctx.gpr[2];
    if(!ok)printf("PEER_HLE nid=%08x rc=%08x expected=%08x\n",nid,(unsigned)ctx.gpr[3],want);
    return ok;
}
static int call(unsigned num,uint32_t a,uint32_t b,uint32_t c,
                uint32_t d,uint32_t e,uint32_t f){
    ppu_context ctx={0};ctx.thread_id=1;ctx.gpr[11]=num;
    ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=c;ctx.gpr[6]=d;ctx.gpr[7]=e;ctx.gpr[8]=f;
    int ok=lv2_try_syscall(&ctx)&&!ctx.gpr[3];
    if(!ok)printf("PEER_LV2 num=%u rc=%08x\n",num,(unsigned)ctx.gpr[3]);
    return ok;
}
static void put(uint32_t ea,uint32_t v){sq_wr32(ea,v);}
static void word(unsigned char* p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static void payload(unsigned char* p,unsigned seq,unsigned add){
    uint32_t v[4]={seq,0xffffffffu,0x12345678u+seq,0x80000000u+seq};
    for(unsigned i=0;i<4;++i)word(p+4*i,v[i]+add);
}
static int equal(uint32_t ea,const unsigned char* data,size_t n){
    unsigned char b[128];return n<=sizeof b&&nx_vm_copy_from_guest(b,ea,n)&&!memcmp(b,data,n);
}
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
static uint32_t event_eq,event_port,event_tid;
static unsigned entered,gate_seen,received;
static int event_valid;
// Called under the actual event queue mutex just before pthread_cond_timedwait.
void nx_event_wait_enter(uint32_t eq){
    if(eq==event_eq)__atomic_store_n(&entered,1,__ATOMIC_RELEASE);
}
// Called by the real lifted worker, before executing its first instruction.
void nx_event_peer_gate(void){
    struct timespec delay={0,1000000};
    for(unsigned i=0;i<2000;++i){
        if(__atomic_load_n(&entered,__ATOMIC_ACQUIRE)){
            sys_event_queue_info* e=&g_sys_event_queues[event_eq-1];
            pthread_mutex_lock(&e->lock);
            int ready=e->active&&!e->cancelled&&e->count==0;
            pthread_mutex_unlock(&e->lock);
            if(!ready)break;
            gate_seen=1;
            return;
        }
        nanosleep(&delay,NULL);
    }
    nx_scheduler_log("EVENT_GATE_TIMEOUT eq=%u\n",event_eq);nx_scheduler_flush();abort();
}
// Observe the actual successful LV2 return registers, not a synthetic event.
void nx_event_received(uint32_t eq,const ppu_context* c){
    if(eq!=event_eq)return;
    ++received;
    event_valid=c->gpr[4]==0xffffffff53505501ULL&&c->gpr[5]==event_tid&&
        c->gpr[6]==((uint64_t)event_port<<32)&&c->gpr[7]==0x5a5a;
    printf("EVENT_RECEIVED eq=%u source=%016llx tid=%llx port=%llx data=%llx %s\n",
        eq,(unsigned long long)c->gpr[4],(unsigned long long)c->gpr[5],
        (unsigned long long)c->gpr[6],(unsigned long long)c->gpr[7],event_valid?"PASS":"FAIL");
}
// Read the completed stderr snapshot after all workers join and VM cleanup.
// The raw file is authoritative; a zero logger error counter alone is not.
int nx_event_log_integrity(void){
    int flush_ok=nx_scheduler_flush()==0;
    int flush_errno=flush_ok?0:errno;
    // All workers have joined and VM cleanup is complete. Release the SD
    // write handle before opening the same file for reading. Do not use
    // stderr (including nx_scheduler_log/flush) after this point.
    int writer_ok=fclose(stderr)==0;
    int writer_errno=writer_ok?0:errno;
    printf("EVENT_STDERR_WRITER flush=%s errno=%d close=%s errno=%d\n",
        flush_ok?"PASS":"FAIL",flush_errno,writer_ok?"PASS":"FAIL",writer_errno);
    if(!flush_ok||!writer_ok){puts("EVENT_STDERR_INTEGRITY=FAIL writer");return 0;}
    errno=0;
    FILE* f=fopen("sdmc:/switch/demonbrandt-boot-stderr.log","rb");
    if(!f){int err=errno;printf("EVENT_STDERR_INTEGRITY=FAIL open errno=%d\n",err);return 0;}
    unsigned bytes=0,bad=0,receives=0,stops=0,joins=0,overlong=0;
    char line[1024];size_t used=0;
    int ch;
    while((ch=fgetc(f))!=EOF){
        ++bytes;
        if(ch!=9&&ch!=10&&ch!=13&&(ch<32||ch>126))++bad;
        if(ch==10){
            line[used]=0;
            if(!strncmp(line,"[evt] q=",8)&&strstr(line," receive RETURNED ")&&strstr(line,"(qcount now 0)"))++receives;
            if(!strncmp(line,"[SPU] tid=",10)&&strstr(line," stopped (")&&strstr(line,"-> status=4660"))++stops;
            if(!strncmp(line,"[NX SPU] joined tid=",20))++joins;
            used=0;
        }else if(used<sizeof line-1)line[used++]=(char)ch;
        else ++overlong;
    }
    int read_ok=!ferror(f);
    int close_ok=fclose(f)==0;
    unsigned errors=nx_scheduler_log_failures();
    int ok=flush_ok&&writer_ok&&read_ok&&close_ok&&bytes&&!bad&&!used&&!overlong&&
        receives==8&&stops==8&&joins==8&&errors==0;
    printf("EVENT_STDERR bytes=%u bad=%u receives=%u stops=%u joins=%u overlong=%u logger_errors=%u\n",
        bytes,bad,receives,stops,joins,overlong,errors);
    return check("EVENT_STDERR_INTEGRITY",ok);
}
#endif
int nx_queue_peer_test(void){
    if(!check("PEER_MAPPED",nx_dma_range_rw(BASE,4096)&&nx_dma_range_rw(CODE,4096)))return 0;
    memset(vm_base+BASE,0,4096);
    if(!check("PEER_CODE",nx_vm_copy_to_guest(CODE,queue_peer_code,sizeof queue_peer_code)))return 0;
    if(!check("PEER_QUEUES_INIT",hle(0x011EE38B,0,OWNER,LF,LB,16,4,2,0)&&
        hle(0x082BFB09,0,OWNER,0,Q,QB,16,4,1)))return 0;
    spu_recomp_register();
    if(!check("PEER_REGISTRY",spu_have_function(0x1000)))return 0;
    if(!check("PEER_SPU_INIT",call(SYS_SPU_INITIALIZE,1,0,0,0,0,0)))return 0;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
    if(!check("EVENT_ATTACH",hle(0xE5443BE7,0,Q,0,0,0,0,0,0)))return 0;
    event_eq=sq_rd32(Q+0x74);event_port=sq_rd32(Q+0x18);
    if(!check("EVENT_BINDING",event_eq>0&&event_eq<=SYS_EVENT_QUEUE_MAX&&event_port>=16&&event_port<64))return 0;
    if(setenv("LIBSRE_OWN_RECHECK_MS","3000",1)!=0)return 0;
#endif
    put(IMG,1);put(IMG+4,0x1000);put(IMG+8,SEG);put(IMG+12,2);
    put(SEG,1);put(SEG+4,0x1000);put(SEG+8,sizeof queue_peer_code);put(SEG+0x10,CODE);
    put(SEG+0x18,1);put(SEG+0x1c,0x200);put(SEG+0x20,96);put(SEG+0x28,DESC);
    put(DESC,LF);put(DESC+16,Q);put(DESC+32,LB);put(DESC+48,QB);
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
    put(SEG+0x20,112);
    put(DESC+96,event_port<<24);
#endif
    // BE masks: toggle the LF pop done/next counters and Q push counter.
    vm_base[DESC+65]=4;vm_base[DESC+71]=4;vm_base[DESC+87]=4;
    unsigned char in[64],out[64],lf[128],q[128],sent[16];
    memset(sent,0xa5,sizeof sent);
    unsigned rounds=0;
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
    unsigned rejected=0;
#endif
    for(unsigned round=0;round<8;++round){
        unsigned start=(round*4)%8,end=(start+4)%8;
        for(unsigned i=0;i<4;++i){
            payload(in+i*16,round*4+i,0);payload(out+i*16,round*4+i,7);
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
            if(i==3)continue;
#endif
            if(!nx_vm_copy_to_guest(SRC,in+i*16,16)||!hle(0x8A85674D,0,LF,SRC,0,0,0,0,0))return 0;
        }
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
        if(!check("PEER_INPUT",equal(LB,in,48)&&sq_rd16(LF)==start&&sq_rd16(LF+8)==(start+3)%8&&
             sq_rd32(Q)==start&&sq_rd32(Q+4)==start))return 0;
        if(!nx_vm_copy_from_guest(q,Q,128))return 0;
        q[7]^=4;
#else
        if(!check("PEER_INPUT",equal(LB,in,64)&&sq_rd16(LF)==start&&sq_rd16(LF+8)==end&&
             sq_rd32(Q)==start&&sq_rd32(Q+4)==start))return 0;
        if(!nx_vm_copy_from_guest(lf,LF,128)||!nx_vm_copy_from_guest(q,Q,128))return 0;
        lf[1]^=4;lf[7]^=4;q[7]^=4;
#endif
        if(!nx_vm_copy_to_guest(QB-16,sent,16)||!nx_vm_copy_to_guest(QB+64,sent,16))return 0;
        memset(vm_base+QB,0xa5,64);
        put(GROUP,0);put(TID,0);put(CAUSE,0xffffffff);put(STATUS,0xffffffff);put(EXIT,0xffffffff);
        if(!call(SYS_SPU_THREAD_GROUP_CREATE,GROUP,1,100,0,0,0))return 0;
        uint32_t gid=sq_rd32(GROUP);
        if(!gid||!call(SYS_SPU_THREAD_INITIALIZE,TID,gid,0,IMG,0,0)||!sq_rd32(TID))return 0;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
        event_tid=sq_rd32(TID);
        if(!call(SYS_SPU_THREAD_CONNECT_EVENT,event_tid,event_eq,1,event_port,0,0))return 0;
        __atomic_store_n(&entered,0,__ATOMIC_RELEASE);gate_seen=received=0;event_valid=0;
        long slept_before=g_sq_stats.q_pop_slept;
        long lost_before=g_sq_stats.lost_wakeups;
        if(!nx_vm_copy_to_guest(DST-16,sent,16)||!nx_vm_copy_to_guest(DST+16,sent,16))return 0;
#endif
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
        conflict_set(0);
#endif
        if(!call(SYS_SPU_THREAD_GROUP_START,gid,0,0,0,0,0))abort();
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
        conflict_wait(1);
        // Worker has completed GETLLAR and is parked at the status read.
        // The real HLE push publishes a fourth entry on the reserved line.
        int contested=nx_vm_copy_to_guest(SRC,in+48,16)&&
            hle(0x8A85674D,0,LF,SRC,0,0,0,0,0)&&equal(LB,in,64)&&
            sq_rd16(LF)==start&&sq_rd16(LF+8)==end&&sq_rd16(LF+0xe)==end&&
            nx_vm_copy_from_guest(lf,LF,128);
        if(!contested)abort();
        conflict_set(2);
        conflict_wait(3);
        // Check the failed conditional store did not change ANY metadata.
        int preserved=equal(LF,lf,128)&&equal(LB,in,64);
        lf[1]^=4;lf[7]^=4;
        conflict_set(4);
        // Worker must read status==1, then obtain a fresh reservation and
        // publish normally. Exit status and final bytes verify that path.
#endif
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
        int woke=hle(0x91066667,0,Q,DST,1,0,0,0,0)&&equal(DST,out,16)&&
            equal(DST-16,sent,16)&&equal(DST+16,sent,16);
        // The blocking pop advances the first counter before the join.
        word(q,start+1);
#endif
        if(!call(SYS_SPU_THREAD_GROUP_JOIN,gid,CAUSE,STATUS,0,0,0))abort();
        int pass=call(SYS_SPU_THREAD_GET_EXIT_STATUS,sq_rd32(TID),EXIT,0,0,0,0)&&
            sq_rd32(EXIT)==0x1234&&sq_rd32(CAUSE)==2&&sq_rd32(STATUS)==0;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
        pass &= check("EVENT_BLOCKING_POP",woke&&gate_seen==1&&received==1&&event_valid&&
            g_sq_stats.q_pop_slept==slept_before+1&&g_sq_stats.lost_wakeups==lost_before);
        sys_event_queue_info* eq=&g_sys_event_queues[event_eq-1];
        pthread_mutex_lock(&eq->lock);
        int empty=eq->count==0;
        pthread_mutex_unlock(&eq->lock);
        pass &= check("EVENT_NO_DUPLICATE",empty);
#endif
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
        int stale_ok=contested&&preserved&&sq_rd32(EXIT)==0x1234;
        pass &= check("CONFLICT_STALE_REJECT",stale_ok);
        if(stale_ok)++rejected;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
        // Exit 0x1234 requires every lifted LR poll/read/ack check to pass.
        pass &= check("CONFLICT_LR_EVENT",stale_ok);
#endif
#endif
        pass &= check("PEER_ATOMIC_LINES",equal(LF,lf,128)&&equal(Q,q,128));
        pass &= check("PEER_DMA_DATA",equal(LB,in,64)&&equal(QB,out,64)&&
            equal(QB-16,sent,16)&&equal(QB+64,sent,16));
        if(!call(SYS_SPU_THREAD_GROUP_DESTROY,gid,0,0,0,0,0))return 0;
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
        unsigned first=1;
#else
        unsigned first=0;
#endif
        for(unsigned i=first;i<4&&pass;++i){
            pass=nx_vm_copy_to_guest(DST-16,sent,16)&&nx_vm_copy_to_guest(DST+16,sent,16)&&
                hle(0x91066667,0,Q,DST,0,0,0,0,0)&&equal(DST,out+i*16,16)&&
                equal(DST-16,sent,16)&&equal(DST+16,sent,16)&&sq_rd32(Q)==(start+i+1)%8;
        }
        pass=pass&&hle(0x91066667,SQ_ERR_AGAIN,Q,DST,0,0,0,0,0);
        printf("PEER_ROUND %u gid=%08x exit=%08x lf=%u/%u q=%u/%u %s\n",
            round,gid,sq_rd32(EXIT),sq_rd16(LF),sq_rd16(LF+8),sq_rd32(Q),sq_rd32(Q+4),pass?"PASS":"FAIL");
        if(!pass)return 0;
        ++rounds;
    }
#ifdef NX_QUEUE_EVENTS_DIAGNOSTIC
    if(!check("EVENT_DETACH",hle(0x039D70B7,0,Q,0,0,0,0,0,0)&&
         sq_rd32(Q+0x18)==0xffffffffu&&!g_sys_event_queues[event_eq-1].active))return 0;
    printf("EVENT_ROUNDS=%u/8 BLOCKING_POPS=%ld LOST_WAKEUPS=%ld\n",rounds,
        g_sq_stats.q_pop_slept,g_sq_stats.lost_wakeups);
#endif
#ifdef NX_QUEUE_CONTENTION_DIAGNOSTIC
    printf("CONFLICT_ROUNDS=%u/8 STALE_REJECTS=%u/8 FRESH_PUBLICATIONS=%u\n",
        rounds,rejected,rounds*2);
    if(rejected!=8)return 0;
#endif
    unsigned errors=nx_scheduler_log_failures();
    printf("PEER_ROUNDS=%u/8 PAYLOADS=%u ATOMIC_PUBLICATIONS=%u LOG_ERRORS=%u\n",
        rounds,rounds*4,rounds*2,errors);
    return rounds==8&&errors==0;
}
