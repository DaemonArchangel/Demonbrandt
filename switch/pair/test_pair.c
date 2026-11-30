// Actual lifted SPU code and pinned MFC fast GET/PUT engine.
// This harness deliberately does not link the full channels/coherency runtime.
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "spu_dma.h"
#include "spu_coherency.h"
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
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
SPU_THREAD_LOCAL unsigned g_spu_pch_n;
void (*volatile g_spu_trace_mark)(const char*,uint32_t,uint32_t)=0;
volatile int g_spu_goto_slow=0,g_yz_lockstep_on=0;
void* volatile g_pm_flow_ctx=0;
static mfc_engine engine;
static spu_context ctx,peer,other;
static unsigned wakes_self,wakes_peer,wakes_other;
void spu_ch_wake(spu_context* c){
    // Observe the real upstream notification; no parked host waiter in this test.
    if(c==&ctx)++wakes_self;
    else if(c==&peer)++wakes_peer;
    else if(c==&other)++wakes_other;
    else abort();
}
static unsigned commands,failed,stops,mailboxes,put_count;
static uint32_t mailbox;
static unsigned get_bytes_ok, put_source_ok;
static uint32_t expected_words[4];
static unsigned trial_index;
static void (*entry)(spu_context*);
static void fatal(void){nx_log("UNEXPECTED_SPU_TEST_HOOK\n");abort();}
void spu_overlay_note_get(spu_context* c,uint32_t a,const uint8_t* p,uint32_t n){(void)c;(void)a;(void)p;(void)n;fatal();}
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
// The real pinned coherence module owns the bitmap, registry and stripe locks.
// Reservation fields are seeded by the harness under the documented lock:
// this does NOT exercise the GETLLAR/PUTLLC instruction implementation.
static void reserve_line(spu_context* c,uint32_t ea){
    spu_lockline_lock_ea(ea,128);
    spu_coh_reserve(c,ea);
    c->resv_ea=ea&~127u;c->resv_valid=1;c->event_status=0;
    spu_lockline_unlock_ea(ea,128);
}
static int coherence_test(void){
    unsigned peer_ok=0,self_ok=0,other_ok=0,rmw_ok=0,unregister_ok=0,seq_ok=0,data_ok=0;
    const uint32_t line=DMA_IN,unrelated=DMA_IN+128;
    unsigned long start_events=g_spu_lr_raise;
    unsigned start_commands=commands,start_puts=put_count,start_stops=stops;
    for(unsigned trial=0;trial<16;++trial){
        spu_context_init(&ctx,0);ctx.ls=vm_spu_ls_host_ptr(0);
        spu_context_init(&peer,1);spu_context_init(&other,2);
        memset(ctx.ls,0,SPU_LS_SIZE);mfc_engine_init(&engine);
        for(unsigned i=0;i<4;++i){expected_words[i]=0x12340000u+trial*16+i;be_write(DMA_IN+i*4,expected_words[i]);be_write(DMA_OUT+i*4,0);}
        trial_index=trial+32;
        ctx.gpr[5]=spu_pref_u32(DMA_IN);ctx.gpr[11]=spu_pref_u32(DMA_OUT);
        reserve_line(&ctx,line);reserve_line(&peer,line);reserve_line(&other,unrelated);
        if(!spu_coh_is_reserved(line)||!spu_coh_is_reserved(unrelated)){
            spu_coh_unregister(&ctx);spu_coh_unregister(&peer);spu_coh_unregister(&other);
            nx_log("COH_BITMAP=FAIL\n");return 0;
        }
        unsigned self_before=wakes_self,peer_before=wakes_peer,other_before=wakes_other;
        long seq=0;int before=spu_lockline_read_begin(line,&seq);
        entry(&ctx); // lifted GET, arithmetic, PUT on reserved line, STOP
        seq_ok+=before&&!spu_lockline_read_same(line,seq);
        peer_ok+=!peer.resv_valid&&(peer.event_status&SPU_EVENT_LR)&&wakes_peer==peer_before+1;
        self_ok+=ctx.resv_valid&&!(ctx.event_status&SPU_EVENT_LR)&&wakes_self==self_before;
        other_ok+=other.resv_valid&&!(other.event_status&SPU_EVENT_LR)&&wakes_other==other_before;
        int data=1;for(unsigned i=0;i<4;++i)data &= be_read(DMA_OUT+4*i)==expected_words[i]+7u;
        data_ok+=data;
        // Actual upstream BE read-modify-write, under the same lock stripe.
        uint32_t old=be_read(DMA_OUT);
        uint32_t returned=spu_coh_rmw32(DMA_OUT,0x80000000u,0);
        rmw_ok+=returned==old&&be_read(DMA_OUT)==(old|0x80000000u)&&!ctx.resv_valid&&
            (ctx.event_status&SPU_EVENT_LR)&&wakes_self==self_before+1&&wakes_peer==peer_before+1&&other.resv_valid;
        // Unregister before reinitializing or destroying a context.
        spu_coh_unregister(&ctx);spu_coh_unregister(&peer);spu_coh_unregister(&other);
        unsigned total=wakes_self+wakes_peer+wakes_other;
        spu_lockline_lock_ea(unrelated,128);spu_coh_notify_write(unrelated);spu_lockline_unlock_ea(unrelated,128);
        unregister_ok+=other.resv_valid&&wakes_self+wakes_peer+wakes_other==total;
        if(trial==0)nx_log("coh trial0 peer_valid=%u self_valid_after_rmw=%u other_valid=%u wake_self=%u wake_peer=%u wake_other=%u\n",
            (unsigned)peer.resv_valid,(unsigned)ctx.resv_valid,(unsigned)other.resv_valid,wakes_self,wakes_peer,wakes_other);
    }
    nx_log("COH trials=16 peer=%u self=%u unrelated=%u rmw=%u unregister=%u seq=%u data=%u LR_events=%lu\n",
        peer_ok,self_ok,other_ok,rmw_ok,unregister_ok,seq_ok,data_ok,g_spu_lr_raise-start_events);
    int ok=1;
    ok &= check("COH_DMA_PEER_INVALIDATION",peer_ok==16);
    ok &= check("COH_DMA_SELF_PRESERVED",self_ok==16);
    ok &= check("COH_UNRELATED_PRESERVED",other_ok==16);
    ok &= check("COH_HOST_RMW_INVALIDATION",rmw_ok==16);
    ok &= check("COH_UNREGISTER",unregister_ok==16);
    ok &= check("COH_SEQUENCE_CHANGED",seq_ok==16);
    ok &= check("COH_DMA_DATA",data_ok==16&&commands-start_commands==32&&put_count-start_puts==16&&stops-start_stops==16&&!failed);
    ok &= check("COH_EVENTS",g_spu_lr_raise-start_events==32&&wakes_peer==16&&wakes_self==16&&wakes_other==0);
    return ok;
}


