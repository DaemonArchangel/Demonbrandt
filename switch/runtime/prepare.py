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
