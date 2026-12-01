// Actual LV2 table and lifted SPU group scheduler; no libnx typedefs here.
#include "runtime/syscalls/sys_memory.h"
#include "nx_dma_range.h"
#include "scheduler_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int lv2_try_syscall(ppu_context*);
extern void spu_recomp_register(void);
extern int spu_have_function(uint32_t);
extern unsigned nx_scheduler_log_failures(void);
static void put(uint32_t ea,uint32_t x){uint8_t* p=vm_base+ea;p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;}
static uint32_t get(uint32_t ea){const uint8_t* p=vm_base+ea;return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static int call(unsigned num,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f)
{
    ppu_context ctx={0};ctx.thread_id=1;
    ctx.gpr[11]=num;ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=c;
    ctx.gpr[6]=d;ctx.gpr[7]=e;ctx.gpr[8]=f;
    int handled=lv2_try_syscall(&ctx);
    if(!handled || ctx.gpr[3]!=0){
        fprintf(stderr,"[NX SPU test] syscall %u handled=%d rc=%08x\n",num,handled,(unsigned)ctx.gpr[3]);fflush(stderr);return 0;
    }
    return 1;
}
int nx_scheduler_test(void)
{
    const uint32_t base=0x00300000, group=base, cause=base+4,status=base+8;
    const uint32_t tids=base+0x10, exits=base+0x20, code=base+0x100;
    if(!nx_dma_range_rw(base,0x1000)||!nx_dma_range_rw(0x40000000,0x10000))return 0;
    memset(vm_base+base,0,0x1000);
    memcpy(vm_base+code,scheduler_spu_code,sizeof scheduler_spu_code);
    spu_recomp_register();
    if(!spu_have_function(0x1000)){puts("SPU_REGISTRY=FAIL");return 0;}
    puts("SPU_REGISTRY=PASS");
    if(!call(SYS_SPU_INITIALIZE,2,0,0,0,0,0))return 0;
    puts("SPU_INITIALIZE=PASS");
    unsigned rounds=0;
    for(unsigned trial=0;trial<4;++trial){
        put(group,0);put(cause,0xffffffff);put(status,0xffffffff);
        if(!call(SYS_SPU_THREAD_GROUP_CREATE,group,2,100,0,0,0)||!get(group))return 0;
        uint32_t gid=get(group);
        for(unsigned i=0;i<2;++i){
            uint32_t img=base+0x200+i*0x80, seg=img+0x10, payload=img+0x50;
            memset(vm_base+img,0,0x80);
            put(img,1);put(img+4,0x1000);put(img+8,seg);put(img+12,2);
            put(seg,1);put(seg+4,0x1000);put(seg+8,sizeof scheduler_spu_code);put(seg+0x10,code);
            uint32_t in=0x40000100u+i*0x100u,out=in+0x40u;
            put(seg+0x18,1);put(seg+0x1c,0x200);put(seg+0x20,32);put(seg+0x28,payload);
            put(payload,in);put(payload+16,out);
            uint32_t val=0x1234u+trial*0x100u+i*0x10u;
            put(in,val-7);put(in+4,0xffffffffu);put(in+8,0x12345678u);put(in+12,0x80000000u+i);
            for(unsigned j=0;j<4;++j)put(out+4*j,0xa5a5a5a5u);
            put(out-4,0xfeedbeefu);put(out+16,0xdecafbadu);
            put(tids+4*i,0);put(exits+4*i,0xffffffff);
            if(!call(SYS_SPU_THREAD_INITIALIZE,tids+4*i,gid,i,img,0,0)||!get(tids+4*i))return 0;
        }
        if(get(tids)==get(tids+4))return 0;
        if(!call(SYS_SPU_THREAD_GROUP_START,gid,0,0,0,0,0))abort();
        if(!call(SYS_SPU_THREAD_GROUP_JOIN,gid,cause,status,0,0,0))abort();
        int ok=get(cause)==2&&get(status)==0;
        for(unsigned i=0;i<2;++i){
            if(!call(SYS_SPU_THREAD_GET_EXIT_STATUS,get(tids+4*i),exits+4*i,0,0,0,0))ok=0;
            uint32_t val=0x1234u+trial*0x100u+i*0x10u;
            uint32_t in=0x40000100u+i*0x100u,out=in+0x40u;
            ok &= get(exits+4*i)==val;
            int dma_ok=get(out)==val&&get(out+4)==6&&get(out+8)==0x1234567fu&&
                get(out+12)==0x80000007u+i&&get(out-4)==0xfeedbeefu&&get(out+16)==0xdecafbadu&&
                get(in)==val-7&&get(in+4)==0xffffffffu&&get(in+8)==0x12345678u&&get(in+12)==0x80000000u+i;
            printf("SPU_DMA trial=%u worker=%u output=%08x/%08x/%08x/%08x %s\n",trial,i,
                get(out),get(out+4),get(out+8),get(out+12),dma_ok?"PASS":"FAIL");
            ok &= dma_ok;
        }
        printf("SPU_GROUP trial=%u gid=%08x tids=%08x/%08x cause=%u status=%08x exits=%08x/%08x %s\n",trial,gid,get(tids),get(tids+4),get(cause),get(status),get(exits),get(exits+4),ok?"PASS":"FAIL");
        if(!call(SYS_SPU_THREAD_GROUP_DESTROY,gid,0,0,0,0,0))return 0;
        if(!ok)return 0;
        ++rounds;
    }
    printf("SPU_GROUP_ROUNDS=%u/4\n",rounds);
    unsigned errors=nx_scheduler_log_failures();
    printf("SPU_LOG_ERRORS=%u\n",errors);
    return rounds==4&&errors==0;
}
