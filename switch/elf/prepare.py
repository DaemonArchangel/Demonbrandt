#!/usr/bin/env python3
"""Exact-pin VM/syscall overlay, plus isolated ELF segment loader test.
The extracted core is deliberately not the complete ppu_load_elf boot path.
"""
import pathlib, sys, subprocess
root=pathlib.Path(sys.argv[1])
out=pathlib.Path(sys.argv[2])
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"sysmem/prepare.py"),str(root)])
p=root/"runtime/ppu/ppu_loader.cpp"
s=p.read_text()
start=s.index("static uint16_t be16(const uint8_t* p) {")
end=s.index("    /* Patch files (PS3_PATCHES, ppu_patch.h):",start)
core=s[start:end]
def once(old,new):
    global core
    assert core.count(old)==1,old
    core=core.replace(old,new,1)
once("    fseek(f, 0, SEEK_END);\n    long sz = ftell(f);\n    fseek(f, 0, SEEK_SET);",
"""    if (fseek(f, 0, SEEK_END)) { fclose(f); return 0; }
    long sz = ftell(f);
    if (sz < 64 || fseek(f, 0, SEEK_SET)) { fclose(f); return 0; }""")
once("    uint32_t entry = (uint32_t)be64(file + 24);",
"""    uint64_t entry64 = be64(file + 24);
    if (!entry64 || entry64 > UINT32_MAX) { free(file); return 0; }
    uint32_t entry = (uint32_t)entry64;""")
once("    int loaded = 0;", """    if (phentsize < 56 || phoff > fsz || (uint64_t)phnum * phentsize > fsz - phoff) {
        free(file); return 0;
    }
    // Preflight every load/TLS header before touching any guest pages.
    // Malformed segments must not turn into truncated 32-bit addresses.
    for (uint16_t i = 0; i < phnum; ++i) {
        const uint8_t* ph = file + phoff + (uint64_t)i * phentsize;
        uint32_t type = be32(ph);
        if (type != 1 && type != 7) continue;
        uint64_t off=be64(ph+8), va=be64(ph+16), filesz=be64(ph+32), memsz=be64(ph+40);
        if (filesz > memsz || off > fsz || filesz > fsz-off ||
            va > UINT32_MAX || memsz > UINT32_MAX || memsz > 0x100000000ULL-va) {
            free(file); return 0;
        }
    }
    g_tls_vaddr = g_tls_filesz = g_tls_memsz = 0;
    int loaded = 0;""")
once("        memcpy(vm_base + (uint32_t)p_vaddr, file + p_offset, (size_t)p_filesz);",
"""        if (vm_commit((uint32_t)p_vaddr, (uint32_t)p_memsz) != CELL_OK) {
            fprintf(stderr, "[ppu] NX segment commit failed: %u\\n", i);
            free(file); return 0;
        }
        memcpy(vm_base + (uint32_t)p_vaddr, file + p_offset, (size_t)p_filesz);""")
# Test only the source-derived segment copy portion. The patch/diagnostic and
# real loader state hooks are not linked, and remain an integration task.
out.mkdir(parents=True,exist_ok=True)
prefix='''// Generated from pinned ppu_loader.cpp: ELF segment core only.
#include "runtime/memory/vm.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
static uint32_t g_tls_vaddr, g_tls_filesz, g_tls_memsz;
extern "C" void nx_test_tls(uint32_t* va, uint32_t* fs, uint32_t* ms) {
    *va=g_tls_vaddr; *fs=g_tls_filesz; *ms=g_tls_memsz;
}
'''
core=core.replace('extern "C" uint32_t ppu_load_elf(', 'extern "C" uint32_t nx_test_load_elf(',1)
(out/"elf_core.cpp").write_text(prefix+core+"    free(file);\n    return loaded ? entry : 0;\n}\n")
(out/"elf_core.diff").write_text("".join(__import__("difflib").unified_diff(s[start:end].splitlines(True),core.splitlines(True),fromfile="pinned ppu_loader.cpp segment core",tofile="NX test segment core")))
print("Generated exact-pin ELF segment test core. Full boot loader remains unmodified.")
