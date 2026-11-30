// Asset-free M1a memory feasibility. No lifted game or runtime linked.
#include <switch.h>
#include <array>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdint>

extern "C" {
size_t __nx_heap_size = 128ULL * 1024 * 1024;
}
namespace {
constexpr uintptr_t arena_size = 0x100000000ULL;
constexpr size_t page = 0x1000;
constexpr size_t mib = 1024 * 1024;
FILE* file = nullptr;
struct Region {
    const char* name;
    uintptr_t offset;
    size_t size;
    Handle handle = INVALID_HANDLE;
    bool mapped = false;
};
// Representative disjoint PS3 ranges, not a complete vm.h implementation.
// Main starts at 64 KiB and stops at the RSX boundary.
std::array<Region, 5> regions{{
    {"hle_sample", 0x20000000, 2*mib},
    {"stack_sample", 0xd0000000, 16*mib},
    {"sysmem_sample", 0x40000000, 160*mib},
    {"rsx_local", 0xc0000000, 256*mib},
    {"main", 0x00010000, 256*mib-0x10000}
}};
void log(const char* fmt, ...) {
    va_list a,b;
    va_start(a,fmt); va_copy(b,a);
    std::vprintf(fmt,a);
    if(file) { std::vfprintf(file,fmt,b); std::fflush(file); }
    va_end(b); va_end(a);
}
const char* result(bool ok) { return ok ? "PASS" : "FAIL"; }
bool budget(const char* name, u64& free_bytes) {
    u64 total=0,used=0;
    Result a=svcGetInfo(&total,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0);
    Result b=svcGetInfo(&used,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0);
    bool ok=R_SUCCEEDED(a)&&R_SUCCEEDED(b)&&total>=used;
    free_bytes=ok?total-used:0;
    log("%s total=%" PRIu64 " used=%" PRIu64 " remaining=%" PRIu64 " rc=%08x/%08x\n",
        name,uint64_t(total),uint64_t(used),uint64_t(free_bytes),unsigned(a),unsigned(b));
    return ok;
}
bool query(uintptr_t addr, u32 expected_type, u32 expected_perm) {
    MemoryInfo m{}; u32 pi=0;
    Result rc=svcQueryMemory(&m,&pi,addr);
    log("query %016" PRIxPTR " rc=%08x type=%u perm=%u size=%" PRIu64 "\n",
        addr,unsigned(rc),unsigned(m.type),unsigned(m.perm),uint64_t(m.size));
    return R_SUCCEEDED(rc)&&m.type==expected_type&&m.perm==expected_perm;
}
uint32_t signature(size_t region, size_t index) {
    return 0x5a370000u ^ (uint32_t(region)<<24) ^ uint32_t(index);
}
bool run() {
    const bool hinted=envIsSyscallHinted(0x50)&&envIsSyscallHinted(0x13)&&envIsSyscallHinted(0x14);
    if(!hinted) { log("shared memory unavailable in loader hints\n"); return false; }
    u64 free_bytes=0;
    if(!budget("before",free_bytes)) return false;
    size_t required=64*mib; // conservative headroom, in addition to all test mappings
    for(const auto& r:regions) required+=r.size;
    if(free_bytes<required) { log("BULK_BLOCKED: insufficient reported budget; no allocations attempted\n"); return false; }
    virtmemLock();
    void* raw=virtmemFindAslr(arena_size*2,page);
    uintptr_t base=(reinterpret_cast<uintptr_t>(raw)+arena_size-1)&~(arena_size-1);
    auto* reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(base),arena_size):nullptr;
    virtmemUnlock();
    log("aligned_base=%016" PRIxPTR " reservation=%s\n",base,result(reservation!=nullptr));
    if(!reservation) return false;
    bool ok=true;
    for(size_t i=0;i<regions.size();++i) {
        auto& r=regions[i]; auto addr=base+r.offset;
        if(!budget(r.name,free_bytes)||free_bytes<r.size+64*mib ||
           !query(addr,MemType_Unmapped,Perm_None) ||
           !query(addr+r.size-page,MemType_Unmapped,Perm_None)) {ok=false;break;}
        log("creating %s size=%zu\n",r.name,r.size);
        Result rc=svcCreateSharedMemory(&r.handle,r.size,Perm_Rw,Perm_Rw);
        log("create %s rc=%08x\n",r.name,unsigned(rc));
        if(R_FAILED(rc)) {r.handle=INVALID_HANDLE;ok=false;break;}
        rc=svcMapSharedMemory(r.handle,reinterpret_cast<void*>(addr),r.size,Perm_Rw);
        log("map %s rc=%08x\n",r.name,unsigned(rc));
        if(R_FAILED(rc)) {ok=false;break;}
        r.mapped=true;
        if(!query(addr,MemType_SharedMem,Perm_Rw)||!query(addr+r.size-page,MemType_SharedMem,Perm_Rw)) {ok=false;break;}
        auto* ptr=reinterpret_cast<volatile uint32_t*>(addr);
        for(size_t n=0;n<r.size/page;++n) {
            ptr[n*page/4]=signature(i,n);
            ptr[(n+1)*page/4-1]=~signature(i,n);
        }
        log("touched %zu pages in %s\n",r.size/page,r.name);
        consoleUpdate(nullptr);
    }
    if(ok) {
        for(size_t i=0;i<regions.size();++i) {
            const auto& r=regions[i];
            auto* ptr=reinterpret_cast<volatile uint32_t*>(base+r.offset);
            bool intact=true;
            for(size_t n=0;n<r.size/page;++n) {
                intact &= ptr[n*page/4]==signature(i,n);
                intact &= ptr[(n+1)*page/4-1]==~signature(i,n);
            }
            log("verify %s=%s\n",r.name,result(intact));
            ok &= intact;
        }
        ok &= query(base,MemType_Unmapped,Perm_None);
        ok &= query(base+0x80000000,MemType_Unmapped,Perm_None);
    }
    log("BULK_BACKING=%s\n",result(ok));
    if(ok) {
        // Diagnostic only: no intentional fault and no write after a protection attempt.
        auto addr=base+regions[0].offset;
        if(envIsSyscallHinted(0x02)) {
            Result rc=svcSetMemoryPermission(reinterpret_cast<void*>(addr),page,Perm_R);
            log("protect_readonly rc=%08x\n",unsigned(rc));
            if(R_SUCCEEDED(rc)) {
                bool ro=query(addr,MemType_SharedMem,Perm_R);
                Result restore=svcSetMemoryPermission(reinterpret_cast<void*>(addr),page,Perm_Rw);
                log("restore_rw rc=%08x\n",unsigned(restore));
                bool rw=R_SUCCEEDED(restore)&&query(addr,MemType_SharedMem,Perm_Rw);
                log("REPROTECTION=%s\n",result(ro&&rw));
            } else log("REPROTECTION=UNSUPPORTED\n");
        } else log("REPROTECTION=NOT_HINTED\n");
    } else log("REPROTECTION=NOT_TESTED\n");
    budget("peak_before_cleanup",free_bytes);
    bool cleanup=true;
    for(size_t i=regions.size();i-- >0;) {
        auto& r=regions[i]; auto addr=base+r.offset;
        if(r.mapped) {
            Result rc=svcUnmapSharedMemory(r.handle,reinterpret_cast<void*>(addr),r.size);
            log("unmap %s rc=%08x\n",r.name,unsigned(rc));
            cleanup &= R_SUCCEEDED(rc);
            if(R_SUCCEEDED(rc)) cleanup &= query(addr,MemType_Unmapped,Perm_None);
        }
        if(r.handle!=INVALID_HANDLE) {
            Result rc=svcCloseHandle(r.handle);
            log("close %s rc=%08x\n",r.name,unsigned(rc));
            cleanup &= R_SUCCEEDED(rc);
        }
    }
    if(cleanup) {
        virtmemLock(); virtmemRemoveReservation(reservation); virtmemUnlock();
    }
    log("BULK_CLEANUP=%s\n",result(cleanup));
    budget("after_cleanup",free_bytes);
    return ok&&cleanup;
}
}
int main() {
    consoleInit(nullptr);
    file=std::fopen("sdmc:/switch/demonbrandt-memory.log","w");
    const bool logging=file!=nullptr;
    log("Demonbrandt M1a | bulk guest memory\ncompiler=%s applet=%d log=%s\n",__VERSION__,int(appletGetAppletType()),result(logging));
    log("requested_heap=%zu override=%d override_size=%" PRIu64 "\n",__nx_heap_size,int(envHasHeapOverride()),uint64_t(envGetHeapOverrideSize()));
    const bool pass=run()&&logging;
    log("M1A_BULK_RESULT=%s\nReprotection is separate; no deliberate faults, GPU or game.\nPress + to exit.\n",result(pass));
    if(file) {std::fclose(file);file=nullptr;}
    PadState pad{}; padConfigureInput(1,HidNpadStyleSet_NpadStandard); padInitializeDefault(&pad);
    while(appletMainLoop()) {padUpdate(&pad);if(padGetButtonsDown(&pad)&HidNpadButton_Plus)break;consoleUpdate(nullptr);}
    consoleExit(nullptr);
    return pass?0:1;
}
