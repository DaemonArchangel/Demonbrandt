// Exact upstream LV2 table + memory modules; no mock handlers.
#include "runtime/syscalls/sys_memory.h"
#include "runtime/syscalls/sys_vm.h"
#include <inttypes.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
static lv2_syscall_table table;
static ppu_context ctx;
enum { OUT=0x20000, INFO=0x20100, ATTR=0x20200 };
static int check(const char* name,int ok){nx_log("%s=%s\n",name,ok?"PASS":"FAIL");return ok;}
static void put(uint32_t a,uint32_t v){unsigned char* p=vm_to_host(a);p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static uint32_t get(uint32_t a){const unsigned char* p=vm_to_host(a);return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static int64_t call(unsigned n,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t e,uint64_t f){
    ppu_context_init(&ctx);ctx.gpr[11]=n;ctx.gpr[3]=a;ctx.gpr[4]=b;ctx.gpr[5]=c;ctx.gpr[6]=d;ctx.gpr[7]=e;ctx.gpr[8]=f;
    lv2_syscall_dispatch(&table,&ctx);return (int64_t)ctx.gpr[3];
}
static unsigned active(void){unsigned n=0;for(unsigned i=0;i<SYS_MEMORY_ALLOC_MAX;i++)n+=!!g_sys_mem_allocs[i].active;return n;}
int nx_vm_test(void){
    int ok=check("VM_INIT",vm_init()==CELL_OK);
    if(!ok)return 0;
    lv2_syscall_table_init(&table);sys_memory_init(&table);sys_vm_init(&table);
    ok &= check("REGISTERED",table.handlers[SYS_MEMORY_ALLOCATE]==sys_memory_allocate&&table.handlers[SYS_VM_MEMORY_MAP]==sys_vm_memory_map);
    ok &= check("UNIMPLEMENTED_ENOSYS",call(SYS_VM_TEST,0,0,0,0,0,0)==(int32_t)CELL_ENOSYS);
    int64_t rc=call(SYS_MEMORY_GET_USER_MEMORY_SIZE,INFO,0,0,0,0,0);
    uint32_t initial=get(INFO+4);
    ok &= check("INITIAL_ACCOUNTING",rc==0&&get(INFO)==initial&&initial>0);
    rc=call(SYS_MEMORY_ALLOCATE,0x100001,SYS_MEMORY_PAGE_SIZE_1M,OUT,0,0,0);
    uint32_t a=get(OUT);
    int valid=rc==0&&a==0x40000000;
    ok &= check("LV2_ALLOC_1M",valid);
    if(valid){
        uint32_t* p=vm_to_host(a);
        ok &= check("ALLOC_ZERO",p[0]==0&&p[0x200000/4-1]==0);
        p[0]=0x12345678;p[0x200000/4-1]=0x87654321;
        rc=call(SYS_MEMORY_GET_PAGE_ATTRIBUTE,a+4096,ATTR,0,0,0,0);
        ok &= check("PAGE_ATTRIBUTE_1M",rc==0&&get(ATTR+0x10)==0x100000);
    }
    rc=call(SYS_MEMORY_ALLOCATE,0x10001,SYS_MEMORY_PAGE_SIZE_64K,OUT,0,0,0);
    uint32_t b=get(OUT);
    ok &= check("LV2_ALLOC_64K",rc==0&&b==0x40200000);
    rc=call(SYS_MEMORY_GET_USER_MEMORY_SIZE,INFO,0,0,0,0,0);
    ok &= check("ALLOC_ACCOUNTING",rc==0&&get(INFO+4)==initial-0x220000&&active()==2);
    rc=call(SYS_MMAPPER_ALLOCATE_ADDRESS,0x10000,0,0x10000,OUT,0,0);
    uint32_t m=get(OUT);
    ok &= check("MMAPPER_ADDRESS",rc==0&&m==0x40220000);
    rc=call(341,OUT,0x10000,0,0,0,0);
    ok &= check("MMAPPER_341",rc==0&&get(OUT)==0x40230000);
    rc=call(SYS_MMAPPER_ALLOCATE_SHARED_MEMORY,0x1234,0x10000,0,OUT,0,0);
    uint32_t id=get(OUT);
    ok &= check("SHARED_ID",rc==0&&id!=0);
    if(rc==0)ok &= check("SHARED_MAP",call(SYS_MMAPPER_MAP_SHARED_MEMORY,m,id,0,0,0,0)==0);
    // Force deterministic failure at next bump address, with an unmapped guard.
    uint32_t bump=g_sys_mem_bump_ptr;
    int guarded=nx_vm_guard(bump)==0;
    ok &= check("FAILURE_GUARD",guarded&&nx_vm_is_unmapped(bump));
    if(guarded){
        uint64_t bytes=nx_vm_backed_bytes();
        const uint32_t sentinel=0xfeedface;put(OUT,sentinel);
        rc=call(SYS_MEMORY_ALLOCATE,0x10000,SYS_MEMORY_PAGE_SIZE_64K,OUT,0,0,0);
        ok &= check("ALLOC_FAILURE_ROLLBACK",rc==(int32_t)CELL_ENOMEM&&get(OUT)==sentinel&&g_sys_mem_bump_ptr==bump&&active()==2&&nx_vm_backed_bytes()==bytes);
        rc=call(SYS_MEMORY_GET_USER_MEMORY_SIZE,INFO,0,0,0,0,0);
        ok &= check("FAILURE_ACCOUNTING",rc==0&&get(INFO+4)==initial-0x220000);
        rc=call(SYS_MMAPPER_ALLOCATE_ADDRESS,0x10000,0,0x10000,OUT,0,0);
        ok &= check("MMAPPER_ADDRESS_FAILURE",rc==(int32_t)CELL_ENOMEM&&get(OUT)==sentinel&&g_sys_mem_bump_ptr==bump);
        rc=call(341,OUT,0x10000,0,0,0,0);
        ok &= check("MMAPPER_341_FAILURE",rc==(int32_t)CELL_ENOMEM&&get(OUT)==sentinel&&g_sys_mem_bump_ptr==bump&&nx_vm_backed_bytes()==bytes&&nx_vm_is_unmapped(bump));
    }
    rc=call(SYS_VM_MEMORY_MAP,SYS_VM_VSIZE_ALIGN,SYS_VM_PSIZE_ALIGN,0xffffffffu,0x200,1,OUT);
    uint32_t v=get(OUT);
    int vmok=rc==0&&v==SYS_VM_REGION_BASE;
    ok &= check("SYS_VM_MAP",vmok);
    if(vmok){
        uint8_t* p=vm_to_host(v);p[0]=0x42;p[SYS_VM_VSIZE_ALIGN-1]=0x24;
        ok &= check("SYS_VM_RESIDENT",p[0]==0x42&&p[SYS_VM_VSIZE_ALIGN-1]==0x24);
        ok &= check("SYS_VM_APPEND_RETURN",call(SYS_VM_APPEND_MEMORY,v,0x10000,0,0,0,0)==0&&call(SYS_VM_RETURN_MEMORY,v,0x10000,0,0,0,0)==0);
        ok &= check("SYS_VM_UNMAP_BOOKKEEPING",call(SYS_VM_UNMAP,v,0,0,0,0,0)==0&&call(SYS_VM_UNMAP,v,0,0,0,0,0)==(int32_t)CELL_EINVAL);
    }
    if(valid)ok &= check("FREE_BOOKKEEPING",call(SYS_MEMORY_FREE,a,0,0,0,0,0)==0&&active()==1);
    nx_log("backed_bytes=%" PRIu64 "\n",nx_vm_backed_bytes());
    vm_shutdown();
    ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    return ok;
}
