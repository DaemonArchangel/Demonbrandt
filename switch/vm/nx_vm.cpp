// Explicit-commit VM adapter. No lazy fault handler or silent RO downgrade.
#include <switch.h>
#include "nx_vm.h"
#include <array>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <algorithm>
namespace {
constexpr uint64_t span=0x100000000ULL, page=4096, limit=1024ULL*1024*1024;
constexpr int32_t bad=static_cast<int32_t>(0x8001000du), oom=static_cast<int32_t>(0x80010004u), unsupported=static_cast<int32_t>(0x80010037u);
struct Region { uint64_t lo=0,hi=0; void* src=nullptr; Handle handle=INVALID_HANDLE; bool mapped=false,guard=false; };
std::array<Region,256> regions{};
std::mutex lock;
VirtmemReservation* reservation=nullptr;
uintptr_t base=0;
uint64_t backed=0;
bool poisoned=false;
bool bounds(uint32_t a,uint32_t n,uint64_t& lo,uint64_t& hi){
    lo=uint64_t(a)&~(page-1);hi=(uint64_t(a)+n+page-1)&~(page-1);
    return n&&hi<=span&&hi>lo;
}
bool unmapped(uint64_t a,uint64_t b){
    MemoryInfo m{};u32 pi=0;
    return R_SUCCEEDED(svcQueryMemory(&m,&pi,base+a))&&m.type==MemType_Unmapped&&m.addr<=base+a&&m.addr+m.size>=base+b;
}
Region* empty(){for(auto& r:regions)if(r.hi==0)return &r;return nullptr;}
bool map(Region& r){
    if(!unmapped(r.lo,r.hi))return false;
    Result rc=svcMapTransferMemory(r.handle,reinterpret_cast<void*>(base+r.lo),r.hi-r.lo,Perm_Rw);
    if(R_FAILED(rc)){nx_log("map rc=%08x\n",unsigned(rc));return false;}
    r.mapped=true;return true;
}
bool unmap(Region& r){
    Result rc=svcUnmapTransferMemory(r.handle,reinterpret_cast<void*>(base+r.lo),r.hi-r.lo);
    if(R_FAILED(rc)){nx_log("unmap rc=%08x\n",unsigned(rc));return false;}
    r.mapped=false;return true;
}
bool destroy(Region& r){
    if(r.mapped&&!unmap(r))return false;
    if(r.handle!=INVALID_HANDLE){
        if(R_FAILED(svcCloseHandle(r.handle)))return false;
        r.handle=INVALID_HANDLE;
    }
    if(r.src){
        MemoryInfo m{};u32 pi=0;
        if(R_FAILED(svcQueryMemory(&m,&pi,reinterpret_cast<uintptr_t>(r.src)))||m.type!=MemType_Heap||m.perm!=Perm_Rw)return false;
        std::free(r.src);backed-=r.hi-r.lo;
    }
    r={};return true;
}
bool create(Region& r,uint64_t lo,uint64_t hi){
    if(hi-lo>limit-backed||!unmapped(lo,hi))return false;
    r.lo=lo;r.hi=hi;
    r.src=memalign(page,hi-lo);
    if(!r.src){r={};return false;}
    backed+=hi-lo;
    std::memset(r.src,0,hi-lo);
    Result rc=svcCreateTransferMemory(&r.handle,r.src,hi-lo,Perm_Rw);
    if(R_FAILED(rc)){r.handle=INVALID_HANDLE;nx_log("create rc=%08x\n",unsigned(rc));return false;}
    return map(r);
}
}
extern "C" int32_t nx_vm_reserve(uint8_t** out){
    std::lock_guard guard(lock);
    if(!out||poisoned)return bad;
    if(base){*out=reinterpret_cast<uint8_t*>(base);return 0;}
    if(!envHasHeapOverride()||envGetHeapOverrideSize()<2*limit||!envIsSyscallHinted(0x15)||!envIsSyscallHinted(0x51)||!envIsSyscallHinted(0x52))return oom;
    virtmemLock();void* raw=virtmemFindAslr(span*2,page);
    uintptr_t aligned=(reinterpret_cast<uintptr_t>(raw)+span-1)&~(span-1);
    reservation=raw?virtmemAddReservation(reinterpret_cast<void*>(aligned),span):nullptr;
    virtmemUnlock();
    if(!reservation)return oom;
    base=aligned;*out=reinterpret_cast<uint8_t*>(base);return 0;
}
extern "C" int32_t nx_vm_commit(uint32_t addr,uint32_t size){
    std::lock_guard guard(lock);uint64_t lo,hi;
    if(!base||poisoned||!bounds(addr,size,lo,hi))return bad;
    // Reject any guard or unmapped protected interval before mutating anything.
    for(auto& r:regions)if(r.hi&&r.lo<hi&&r.hi>lo&&(r.guard||!r.mapped))return bad;
    std::array<Region*,256> added{};size_t count=0;
    uint64_t at=lo;
    while(at<hi){
        uint64_t next=hi;bool covered=false;
        for(auto& r:regions)if(r.hi){
            if(r.lo<=at&&r.hi>at){at=std::min(hi,r.hi);covered=true;break;}
            if(r.lo>at)next=std::min(next,r.lo);
        }
        if(covered)continue;
        auto* r=empty();
        if(!r)break;
        added[count++]=r;
        if(!create(*r,at,next))break;
        at=next;
    }
    if(at==hi)return 0;
    while(count)if(!destroy(*added[--count]))poisoned=true;
    return oom;
}
extern "C" int32_t nx_vm_guard(uint32_t addr){
    std::lock_guard guard(lock);
    if(!base||poisoned||addr%page)return bad;
    for(auto& r:regions)if(r.hi&&r.lo<uint64_t(addr)+page&&r.hi>addr)
        return r.guard&&r.lo==addr?0:bad;
    auto* r=empty();if(!r||!unmapped(addr,uint64_t(addr)+page))return bad;
    r->lo=addr;r->hi=uint64_t(addr)+page;r->guard=true;return 0;
}
extern "C" int32_t nx_vm_protect(uint32_t addr,uint32_t size,int read,int write,int exec){
    std::lock_guard guard(lock);uint64_t lo,hi;
    if(!base||poisoned||!bounds(addr,size,lo,hi))return bad;
    if(exec||read!=write)return unsupported;
    // Whole transfer regions only. Reject partial transitions, never claim false RO.
    for(auto& r:regions)if(r.hi&&r.lo==lo&&r.hi==hi&&!r.guard){
        if(bool(read)==r.mapped)return 0;
        if(read?map(r):unmap(r))return 0;
        return bad;
    }
    if(!read&&unmapped(lo,hi))return 0; // no mapping changed; not a persistent guard
    return unsupported;
}
extern "C" int32_t nx_vm_release(){
    std::lock_guard guard(lock);
    bool ok=true;
    for(auto& r:regions)if(r.hi&&!destroy(r))ok=false;
    if(!ok){poisoned=true;return bad;}
    if(reservation){virtmemLock();virtmemRemoveReservation(reservation);virtmemUnlock();}
    reservation=nullptr;base=0;poisoned=false;return 0;
}
extern "C" uint64_t nx_vm_backed_bytes(){std::lock_guard guard(lock);return backed;}
extern "C" int nx_vm_is_unmapped(uint32_t addr){std::lock_guard guard(lock);return base&&unmapped(addr,uint64_t(addr)+1);}

