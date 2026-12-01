#!/usr/bin/env python3
"""Exact-pin NX diagnostic: migrate one real LV2 output boundary, not all HLE."""
import pathlib, subprocess, sys
root=pathlib.Path(sys.argv[1])
pin="3b71de065cbc548e7356a7e685ded1249a70702a"
assert subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip()==pin
p=root/"runtime/syscalls/lv2_register.c"
s=p.read_text()
def once(old,new):
    global s
    assert s.count(old)==1,(old,s.count(old))
    s=s.replace(old,new,1)
# sys_memory.h includes vm.h, whose NX branch includes nx_vm.h.
once("    uint32_t version_ea = (uint32_t)ctx->gpr[4];", """#ifdef __SWITCH__
    uint64_t version_ea = ctx->gpr[4];
#else
    uint32_t version_ea = (uint32_t)ctx->gpr[4];
#endif""")
once("    vm_write_be32(version_ea, version);", """#ifdef __SWITCH__
    const uint8_t bytes[4]={(uint8_t)(version>>24),(uint8_t)(version>>16),
                            (uint8_t)(version>>8),(uint8_t)version};
    if(!nx_vm_copy_to_guest(version_ea,bytes,sizeof bytes)){
        ctx->gpr[3]=(uint64_t)(int64_t)(int32_t)CELL_EFAULT;
        return (int64_t)(int32_t)CELL_EFAULT;
    }
#else
    vm_write_be32(version_ea, version);
#endif""")
p.write_text(s)
print("M2c5b checked SDK-version syscall output overlay applied.")
