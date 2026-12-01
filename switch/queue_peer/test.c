// M2c8: real LV2 worker and original lifted SPU queue peer.
// The PPU-side HLE calls are made with a synthetic context, as in M2c7.
#include "runtime/syscalls/sys_memory.h"
#include "libs/spurs/spurs_queues.h"
#include "nx_dma_range.h"
#include "queue_peer_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
int nx_queue_peer_test(void){
    if(!check("PEER_MAPPED",nx_dma_range_rw(BASE,4096)&&nx_dma_range_rw(CODE,4096)))return 0;
    memset(vm_base+BASE,0,4096);
    if(!check("PEER_CODE",nx_vm_copy_to_guest(CODE,queue_peer_code,sizeof queue_peer_code)))return 0;
    if(!check("PEER_QUEUES_INIT",hle(0x011EE38B,0,OWNER,LF,LB,16,4,2,0)&&
        hle(0x082BFB09,0,OWNER,0,Q,QB,16,4,1)))return 0;
    spu_recomp_register();
    if(!check("PEER_REGISTRY",spu_have_function(0x1000)))return 0;
    if(!check("PEER_SPU_INIT",call(SYS_SPU_INITIALIZE,1,0,0,0,0,0)))return 0;
    put(IMG,1);put(IMG+4,0x1000);put(IMG+8,SEG);put(IMG+12,2);
    put(SEG,1);put(SEG+4,0x1000);put(SEG+8,sizeof queue_peer_code);put(SEG+0x10,CODE);
    put(SEG+0x18,1);put(SEG+0x1c,0x200);put(SEG+0x20,96);put(SEG+0x28,DESC);
    put(DESC,LF);put(DESC+16,Q);put(DESC+32,LB);put(DESC+48,QB);
    // BE masks: toggle the LF pop done/next counters and Q push counter.
    vm_base[DESC+65]=4;vm_base[DESC+71]=4;vm_base[DESC+87]=4;
    unsigned char in[64],out[64],lf[128],q[128],sent[16];
    memset(sent,0xa5,sizeof sent);
    unsigned rounds=0;
    for(unsigned round=0;round<8;++round){
        unsigned start=(round*4)%8,end=(start+4)%8;
        for(unsigned i=0;i<4;++i){
            payload(in+i*16,round*4+i,0);payload(out+i*16,round*4+i,7);
            if(!nx_vm_copy_to_guest(SRC,in+i*16,16)||!hle(0x8A85674D,0,LF,SRC,0,0,0,0,0))return 0;
        }
        if(!check("PEER_INPUT",equal(LB,in,64)&&sq_rd16(LF)==start&&sq_rd16(LF+8)==end&&
             sq_rd32(Q)==start&&sq_rd32(Q+4)==start))return 0;
        if(!nx_vm_copy_from_guest(lf,LF,128)||!nx_vm_copy_from_guest(q,Q,128))return 0;
        lf[1]^=4;lf[7]^=4;q[7]^=4;
        if(!nx_vm_copy_to_guest(QB-16,sent,16)||!nx_vm_copy_to_guest(QB+64,sent,16))return 0;
        memset(vm_base+QB,0xa5,64);
        put(GROUP,0);put(TID,0);put(CAUSE,0xffffffff);put(STATUS,0xffffffff);put(EXIT,0xffffffff);
        if(!call(SYS_SPU_THREAD_GROUP_CREATE,GROUP,1,100,0,0,0))return 0;
        uint32_t gid=sq_rd32(GROUP);
        if(!gid||!call(SYS_SPU_THREAD_INITIALIZE,TID,gid,0,IMG,0,0)||!sq_rd32(TID))return 0;
        if(!call(SYS_SPU_THREAD_GROUP_START,gid,0,0,0,0,0))abort();
        if(!call(SYS_SPU_THREAD_GROUP_JOIN,gid,CAUSE,STATUS,0,0,0))abort();
        int pass=call(SYS_SPU_THREAD_GET_EXIT_STATUS,sq_rd32(TID),EXIT,0,0,0,0)&&
            sq_rd32(EXIT)==0x1234&&sq_rd32(CAUSE)==2&&sq_rd32(STATUS)==0;
        pass &= check("PEER_ATOMIC_LINES",equal(LF,lf,128)&&equal(Q,q,128));
        pass &= check("PEER_DMA_DATA",equal(LB,in,64)&&equal(QB,out,64)&&
            equal(QB-16,sent,16)&&equal(QB+64,sent,16));
        if(!call(SYS_SPU_THREAD_GROUP_DESTROY,gid,0,0,0,0,0))return 0;
        for(unsigned i=0;i<4&&pass;++i){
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
    unsigned errors=nx_scheduler_log_failures();
    printf("PEER_ROUNDS=%u/8 PAYLOADS=%u ATOMIC_PUBLICATIONS=%u LOG_ERRORS=%u\n",
        rounds,rounds*4,rounds*2,errors);
    return rounds==8&&errors==0;
}