// Source-derived atomic core generated at exact pin; not full spu_mfc_atomic.
#include "nx_atomic_core.inc"
static void setup_atomic(spu_context* c,uint32_t ea){
    c->mfc_eah=0;c->mfc_eal=ea;c->mfc_lsa=0x200;
}
static void ls_word(spu_context* c,uint32_t v){
    uint8_t* p=c->ls+0x200;p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static int atomic_test(void){
    const uint32_t line=DMA_IN+0x200;
    unsigned snap=0,commit=0,peer_loss=0,fail=0,stale=0,uncond=0,invalid=0,retry=0;
    unsigned long initial_events=g_spu_lr_raise;
    for(unsigned t=0;t<16;++t){
        spu_context_init(&ctx,0);ctx.ls=vm_spu_ls_host_ptr(0);
        spu_context_init(&peer,1);
        setup_atomic(&ctx,line);setup_atomic(&peer,line);
        for(unsigned i=0;i<32;++i)be_write(line+4*i,0x12340000+t*64+i);
        unsigned ws=wakes_self,wp=wakes_peer;
        int a=nx_atomic_command(&ctx,MFC_GETLLAR_CMD),b=nx_atomic_command(&peer,MFC_GETLLAR_CMD);
        snap+=a&&b&&ctx.atomic_stat==4&&peer.atomic_stat==4&&ctx.resv_valid&&peer.resv_valid&&
            ctx.resv_ea==line&&peer.resv_ea==line&&!memcmp(ctx.ls+0x200,vm_to_host(line),128)&&
            !memcmp(ctx.resv_line,ctx.ls+0x200,128)&&!memcmp(peer.resv_line,ctx.resv_line,128);
        uint32_t new_word=0xab000000u+t;ls_word(&ctx,new_word);
        a=nx_atomic_command(&ctx,MFC_PUTLLC_CMD);
        int same=1;for(unsigned i=1;i<32;++i)same &= be_read(line+4*i)==0x12340000+t*64+i;
        commit+=a&&ctx.atomic_stat==0&&!ctx.resv_valid&&be_read(line)==new_word&&same;
        peer_loss+=!peer.resv_valid&&(peer.event_status&SPU_EVENT_LR)&&wakes_peer==wp+1&&wakes_self==ws;
        ls_word(&peer,0xbadbad00u);
        b=nx_atomic_command(&peer,MFC_PUTLLC_CMD);
        fail+=b&&peer.atomic_stat==1&&!peer.resv_valid&&be_read(line)==new_word;
        // Simulate an unannounced raw store; compare must fail even if reservation remains valid.
        nx_atomic_command(&ctx,MFC_GETLLAR_CMD);
        be_write(line+4,0x55550000u+t);
        ls_word(&ctx,0xccccccccu);
        a=nx_atomic_command(&ctx,MFC_PUTLLC_CMD);
        stale+=a&&ctx.atomic_stat==1&&!ctx.resv_valid&&be_read(line)==new_word&&be_read(line+4)==0x55550000u+t;
        a=nx_atomic_command(&ctx,MFC_GETLLAR_CMD);
        ls_word(&ctx,new_word+1);
        retry+=a&&nx_atomic_command(&ctx,MFC_PUTLLC_CMD)&&ctx.atomic_stat==0&&be_read(line)==new_word+1;
        nx_atomic_command(&ctx,MFC_GETLLAR_CMD);nx_atomic_command(&peer,MFC_GETLLAR_CMD);
        ls_word(&ctx,0xdddd0000u+t);
        a=nx_atomic_command(&ctx,MFC_PUTLLUC_CMD);
        uncond+=a&&ctx.atomic_stat==2&&!ctx.resv_valid&&!peer.resv_valid&&
            (ctx.event_status&SPU_EVENT_LR)&&(peer.event_status&SPU_EVENT_LR)&&
            wakes_self==ws+1&&wakes_peer==wp+2&&be_read(line)==0xdddd0000u+t;
        setup_atomic(&ctx,DMA_HOLES+4096);
        int hole=!nx_atomic_command(&ctx,MFC_GETLLAR_CMD)&&!ctx.resv_valid;
        setup_atomic(&ctx,line);ctx.mfc_eah=1;
        int high=!nx_atomic_command(&ctx,MFC_PUTLLC_CMD);
        setup_atomic(&ctx,line);ctx.mfc_lsa=SPU_LS_SIZE-16;
        int ls_bad=!nx_atomic_command(&ctx,MFC_GETLLAR_CMD);
        setup_atomic(&ctx,line+1);
        int align_bad=!nx_atomic_command(&ctx,MFC_GETLLAR_CMD);
        invalid+=hole&&high&&ls_bad&&align_bad&&ctx.atomic_stat==1&&be_read(line)==0xdddd0000u+t;
        spu_coh_unregister(&ctx);spu_coh_unregister(&peer);
        if(t==0)nx_log("atomic trial0 commit=%08x fail_status=1 unconditional=%08x wakes_self=%u wakes_peer=%u\n",new_word,be_read(line),wakes_self-ws,wakes_peer-wp);
    }
    nx_log("ATOMIC trials=16 snapshot=%u commit=%u peer_loss=%u failure=%u stale=%u retry=%u unconditional=%u invalid=%u LR_events=%lu\n",snap,commit,peer_loss,fail,stale,retry,uncond,invalid,g_spu_lr_raise-initial_events);
    int ok=1;
    ok &= check("ATOMIC_GETLLAR_SNAPSHOT",snap==16);
    ok &= check("ATOMIC_PUTLLC_COMMIT",commit==16);
    ok &= check("ATOMIC_PEER_LOST",peer_loss==16);
    ok &= check("ATOMIC_PUTLLC_FAILURE",fail==16);
    ok &= check("ATOMIC_STALE_COMPARE",stale==16);
    ok &= check("ATOMIC_RETRY",retry==16);
    ok &= check("ATOMIC_PUTLLUC",uncond==16);
    ok &= check("ATOMIC_INVALID_RANGE",invalid==16);
    ok &= check("ATOMIC_EVENTS",g_spu_lr_raise-initial_events==48);
    return ok;
}


// Two real host threads, deterministic contention on one guest cache line.
// All transactions use the conservative locked GETLLAR path for this build.
// This is not a test of the upstream lock-free snapshot optimization.
enum { PAIR_ROUNDS=64, PAIR_LINE=DMA_IN+0x400 };
struct PairStats { uint64_t tid; unsigned snapshots,wins,losses,retries,rounds,errors; };
static struct PairStats pair_stats[2];
static unsigned pair_arrived,pair_abort,pair_won[2];
extern int nx_run_pair(void);
extern void nx_pair_tick(void);
extern uint64_t nx_pair_tid(void);
static int pair_barrier(unsigned stage){
    __atomic_add_fetch(&pair_arrived,1,__ATOMIC_ACQ_REL);
    unsigned target=2u*stage;
    for(unsigned n=0;__atomic_load_n(&pair_arrived,__ATOMIC_ACQUIRE)<target;++n){
        if(__atomic_load_n(&pair_abort,__ATOMIC_ACQUIRE)||n>=5000){
            __atomic_store_n(&pair_abort,1,__ATOMIC_RELEASE);return 0;
        }
        nx_pair_tick();
    }
    return !__atomic_load_n(&pair_abort,__ATOMIC_ACQUIRE);
}
static void pair_fail(struct PairStats* p){
    ++p->errors;__atomic_store_n(&pair_abort,1,__ATOMIC_RELEASE);
}
void nx_pair_worker(unsigned i){
    spu_context* c=i?&peer:&ctx;
    struct PairStats* p=&pair_stats[i];
    p->tid=nx_pair_tid();
    if(!p->tid){pair_fail(p);return;}
    for(unsigned t=0;t<PAIR_ROUNDS;++t){
        unsigned stage=t*3;
        if(!nx_atomic_command(c,MFC_GETLLAR_CMD)||c->atomic_stat!=4||
            spu_ls_read32(c,0x200)!=2*t){pair_fail(p);return;}
        ++p->snapshots;
        ls_word(c,2*t+1);
        // Both contexts must have taken their snapshot before either commits.
        if(!pair_barrier(stage+1))return;
        if(!nx_atomic_command(c,MFC_PUTLLC_CMD)){pair_fail(p);return;}
        unsigned won=c->atomic_stat==0;
        if(!won&&c->atomic_stat!=1){pair_fail(p);return;}
        pair_won[i]=won;
        p->wins+=won;p->losses+=!won;
        if(!pair_barrier(stage+2))return;
        if(pair_won[0]+pair_won[1]!=1){pair_fail(p);return;}
        if(!won){
            if(!nx_atomic_command(c,MFC_GETLLAR_CMD)||c->atomic_stat!=4||
                spu_ls_read32(c,0x200)!=2*t+1){pair_fail(p);return;}
            ls_word(c,2*t+2);
            if(!nx_atomic_command(c,MFC_PUTLLC_CMD)||c->atomic_stat!=0){pair_fail(p);return;}
            ++p->retries;
        }
        if(!pair_barrier(stage+3))return;
        // The next round's first commit cannot start until BOTH reach its barrier.
        // Read under the actual upstream stripe lock for a synchronized check.
        spu_lockline_lock_ea(PAIR_LINE,128);
        uint32_t v=be_read(PAIR_LINE);
        spu_lockline_unlock_ea(PAIR_LINE,128);
        if(v!=2*t+2){pair_fail(p);return;}
        ++p->rounds;
    }
}
static int pair_test(void){
    int ok=check("PAIR_LS_MAP",vm_spu_ls_map(1)==CELL_OK);
    if(!ok)return 0;
    spu_context_init(&ctx,0);ctx.ls=vm_spu_ls_host_ptr(0);
    spu_context_init(&peer,1);peer.ls=vm_spu_ls_host_ptr(1);
    setup_atomic(&ctx,PAIR_LINE);setup_atomic(&peer,PAIR_LINE);
    for(unsigned i=0;i<32;++i)be_write(PAIR_LINE+4*i,i?0xa5a50000u+i:0);
    // Prime the same-line registry and all lazy knobs before creating threads.
    // Drop these reservations so there is no first-round spurious event.
    nx_atomic_command(&ctx,MFC_GETLLAR_CMD);nx_atomic_command(&peer,MFC_GETLLAR_CMD);
    spu_lockline_lock_ea(PAIR_LINE,128);
    ctx.resv_valid=peer.resv_valid=0;
    spu_lockline_unlock_ea(PAIR_LINE,128);
    unsigned long before=g_spu_lr_raise;
    unsigned before_self=wakes_self,before_peer=wakes_peer;
    nx_log("arming pair: %u forced same-line collisions, locked snapshots\n",PAIR_ROUNDS);
    int launched=nx_run_pair();
    unsigned wins=0,losses=0,retries=0,snapshots=0;
    for(unsigned i=0;i<2;++i){
        const struct PairStats* p=&pair_stats[i];
        nx_log("pair worker=%u tid=%" PRIu64 " snapshots=%u wins=%u losses=%u retries=%u rounds=%u errors=%u\n",
            i,p->tid,p->snapshots,p->wins,p->losses,p->retries,p->rounds,p->errors);
        wins+=p->wins;losses+=p->losses;retries+=p->retries;snapshots+=p->snapshots;
    }
    uint32_t final=be_read(PAIR_LINE);
    int unchanged=1;for(unsigned i=1;i<32;++i)unchanged &= be_read(PAIR_LINE+4*i)==0xa5a50000u+i;
    nx_log("PAIR rounds=%u wins=%u losses=%u retries=%u snapshots=%u final=%u expected=%u LR_events=%lu barriers=%u abort=%u\n",
        PAIR_ROUNDS,wins,losses,retries,snapshots,final,2u*PAIR_ROUNDS,g_spu_lr_raise-before,pair_arrived,pair_abort);
    ok &= check("PAIR_THREADS",launched&&pair_stats[0].tid&&pair_stats[1].tid&&pair_stats[0].tid!=pair_stats[1].tid);
    ok &= check("PAIR_RENDEZVOUS",!pair_abort&&pair_arrived==6u*PAIR_ROUNDS&&pair_stats[0].rounds==PAIR_ROUNDS&&pair_stats[1].rounds==PAIR_ROUNDS&&!pair_stats[0].errors&&!pair_stats[1].errors);
    ok &= check("PAIR_SNAPSHOTS",snapshots==2u*PAIR_ROUNDS);
    ok &= check("PAIR_FORCED_CONFLICTS",wins==PAIR_ROUNDS&&losses==PAIR_ROUNDS);
    ok &= check("PAIR_RETRIES",retries==PAIR_ROUNDS);
    ok &= check("PAIR_NO_LOST_UPDATES",final==2u*PAIR_ROUNDS&&unchanged);
    ok &= check("PAIR_LR_EVENTS",g_spu_lr_raise-before==PAIR_ROUNDS&&wakes_self-before_self==pair_stats[0].losses&&wakes_peer-before_peer==pair_stats[1].losses);
    spu_coh_unregister(&ctx);spu_coh_unregister(&peer);
    return ok;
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
    if(ok)ok &= coherence_test();
    if(ok)ok &= atomic_test();
    if(ok)ok &= pair_test();
    vm_shutdown();ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    return ok;
}
