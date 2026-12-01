#!/usr/bin/env python3
"""Native subset of Win32 compatibility; unsupported operations fail explicitly."""
import pathlib,sys
root=pathlib.Path(sys.argv[1]).resolve()
p=root/"runtime/platform/win32_compat.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
def branch(start,end,nx):
    global s
    a=s.index(start);b=s.index(end,a)
    s=s[:a]+"#ifdef __SWITCH__\n"+nx+"\n#else\n"+s[a:b]+"#endif\n\n"+s[b:]
once("#include <sys/mman.h>\n#include <sys/resource.h>",
"""#ifdef __SWITCH__
#include "nx_platform.h"
#include "nx_vm.h"
#include <malloc.h>
#else
#include <sys/mman.h>
#include <sys/resource.h>
#endif""")
once("#else\n#  include <semaphore.h>\n#  include <ucontext.h>\n#endif",
"""#elif !defined(__SWITCH__)
#  include <semaphore.h>
#  include <ucontext.h>
#endif""")
once("#else\n    sem_t          park_ack, park_go;", "#elif !defined(__SWITCH__)\n    sem_t          park_ack, park_go;")
once("#if !defined(__APPLE__)\n        if (o->park_ready)", "#if !defined(__APPLE__) && !defined(__SWITCH__)\n        if (o->park_ready)")
once("#if !defined(__APPLE__)\n    if (sem_init", "#if !defined(__APPLE__) && !defined(__SWITCH__)\n    if (sem_init")
once("    pthread_attr_init(&attr);\n    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);",
"""#ifdef __SWITCH__
    int attr_ok=pthread_attr_init(&attr)==0;
    int setup=attr_ok?pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED):EINVAL;
#else
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
#endif""")
once("        size_t page = (size_t)sysconf(_SC_PAGESIZE);\n        if (page == 0) page = 4096;\n        size_t sz = (stack + page - 1) & ~(page - 1);\n        if (sz < (size_t)PTHREAD_STACK_MIN) sz = ((size_t)PTHREAD_STACK_MIN + page - 1) & ~(page - 1);\n        pthread_attr_setstacksize(&attr, sz);",
"""#ifdef __SWITCH__
        const size_t page=4096;
        if(stack<64u*1024)stack=64u*1024;
        if(!setup){
            if(stack>SIZE_MAX-(page-1))setup=EINVAL;
            else setup=pthread_attr_setstacksize(&attr,(stack+page-1)&~(page-1));
        }
#else
        size_t page = (size_t)sysconf(_SC_PAGESIZE);
        if (page == 0) page = 4096;
        size_t sz = (stack + page - 1) & ~(page - 1);
        if (sz < (size_t)PTHREAD_STACK_MIN) sz = ((size_t)PTHREAD_STACK_MIN + page - 1) & ~(page - 1);
        pthread_attr_setstacksize(&attr, sz);
#endif""")
once("    int rc = pthread_create(&t->pt, &attr, thread_trampoline, t);\n    pthread_attr_destroy(&attr);",
"""#ifdef __SWITCH__
    int rc=setup?setup:pthread_create(&t->pt,&attr,thread_trampoline,t);
    if(attr_ok)pthread_attr_destroy(&attr);
#else
    int rc = pthread_create(&t->pt, &attr, thread_trampoline, t);
    pthread_attr_destroy(&attr);
#endif""")
# No Linux signal-based context suspension on NX. CREATE_SUSPENDED still uses
# the original pthread gate, whereas suspension of a running worker fails.
branch("/* --- the register file", "/* Can this record be stopped", """/* No native live-thread context editing yet. Never claim a parked thread. */""")
once("#if defined(__APPLE__)\n            thread_resume(t->port);", "#if defined(__SWITCH__)\n            /* Running workers cannot be suspended by this backend. */\n#elif defined(__APPLE__)\n            thread_resume(t->port);")
once("#if defined(__APPLE__)\n            ok = (thread_suspend(t->port) == KERN_SUCCESS);",
"#if defined(__SWITCH__)\n            ok=0;\n#elif defined(__APPLE__)\n            ok = (thread_suspend(t->port) == KERN_SUCCESS);")
for name,ctype in (("GetThreadContext","CONTEXT*"),("SetThreadContext","const CONTEXT*")):
    once("BOOL "+name+"(HANDLE h, "+ctype+" ctx)\n{\n    ps3_obj* t = thread_of(h);",
         "BOOL "+name+"(HANDLE h, "+ctype+" ctx)\n{\n#ifdef __SWITCH__\n    (void)h;(void)ctx;SetLastError(50u);return FALSE; /* ERROR_NOT_SUPPORTED */\n#else\n    ps3_obj* t = thread_of(h);")
    next_name="BOOL SetThreadContext" if name=="GetThreadContext" else "HANDLE OpenThread"
    a=s.index("BOOL "+name+"(");b=s.index(next_name,a)
    close=s.rfind("}",a,b)
    s=s[:close]+"#endif\n"+s[close:]
