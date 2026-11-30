// Actual lifted SPU code and pinned MFC fast GET/PUT engine.
// This harness deliberately does not link the full channels/coherency runtime.
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "spu_dma.h"
#include "runtime/memory/vm.h"
#include "nx_dma_range.h"
#include <inttypes.h>
#if !defined(__aarch64__) || !defined(PS3_SSE2NEON)
#error Expected native ARM64 SIMD helper path
#endif
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
int g_spu_ovl_note=0,g_spu_ls_watch_n=0,g_spu_ch_diag=1;
unsigned g_spu_ch_diag_gen=0;
uint32_t g_barrier_sync_watch=0;
volatile unsigned g_wws_batch_gets=0;
unsigned char g_spu_coh_bitmap[1];
struct spu_coh_armed_line_t g_spu_coh_armed_line={0};
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
SPU_THREAD_LOCAL unsigned g_spu_pch_n;
void (*volatile g_spu_trace_mark)(const char*,uint32_t,uint32_t)=0;
volatile int g_spu_goto_slow=0,g_yz_lockstep_on=0;
void* volatile g_pm_flow_ctx=0;
static mfc_engine engine;
static spu_context ctx;
static unsigned commands,failed,stops,mailboxes,put_count;
static uint32_t mailbox;
static unsigned get_bytes_ok, put_source_ok;
static uint32_t expected_words[4];
static unsigned trial_index;
static void (*entry)(spu_context*);
static void fatal(void){nx_log("UNEXPECTED_SPU_TEST_HOOK\n");abort();}
void spu_overlay_note_get(spu_context* c,uint32_t a,const uint8_t* p,uint32_t n){(void)c;(void)a;(void)p;(void)n;fatal();}
void spu_coh_notify_write_except(uint32_t a,const void* c){(void)a;(void)c;fatal();}
void spu_lockline_lock_ea(uint32_t a,uint32_t n){(void)a;(void)n;fatal();}
void spu_lockline_unlock_ea(uint32_t a,uint32_t n){(void)a;(void)n;fatal();}
void spu_ls_watch_slow(uint32_t a,int w,const uint8_t* p,uint32_t pc,uint32_t lr){(void)a;(void)w;(void)p;(void)pc;(void)lr;fatal();}
void spu_indirect_branch(spu_context* c){(void)c;fatal();}
void spu_indirect_branch_mt(spu_context* c){(void)c;fatal();}
void spu_halt(spu_context* c){(void)c;fatal();}
void spu_stop(spu_context* c){(void)c;++stops;}
void spu_register_function(uint32_t addr,void (*fn)(spu_context*)){if(addr==0)entry=fn;}
enum { DMA_IN=0x40000000, DMA_OUT=0x40000010, DMA_HOLES=0x40010000 };
static void put_note(uint32_t a,uint32_t n){if(a!=DMA_OUT||n!=16)fatal();++put_count;}
void (*g_spu_put_hook)(uint32_t,uint32_t)=put_note;
u128 spu_rdch(spu_context* c,uint32_t ch){(void)c;(void)ch;fatal();return spu_zero();}
uint32_t spu_rchcnt(spu_context* c,uint32_t ch){(void)c;(void)ch;fatal();return 0;}
void spu_wrch(spu_context* c,uint32_t ch,u128 val){
    const uint32_t v=val._u32[0];
    switch(ch){
    case MFC_LSA:c->mfc_lsa=v;break;
    case MFC_EAH:c->mfc_eah=v;break;
    case MFC_EAL:c->mfc_eal=v;break;
    case MFC_Size:c->mfc_size=v;break;
    case MFC_TagID:c->mfc_tag=v&31;break;
    case MFC_Cmd:
        if(v!=0x40&&v!=0x20)fatal();
        ++commands;
        if(v==0x20){
            int match=1;
            for(unsigned i=0;i<4;++i)match &= spu_ls_read32(c,0x100+4*i)==expected_words[i]+7u;
            put_source_ok+=match;
            if(trial_index==0||!match)nx_log("PUT trial=%u EA=%08x LSA=%05x LS0=%08x expected=%08x\n",trial_index,c->mfc_eal,c->mfc_lsa,spu_ls_read32(c,0x100),expected_words[0]+7u);
        }
        if(mfc_fast_xfer(&engine,c,v)!=0)++failed;
        else if(v==0x40){
            int match=1;
            for(unsigned i=0;i<4;++i)match &= spu_ls_read32(c,0x100+4*i)==expected_words[i];
            get_bytes_ok+=match;
            if(trial_index==0||!match)nx_log("GET trial=%u EA=%08x LSA=%05x LS0=%08x expected=%08x\n",trial_index,c->mfc_eal,c->mfc_lsa,spu_ls_read32(c,0x100),expected_words[0]);
        }
        break;
    case SPU_WrOutMbox:mailbox=v;++mailboxes;break;
    default:fatal();
    }
}
static int check(const char* n,int ok){nx_log("%s=%s\n",n,ok?"PASS":"FAIL");return ok;}
static void be_write(uint32_t a,uint32_t v){
    uint8_t* p=vm_to_host(a);p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static uint32_t be_read(uint32_t a){
    const uint8_t* p=vm_to_host(a);return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
int nx_vm_test(void){
    const uint32_t in=DMA_IN,out=DMA_OUT,holes=DMA_HOLES;
    const uint32_t ls_base=vm_spu_ls_addr(0);
    const uint64_t ls_end=(uint64_t)ls_base+8u*VM_SPU_WINDOW_SIZE;
    nx_log("fixture input=%08x output=%08x hole=%08x SPU window=%08x..%08" PRIx64 "\n",in,out,holes+4096,ls_base,ls_end);
    int ok=check("VM_INIT",vm_init()==CELL_OK);
    if(!ok)return 0;
    int distinct=(uint64_t)in>=ls_end && (uint64_t)holes>=ls_end && (uint64_t)in+4096<=holes && out>=in && out+16<=in+4096;
    ok &= check("FIXTURE_NONOVERLAP",distinct);
    int mapped=distinct&&vm_commit(in,4096)==CELL_OK&&vm_commit(holes,4096)==CELL_OK&&vm_commit(holes+8192,4096)==CELL_OK;
    ok &= check("DMA_BACKING",mapped);
    int ls=vm_spu_ls_map(0)==CELL_OK;
    ok &= check("SPU_LS_MAP",ls);
    ok &= check("HOLE_ACTUALLY_UNMAPPED",nx_vm_is_unmapped(holes+4096));
    ok &= check("DMA_ENDPOINTS_MAPPED",mfc_ea_range_committed(holes,4096)&&mfc_ea_range_committed(holes+8192,4096));
    spu_recomp_register();
    ok &= check("SPU_FUNCTION_TABLE",entry!=0);
    if(ok){
        unsigned get_ok=0,put_ok=0,tag_ok=0,mail_ok=0,stop_ok=0;
        for(unsigned trial=0;trial<32;++trial){
            uint32_t v[4]={0xdeadbeefu+trial,0xffffffffu-trial,0x12345678u+trial,trial};
            for(unsigned i=0;i<4;++i){be_write(in+i*4,v[i]);be_write(out+i*4,0);}
            spu_context_init(&ctx,0);ctx.ls=vm_spu_ls_host_ptr(0);
            memset(ctx.ls,0,SPU_LS_SIZE);
            mfc_engine_init(&engine);
            ctx.gpr[5]=spu_pref_u32(in);ctx.gpr[11]=spu_pref_u32(out);
            trial_index=trial;memcpy(expected_words,v,sizeof v);
            entry(&ctx);
            if(trial==0)nx_log("trial0 lanes=%08x/%08x/%08x/%08x output=%08x mailbox=%08x\n",ctx.gpr[10]._u32[0],ctx.gpr[10]._u32[1],ctx.gpr[10]._u32[2],ctx.gpr[10]._u32[3],be_read(out),mailbox);
            int g=1,p=1;
            for(unsigned i=0;i<4;++i){
                g &= spu_ls_read32(&ctx,0x100+i*4)==v[i]+7u;
                p &= be_read(out+i*4)==v[i]+7u&&be_read(in+i*4)==v[i];
            }
            get_ok+=g;put_ok+=p;
            tag_ok+=mfc_read_tag_status(&engine,(1u<<2)|(1u<<3))==((1u<<2)|(1u<<3));
            mail_ok+=mailbox==v[0]+7u&&mailboxes==trial+1;
            stop_ok+=ctx.status==SPU_STATUS_STOPPED_BY_STOP&&stops==trial+1;
        }
        nx_log("SPU trials=32 ls_arithmetic=%u put=%u tags=%u mailbox=%u stop=%u commands=%u failed=%u put_hooks=%u\n",
            get_ok,put_ok,tag_ok,mail_ok,stop_ok,commands,failed,put_count);
        ok &= check("DMA_GET_BYTES",get_bytes_ok==32);
        ok &= check("PUT_SOURCE_ARITHMETIC",put_source_ok==32);
        ok &= check("LIFTED_GET_LS_ARITHMETIC",get_ok==32);
        ok &= check("LIFTED_PUT",put_ok==32&&commands==64&&!failed&&put_count==32);
        ok &= check("MFC_TAGS",tag_ok==32);
        ok &= check("MAILBOX",mail_ok==32);
        ok &= check("STOP",stop_ok==32);
        ok &= check("DMA_HOLE_REJECTED",!mfc_ea_range_committed(holes+4080,4128)&&!mfc_ea_range_committed(holes+4096,16));
        ok &= check("DMA_HIGH_EA_REJECTED",!mfc_ea_range_committed(0x100000000ULL+in,16));
        ok &= check("DMA_WRAP_REJECTED",!mfc_ea_range_committed(0xfffffff0,32));
        int unmapped=vm_protect(holes,4096,0,0,0)==CELL_OK;
        ok &= check("DMA_UNMAP_REJECTED",unmapped&&!mfc_ea_range_committed(holes,16));
        int restored=vm_protect(holes,4096,1,1,0)==CELL_OK;
        ok &= check("DMA_REMAP_ACCEPTED",restored&&mfc_ea_range_committed(holes,16));
        ctx.mfc_lsa=0x100;ctx.mfc_eah=0;ctx.mfc_eal=holes+4096;ctx.mfc_size=16;
        ok &= check("INVALID_FAST_DMA_REJECTED",mfc_fast_xfer(&engine,&ctx,0x40)<0);
    }
    vm_shutdown();ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    return ok;
}
