// Keep libnx types outside the upstream Win32 compatibility namespace.
#include <switch.h>
#include "nx_platform.h"
uint64_t nx_thread_cpu_ns(void)
{
    u64 ticks=0;
    if(R_FAILED(svcGetInfo(&ticks,InfoType_ThreadTickCount,CUR_THREAD_HANDLE,TickCountInfo_Total)))
        return UINT64_MAX;
    return armTicksToNs(ticks);
}
int nx_thread_stack_range(uintptr_t* lo,uintptr_t* hi)
{
    if(!lo||!hi)return 0;
    *lo=*hi=0;
    Thread* t=threadGetSelf();
    if(!t||!t->stack_mirror||!t->stack_sz)return 0;
    uintptr_t base=(uintptr_t)t->stack_mirror, end=base+t->stack_sz;
    uintptr_t sp=(uintptr_t)&base;
    if(end<=base||sp<base||sp>=end)return 0;
    *lo=base;*hi=end;return 1;
}

int nx_low_guest_window_clear(void)
{
    // Snapshot only: no reservation and no promise about future mappings.
    uint64_t at=0x10000, end=0x100000000ULL;
    while(at<end){
        MemoryInfo m={0};u32 page=0;
        if(R_FAILED(svcQueryMemory(&m,&page,at)) || m.addr>at ||
           !m.size || m.size>UINT64_MAX-m.addr || m.addr+m.size<=at ||
           m.perm!=0)return 0;
        at=m.addr+m.size;
    }
    return 1;
}

int nx_query_region(uint64_t address,uint64_t* base,uint64_t* size,uint32_t* perm,int* mapped)
{
    MemoryInfo m={0};u32 page=0;
    if(R_FAILED(svcQueryMemory(&m,&page,address))||m.addr>address||!m.size||
       m.size>UINT64_MAX-m.addr||m.addr+m.size<=address)return 0;
    *base=m.addr;*size=m.size;*perm=m.perm&7u;
    *mapped=m.type!=MemType_Unmapped;
    return 1;
}
uint64_t nx_core_mask(void)
{
    u64 v=0;
    return R_SUCCEEDED(svcGetInfo(&v,InfoType_CoreMask,CUR_PROCESS_HANDLE,0))?v:0;
}
uint64_t nx_address_max(void)
{
    u64 base=0,size=0;
    if(R_FAILED(svcGetInfo(&base,InfoType_AslrRegionAddress,CUR_PROCESS_HANDLE,0))||
       R_FAILED(svcGetInfo(&size,InfoType_AslrRegionSize,CUR_PROCESS_HANDLE,0))||
       !size||size>UINT64_MAX-base)return 0;
    return base+size-1;
}
