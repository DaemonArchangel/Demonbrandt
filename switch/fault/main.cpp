// M1b2: bounded, single-thread checkpoint recovery from synthetic data aborts.
// No transparent instruction resume, no general exception dispatcher.
#include <switch.h>
#include <csetjmp>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
extern "C" {
alignas(16) u8 __nx_exception_stack[64*1024];
u64 __nx_exception_stack_size=sizeof(__nx_exception_stack);
uint32_t des_load(const void*);
void des_store(void*,uint32_t);
extern char des_load_pc[],des_store_pc[];
}
asm(".pushsection .text.des_fault_leaf,\"ax\",%progbits\n"
    ".balign 4\n.global des_load\n.type des_load,%function\n"
    "des_load:\n.global des_load_pc\ndes_load_pc:\nldr w0,[x0]\nret\n"
    ".size des_load,.-des_load\n"
    ".balign 4\n.global des_store\n.type des_store,%function\n"
    "des_store:\n.global des_store_pc\ndes_store_pc:\nstr w1,[x0]\nret\n"
    ".size des_store,.-des_store\n.popsection\n");
namespace {
constexpr uintptr_t span=0x100000000ULL;
constexpr size_t page=0x1000;
FILE* file=nullptr;
std::jmp_buf checkpoint;
volatile bool armed=false;
volatile uintptr_t expected_far=0,expected_pc=0,observed_far=0,observed_pc=0;
volatile uint32_t expected_write=0,observed_esr=0,observed_desc=0,fault_count=0;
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
// Only POD locals, no RAII objects or locks across the checkpoint.
// The handler records the exact expected leaf fault then returns via longjmp.
// Mapping and any logging happen on the normal stack, outside exception context.
bool expect_fault(uintptr_t addr,bool write){
    expected_far=addr;expected_pc=reinterpret_cast<uintptr_t>(write?des_store_pc:des_load_pc);
    expected_write=write?1u:0u;
    observed_far=0;observed_pc=0;observed_esr=0;observed_desc=0;
    log("arming %s far=%016" PRIxPTR " pc=%016" PRIxPTR "\n",write?"write":"read",addr,uintptr_t(expected_pc));
    if(setjmp(checkpoint)==0){
        armed=true;
        if(write)des_store(reinterpret_cast<void*>(addr),0xabcdef01u);
        else (void)des_load(reinterpret_cast<const void*>(addr));
        armed=false;
        log("FAULT_NOT_DELIVERED\n");
        return false;
    }
    armed=false;
    bool ok=observed_far==expected_far&&observed_pc==expected_pc&&((observed_esr>>6)&1u)==expected_write;
    log("captured far=%016" PRIxPTR " pc=%016" PRIxPTR " esr=%08x desc=%08x %s\n",
        uintptr_t(observed_far),uintptr_t(observed_pc),uint32_t(observed_esr),uint32_t(observed_desc),verdict(ok));
    return ok;
}
bool run(){
    if(!envIsSyscallHinted(0x15)||!envIsSyscallHinted(0x51)||!envIsSyscallHinted(0x52)||!envIsSyscallHinted(0x28)){
        log("FAULT_BLOCKED: missing syscall hint\n");return false;
    }
    u64 debug=0;
    Result dr=svcGetInfo(&debug,InfoType_DebuggerAttached,0,0);
    log("debugger rc=%08x attached=%" PRIu64 "\n",unsigned(dr),uint64_t(debug));
    if(R_FAILED(dr)||debug){log("FAULT_BLOCKED: debugger state\n");return false;}
    virtmemLock();void* raw=virtmemFindAslr(span*2,page);
    uintptr_t base=(reinterpret_cast<uintptr_t>(raw)+span-1)&~(span-1);
    auto* reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(base),span):nullptr;
    virtmemUnlock();
    log("arena=%016" PRIxPTR " reserve=%s\n",base,verdict(reservation!=nullptr));
    if(!reservation)return false;
    const uintptr_t addr=base+0x40000000,guard=base+0xd0000000;
    void* source=memalign(page,page);
    Handle handle=INVALID_HANDLE;bool mapped=false;
    bool ok=source&&is(reinterpret_cast<uintptr_t>(source),MemType_Heap,Perm_Rw);
    if(ok){
        *static_cast<uint32_t*>(source)=0x13572468u;
        Result rc=svcCreateTransferMemory(&handle,source,page,Perm_Rw);
        log("create rc=%08x\n",unsigned(rc));
        ok=R_SUCCEEDED(rc);
        if(!ok)handle=INVALID_HANDLE;
    }
    auto map=[&](){
        Result rc=svcMapTransferMemory(handle,reinterpret_cast<void*>(addr),page,Perm_Rw);
        log("map rc=%08x\n",unsigned(rc));
        if(R_FAILED(rc))return false;
        mapped=true;return is(addr,MemType_TransferMem,Perm_Rw);
    };
    auto unmap=[&](){
        Result rc=svcUnmapTransferMemory(handle,reinterpret_cast<void*>(addr),page);
        log("unmap rc=%08x\n",unsigned(rc));
        if(R_FAILED(rc))return false;
        mapped=false;return is(addr,MemType_Unmapped,Perm_None);
    };
    if(ok){
        ok=is(addr,MemType_Unmapped,Perm_None)&&expect_fault(addr,false)&&map();
        if(ok)ok=des_load(reinterpret_cast<void*>(addr))==0x13572468u;
        log("READ_FAULT_CHECKPOINT=%s\n",verdict(ok));
    }
    if(ok){
        ok=unmap()&&expect_fault(addr,true)&&map();
        if(ok){
            des_store(reinterpret_cast<void*>(addr),0xabcdef01u);
            ok=des_load(reinterpret_cast<void*>(addr))==0xabcdef01u;
        }
        log("WRITE_FAULT_CHECKPOINT=%s\n",verdict(ok));
    }
    if(ok){
        ok=is(guard,MemType_Unmapped,Perm_None)&&expect_fault(guard,false)&&is(guard,MemType_Unmapped,Perm_None);
        log("GUARD_FAULT_CHECKPOINT=%s\n",verdict(ok));
    }
    bool clean=true;
    if(mapped)clean=unmap();
    if(clean&&handle!=INVALID_HANDLE){
        Result rc=svcCloseHandle(handle);log("close rc=%08x\n",unsigned(rc));clean=R_SUCCEEDED(rc);
    }
    if(clean&&source){
        clean=is(reinterpret_cast<uintptr_t>(source),MemType_Heap,Perm_Rw);
        if(clean){if(ok)ok=*static_cast<uint32_t*>(source)==0xabcdef01u;std::free(source);}
    }
    if(clean){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    log("fault_count=%u cleanup=%s\n",uint32_t(fault_count),verdict(clean));
    return ok&&clean&&fault_count==3;
}
}
extern "C" void __libnx_exception_handler(ThreadExceptionDump* ctx){
    // Never accept arbitrary faults. Returning invokes libnx's fatal path.
    if(!armed||!ctx)return;
    const uint32_t esr=ctx->esr,ec=esr>>26;
    if((ec!=0x24&&ec!=0x25)||ctx->far.x!=expected_far||ctx->pc.x!=expected_pc||
       ((esr>>6)&1u)!=expected_write)return;
    observed_far=ctx->far.x;observed_pc=ctx->pc.x;observed_esr=esr;observed_desc=ctx->error_desc;
    fault_count=fault_count+1;armed=false;
    std::longjmp(checkpoint,1);
}
int main(){
    consoleInit(nullptr);file=std::fopen("sdmc:/switch/demonbrandt-fault.log","w");
    bool logging=file!=nullptr;
    log("Demonbrandt M1b2 | controlled fault checkpoint\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),verdict(logging));
    bool pass=logging&&run();
    log("M1B2_CHECKPOINT_RESULT=%s\nNo transparent resume, SIMD preservation, concurrent faults, GPU or game tested.\nPress + to exit.\n",verdict(pass));
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
