#!/usr/bin/env python3
"""Adapt the real boot and loader, not the isolated ELF diagnostic."""
import pathlib,sys
root=pathlib.Path(sys.argv[1]).resolve()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
p=root/"runtime/ppu/ppu_loader.cpp"
s=p.read_text()
once("#include <sys/mman.h>   /* the guest-pointer trap reserves the low 4 GB */",
"""#ifdef __SWITCH__
#include "nx_platform.h"
#include "nx_dma_range.h"
#else
#include <sys/mman.h>   /* the guest-pointer trap reserves the low 4 GB */
#endif""")
once("#else  /* POSIX */\n\n/* Both signals",'''#elif defined(__SWITCH__)
extern "C" void ps3_install_guest_ptr_trap(void)
{
    // Audit current low addresses; no claim of a reserved window or VEH.
    // Unexpected access remains a native fatal exception, never auto-commit.
    if (!nx_low_guest_window_clear()) {
        fprintf(stderr,"[NX] low guest-pointer window not safe or query failed\n");
        abort();
    }
    fprintf(stderr,"[NX] low guest-pointer window audit passed; desktop trap unavailable\n");
}
#else  /* POSIX */

/* Both signals'''.replace('failed\n','failed\\n').replace('unavailable\n','unavailable\\n'))
# Diagnostics must not touch an unmapped guest hole just to test readability.
once("    if (vm_oob(ea, n)) return false;\n#ifdef _WIN32\n    return true;",
"""    if (vm_oob(ea, n)) return false;
#if defined(__SWITCH__)
    return nx_dma_range_rw(ea,n)!=0;
#elif defined(_WIN32)
    return true;""")
# Reuse the previously hardware-tested segment preflight semantics in the
# actual loader. Keep desktop behavior unchanged.
once("    fseek(f, 0, SEEK_END);\n    long sz = ftell(f);\n    fseek(f, 0, SEEK_SET);",
"""#ifdef __SWITCH__
    if(fseek(f,0,SEEK_END)){fclose(f);return 0;}
    long sz=ftell(f);
    if(sz<64 || fseek(f,0,SEEK_SET)){fclose(f);return 0;}
#else
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
#endif""")
once("    uint32_t entry = (uint32_t)be64(file + 24);",
"""#ifdef __SWITCH__
    uint64_t entry64=be64(file+24);
    if(!entry64 || entry64>UINT32_MAX-7u){free(file);return 0;}
#endif
    uint32_t entry = (uint32_t)be64(file + 24);""")
once("    int loaded = 0;\n    for (uint16_t i = 0; i < phnum; i++) {",
"""#ifdef __SWITCH__
    if(phentsize<56 || phoff>fsz || (uint64_t)phnum*phentsize>fsz-phoff){
        free(file);return 0;
    }
    for(uint16_t i=0;i<phnum;++i){
        const uint8_t* ph=file+phoff+(uint64_t)i*phentsize;
        uint32_t type=be32(ph);
        if(type!=1 && type!=7)continue;
        uint64_t off=be64(ph+8),va=be64(ph+16),fs=be64(ph+32),ms=be64(ph+40);
        if(fs>ms || off>fsz || fs>fsz-off || va>UINT32_MAX ||
           ms>UINT32_MAX || ms>0x100000000ULL-va ||
           (type==7 && ms>0x100000u)){
            free(file);return 0;
        }
    }
    g_tls_vaddr=g_tls_filesz=g_tls_memsz=0;
#endif
    int loaded = 0;
    for (uint16_t i = 0; i < phnum; i++) {""")
once("        memcpy(vm_base + (uint32_t)p_vaddr, file + p_offset, (size_t)p_filesz);",
"""#ifdef __SWITCH__
        if(vm_commit((uint32_t)p_vaddr,(uint32_t)p_memsz)!=CELL_OK){
            fprintf(stderr,"[NX] ELF segment %u commit failed\\n",i);
            free(file);return 0;
        }
#endif
        memcpy(vm_base + (uint32_t)p_vaddr, file + p_offset, (size_t)p_filesz);""")
once("    /* Patch files (PS3_PATCHES, ppu_patch.h):",
"""#ifdef __SWITCH__
    if(!loaded || !nx_dma_range_rw(entry,8) ||
       (g_tls_filesz && !nx_dma_range_rw(g_tls_vaddr,g_tls_filesz))){
        free(file);return 0;
    }
#endif
    /* Patch files (PS3_PATCHES, ppu_patch.h):""")
