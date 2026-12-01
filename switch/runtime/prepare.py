#!/usr/bin/env python3
"""Reuse proven NX VM/syscall overlay, then the proven DMA range guard."""
import pathlib, subprocess, sys
root=pathlib.Path(sys.argv[1]).resolve()
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"sysmem/prepare.py"),str(root)])
p=root/"runtime/spu/spu_dma.h"
s=p.read_text()
old='#include "../platform/win32_compat.h"'
assert s.count(old)==1
s=s.replace(old,'#ifdef __SWITCH__\n#include "nx_dma_range.h"\n#else\n'+old+'\n#endif')
start=s.index("static MFC_NOINLINE int mfc_ea_range_commit_slow(uint64_t ea, uint32_t size);")
end=s.index("/* MFC queue depth */",start)
s=s[:start]+"""#ifdef __SWITCH__
static inline int mfc_ea_range_committed(uint64_t ea, uint32_t size)
{
    return nx_dma_range_rw(ea,size);
}
#else
"""+s[start:end]+"#endif\n\n"+s[end:]
p.write_text(s)
# The real channel runtime includes x86 MXCSR intrinsics unconditionally.
# Use the same upstream ARM64 SSE adapter as the validated lifted code.
p=root/"runtime/spu/spu_channels.c"
s=p.read_text()
old="#include <xmmintrin.h>   /* _mm_getcsr / _mm_setcsr: the SPU's float mode, spu_run_with_halt */"
assert s.count(old)==1
s=s.replace(old,"#ifdef __SWITCH__\n#include \"ps3emu/ps3_sse.h\"\n#else\n"+old+"\n#endif")
p.write_text(s)
print("Runtime compile frontier overlay applied; no desktop branches removed.")


# Only Linux uses SYS_gettid in this header. Keep other host branches intact.
p=root/"runtime/platform/win32_compat.h"
s=p.read_text()
old="#include <sys/syscall.h>"
assert s.count(old)==1
s=s.replace(old,"#ifndef __SWITCH__\n"+old+"\n#endif")
p.write_text(s)

# The NRO is one statically linked image; no dladdr or dynamic modules.
# libnx switch.ld defines __start__/__end__. Provide only the information
# actually known; symbol names and module paths remain explicitly unavailable.
p=root/"runtime/platform/win32_backtrace.h"
s=p.read_text()
old="#include <dlfcn.h>"
assert s.count(old)==1
s=s.replace(old,'''#ifdef __SWITCH__
#ifdef __cplusplus
extern "C" {
#endif
extern char __start__[], __end__[];
#ifdef __cplusplus
}
#endif
typedef struct {
    const char* dli_fname;
    void* dli_fbase;
    const char* dli_sname;
    void* dli_saddr;
} ps3_nx_dl_info;
static inline int ps3_nx_dladdr(const void* addr, ps3_nx_dl_info* info)
{
    memset(info,0,sizeof *info);
    uintptr_t p=(uintptr_t)addr;
    if(p<(uintptr_t)__start__ || p>=(uintptr_t)__end__)return 0;
    info->dli_fbase=(void*)__start__;
    return 1; /* base only; no path or symbol */
}
#define Dl_info ps3_nx_dl_info
#define dladdr ps3_nx_dladdr
#else
#include <dlfcn.h>
#endif''')
old="#endif /* _WIN32 */\n#endif /* PS3RECOMP_WIN32_BACKTRACE_H */"
assert s.count(old)==1
s=s.replace(old,"#ifdef __SWITCH__\n#undef Dl_info\n#undef dladdr\n#endif\n"+old)
p.write_text(s)

# This file-map abstraction only promises a stable, read-only view to the
# caller. A bounded owned snapshot preserves the bytes, not lazy paging.
p=root/"runtime/platform/plat_posix.c"
s=p.read_text()
old="#include <sys/mman.h>"
assert s.count(old)==1
s=s.replace(old,'''#ifdef __SWITCH__
#include <stdlib.h>
#include <stdio.h>
#else
#include <sys/mman.h>
#endif''')
begin=s.index("int plat_file_map_read(const char* path, plat_file_map* m)")
end=s.index("/* ---- A core for one thread (Linux)",begin)
s=s[:begin]+'''#ifdef __SWITCH__
int plat_file_map_read(const char* path, plat_file_map* m)
{
    m->p=NULL;m->n=0;
    FILE* f=fopen(path,"rb");
    if(!f)return 0;
    struct stat st;
    // Deliberate 64 MiB ceiling until a real cache budget is established.
    if(fstat(fileno(f),&st)!=0 || !S_ISREG(st.st_mode) ||
       st.st_size<=0 || (uint64_t)st.st_size>64ull*1024*1024){
        fclose(f);return 0;
    }
    size_t n=(size_t)st.st_size;
    void* p=malloc(n);
    if(!p){fclose(f);return 0;}
    int ok=fread(p,1,n,f)==n && !ferror(f);
    fclose(f);
    if(!ok){free(p);return 0;}
    m->p=p;m->n=n;return 1;
}
void plat_file_unmap(plat_file_map* m)
{
    free((void*)m->p);m->p=NULL;m->n=0;
}
#else
'''+s[begin:end]+"#endif\n\n"+s[end:]
p.write_text(s)
print("NX header guards, static image diagnostics, bounded file snapshots applied.")


