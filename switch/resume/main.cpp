// M1b3: exact single-thread retry of known synthetic data-abort instructions.
#include <switch.h>
#include <cstddef>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
extern "C" {
alignas(16) unsigned char des_saved[832]{};
alignas(16) unsigned char des_stack[65536]{};
volatile uint32_t des_state=0;
extern char des_read_pc[],des_write_pc[];
void des_trial(void*,const uint64_t*,uint64_t*,unsigned);
[[noreturn]] void des_resume_trap();
[[noreturn]] void des_dispatch();
}
static_assert(offsetof(ThreadExceptionFrameA64,elr_el1)==88);
static_assert(offsetof(ThreadExceptionFrameA64,pstate)==96);
static_assert(offsetof(ThreadExceptionFrameA64,esr)==108);
static_assert(offsetof(ThreadExceptionFrameA64,far)==112);
namespace {
constexpr uintptr_t span=0x100000000ULL;
constexpr size_t page=0x1000;
FILE* file=nullptr;
uintptr_t guest=0,expected_pc=0;
Handle handle=INVALID_HANDLE;
unsigned expected_write=0;
volatile unsigned count=0;
volatile Result map_rc=0;
volatile bool mapped=false;
void log(const char* fmt,...){
    va_list a,b;va_start(a,fmt);va_copy(b,a);
    std::vprintf(fmt,a);if(file){std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);
}
const char* verdict(bool ok){return ok?"PASS":"FAIL";}
bool is(uintptr_t addr,u32 type,u32 perm){
    MemoryInfo m{};u32 pi=0;Result rc=svcQueryMemory(&m,&pi,addr);
    log("query %016" PRIxPTR " rc=%08x type=%u perm=%u\n",addr,unsigned(rc),unsigned(m.type),unsigned(m.perm));
    return R_SUCCEEDED(rc)&&m.type==type&&m.perm==perm;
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
    guest=base+0x40000000;
    void* source=memalign(page,page);
    bool ok=source&&is(reinterpret_cast<uintptr_t>(source),MemType_Heap,Perm_Rw);
    if(ok){
        *static_cast<uint32_t*>(source)=0x13572468u;
        Result rc=svcCreateTransferMemory(&handle,source,page,Perm_Rw);
        log("create rc=%08x\n",unsigned(rc));ok=R_SUCCEEDED(rc);
        if(!ok)handle=INVALID_HANDLE;
    }
    uint32_t expected_word=0x13572468u;
    for(unsigned trial=0;ok&&trial<16;++trial){
        alignas(16) uint64_t expected[66],actual[72]{};
        for(unsigned i=0;i<64;++i)expected[i]=0x7ff1234589abc000ULL+trial*128+i;
        expected[64]=(trial%4)*0x400000u;
        expected[65]=1;
        expected_write=trial%2;
        expected_pc=reinterpret_cast<uintptr_t>(expected_write?des_write_pc:des_read_pc);
        if(!is(guest,MemType_Unmapped,Perm_None)){ok=false;break;}
        log("arming trial=%u %s pc=%016" PRIxPTR "\n",trial,expected_write?"write":"read",expected_pc);
        des_state=1;
        des_trial(reinterpret_cast<void*>(guest),expected,actual,expected_write);
        bool resumed=des_state==0&&mapped&&count==trial+1&&R_SUCCEEDED(map_rc);
        bool simd=true;
        for(unsigned i=0;i<66;++i){
            if(actual[i]!=expected[i]){
                log("register mismatch word=%u expected=%016" PRIx64 " actual=%016" PRIx64 "\n",i,expected[i],actual[i]);simd=false;
            }
        }
        bool gpr=actual[66]==0x60000000&&actual[67]==0x1909&&actual[68]==0x1917&&actual[69]==0x1919&&actual[70]==0x1928;
        if(expected_write)expected_word=0x4567;
        bool data=actual[71]==expected_word&&is(guest,MemType_TransferMem,Perm_Rw);
        if(data)data=*reinterpret_cast<volatile uint32_t*>(guest)==expected_word;
        log("trial=%u retry=%s SIMD_FP=%s GPR_NZCV=%s data=%s\n",trial,verdict(resumed),verdict(simd),verdict(gpr),verdict(data));
        ok=resumed&&simd&&gpr&&data;
        if(mapped){
            Result rc=svcUnmapTransferMemory(handle,reinterpret_cast<void*>(guest),page);
            log("unmap rc=%08x\n",unsigned(rc));
            if(R_SUCCEEDED(rc))mapped=false;
            ok &= R_SUCCEEDED(rc);
        }
    }
    bool clean=!mapped;
    if(clean&&handle!=INVALID_HANDLE){Result rc=svcCloseHandle(handle);log("close rc=%08x\n",unsigned(rc));clean=R_SUCCEEDED(rc);}
    if(clean&&source){
        clean=is(reinterpret_cast<uintptr_t>(source),MemType_Heap,Perm_Rw);
        if(clean){if(ok)ok=*static_cast<uint32_t*>(source)==expected_word;std::free(source);}
    }
    if(clean){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    log("retry_count=%u cleanup=%s\n",unsigned(count),verdict(clean));
    return ok&&clean&&count==16;
}
}
extern "C" [[noreturn]] void des_dispatch(){
    // Private exception stack, exactly one armed main-thread fault. No stdio or heap.
    auto* frame=reinterpret_cast<const ThreadExceptionFrameA64*>(des_saved);
    uint32_t ec=frame->esr>>26;
    if(des_state!=2||frame->far!=guest||frame->elr_el1!=expected_pc||
       (ec!=0x24&&ec!=0x25)||((frame->esr>>6)&1u)!=expected_write){
        svcBreak(BreakReason_Panic,0,0);for(;;){}
    }
    map_rc=svcMapTransferMemory(handle,reinterpret_cast<void*>(guest),page,Perm_Rw);
    if(R_FAILED(map_rc)){svcBreak(BreakReason_Panic,0,0);for(;;){}}
    mapped=true;count=count+1;
    svcSleepThread(1);
    asm volatile("movi v0.2d,#0\n movi v31.2d,#0\n msr fpcr,xzr\n msr fpsr,xzr":::"v0","v31","memory");
    des_resume_trap();
}
int main(){
    consoleInit(nullptr);file=std::fopen("sdmc:/switch/demonbrandt-resume.log","w");
    bool logging=file!=nullptr;
    log("Demonbrandt M1b3 | transparent single-thread retry\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),verdict(logging));
    bool pass=logging&&run();
    log("M1B3_RETRY_RESULT=%s\nNo concurrent faults, general decoder, RO enforcement, GPU or game.\nPress + to exit.\n",verdict(pass));
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
