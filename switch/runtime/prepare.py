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