// Checked copies for explicit HLE boundaries. The region mutex covers both
// validation and copying, so adapter-driven protect/release cannot race the
// access. It does NOT synchronize ordinary guest data writes or external maps.
// Host buffers must be valid caller-owned memory, outside the guest arena.
namespace {
bool owned_rw(uint64_t ea, size_t n) {
    if(!base || poisoned || !n || ea < page || ea >= span ||
       uint64_t(n) > span-ea || base > UINTPTR_MAX-span) return false;
    uint64_t at=ea, end=ea+n;
    while(at<end){
        const Region* found=nullptr;
        for(const auto& r:regions)
            if(r.hi && r.lo<=at && at<r.hi){found=&r;break;}
        if(!found || found->guard || !found->mapped) return false;
        MemoryInfo m{};u32 pi=0;
        const uint64_t va=base+at;
        if(R_FAILED(svcQueryMemory(&m,&pi,va)) ||
           m.type!=MemType_TransferMem || m.perm!=Perm_Rw ||
           m.addr>va || !m.size || va-m.addr>=m.size) return false;
        const uint64_t step=std::min({end-at,found->hi-at,m.size-(va-m.addr)});
        if(!step)return false;
        at+=step;
    }
    return true;
}
bool external_buffer(const void* p,size_t n) {
    if(!p || !n)return false;
    const uintptr_t lo=reinterpret_cast<uintptr_t>(p);
    if(n>UINTPTR_MAX-lo)return false;
    return lo+n<=base || lo>=base+span;
}
}
extern "C" int nx_vm_copy_from_guest(void* dst,uint64_t ea,size_t n){
    std::lock_guard guard(lock);
    if(!owned_rw(ea,n)||!external_buffer(dst,n))return 0;
    std::memcpy(dst,reinterpret_cast<const void*>(base+ea),n);
    return 1;
}
extern "C" int nx_vm_copy_to_guest(uint64_t ea,const void* src,size_t n){
    std::lock_guard guard(lock);
    if(!owned_rw(ea,n)||!external_buffer(src,n))return 0;
    std::memcpy(reinterpret_cast<void*>(base+ea),src,n);
    return 1;
}