# libnx's pthread implementation does not publish PTHREAD_STACK_MIN.
# Explicit NX floor is a conservative project policy, not an OS ABI constant.
p=root/"runtime/platform/plat_posix.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
once('#include "plat.h"','#include "plat.h"\n#ifdef __SWITCH__\n#include "nx_platform.h"\n#endif')
once("        size_t page = (size_t)sysconf(_SC_PAGESIZE);\n        if (page == 0) page = 4096;\n        if (stack < (size_t)PTHREAD_STACK_MIN) stack = (size_t)PTHREAD_STACK_MIN;\n        stack = (stack + page - 1) & ~(page - 1);",'''#ifdef __SWITCH__
        const size_t page=4096;
        if(stack<64u*1024)stack=64u*1024;
        if(stack>SIZE_MAX-(page-1)){pthread_attr_destroy(&attr);return 0;}
#else
        size_t page = (size_t)sysconf(_SC_PAGESIZE);
        if (page == 0) page = 4096;
        if (stack < (size_t)PTHREAD_STACK_MIN) stack = (size_t)PTHREAD_STACK_MIN;
#endif
        stack = (stack + page - 1) & ~(page - 1);''')
# Do not silently replace a requested deep stack with a small default on NX.
once("    return stack_reserve != 0 && start_detached(fn, arg, 0);",'''#ifdef __SWITCH__
    return 0;
#else
    return stack_reserve != 0 && start_detached(fn, arg, 0);
#endif''')
once("    if (!t_stack_hi) {\n#if defined(__APPLE__)",'''    if (!t_stack_hi) {
#if defined(__SWITCH__)
        nx_thread_stack_range(&t_stack_lo,&t_stack_hi);
#elif defined(__APPLE__)''')
p.write_text(s)

# Both CPU-clock users need real thread execution time, not a wall clock.
# The profiling and optional slowdown paths explicitly handle an unavailable
# kernel counter so a failed query cannot wedge a busy loop.
p=root/"runtime/spu/spu_channels.c"
s=p.read_text()
once('#include "spu_dma.h"','#include "spu_dma.h"\n#ifdef __SWITCH__\n#include "nx_platform.h"\n#endif')
once("#else\n    struct timespec ts;\n    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;", "#elif defined(__SWITCH__)\n    return nx_thread_cpu_ns();\n#else\n    struct timespec ts;\n    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;")
once("#else\n    struct timespec ts;\n    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);", "#elif defined(__SWITCH__)\n    return nx_thread_cpu_ns();\n#else\n    struct timespec ts;\n    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);")
once("    const double cpu_s = (double)(cpu - cpu0) / 1e9;",'''#ifdef __SWITCH__
    if(cpu==UINT64_MAX || cpu0==UINT64_MAX || cpu<cpu0){
        fprintf(stderr,"[spu-rate] native thread CPU time unavailable; sample skipped%c",10);
        t0=0;return;
    }
#endif
    const double cpu_s = (double)(cpu - cpu0) / 1e9;''')
once("    if (base && now > base) {\n        const unsigned long long until = now + (unsigned long long)((double)(now - base) * (factor - 1.0));\n        while (spu_slow_thread_clock() < until) YieldProcessor();\n    }",'''#ifdef __SWITCH__
    if(base && base!=UINT64_MAX && now!=UINT64_MAX && now>base && factor>1.0){
        double delay=(double)(now-base)*(factor-1.0);
        // A debugging knob must not spin indefinitely or overflow.
        if(delay>100000000.0)delay=100000000.0;
        const unsigned long long until=now+(unsigned long long)delay;
        LARGE_INTEGER wall0,wall,freq;
        QueryPerformanceCounter(&wall0);QueryPerformanceFrequency(&freq);
        for(;;){
            unsigned long long tick=spu_slow_thread_clock();
            if(tick==UINT64_MAX||tick>=until)break;
            QueryPerformanceCounter(&wall);
            if(wall.QuadPart-wall0.QuadPart>=freq.QuadPart/4)break;
            YieldProcessor();
        }
    }
#else
    if (base && now > base) {
        const unsigned long long until = now + (unsigned long long)((double)(now - base) * (factor - 1.0));
        while (spu_slow_thread_clock() < until) YieldProcessor();
    }
#endif''')
p.write_text(s)
print("NX thread CPU counter and native stack bounds overlay applied.")

subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent/"prepare_boot.py"),str(root)])

subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent/"prepare_compat.py"),str(root)])
