// M1b4: concurrent synthetic data-abort retry, three fixed worker slots.
// Not a generic production handler: one registered page and one slot per worker.
#include <switch.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <malloc.h>
extern "C" {
alignas(16) unsigned char des_saved[3][1024]{};
alignas(16) unsigned char des_stacks[3][65536]{};
alignas(4) std::atomic<uint32_t> des_states[3]{};
uintptr_t des_guest_start=0;
extern char des_read_pc[],des_write_pc[];
void des_trial(void*,const uint64_t*,uint64_t*,unsigned);
[[noreturn]] void des_resume_trap(unsigned);
[[noreturn]] void des_dispatch(unsigned);
}
static_assert(sizeof(std::atomic<uint32_t>)==4 && std::atomic<uint32_t>::is_always_lock_free);
static_assert(offsetof(ThreadExceptionFrameA64,elr_el1)==88);
static_assert(offsetof(ThreadExceptionFrameA64,pstate)==96);
static_assert(offsetof(ThreadExceptionFrameA64,esr)==108);
static_assert(offsetof(ThreadExceptionFrameA64,far)==112);
namespace {
constexpr unsigned workers=3,trials=16;
constexpr uintptr_t span=0x100000000ULL;
constexpr size_t page=0x1000;
FILE* file=nullptr;
struct Worker {
    void* source=nullptr;
    Handle handle=INVALID_HANDLE;
    uint64_t tid=0;
    unsigned trial=0,write=0,count=0;
    uint32_t expected_word=0;
    Result map_rc=0;
    bool mapped=false,passed=true;
    unsigned simd_pass=0,gpr_pass=0,data_pass=0,retry_pass=0;
};
std::array<Worker,workers> slots{};
std::atomic<unsigned> arrived{0},active{0},peak{0};
std::atomic<bool> start{false},cancel{false};
void log(const char* fmt,...){
    va_list a,b;va_start(a,fmt);va_copy(b,a);
    std::vprintf(fmt,a);if(file){std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);
}
const char* verdict(bool ok){return ok?"PASS":"FAIL";}
uintptr_t address(unsigned i){return des_guest_start+page*i;}
bool is(uintptr_t addr,u32 type,u32 perm){
    MemoryInfo m{};u32 pi=0;Result rc=svcQueryMemory(&m,&pi,addr);
    return R_SUCCEEDED(rc)&&m.type==type&&m.perm==perm;
}
[[noreturn]] void fatal(){svcBreak(BreakReason_Panic,0,0);for(;;){}}
void worker(unsigned i){
    auto& w=slots[i];
    while(!start.load(std::memory_order_acquire))std::this_thread::yield();
    if(cancel.load())return;
    u64 tid=0;
    if(R_FAILED(svcGetThreadId(&tid,CUR_THREAD_HANDLE))){w.passed=false;cancel.store(true);return;}
    w.tid=tid;
    for(unsigned trial=0;trial<trials;++trial){
        if(cancel.load()){w.passed=false;break;}
        alignas(16) uint64_t expected[66],actual[72]{};
        for(unsigned n=0;n<64;++n)expected[n]=0x7ff1234589abc000ULL+i*0x10000+trial*128+n;
        expected[64]=((trial+i)%4)*0x400000u;expected[65]=1;
        w.trial=trial;w.write=(trial+i)%2;
        if(!is(address(i),MemType_Unmapped,Perm_None)){w.passed=false;cancel.store(true);break;}
        des_states[i].store(1,std::memory_order_release);
        des_trial(reinterpret_cast<void*>(address(i)),expected,actual,w.write);
        bool retry=des_states[i].load(std::memory_order_acquire)==0&&w.mapped&&w.count==trial+1&&R_SUCCEEDED(w.map_rc);
        bool simd=true;
        for(unsigned n=0;n<66;++n)simd &= actual[n]==expected[n];
        bool gpr=actual[66]==0x60000000&&actual[67]==0x1909&&actual[68]==0x1917&&actual[69]==0x1919&&actual[70]==0x1928;
        if(w.write)w.expected_word=0x4567;
        bool data=actual[71]==w.expected_word&&is(address(i),MemType_TransferMem,Perm_Rw);
        if(data)data=*reinterpret_cast<volatile uint32_t*>(address(i))==w.expected_word;
        w.retry_pass+=retry;w.simd_pass+=simd;w.gpr_pass+=gpr;w.data_pass+=data;
        w.passed &= retry&&simd&&gpr&&data;
        if(w.mapped){
            Result rc=svcUnmapTransferMemory(w.handle,reinterpret_cast<void*>(address(i)),page);
            if(R_SUCCEEDED(rc))w.mapped=false;
            else {w.passed=false;cancel.store(true);break;}
        }
        // Register mismatches do not break the rendezvous. Finish all waves.
    }
}
bool run(){
    if(!envIsSyscallHinted(0x15)||!envIsSyscallHinted(0x51)||!envIsSyscallHinted(0x52)||!envIsSyscallHinted(0x28))return false;
    u64 debug=0;Result dr=svcGetInfo(&debug,InfoType_DebuggerAttached,0,0);
    log("debugger rc=%08x attached=%" PRIu64 "\n",unsigned(dr),uint64_t(debug));
    if(R_FAILED(dr)||debug)return false;
    virtmemLock();void* raw=virtmemFindAslr(span*2,page);
    uintptr_t base=(reinterpret_cast<uintptr_t>(raw)+span-1)&~(span-1);
    auto* reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(base),span):nullptr;
    virtmemUnlock();
    log("arena=%016" PRIxPTR " reserve=%s\n",base,verdict(reservation!=nullptr));
    if(!reservation)return false;
    des_guest_start=base+0x40000000;
    bool ok=true;
    for(unsigned i=0;i<workers;++i){
        auto& w=slots[i];
        w.source=memalign(page,page);
        if(!w.source||!is(reinterpret_cast<uintptr_t>(w.source),MemType_Heap,Perm_Rw)){ok=false;break;}
        w.expected_word=0x13572468u+i;
        *static_cast<uint32_t*>(w.source)=w.expected_word;
        Result rc=svcCreateTransferMemory(&w.handle,w.source,page,Perm_Rw);
        log("slot=%u source=%p guest=%016" PRIxPTR " create=%08x\n",i,w.source,address(i),unsigned(rc));
        if(R_FAILED(rc)){w.handle=INVALID_HANDLE;ok=false;break;}
    }
    if(ok){
        std::array<std::jthread,workers> threads;
        try{for(unsigned i=0;i<workers;++i)threads[i]=std::jthread(worker,i);}
        catch(const std::exception& e){log("thread creation failed: %s\n",e.what());cancel.store(true);ok=false;}
        log("arming %u workers x %u trials; forced overlapping handlers\n",workers,trials);
        start.store(true,std::memory_order_release);
        for(auto& t:threads)if(t.joinable())t.join();
        for(unsigned i=0;i<workers;++i){
            auto& w=slots[i];
            log("worker=%u tid=%" PRIu64 " retry=%u SIMD_FP=%u GPR_NZCV=%u data=%u faults=%u %s\n",
                i,w.tid,w.retry_pass,w.simd_pass,w.gpr_pass,w.data_pass,w.count,verdict(w.passed&&w.count==trials));
            ok &= w.passed&&w.count==trials&&w.retry_pass==trials&&w.simd_pass==trials&&w.gpr_pass==trials&&w.data_pass==trials;
        }
        ok &= !cancel.load()&&arrived.load()==workers*trials&&active.load()==0&&peak.load()==workers;
    }
    bool clean=true;
    for(unsigned i=0;i<workers;++i){
        auto& w=slots[i];bool safe=true;
        if(w.mapped){
            Result rc=svcUnmapTransferMemory(w.handle,reinterpret_cast<void*>(address(i)),page);
            log("cleanup unmap %u rc=%08x\n",i,unsigned(rc));safe=R_SUCCEEDED(rc);
        }
        if(safe&&w.handle!=INVALID_HANDLE){
            Result rc=svcCloseHandle(w.handle);log("close %u rc=%08x\n",i,unsigned(rc));safe=R_SUCCEEDED(rc);
        }
        if(safe&&w.source){
            safe=is(reinterpret_cast<uintptr_t>(w.source),MemType_Heap,Perm_Rw);
            if(safe){if(ok)ok &= *static_cast<uint32_t*>(w.source)==w.expected_word;std::free(w.source);}
        }
        clean &= safe;
    }
    if(clean){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    log("total_faults=%u peak_concurrent_handlers=%u active_after=%u cleanup=%s\n",arrived.load(),peak.load(),active.load(),verdict(clean));
    return ok&&clean;
}
}
extern "C" [[noreturn]] void des_dispatch(unsigned i){
    if(i>=workers)fatal();
    auto& w=slots[i];
    auto* f=reinterpret_cast<const ThreadExceptionFrameA64*>(des_saved[i]);
    uint32_t ec=f->esr>>26;
    uintptr_t pc=reinterpret_cast<uintptr_t>(w.write?des_write_pc:des_read_pc);
    u64 tid=0;
    if(des_states[i].load(std::memory_order_acquire)!=2||f->far!=address(i)||f->elr_el1!=pc||
       (ec!=0x24&&ec!=0x25)||((f->esr>>6)&1u)!=w.write||
       R_FAILED(svcGetThreadId(&tid,CUR_THREAD_HANDLE))||tid!=w.tid)fatal();
    // The kernel exception-entry lock has already been released.
    // Force all three private handlers to overlap at every wave. Timeout rather than spin forever.
    unsigned n=active.fetch_add(1)+1;
    unsigned old=peak.load();
    while(old<n&&!peak.compare_exchange_weak(old,n)){}
    arrived.fetch_add(1);
    const unsigned target=(w.trial+1)*workers;
    for(unsigned waits=0;arrived.load()<target;++waits){
        if(cancel.load()||waits>=5000)fatal();
        svcSleepThread(1000000);
    }
    w.map_rc=svcMapTransferMemory(w.handle,reinterpret_cast<void*>(address(i)),page,Perm_Rw);
    if(R_FAILED(w.map_rc))fatal();
    w.mapped=true;++w.count;
    svcSleepThread(1);
    asm volatile("movi v0.2d,#0\n movi v31.2d,#0\n msr fpcr,xzr\n msr fpsr,xzr":::"v0","v31","memory");
    active.fetch_sub(1);
    des_resume_trap(i);
}
int main(){
    consoleInit(nullptr);file=std::fopen("sdmc:/switch/demonbrandt-concurrent.log","w");
    bool logging=file!=nullptr;
    log("Demonbrandt M1b4 | three concurrent fault workers\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),verdict(logging));
    bool pass=logging&&run();
    log("M1B4_CONCURRENT_RESULT=%s\nFixed private slots only; no same-page contention, general decoder, RO enforcement, GPU or game.\nPress + to exit.\n",verdict(pass));
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
