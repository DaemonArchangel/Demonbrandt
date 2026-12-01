// Keep libnx and PS3 typedefs in separate translation units.
#include "runtime/memory/vm.h"
#include "joint.h"
#include <inttypes.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
enum { MAIN=VM_MAIN_MEM_BASE, SYS=0x40000000, RSX=0xc0000000,
       HLE=0x20000000, STACK_BYTES=16*1024*1024 };
static uint32_t stack;
static int check(const char* n,int pass){nx_log("%s=%s\n",n,pass?"PASS":"FAIL");return pass;}
static uint32_t pattern(uint32_t i){return (i*0x9e3779b9u)^0x6ab3c51du^(i>>11);}
static void stamp(uint32_t ea,uint32_t value){*(uint32_t*)vm_to_host(ea)=value;}
static int equal(uint32_t ea,uint32_t value){return *(uint32_t*)vm_to_host(ea)==value;}
int joint_guest_begin(void){
    if(!check("JOINT_VM_INIT",vm_init()==CELL_OK))return 0;
    if(!check("JOINT_LAYOUT",vm_sysmem_base()==SYS&&vm_sysmem_size()>=160u*1024*1024&&
        vm_rsx_local_base()==RSX&&vm_rsx_local_size()==256u*1024*1024))return 0;
    if(!check("JOINT_SYSMEM",vm_commit(SYS,160u*1024*1024)==CELL_OK))return 0;
    if(!check("JOINT_RSX",vm_commit(RSX,256u*1024*1024)==CELL_OK))return 0;
    if(!check("JOINT_HLE",vm_commit(HLE,2u*1024*1024)==CELL_OK))return 0;
    vm_stack_alloc sa;vm_stack_alloc_init(&sa);stack=vm_stack_allocate(&sa,STACK_BYTES);
    if(!check("JOINT_STACK",stack!=0&&nx_vm_is_unmapped(VM_STACK_BASE)))return 0;
    for(unsigned i=0;i<8;i++)if(vm_spu_ls_map(i)!=CELL_OK)return check("JOINT_SPU_LS",0);
    check("JOINT_SPU_LS",1);
    uint64_t bytes=nx_vm_backed_bytes();
    nx_log("guest backed_bytes=%" PRIu64 " (expected 725614592)\n",bytes);
    if(!check("JOINT_BACKING",bytes==692ull*1024*1024))return 0;
    uint32_t* p=vm_to_host(SYS),*q=vm_to_host(RSX);
    for(uint32_t i=0;i<JOINT_TOTAL/4;i++){p[i]=pattern(i);q[i]=~pattern(i);}
    stamp(MAIN,0x01234567);stamp(MAIN+VM_MAIN_MEM_SIZE-4,0x89abcdef);
    stamp(SYS+160u*1024*1024-4,0xf00dbabe);stamp(RSX+256u*1024*1024-4,0xfacecafe);
    stamp(HLE,0x11223344);stamp(HLE+2u*1024*1024-4,0x55667788);
    stamp(stack,0x12345678);stamp(stack+STACK_BYTES-4,0x87654321);
    for(unsigned i=0;i<8;i++){
        uint32_t ea=VM_SPU_BASE+i*VM_SPU_WINDOW_SIZE;
        stamp(ea,0xabc00000u+i);stamp(ea+VM_SPU_WINDOW_SIZE-4,0xdef00000u+i);
    }
    return check("JOINT_GUEST_FIXTURE",1);
}
const void* joint_guest_source(uint32_t off){
    return vm_base&&off<=JOINT_TOTAL-JOINT_CHUNK?vm_to_host(SYS+off):0;
}
void* joint_guest_dest(uint32_t off){
    return vm_base&&off<=JOINT_TOTAL-JOINT_CHUNK?vm_to_host(RSX+off):0;
}
int joint_guest_verify(void){
    if(!vm_base)return 0;
    const uint32_t* p=vm_to_host(SYS),*q=vm_to_host(RSX);
    uint32_t src_bad=0,dst_bad=0;
    for(uint32_t i=0;i<JOINT_TOTAL/4;i++){
        uint32_t v=pattern(i);src_bad+=p[i]!=v;dst_bad+=q[i]!=v;
    }
    nx_log("guest transfer bytes=%u source_bad_words=%u dest_bad_words=%u\n",JOINT_TOTAL,src_bad,dst_bad);
    int ok=check("JOINT_GUEST_DATA",!src_bad&&!dst_bad);
    int sent=equal(MAIN,0x01234567)&&equal(MAIN+VM_MAIN_MEM_SIZE-4,0x89abcdef)&&
        equal(SYS+160u*1024*1024-4,0xf00dbabe)&&equal(RSX+256u*1024*1024-4,0xfacecafe)&&
        equal(HLE,0x11223344)&&equal(HLE+2u*1024*1024-4,0x55667788)&&
        equal(stack,0x12345678)&&equal(stack+STACK_BYTES-4,0x87654321);
    for(unsigned i=0;i<8;i++){
        uint32_t ea=VM_SPU_BASE+i*VM_SPU_WINDOW_SIZE;
        sent &= equal(ea,0xabc00000u+i)&&equal(ea+VM_SPU_WINDOW_SIZE-4,0xdef00000u+i);
    }
    ok &= check("JOINT_GUEST_SENTINELS",sent&&nx_vm_is_unmapped(VM_STACK_BASE));
    ok &= check("JOINT_BACKING_RETAINED",nx_vm_backed_bytes()==692ull*1024*1024);
    return ok;
}
int joint_guest_end(void){
    vm_shutdown();
    return check("JOINT_VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
}
