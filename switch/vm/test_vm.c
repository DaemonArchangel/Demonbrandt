// C translation unit deliberately isolates upstream PS3 typedefs from libnx.
#include "runtime/memory/vm.h"
#include <inttypes.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
static int check(const char* label,int ok){nx_log("%s=%s\n",label,ok?"PASS":"FAIL");return ok;}
int nx_vm_test(void){
    int ok=check("VM_INIT",vm_init()==CELL_OK);
    if(!ok)return 0;
    ok &= check("ALIGN",((uintptr_t)vm_base&0xffffffffu)==0);
    ok &= check("MAIN_ZERO",*(uint32_t*)vm_to_host(VM_MAIN_MEM_BASE)==0);
    ok &= check("EA_ROUNDTRIP",vm_to_guest(vm_to_host(0x12345678))==0x12345678);
    // Pin's VM_MAIN_MEM_SIZE actually extends 64KiB into RSX; preserve it for header test.
    ok &= check("ZERO_PAGE",vm_commit(0,4096)==CELL_OK);
    if(ok)*(uint32_t*)vm_to_host(0)=0xaabbccdd;
    ok &= check("DEFAULT_LAYOUT",vm_rsx_local_base()==0xc0000000&&vm_rsx_local_size()==0x10000000&&vm_sysmem_base()==0x40000000&&vm_sysmem_size()==0x10000000&&vm_sysmem_high_size()==0);
    uint32_t low=0,high=0;
    uint32_t a=vm_sysmem_take(&low,&high,0x200000,0x100000);
    ok &= check("SYSMEM_TAKE",a==0x40000000);
    if(ok)ok &= check("SYSMEM_COMMIT",vm_commit(a,0x200000)==CELL_OK);
    if(ok){
        uint32_t* p=vm_to_host(a);p[0]=0x12345678;p[0x200000/4-1]=0x87654321;
        uint64_t bytes=nx_vm_backed_bytes();
        ok &= check("OVERLAP_IDEMPOTENT",vm_commit(a+4096,4096)==CELL_OK&&nx_vm_backed_bytes()==bytes&&p[0]==0x12345678);
        ok &= check("RO_REJECTED",vm_protect(a,0x200000,1,0,0)==(int32_t)CELL_ENOTSUP);
        ok &= check("PARTIAL_NONE_REJECTED",vm_protect(a+4096,4096,0,0,0)==(int32_t)CELL_ENOTSUP);
        int no=vm_protect(a,0x200000,0,0,0)==CELL_OK&&nx_vm_is_unmapped(a);
        ok &= check("WHOLE_NONE",no);
        int rw=vm_protect(a,0x200000,1,1,0)==CELL_OK;
        ok &= check("WHOLE_RW_RESTORE",rw);
        if(rw)ok &= check("CONTENTS_RETAINED",p[0]==0x12345678&&p[0x200000/4-1]==0x87654321);
    }
    vm_stack_alloc sa;vm_stack_alloc_init(&sa);
    uint32_t s=vm_stack_allocate(&sa,VM_PPU_STACK_SIZE);
    ok &= check("STACK_GUARD",s==VM_STACK_BASE+4096&&nx_vm_is_unmapped(VM_STACK_BASE));
    ok &= check("GUARD_COMMIT_REJECTED",vm_commit(VM_STACK_BASE,4096)!=CELL_OK);
    if(s){*(uint32_t*)vm_to_host(s)=0xcafef00d;ok &= check("STACK_RW",*(uint32_t*)vm_to_host(s)==0xcafef00d);}
    int spu=vm_spu_ls_map(0)==CELL_OK&&vm_spu_ls_map(1)==CELL_OK;
    ok &= check("SPU_LS_MAP",spu&&vm_spu_ls_map(8)==(int32_t)CELL_EINVAL);
    if(spu){vm_spu_ls_host_ptr(0)[0]=0x12;vm_spu_ls_host_ptr(1)[0]=0x34;ok &= check("SPU_LS_INDEPENDENT",vm_spu_ls_host_ptr(0)[0]==0x12&&vm_spu_ls_host_ptr(1)[0]==0x34);}
    int rsx=vm_commit(vm_rsx_local_base(),vm_rsx_local_size())==CELL_OK;
    ok &= check("RSX_COMMIT",rsx);
    if(rsx){uint8_t* p=vm_to_host(vm_rsx_local_base());p[0]=0x42;p[vm_rsx_local_size()-1]=0x24;ok &= check("RSX_RW",p[0]==0x42&&p[vm_rsx_local_size()-1]==0x24);}
    ok &= check("WRAP_REJECTED",vm_commit(0xfffff000,8192)!=CELL_OK);
    nx_log("backed_bytes=%" PRIu64 "\n",nx_vm_backed_bytes());
    vm_shutdown();
    ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    if(!vm_base){int restart=vm_init()==CELL_OK;ok &= check("REINIT",restart);if(restart){vm_shutdown();ok &= check("REINIT_CLEANUP",!vm_base&&!nx_vm_backed_bytes());}}
    return ok;
}
