// Asset-free M1a2. Test existing loader heap pages as sparse guest backing.
#include <switch.h>
#include <array>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>

namespace {
constexpr uintptr_t span=0x100000000ULL;
constexpr size_t page=0x1000, mib=1024*1024;
FILE* file=nullptr;
void log(const char* fmt, ...) {
    va_list a,b; va_start(a,fmt); va_copy(b,a);
    std::vprintf(fmt,a);
    if(file) {std::vfprintf(file,fmt,b);std::fflush(file);}
    va_end(b);va_end(a);
}
const char* verdict(bool ok){return ok?"PASS":"FAIL";}
void memory(const char* tag){
    u64 total=0,used=0;
    Result a=svcGetInfo(&total,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0);
    Result b=svcGetInfo(&used,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0);
    log("%s total=%" PRIu64 " used=%" PRIu64 " rc=%08x/%08x\n",tag,uint64_t(total),uint64_t(used),unsigned(a),unsigned(b));
}
bool query(uintptr_t addr,u32 type,u32 perm){
    MemoryInfo m{};u32 pi=0;
    Result rc=svcQueryMemory(&m,&pi,addr);
    log("query %016" PRIxPTR " rc=%08x type=%u perm=%u attr=%u\n",addr,unsigned(rc),unsigned(m.type),unsigned(m.perm),unsigned(m.attr));
    return R_SUCCEEDED(rc)&&m.type==type&&m.perm==perm;
}
struct Region {
    const char* name;
    uintptr_t offset;
    size_t size;
    void* source=nullptr;
    Handle handle=INVALID_HANDLE;
    bool mapped=false;
};
uint32_t value(size_t r,size_t n){return 0x5a370000u^(uint32_t(r)<<24)^uint32_t(n);}
template<size_t N>
bool scenario(uintptr_t base,std::array<Region,N>& regions,bool& cleanup){
    bool ok=true;
    for(size_t i=0;i<N;++i){
        auto& r=regions[i];uintptr_t dst=base+r.offset;
        log("region %s size=%zu guest=%08" PRIxPTR "\n",r.name,r.size,r.offset);
        if(!query(dst,MemType_Unmapped,Perm_None)||!query(dst+r.size-page,MemType_Unmapped,Perm_None)){ok=false;break;}
        r.source=memalign(page,r.size);
        log("heap allocation %p\n",r.source);
        if(!r.source){ok=false;break;}
        uintptr_t src=reinterpret_cast<uintptr_t>(r.source);
        if(!query(src,MemType_Heap,Perm_Rw)||!query(src+r.size-page,MemType_Heap,Perm_Rw)){ok=false;break;}
        auto* s=static_cast<volatile uint32_t*>(r.source);
        for(size_t p=0;p<r.size/page;++p){s[p*page/4]=value(i,p);s[(p+1)*page/4-1]=~value(i,p);}
        Result rc=svcCreateTransferMemory(&r.handle,r.source,r.size,Perm_Rw);
        log("create transfer rc=%08x\n",unsigned(rc));
        if(R_FAILED(rc)){r.handle=INVALID_HANDLE;ok=false;break;}
        rc=svcMapTransferMemory(r.handle,reinterpret_cast<void*>(dst),r.size,Perm_Rw);
        log("map transfer rc=%08x\n",unsigned(rc));
        if(R_FAILED(rc)){ok=false;break;}
        r.mapped=true;
        if(!query(dst,MemType_TransferMem,Perm_Rw)||!query(dst+r.size-page,MemType_TransferMem,Perm_Rw)){ok=false;break;}
        // Never touch owner view while locked unless its permission has been checked.
        auto* d=reinterpret_cast<volatile uint32_t*>(dst);
        bool intact=true;
        for(size_t p=0;p<r.size/page;++p){
            intact &= d[p*page/4]==value(i,p) && d[(p+1)*page/4-1]==~value(i,p);
            d[p*page/4]=value(i,p)^0xffffffffu;
        }
        log("initial backing %s=%s\n",r.name,verdict(intact));
        if(!intact){ok=false;break;}
        consoleUpdate(nullptr);
    }
    if(ok){
        for(size_t i=0;i<N;++i){
            auto& r=regions[i];auto* d=reinterpret_cast<volatile uint32_t*>(base+r.offset);
            bool intact=true;
            for(size_t p=0;p<r.size/page;++p) intact &= d[p*page/4]==(value(i,p)^0xffffffffu) && d[(p+1)*page/4-1]==~value(i,p);
            log("independent guest %s=%s\n",r.name,verdict(intact));ok &= intact;
        }
        ok &= query(base,MemType_Unmapped,Perm_None);
        ok &= query(base+0x80000000,MemType_Unmapped,Perm_None);
    }
    memory("before_cleanup");
    cleanup=true;
    for(size_t i=N;i-- >0;){
        auto& r=regions[i];bool safe=true;
        uintptr_t dst=base+r.offset;
        const bool was_mapped=r.mapped;
        if(r.mapped){
            Result rc=svcUnmapTransferMemory(r.handle,reinterpret_cast<void*>(dst),r.size);
            log("unmap %s rc=%08x\n",r.name,unsigned(rc));
            safe=R_SUCCEEDED(rc);
            if(safe) cleanup &= query(dst,MemType_Unmapped,Perm_None);
        }
        if(safe&&r.handle!=INVALID_HANDLE){
            Result rc=svcCloseHandle(r.handle);
            log("close %s rc=%08x\n",r.name,unsigned(rc));
            safe=R_SUCCEEDED(rc);
        }
        if(safe&&r.source){
            auto src=reinterpret_cast<uintptr_t>(r.source);
            safe=query(src,MemType_Heap,Perm_Rw)&&query(src+r.size-page,MemType_Heap,Perm_Rw);
            if(safe&&was_mapped&&ok){
                auto* s=static_cast<volatile uint32_t*>(r.source);bool intact=true;
                for(size_t p=0;p<r.size/page;++p) intact &= s[p*page/4]==(value(i,p)^0xffffffffu) && s[(p+1)*page/4-1]==~value(i,p);
                log("owner writeback %s=%s\n",r.name,verdict(intact));ok &= intact;
            }
            if(safe) std::free(r.source);
        }
        cleanup &= safe;
        if(!safe) log("CLEANUP_BLOCKED %s: retaining allocation/handle until process exit\n",r.name);
    }
    memory("after_cleanup");
    log("scenario contents=%s cleanup=%s\n",verdict(ok),verdict(cleanup));
    return ok&&cleanup;
}
bool run(){
    log("hints create=%d map=%d unmap=%d\n",int(envIsSyscallHinted(0x15)),int(envIsSyscallHinted(0x51)),int(envIsSyscallHinted(0x52)));
    if(!envIsSyscallHinted(0x15)||!envIsSyscallHinted(0x51)||!envIsSyscallHinted(0x52)){log("TRANSFER_BLOCKED: missing syscall hint\n");return false;}
    virtmemLock();
    void* raw=virtmemFindAslr(span*2,page);
    uintptr_t base=(reinterpret_cast<uintptr_t>(raw)+span-1)&~(span-1);
    auto* reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(base),span):nullptr;
    virtmemUnlock();
    log("aligned_base=%016" PRIxPTR " reservation=%s\n",base,verdict(reservation!=nullptr));
    if(!reservation)return false;
    std::array<Region,2> small{{{"page",0x10000,page},{"two_mib",0x40000000,2*mib}}};
    bool clean=false;
    bool pass=scenario(base,small,clean);
    log("TRANSFER_SMALL=%s\n",verdict(pass));
    if(pass){
        // A loader override is preallocated memory, not additional kernel headroom.
        // Require at least 1 GiB override for this ~690 MiB test; malloc checks each allocation.
        if(!envHasHeapOverride()||envGetHeapOverrideSize()<1024*mib){
            log("TRANSFER_BULK=BLOCKED: no >=1GiB loader heap\n");pass=false;
        }else{
            std::array<Region,5> bulk{{
                {"hle",0x20000000,2*mib},{"stack",0xd0000000,16*mib},
                {"sysmem",0x40000000,160*mib},{"rsx_local",0xc0000000,256*mib},
                {"main",0x10000,256*mib-0x10000}
            }};
            pass=scenario(base,bulk,clean);
            log("TRANSFER_BULK=%s\n",verdict(pass));
        }
    }else log("TRANSFER_BULK=NOT_TESTED\n");
    if(clean){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    return pass&&clean;
}
}
int main(){
    consoleInit(nullptr);
    file=std::fopen("sdmc:/switch/demonbrandt-heapback.log","w");
    const bool logging=file!=nullptr;
    log("Demonbrandt M1a2 | loader heap transfer memory\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),verdict(logging));
    log("heap_override=%d size=%" PRIu64 "\n",int(envHasHeapOverride()),uint64_t(envGetHeapOverrideSize()));
    memory("startup");
    bool pass=run()&&logging;
    log("M1A2_RESULT=%s\nNo deliberate faults, permission changes, GPU or game.\nPress + to exit.\n",verdict(pass));
    if(file){std::fclose(file);file=nullptr;}
    PadState pad{};padConfigureInput(1,HidNpadStyleSet_NpadStandard);padInitializeDefault(&pad);
    while(appletMainLoop()){padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);return pass?0:1;
}
