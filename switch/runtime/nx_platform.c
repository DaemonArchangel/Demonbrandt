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
