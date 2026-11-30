#!/usr/bin/env python3
"""Build-only overlay for the exact pinned VM header. Fail on source drift."""
import pathlib, subprocess, sys
root=pathlib.Path(sys.argv[1])
pin="3b71de065cbc548e7356a7e685ded1249a70702a"
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()==pin
p=root/"runtime/memory/vm.h"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new,1)
once("#ifdef _WIN32\n  #define WIN32_LEAN_AND_MEAN", "#if defined(__SWITCH__)\n  #include \"nx_vm.h\"\n#elif defined(_WIN32)\n  #define WIN32_LEAN_AND_MEAN")
once("#ifdef _WIN32\n    return VM_PAGE_SIZE;", "#if defined(_WIN32) || defined(__SWITCH__)\n    return VM_PAGE_SIZE;")
once("#ifndef _WIN32\n/* mprotect", "#if !defined(_WIN32) && !defined(__SWITCH__)\n/* mprotect")
def wrap(signature, body):
    global s
    start=s.index(signature)
    a=s.index("{",start)
    depth=1
    b=a+1
    while depth:
        if s[b]=="{": depth+=1
        elif s[b]=="}": depth-=1
        b+=1
    s=s[:a+1]+"\n#ifdef __SWITCH__\n"+body+"\n#else"+s[a+1:b-1]+"#endif\n"+s[b-1:]
wrap("static inline int32_t vm_init(void)\n", """    if (vm_base) return CELL_OK;
    if (nx_vm_reserve(&vm_base)) return CELL_ENOMEM;
    // Boot harness needs its own policy; this is vm.h only.
    if (nx_vm_commit(VM_MAIN_MEM_BASE, VM_MAIN_MEM_SIZE) != 0) {
        nx_vm_release(); vm_base = 0; return CELL_ENOMEM;
    }
    return CELL_OK;""")
wrap("static inline void vm_shutdown(void)\n", """    if (nx_vm_release() == 0) vm_base = 0;""")
wrap("static inline int32_t vm_commit(uint32_t addr, uint32_t size)\n", """    return VM_READY ? nx_vm_commit(addr, size) : CELL_EFAULT;""")
wrap("static inline int32_t vm_protect(uint32_t addr, uint32_t size, int read, int write, int exec)\n", """    return VM_READY ? nx_vm_protect(addr, size, read, write, exec) : CELL_EFAULT;""")
wrap("static inline uint32_t vm_stack_allocate(vm_stack_alloc* sa, uint32_t stack_size)\n", """    uint64_t size = ((uint64_t)stack_size + VM_PAGE_SIZE - 1) & ~(uint64_t)(VM_PAGE_SIZE - 1);
    uint64_t base = sa->next_addr;
    if (!size || base + VM_PAGE_SIZE + size > sa->region_end) return 0;
    if (nx_vm_guard((uint32_t)base) != CELL_OK) return 0;
    if (vm_commit((uint32_t)(base + VM_PAGE_SIZE), (uint32_t)size) != CELL_OK) return 0;
    sa->next_addr = (uint32_t)(base + VM_PAGE_SIZE + size);
    return (uint32_t)(base + VM_PAGE_SIZE);""")
p.write_text(s)
print("Applied exact-pin VM header overlay; desktop branches retained.")