once("        if (g_tls_filesz) memcpy(vm_base + base, vm_base + g_tls_vaddr, g_tls_filesz);",
"""#ifdef __SWITCH__
        if(vm_commit(base,total)!=CELL_OK){
            __atomic_store_n(&s_tls_used[i],(uint8_t)0,__ATOMIC_RELEASE);
            fprintf(stderr,"[NX] thread TLS commit failed\\n");abort();
        }
#endif
        if (g_tls_filesz) memcpy(vm_base + base, vm_base + g_tls_vaddr, g_tls_filesz);""")
once("    static int n_full = 0;\n    if (n_full < 4) {",
"""#ifdef __SWITCH__
    fprintf(stderr,"[NX] thread TLS exhausted; refusing shared TLS\\n");abort();
#endif
    static int n_full = 0;
    if (n_full < 4) {""")
once("        memcpy(vm_base + PPU_TLS_IMG, vm_base + g_tls_vaddr, g_tls_filesz);",
"""#ifdef __SWITCH__
        if(vm_commit(PPU_TLS_IMG,ppu_tls_block_bytes())!=CELL_OK){
            fprintf(stderr,"[NX] main TLS commit failed\\n");abort();
        }
#endif
        memcpy(vm_base + PPU_TLS_IMG, vm_base + g_tls_vaddr, g_tls_filesz);""")
# Inline mmapper must not publish an address on a failed commitment.
once("        vm_commit(va, size);\n        if (outp) vm_write32(outp, va);",
"""#ifdef __SWITCH__
        if(vm_commit(va,size)!=CELL_OK){
            s_map_next=va;ctx->gpr[3]=(uint64_t)(int64_t)(int32_t)CELL_ENOMEM;return;
        }
#else
        vm_commit(va, size);
#endif
        if (outp) vm_write32(outp, va);""")
p.write_text(s)

p=root/"runtime/ppu/tests/boot_main.cpp"
s=p.read_text()
once("#include <sys/mman.h>\n#include <unistd.h>   /* getpid: the CPU table's main thread */",
"""#ifdef __SWITCH__
#include "nx_platform.h"
#include "nx_dma_range.h"
#else
#include <sys/mman.h>
#endif
#include <unistd.h>   /* getpid: the CPU table's main thread */""")
once("    return (const uint8_t*)vm_base + ea;",
"""#ifdef __SWITCH__
    if(!nx_dma_range_rw(ea,min_bytes?min_bytes:1))return nullptr;
#endif
    return (const uint8_t*)vm_base + ea;""")
once("#ifdef _WIN32\n    /* Reserve the full 4 GB guest space;",
"""#if defined(__SWITCH__)
    // Native sparse guest arena: never use desktop mmap or demand-commit.
    if(!nx_low_guest_window_clear()){
        fprintf(stderr,"[NX] low guest window audit failed\\n");return 1;
    }
    if(vm_init()!=CELL_OK){fprintf(stderr,"[NX] VM init failed\\n");return 1;}
    ppu_vm_size=0; // full EA width, NOT fully backed
    fprintf(stderr,"[NX] sparse VM initialized; unmapped access remains fatal\\n");
#elif defined(_WIN32)
    /* Reserve the full 4 GB guest space;""")
# Allocate the main stack after LV2 initializes the shared allocator but
# before vblank/guest workers are started. No silent desktop stack fallback.
once("    g_ps3_guest_caller = harness_guest_caller;",
"""#ifdef __SWITCH__
    uint32_t nx_main_stack=vm_stack_allocate(&g_vm_stack_alloc,VM_PPU_STACK_SIZE);
    if(!nx_main_stack){fprintf(stderr,"[NX] main stack allocation failed\\n");return 1;}
#endif
    g_ps3_guest_caller = harness_guest_caller;""")
once("    uint32_t stack_top = STACK_TOP;\n    { const char* ms = getenv(\"PS3_MAIN_STACK_LV2\");",
"""#ifdef __SWITCH__
    uint32_t stack_top=nx_main_stack+VM_PPU_STACK_SIZE;
#else
    uint32_t stack_top = STACK_TOP;
    { const char* ms = getenv("PS3_MAIN_STACK_LV2");""")
once("    printf(\"\\n[boot] dispatching entry OPD", """#endif
    printf("\\n[boot] dispatching entry OPD""")
p.write_text(s)
print("Actual NX boot and loader overlay applied; full runtime still not linked.")