once("#else\n    /* Per-thread user and system time apart needs /proc/self/task/<tid>/stat;",
"""#elif defined(__SWITCH__)
    // Only the current thread's CPU counter is currently implemented.
    if(!pthread_equal(pt,pthread_self())){SetLastError(50u);return FALSE;}
    uint64_t ns=nx_thread_cpu_ns();
    if(ns==UINT64_MAX){SetLastError(50u);return FALSE;}
    ft_store(user,ns/100u);
#else
    /* Per-thread user and system time apart needs /proc/self/task/<tid>/stat;""")
# Preserve the original wait/event implementation. Optional desktop tuning
# APIs must not report success for changes the NX backend did not perform.
once("BOOL SetThreadPriority(HANDLE h, int priority)\n{\n", """BOOL SetThreadPriority(HANDLE h, int priority)
{
#ifdef __SWITCH__
    (void)h;(void)priority;SetLastError(50u);return FALSE;
#endif
""")
once("DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask)\n{\n", """DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask)
{
#ifdef __SWITCH__
    (void)h;(void)mask;SetLastError(50u);return 0;
#endif
""")
# NX implementation uses only the proven guest VM plus owned RW allocations.
# Never silently emulate executable memory or a reservation with accessible RAM.
branch("#define VA_REGIONS 512","/* Every Win32 protection",'''extern uint8_t* vm_base;
#define NX_HOST_REGIONS 128
static struct {void* p;size_t n;} nx_host_regions[NX_HOST_REGIONS];
static int nx_ea_span(const void* address,size_t size,uint32_t* ea){
    uintptr_t a=(uintptr_t)address,b=(uintptr_t)vm_base;
    if(!vm_base||!size||size>UINT32_MAX||a<b||a-b>=0x100000000ULL||
       size>0x100000000ULL-(a-b))return 0;
    *ea=(uint32_t)(a-b);return 1;
}
LPVOID VirtualAlloc(LPVOID address,SIZE_T size,DWORD type,DWORD protect)
{
    uint32_t ea;
    if(!size||protect!=PAGE_READWRITE){SetLastError(50u);return NULL;}
    if(address && type==MEM_COMMIT && nx_ea_span(address,size,&ea)){
        uint32_t off=ea&4095u;
        if((uint64_t)size+off>UINT32_MAX){SetLastError(ERROR_INVALID_PARAMETER);return NULL;}
        if(nx_vm_commit(ea-off,(uint32_t)size+off)==0)return vm_base+ea-off;
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;
    }
    if(address || type!=(MEM_RESERVE|MEM_COMMIT) || size>SIZE_MAX-4095u){
        SetLastError(50u);return NULL;
    }
    size_t n=(size+4095u)&~(size_t)4095u;
    // Fully backed, aligned, zero-filled owned host allocation only.
    void* q=memalign(4096,n);
    if(!q){SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;}
    memset(q,0,n);
    pthread_mutex_lock(&s_lock);
    for(unsigned i=0;i<NX_HOST_REGIONS;++i)if(!nx_host_regions[i].p){
        nx_host_regions[i].p=q;nx_host_regions[i].n=n;
        pthread_mutex_unlock(&s_lock);return q;
    }
    pthread_mutex_unlock(&s_lock);free(q);SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;
}
BOOL VirtualFree(LPVOID address,SIZE_T size,DWORD type)
{
    if(type!=MEM_RELEASE||size||!address){SetLastError(50u);return FALSE;}
    pthread_mutex_lock(&s_lock);
    for(unsigned i=0;i<NX_HOST_REGIONS;++i)if(nx_host_regions[i].p==address){
        nx_host_regions[i].p=NULL;nx_host_regions[i].n=0;
        pthread_mutex_unlock(&s_lock);free(address);return TRUE;
    }
    pthread_mutex_unlock(&s_lock);SetLastError(50u);return FALSE;
}
static DWORD nx_win_prot(uint32_t perm)
{
    if(perm&4u)return (perm&2u)?PAGE_EXECUTE_READWRITE:(perm&1u)?PAGE_EXECUTE_READ:PAGE_EXECUTE;
    if(perm&2u)return PAGE_READWRITE;
    if(perm&1u)return PAGE_READONLY;
    return PAGE_NOACCESS;
}
BOOL VirtualProtect(LPVOID address,SIZE_T size,DWORD protect,DWORD* old)
{
    uint32_t ea,perm;uint64_t base,span;int mapped;
    if(!nx_ea_span(address,size,&ea)||(protect!=PAGE_READWRITE&&protect!=PAGE_NOACCESS)||
       !nx_query_region((uintptr_t)address,&base,&span,&perm,&mapped)){
        SetLastError(50u);return FALSE;
    }
    // Adapter requires exact existing region for permission changes. It
    // refuses partial and RO changes; do not fake previous protection.
    if(nx_vm_protect(ea,(uint32_t)size,protect==PAGE_READWRITE,protect==PAGE_READWRITE,0)!=0){
        SetLastError(50u);return FALSE;
    }
    if(old)*old=nx_win_prot(perm);
    return TRUE;
}
void GetSystemInfo(SYSTEM_INFO* si)
{
    if(!si)return;
    memset(si,0,sizeof *si);
    uint64_t mask=nx_core_mask();
    si->dwPageSize=4096;si->dwAllocationGranularity=4096;
    si->dwActiveProcessorMask=(DWORD_PTR)mask;
    si->dwNumberOfProcessors=(DWORD)__builtin_popcountll(mask);
    si->lpMinimumApplicationAddress=(LPVOID)(uintptr_t)4096;
    si->lpMaximumApplicationAddress=(LPVOID)(uintptr_t)nx_address_max();
}
SIZE_T VirtualQuery(LPCVOID address,PMEMORY_BASIC_INFORMATION mbi,SIZE_T length)
{
    if(!mbi||length<sizeof *mbi){SetLastError(ERROR_INVALID_PARAMETER);return 0;}
    uint64_t base,span;uint32_t perm;int mapped;
    if(!nx_query_region((uintptr_t)address,&base,&span,&perm,&mapped)){
        SetLastError(ERROR_INVALID_PARAMETER);return 0;
    }
    memset(mbi,0,sizeof *mbi);
    mbi->BaseAddress=(PVOID)(uintptr_t)base;mbi->RegionSize=(SIZE_T)span;
    mbi->Protect=nx_win_prot(perm);
    mbi->State=mapped?(perm?MEM_COMMIT:MEM_RESERVE):MEM_FREE;
    if(mapped){
        mbi->AllocationBase=mbi->BaseAddress;mbi->AllocationProtect=mbi->Protect;mbi->Type=MEM_PRIVATE;
    }
    // Host heap region from kernel query can include allocator free space;
    // this checks mapped accessibility, not ownership or C object lifetime.
    return sizeof *mbi;
}
''')
# No desktop VEH or signal context emulation. Returning NULL is a real
# rejection, not a successful registration. Native fatal exceptions remain.
branch("#define VEH_MAX      64","#else  /* _WIN32 */",'''PVOID AddVectoredExceptionHandler(ULONG first,PVECTORED_EXCEPTION_HANDLER handler)
{
    (void)first;(void)handler;SetLastError(50u);return NULL;
}
ULONG RemoveVectoredExceptionHandler(PVOID handle)
{
    (void)handle;SetLastError(50u);return 0;
}
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    (void)filter;SetLastError(50u);return NULL;
}
''')
p.write_text(s)
print("NX compatibility subset applied: actual pthread waits, guest VM and host allocations, native queries; live suspension/VEH explicitly unsupported.")
