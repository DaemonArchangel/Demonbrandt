// Real pinned C LV2 handlers; ABI bridge copies context rather than aliasing types.
#include "runtime/syscalls/sys_memory.h"
#include "runtime/syscalls/sys_vm.h"
#include <stddef.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
static lv2_syscall_table table;
void nx_lv2_init(void){lv2_syscall_table_init(&table);sys_memory_init(&table);sys_vm_init(&table);}
int nx_context_abi(size_t size,size_t vr,size_t cia,size_t reserve){
    return size==sizeof(ppu_context)&&vr==offsetof(ppu_context,vr)&&cia==offsetof(ppu_context,cia)&&reserve==offsetof(ppu_context,reserve_valid);
}
void nx_lv2_dispatch(void* raw){ppu_context ctx;memcpy(&ctx,raw,sizeof ctx);lv2_syscall_dispatch(&table,&ctx);memcpy(raw,&ctx,sizeof ctx);}
uint32_t nx_bump(void){return g_sys_mem_bump_ptr;}
