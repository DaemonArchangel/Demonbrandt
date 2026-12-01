// Real pinned LIBSRE_OWN HLE dispatch, with a deterministic host-simulated
// queue peer. No retail code, actual SPU peer, sleeping or event-port setup.
#include "runtime/syscalls/sys_memory.h"
#include "libs/spurs/spurs_queues.h"
#include "nx_dma_range.h"
#include <stdio.h>
#include <string.h>
enum { LF_INIT=0x011EE38B, LF_PUSH=0x8A85674D,
       Q_INIT=0x082BFB09, Q_POP=0x91066667 };
enum { BASE=0x00301000, LF=BASE, Q=BASE+0x80, LB=BASE+0x100,
       QB=BASE+0x200, SRC=BASE+0x300, DST=BASE+0x340,
       OWNER=BASE+0x400, SP=BASE+0xE00, DEPTH=4, SIZE=16, SPAN=8 };
extern void ps3_hle_call(uint32_t,ppu_context*);
static int check(const char* name,int ok){
    printf("%s=%s\n",name,ok?"PASS":"FAIL");return ok;
}
static int invoke(uint32_t nid,uint32_t expected,uint32_t a,uint32_t b,uint32_t c,
                  uint32_t d,uint32_t e,uint32_t f,uint32_t g){
    ppu_context ctx={0};
    ctx.thread_id=1;ctx.gpr[1]=SP;ctx.gpr[2]=0x123456789abcdef0ULL;
    ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=c;ctx.gpr[6]=d;
    ctx.gpr[7]=e;ctx.gpr[8]=f;ctx.gpr[9]=g;
    ps3_hle_call(nid,&ctx);
    int ok=ctx.gpr[3]==(uint64_t)(int64_t)(int32_t)expected&&
           ctx.gpr[2]==0x123456789abcdef0ULL&&sq_rd64(SP+0x28)==ctx.gpr[2];
    if(!ok)printf("QUEUE_HLE nid=%08x expected=%08x actual=%016llx toc=%016llx\n",
        nid,expected,(unsigned long long)ctx.gpr[3],(unsigned long long)ctx.gpr[2]);
    return ok;
}
static int linit(uint32_t expected,uint32_t q,uint32_t size,uint32_t depth){
    return invoke(LF_INIT,expected,OWNER,q,LB,size,depth,2,0);
}
static int push(uint32_t expected,uint32_t q,uint32_t src,uint32_t blocking){
    return invoke(LF_PUSH,expected,q,src,blocking,0,0,0,0);
}
static int qinit(uint32_t expected,uint32_t q,uint32_t size,uint32_t depth){
    return invoke(Q_INIT,expected,OWNER,0,q,QB,size,depth,1);
}
static int pop(uint32_t expected,uint32_t q,uint32_t dst,uint32_t blocking){
    return invoke(Q_POP,expected,q,dst,blocking,0,0,0,0);
}
static void pattern(unsigned char b[SIZE],unsigned seq,unsigned tag){
    for(unsigned i=0;i<SIZE;++i)b[i]=(unsigned char)(seq*13u+i*7u+tag);
}
static int bytes_at(uint32_t ea,const unsigned char* b,size_t n){
    unsigned char got[128];
    return n<=sizeof got&&nx_vm_copy_from_guest(got,ea,n)&&!memcmp(got,b,n);
}
int nx_spurs_queues_test(void){
    if(!check("QUEUE_MAPPED",nx_dma_range_rw(BASE,0x1000)))return 0;
    memset(vm_base+BASE,0,0x1000);
    if(!check("QUEUE_OWN_ROUTE",spurs_own_families()==3&&spurs_own_nid(LF_INIT)&&
         spurs_own_nid(LF_PUSH)&&spurs_own_nid(Q_INIT)&&spurs_own_nid(Q_POP)))return 0;
    int ok=1;
    ok &= check("LF_INIT",linit(0,LF,SIZE,DEPTH)&&sq_rd32(LF+0x10)==SIZE&&
        sq_rd32(LF+0x14)==DEPTH&&sq_rd64(LF+0x18)==LB&&sq_rd32(LF+0x20)==0xffffffffu&&
        sq_rd32(LF+0x24)==2&&sq_rd32(LF+0x2c)==2&&sq_rd64(LF+0x70)==OWNER);
    ok &= check("LF_REINIT",linit(0,LF,SIZE,DEPTH)&&linit(SQ_ERR_INVAL,LF,SIZE,DEPTH+1));
    ok &= check("LF_INVALID_INIT",linit(SQ_ERR_NULL_POINTER,0,SIZE,DEPTH)&&
        linit(SQ_ERR_ALIGN,LF+16,SIZE,DEPTH)&&linit(SQ_ERR_INVAL,LF,15,DEPTH));
    ok &= check("Q_INIT",qinit(0,Q,SIZE,DEPTH)&&sq_rd32(Q+8)==SIZE&&
        sq_rd32(Q+12)==DEPTH&&sq_rd64(Q+16)==QB&&sq_rd32(Q+0x18)==0xffffffffu&&
        sq_rd32(Q+0x1c)==1&&sq_rd64(Q+0x68)==OWNER);
    ok &= check("Q_INVALID_INIT",qinit(SQ_ERR_NULL_POINTER,0,SIZE,DEPTH)&&
        qinit(SQ_ERR_ALIGN,Q+16,SIZE,DEPTH)&&qinit(SQ_ERR_INVAL,Q,SIZE,0));
    if(!ok)return 0;
    unsigned char sent[16],data[16],snapshot[128],ring[64];
    memset(sent,0xa5,sizeof sent);
    ok &= check("LF_BAD_ARGS",push(SQ_ERR_NULL_POINTER,LF,0,0)&&push(SQ_ERR_ALIGN,LF,SRC+1,0)&&
        push(SQ_ERR_STAT,LF,SRC,1));
    ok &= check("Q_BAD_ARGS",pop(SQ_ERR_NULL_POINTER,Q,0,0)&&pop(SQ_ERR_ALIGN,Q,DST+1,0)&&
        pop(SQ_ERR_STAT,Q,DST,1));
    // Independent host-side peer only: lock the real queue line and model
    // completed consumer/producer publications. Never claim lifted SPU peer.
    unsigned lf_rounds=0,q_rounds=0;
    for(unsigned round=0;round<64&&ok;++round){
        unsigned start=(round*DEPTH)%SPAN,end=(start+DEPTH)%SPAN;
        for(unsigned i=0;i<DEPTH&&ok;++i){
            pattern(data,round*DEPTH+i,17);
            ok &= nx_vm_copy_to_guest(SRC,data,SIZE)&&push(0,LF,SRC,0);
            ok &= sq_rd16(LF+8)==(start+i+1)%SPAN&&sq_rd16(LF+0xe)==(start+i+1)%SPAN&&
                sq_rd16(LF+0xa)==0&&sq_rd16(LF)==start;
        }
        if(!ok)break;
        ok &= nx_vm_copy_from_guest(snapshot,LF,sizeof snapshot)&&nx_vm_copy_from_guest(ring,LB,sizeof ring);
        ok &= push(SQ_ERR_AGAIN,LF,SRC,0)&&bytes_at(LF,snapshot,sizeof snapshot)&&bytes_at(LB,ring,sizeof ring);
        for(unsigned i=0;i<DEPTH&&ok;++i){
            pattern(data,round*DEPTH+i,17);
            ok &= bytes_at(LB+i*SIZE,data,SIZE);
            sq_line_lock(LF);
            sq_wr16(LF,(uint16_t)((start+i+1)%SPAN));
            sq_wr16(LF+6,(uint16_t)((start+i+1)%SPAN));
            sq_line_unlock(LF,1);
        }
        if(ok&&sq_rd16(LF)==end)++lf_rounds;else ok=0;
    }
    ok &= check("LF_FIFO_FULL_WRAP",lf_rounds==64);
    for(unsigned round=0;round<64&&ok;++round){
        unsigned start=(round*DEPTH)%SPAN,end=(start+DEPTH)%SPAN;
        // Host-simulated SPU producer publishes all four slots.
        for(unsigned i=0;i<DEPTH&&ok;++i){
            pattern(data,round*DEPTH+i,93);
            ok &= nx_vm_copy_to_guest(QB+i*SIZE,data,SIZE);
        }
        if(!ok)break;
        sq_line_lock(Q);sq_wr32(Q+4,end);sq_line_unlock(Q,1);
        for(unsigned i=0;i<DEPTH&&ok;++i){
            pattern(data,round*DEPTH+i,93);
            ok &= nx_vm_copy_to_guest(DST-16,sent,16)&&nx_vm_copy_to_guest(DST+16,sent,16)&&
                pop(0,Q,DST,0)&&bytes_at(DST,data,SIZE)&&bytes_at(DST-16,sent,16)&&bytes_at(DST+16,sent,16)&&
                sq_rd32(Q)==(start+i+1)%SPAN&&sq_rd32(Q+4)==end;
        }
        if(!ok)break;
        ok &= nx_vm_copy_to_guest(DST,sent,SIZE)&&nx_vm_copy_from_guest(snapshot,Q,sizeof snapshot)&&
            pop(SQ_ERR_AGAIN,Q,DST,0)&&bytes_at(DST,sent,SIZE)&&bytes_at(Q,snapshot,sizeof snapshot);
        if(ok)++q_rounds;
    }
    ok &= check("Q_FIFO_EMPTY_WRAP",q_rounds==64);
    printf("QUEUE_ROUNDS LF=%u/64 Q=%u/64 payloads=%u\n",lf_rounds,q_rounds,(lf_rounds+q_rounds)*DEPTH);
    ok &= check("QUEUE_STATS",g_sq_stats.lfq_push==320&&g_sq_stats.q_pop==320&&g_sq_stats.q_again==64&&
        g_sq_stats.lfq_push_slept==0&&g_sq_stats.q_pop_slept==0&&g_sq_stats.lost_wakeups==0&&g_sq_stats.lfq_signals==0);
    printf("QUEUE_STATS_RAW push=%ld pop=%ld again=%ld slept=%ld/%ld lost=%ld signals=%ld\n",
        g_sq_stats.lfq_push,g_sq_stats.q_pop,g_sq_stats.q_again,g_sq_stats.lfq_push_slept,
        g_sq_stats.q_pop_slept,g_sq_stats.lost_wakeups,g_sq_stats.lfq_signals);
    return ok;
}
