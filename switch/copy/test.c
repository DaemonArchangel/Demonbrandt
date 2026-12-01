// Actual pinned VM header, with the existing NX overlay; no libnx typedefs.
#include "runtime/memory/vm.h"
#include <stdint.h>
#include <string.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
static int check(const char* name,int ok){nx_log("%s=%s\n",name,ok?"PASS":"FAIL");return ok;}
static int all(const unsigned char* b,size_t n,unsigned char v){
    for(size_t i=0;i<n;++i)if(b[i]!=v)return 0;
    return 1;
}
int nx_checked_copy_test(void){
    const uint32_t a=0x40000000u, b=a+4096, hole=b+4096, guard=hole+4096;
    unsigned char input[32], output[32], sentinel[32];
    for(unsigned i=0;i<32;++i)input[i]=(unsigned char)(i*7u+3u);
    memset(sentinel,0xa5,sizeof sentinel);
    int ok=check("BEFORE_INIT_REJECT",!nx_vm_copy_from_guest(output,a,1));
    int init=vm_init()==CELL_OK;
    ok &= check("VM_INIT",init);
    if(!init)return 0;
    ok &= check("ARENA_ALIGNED",(uintptr_t)vm_base>=0x100000000ULL&&((uintptr_t)vm_base&0xffffffffULL)==0);
    int setup=vm_commit(a,4096)==CELL_OK&&vm_commit(b,4096)==CELL_OK&&
        nx_vm_guard(guard)==CELL_OK&&nx_vm_is_unmapped(hole)&&nx_vm_is_unmapped(guard);
    ok &= check("DISTINCT_REGIONS_AND_HOLES",setup);
    if(setup){
        memset(output,0,sizeof output);
        ok &= check("CROSS_REGION_WRITE",nx_vm_copy_to_guest(b-16,input,sizeof input));
        ok &= check("CROSS_REGION_READ",nx_vm_copy_from_guest(output,b-16,sizeof output)&&!memcmp(input,output,sizeof input));
        // Independently inspect the two known-mapped endpoints, not the copy API.
        ok &= check("ENDPOINT_BYTES",*(const uint8_t*)vm_to_host(b-16)==input[0]&&
            *(const uint8_t*)vm_to_host(b+15)==input[31]);
        ok &= check("SEED_HOLE_EDGE",nx_vm_copy_to_guest(hole-16,sentinel,16));
        memset(output,0xa5,sizeof output);
        ok &= check("HOLE_READ_ATOMIC_REJECT",!nx_vm_copy_from_guest(output,hole-16,32)&&all(output,32,0xa5));
        ok &= check("HOLE_WRITE_ATOMIC_REJECT",!nx_vm_copy_to_guest(hole-16,input,32)&&
            nx_vm_copy_from_guest(output,hole-16,16)&&all(output,16,0xa5));
        ok &= check("GUARD_REJECT",!nx_vm_copy_from_guest(output,guard,1)&&!nx_vm_copy_to_guest(guard,input,1));
        ok &= check("ZERO_NULL_LENGTH_REJECT",!nx_vm_copy_from_guest(output,0,1)&&!nx_vm_copy_to_guest(0,input,1)&&
            !nx_vm_copy_from_guest(0,a,1)&&!nx_vm_copy_to_guest(a,0,1)&&!nx_vm_copy_from_guest(output,a,0));
        ok &= check("EA_WIDTH_OVERFLOW_REJECT",!nx_vm_copy_from_guest(output,0x100000000ULL+a,1)&&
            !nx_vm_copy_to_guest(UINT64_MAX,input,1)&&!nx_vm_copy_to_guest(0xfffffff0ULL,input,32)&&
            !nx_vm_copy_from_guest(output,a,SIZE_MAX));
        ok &= check("GUEST_ALIAS_HOST_BUFFER_REJECT",!nx_vm_copy_from_guest(vm_base+a,b,1)&&
            !nx_vm_copy_to_guest(a,vm_base+b,1));
        int hidden=vm_protect(b,4096,0,0,0)==CELL_OK;
        ok &= check("PROTECT_NONE",hidden);
        if(hidden){
            memset(output,0xa5,sizeof output);
            ok &= check("PROTECTED_REJECT",!nx_vm_copy_from_guest(output,b-16,32)&&all(output,32,0xa5)&&
                !nx_vm_copy_to_guest(b-16,sentinel,32));
        }
        int restored=vm_protect(b,4096,1,1,0)==CELL_OK;
        ok &= check("RESTORE_RW",restored);
        if(restored)ok &= check("RESTORED_CONTENTS",nx_vm_copy_from_guest(output,b-16,32)&&!memcmp(input,output,32));
        // Host address as a full-width guest EA is never accepted when outside
        // guest width. Low host pointers are not dereferenced as host addresses.
        uintptr_t hp=(uintptr_t)input;
        if(hp>=0x100000000ULL)ok &= check("HIGH_HOST_ADDRESS_REJECT",!nx_vm_copy_from_guest(output,hp,1));
        else nx_log("HIGH_HOST_ADDRESS_REJECT=SKIP (host buffer below 4 GiB)\n");
    }
    vm_shutdown();
    ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    ok &= check("AFTER_SHUTDOWN_REJECT",!nx_vm_copy_from_guest(output,a,1)&&!nx_vm_copy_to_guest(a,input,1));
    return ok;
}
