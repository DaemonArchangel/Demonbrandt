// Asset-free M1b1: transfer-backed page lifetime and permissions.
// No deliberate CPU exception, no kernel patches, no guest executable.
#include <switch.h>
#include <array>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
namespace {
constexpr uintptr_t span=0x100000000ULL;
constexpr size_t page=0x1000;
FILE* file=nullptr;
void log(const char* fmt,...){
    va_list a,b;va_start(a,fmt);va_copy(b,a);
    std::vprintf(fmt,a);if(file){std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);
}
const char* verdict(bool ok){return ok?"PASS":"FAIL";}
bool query(uintptr_t addr,MemoryInfo& m){
    u32 pi=0;Result rc=svcQueryMemory(&m,&pi,addr);
    log("query %016" PRIxPTR " rc=%08x type=%u perm=%u attr=%u\n",addr,unsigned(rc),unsigned(m.type),unsigned(m.perm),unsigned(m.attr));
    return R_SUCCEEDED(rc);
}
bool is(uintptr_t addr,u32 type,u32 perm){
    MemoryInfo m{};return query(addr,m)&&m.type==type&&m.perm==perm;
}
struct Slot{
    uintptr_t off;
    void* src=nullptr;
    Handle handle=INVALID_HANDLE;
    bool mapped=false;
};
bool map(uintptr_t base,Slot& s){
    if(!is(base+s.off,MemType_Unmapped,Perm_None))return false;
    Result rc=svcMapTransferMemory(s.handle,reinterpret_cast<void*>(base+s.off),page,Perm_Rw);
    log("map %08" PRIxPTR " rc=%08x\n",s.off,unsigned(rc));
    if(R_FAILED(rc))return false;
    s.mapped=true;
    return is(base+s.off,MemType_TransferMem,Perm_Rw);
}
bool unmap(uintptr_t base,Slot& s){
    Result rc=svcUnmapTransferMemory(s.handle,reinterpret_cast<void*>(base+s.off),page);
    log("unmap %08" PRIxPTR " rc=%08x\n",s.off,unsigned(rc));
    if(R_FAILED(rc))return false;
    s.mapped=false;
    return is(base+s.off,MemType_Unmapped,Perm_None);
}
bool setup(uintptr_t base,Slot& s){
    s.src=memalign(page,page);
    if(!s.src||!is(reinterpret_cast<uintptr_t>(s.src),MemType_Heap,Perm_Rw))return false;
    *static_cast<uint32_t*>(s.src)=0x13570000u^uint32_t(s.off);
    Result rc=svcCreateTransferMemory(&s.handle,s.src,page,Perm_Rw);
    log("create %08" PRIxPTR " rc=%08x\n",s.off,unsigned(rc));
    if(R_FAILED(rc)){s.handle=INVALID_HANDLE;return false;}
    return map(base,s);
}
bool run(){
    if(!envIsSyscallHinted(0x15)||!envIsSyscallHinted(0x51)||!envIsSyscallHinted(0x52))return false;
    virtmemLock();void* raw=virtmemFindAslr(span*2,page);
    uintptr_t base=(reinterpret_cast<uintptr_t>(raw)+span-1)&~(span-1);
    auto* reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(base),span):nullptr;
    virtmemUnlock();
    log("arena=%016" PRIxPTR " reserve=%s\n",base,verdict(reservation!=nullptr));
    if(!reservation)return false;
    // Page zero is intentionally tested: boot_main documents null-object writes.
    // Leave a genuine unmapped guard at 0xd0000000 between no other allocations.
    std::array<Slot,4> slots{{{0},{0x40000000},{0x40001000},{0xd0001000}}};
    bool ok=true;
    for(auto& s:slots){if(!setup(base,s)){ok=false;break;}}
    if(ok){
        for(auto& s:slots){
            auto* p=reinterpret_cast<volatile uint32_t*>(base+s.off);
            ok &= *p==(0x13570000u^uint32_t(s.off));
            *p=0xaabb0000u^uint32_t(s.off);
        }
        ok &= is(base+0xd0000000,MemType_Unmapped,Perm_None);
        // Upstream GUEST_EA relies on low 32 bits of a host pointer.
        for(auto& s:slots)ok &= uint32_t(base+s.off)==uint32_t(s.off);
        log("ZERO_GUARD_EA=%s\n",verdict(ok));
    }
    if(ok){
        auto& s=slots[1];uintptr_t addr=base+s.off;
        if(envIsSyscallHinted(0x02)){
            for(u32 perm: {u32(Perm_R),u32(Perm_None)}){
                Result rc=svcSetMemoryPermission(reinterpret_cast<void*>(addr),page,perm);
                log("protect perm=%u rc=%08x\n",perm,unsigned(rc));
                if(R_FAILED(rc)){
                    log("REPROTECT_%s=UNSUPPORTED\n",perm==Perm_R?"RO":"NONE");
                    if(!is(addr,MemType_TransferMem,Perm_Rw)){ok=false;break;}
                    continue;
                }
                bool matched=is(addr,MemType_TransferMem,perm);
                Result restore=svcSetMemoryPermission(reinterpret_cast<void*>(addr),page,Perm_Rw);
                log("restore rw rc=%08x\n",unsigned(restore));
                bool restored=R_SUCCEEDED(restore)&&is(addr,MemType_TransferMem,Perm_Rw);
                log("REPROTECT_%s=%s\n",perm==Perm_R?"RO":"NONE",verdict(matched&&restored));
                if(!matched||!restored){ok=false;break;}
            }
        }else log("REPROTECT=NOT_HINTED\n");
        // No data access after a permission transition unless RW is confirmed.
        if(ok){
            bool remap=true;
            auto* p=reinterpret_cast<volatile uint32_t*>(addr);
            auto* adjacent=reinterpret_cast<volatile uint32_t*>(base+slots[2].off);
            for(unsigned n=0;n<16;++n){
                if(!unmap(base,s)){remap=false;break;}
                if(!is(base+slots[2].off,MemType_TransferMem,Perm_Rw)||
                   *adjacent!=(0xaabb0000u^uint32_t(slots[2].off))){remap=false;break;}
                if(!map(base,s)){remap=false;break;}
                if(*p!=(0xaabb0000u^uint32_t(s.off))){remap=false;break;}
            }
            log("UNMAP_REMAP=%s\n",verdict(remap));ok &= remap;
        }
    }
    bool cleanup=true;
    for(auto it=slots.rbegin();it!=slots.rend();++it){
        auto& s=*it;bool safe=true;
        if(s.mapped)safe=unmap(base,s);
        if(safe&&s.handle!=INVALID_HANDLE){
            Result rc=svcCloseHandle(s.handle);log("close rc=%08x\n",unsigned(rc));safe=R_SUCCEEDED(rc);
        }
        if(safe&&s.src){
            safe=is(reinterpret_cast<uintptr_t>(s.src),MemType_Heap,Perm_Rw);
            if(safe&&ok)ok &= *static_cast<volatile uint32_t*>(s.src)==(0xaabb0000u^uint32_t(s.off));
            if(safe)std::free(s.src);
        }
        cleanup &= safe;
    }
    if(cleanup){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    log("CLEANUP=%s\n",verdict(cleanup));
    return ok&&cleanup;
}
}
int main(){
    consoleInit(nullptr);file=std::fopen("sdmc:/switch/demonbrandt-protection.log","w");
    bool logging=file!=nullptr;
    log("Demonbrandt M1b1 | transfer page protection\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),verdict(logging));
    bool pass=run()&&logging;
    log("M1B1_RESULT=%s\nREPROTECT unsupported is diagnostic; no deliberate faults or game.\nPress + to exit.\n",verdict(pass));
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
