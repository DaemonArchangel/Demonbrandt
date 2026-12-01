// Actual LV2 table after synthetic boot; no libnx typedefs.
#include "runtime/syscalls/sys_memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int lv2_try_syscall(ppu_context*);
static int check(const char* name,int ok){
    printf("%s=%s\n",name,ok?"PASS":"FAIL");return ok;
}
static int sdk(uint64_t ea,int32_t expected){
    ppu_context ctx={0};
    ctx.thread_id=1;
    ctx.gpr[11]=25; // sys_process_get_sdk_version
    ctx.gpr[3]=1;
    ctx.gpr[4]=ea;
    int handled=lv2_try_syscall(&ctx);
    if(!handled||ctx.gpr[3]!=(uint64_t)(int64_t)expected){
        printf("SDK_CALL ea=%016llx handled=%d rc=%016llx expected=%08x\n",
               (unsigned long long)ea,handled,(unsigned long long)ctx.gpr[3],(unsigned)expected);
        return 0;
    }
    return 1;
}
static int equal(uint64_t ea,const uint8_t* expected,size_t n){
    uint8_t out[16];
    return n<=sizeof out&&nx_vm_copy_from_guest(out,ea,n)&&memcmp(out,expected,n)==0;
}
int nx_checked_hle_test(void){
    const uint32_t a=0x41000000,b=a+4096,hole=b+4096,guard=hole+4096;
    const uint8_t value[4]={0x12,0x34,0x56,0x78};
    const uint8_t sent[8]={0xa5,0xa5,0xa5,0xa5,0xa5,0xa5,0xa5,0xa5};
    const uint8_t around[8]={0xa5,0xa5,0x12,0x34,0x56,0x78,0xa5,0xa5};
    const int32_t fault=(int32_t)CELL_EFAULT;
    int setup=nx_vm_is_unmapped(a)&&nx_vm_is_unmapped(b)&&
        nx_vm_is_unmapped(hole)&&nx_vm_is_unmapped(guard)&&
        vm_commit(a,4096)==CELL_OK&&vm_commit(b,4096)==CELL_OK&&
        nx_vm_guard(guard)==CELL_OK;
    if(!check("SDK_SETUP",setup))return 0;
    if(!check("SDK_OVERRIDE",setenv("PS3_SDK_VERSION","0x12345678",1)==0))return 0;
    int ok=1;
    ok &= check("SDK_VALID_BE",nx_vm_copy_to_guest(a,sent,8)&&sdk(a+2,0)&&equal(a,around,8));
    ok &= check("SDK_CROSS_REGION",nx_vm_copy_to_guest(b-4,sent,8)&&sdk(b-2,0)&&equal(b-4,around,8));
    ok &= check("SDK_HOLE_ATOMIC",nx_vm_copy_to_guest(hole-4,sent,4)&&sdk(hole-2,fault)&&equal(hole-4,sent,4));
    ok &= check("SDK_NULL",sdk(0,fault));
    ok &= check("SDK_UNMAPPED",sdk(hole,fault));
    ok &= check("SDK_GUARD",sdk(guard,fault));
    ok &= check("SDK_HIGH_ALIAS",nx_vm_copy_to_guest(a,sent,8)&&
        sdk(0x100000000ULL+a+2,fault)&&equal(a,sent,8));
    ok &= check("SDK_OVERFLOW",sdk(UINT64_MAX,fault)&&sdk(0xfffffffeULL,fault));
    // The high arena is guaranteed >4GiB by the boot diagnostic.
    ok &= check("SDK_NATIVE_HIGH",sdk((uintptr_t)vm_base+a,fault)&&equal(a,sent,8));
    int hidden=vm_protect(b,4096,0,0,0)==CELL_OK;
    ok &= check("SDK_PROTECT_NONE",hidden);
    if(hidden)ok &= check("SDK_PROTECTED",sdk(b,fault)&&sdk(b-2,fault));
    int restored=vm_protect(b,4096,1,1,0)==CELL_OK;
    ok &= check("SDK_RESTORE_RW",restored);
    if(restored)ok &= check("SDK_PROTECTED_CONTENTS",equal(b-4,around,8)&&sdk(b+16,0)&&equal(b+16,value,4));
    ok &= check("SDK_OVERRIDE_CLEAR",unsetenv("PS3_SDK_VERSION")==0);
    return ok;
}
