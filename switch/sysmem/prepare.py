#!/usr/bin/env python3
"""Apply Horizon syscall failure handling to a fresh, pinned VM overlay."""
import pathlib, sys, subprocess
root=pathlib.Path(sys.argv[1])
subprocess.check_call([sys.executable,str(pathlib.Path(__file__).resolve().parent.parent/"vm/prepare.py"),str(root)])
p=root/"runtime/syscalls/sys_memory.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new,1)
# Keep the bump lock through the commit on Horizon. Roll back BOTH windows and
# leave records, total allocated, and guest out-pointer unchanged on failure.
once("    /* The first range while the block fits there, then the second (vm.h) */", """#ifdef __SWITCH__
    uint32_t old_low=g_sys_mem_bump_ptr, old_high=s_sys_mem_bump_high;
#endif
    /* The first range while the block fits there, then the second (vm.h) */""")
once("    s_total_allocated += size;", """#ifdef __SWITCH__
    if (vm_commit(alloc_addr,size) != CELL_OK) {
        g_sys_mem_bump_ptr=old_low;
        s_sys_mem_bump_high=old_high;
        bump_unlock();
        return (int64_t)(int32_t)CELL_ENOMEM;
    }
#endif
    s_total_allocated += size;""")
once("    if (vm_commit(alloc_addr, size) != CELL_OK) {\n        a->active = 0;\n        return (int64_t)(int32_t)CELL_ENOMEM;\n    }", """#ifndef __SWITCH__
    if (vm_commit(alloc_addr, size) != CELL_OK) {
        a->active = 0;
        return (int64_t)(int32_t)CELL_ENOMEM;
    }
#endif""")
# mmapper address and memory: same transactional bump policy.
once("""    const uint32_t alloc_addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, alignment);
    if (!alloc_addr) {
        bump_unlock();
        return (int64_t)(int32_t)CELL_ENOMEM;
    }

    bump_unlock();

    /* Commit the reserved region */
    vm_commit(alloc_addr, size);""", """#ifdef __SWITCH__
    uint32_t old_low=g_sys_mem_bump_ptr, old_high=s_sys_mem_bump_high;
#endif
    const uint32_t alloc_addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, alignment);
    if (!alloc_addr) {
#ifdef __SWITCH__
        g_sys_mem_bump_ptr=old_low; s_sys_mem_bump_high=old_high;
#endif
        bump_unlock();
        return (int64_t)(int32_t)CELL_ENOMEM;
    }
#ifdef __SWITCH__
    if (vm_commit(alloc_addr,size) != CELL_OK) {
        g_sys_mem_bump_ptr=old_low; s_sys_mem_bump_high=old_high;
        bump_unlock();
        return (int64_t)(int32_t)CELL_ENOMEM;
    }
    bump_unlock();
#else
    bump_unlock();
    /* Commit the reserved region */
    vm_commit(alloc_addr, size);
#endif""")
once("""    bump_lock();
    const uint32_t addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, VM_PAGE_SIZE);
    bump_unlock();
    if (!addr)
        return (int64_t)(int32_t)CELL_ENOMEM;

    vm_commit(addr, size);""", """    bump_lock();
#ifdef __SWITCH__
    uint32_t old_low=g_sys_mem_bump_ptr, old_high=s_sys_mem_bump_high;
#endif
    const uint32_t addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, VM_PAGE_SIZE);
#ifdef __SWITCH__
    if (!addr || vm_commit(addr,size) != CELL_OK) {
        g_sys_mem_bump_ptr=old_low; s_sys_mem_bump_high=old_high;
        bump_unlock();
        return (int64_t)(int32_t)CELL_ENOMEM;
    }
    bump_unlock();
#else
    bump_unlock();
    if (!addr)
        return (int64_t)(int32_t)CELL_ENOMEM;
    vm_commit(addr, size);
#endif""")
# Failed vm_sysmem_take may initialize bump variables, restore those too.
once("""    uint32_t alloc_addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, alignment);
    if (!alloc_addr) {
        bump_unlock();""", """    uint32_t alloc_addr = vm_sysmem_take(&g_sys_mem_bump_ptr, &s_sys_mem_bump_high, size, alignment);
    if (!alloc_addr) {
#ifdef __SWITCH__
        g_sys_mem_bump_ptr=old_low; s_sys_mem_bump_high=old_high;
#endif
        bump_unlock();""")
# Prevent overflow in alignment before committing. Other ABI validation unchanged.
s=s.replace("    size = VM_ALIGN_UP(size, alignment);", """#ifdef __SWITCH__
    if (!alignment || (alignment & (alignment-1)) ||
        (uint64_t)size+alignment-1 > UINT32_MAX)
        return (int64_t)(int32_t)CELL_EINVAL;
#endif
    size = VM_ALIGN_UP(size, alignment);""")
once("    size = VM_ALIGN_UP(size, VM_PAGE_SIZE);", """#ifdef __SWITCH__
    if ((uint64_t)size+VM_PAGE_SIZE-1 > UINT32_MAX)
        return (int64_t)(int32_t)CELL_EINVAL;
#endif
    size = VM_ALIGN_UP(size, VM_PAGE_SIZE);""")
p.write_text(s)
print("Applied pinned syscall overlay (desktop branches preserved).")
