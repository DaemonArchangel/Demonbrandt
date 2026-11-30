// Actual generated PPC64 -> C++ lift, minimal test-only host ABI.
#include "ppu_recomp.h"
#include "runtime/memory/vm.h"
#include "fixture.h"
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
extern "C" uint32_t nx_test_load_elf(const char*);
extern "C" void nx_lv2_init();
extern "C" void nx_lv2_dispatch(void*);
extern "C" int nx_context_abi(size_t,size_t,size_t,size_t);
extern "C" uint32_t nx_bump();
extern "C" { PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*)=nullptr; }
namespace {
constexpr uint32_t data=0x30002000, code=0x30000000, in=data+8, out=data+16;
unsigned calls=0;
bool check(const char* n,bool ok){nx_log("%s=%s\n",n,ok?"PASS":"FAIL");return ok;}
[[noreturn]] void fail(){nx_log("UNEXPECTED_TEST_ABI_ACCESS\n");std::abort();}
uint8_t* ptr(uint64_t addr,size_t n){
    // Only fixture page and the known allocated output page, not a production VM accessor.
    if(addr>=data && addr<=uint64_t(data)+4096 && n<=uint64_t(data)+4096-addr)return vm_base+addr;
    if(addr>=0x40000000ULL && addr<=0x40010000ULL && n<=0x40010000ULL-addr && !nx_vm_is_unmapped(uint32_t(addr)))return vm_base+addr;
    fail();
}
template<class T> T read(uint64_t a){T v=0;auto* p=ptr(a,sizeof(T));for(size_t i=0;i<sizeof(T);++i)v=T((v<<8)|p[i]);return v;}
template<class T> void write(uint64_t a,T v){auto* p=ptr(a,sizeof(T));for(size_t i=sizeof(T);i;){p[--i]=uint8_t(v);v>>=8;}}
}
extern "C" uint8_t vm_read8(uint64_t a){return read<uint8_t>(a);}
extern "C" uint16_t vm_read16(uint64_t a){return read<uint16_t>(a);}
extern "C" uint32_t vm_read32(uint64_t a){return read<uint32_t>(a);}
extern "C" uint64_t vm_read64(uint64_t a){return read<uint64_t>(a);}
extern "C" void vm_write8(uint64_t a,uint8_t v){write(a,v);}
extern "C" void vm_write16(uint64_t a,uint16_t v){write(a,v);}
extern "C" void vm_write32(uint64_t a,uint32_t v){write(a,v);}
extern "C" void vm_write64(uint64_t a,uint64_t v){write(a,v);}
extern "C" void lv2_syscall(ppu_context* ctx){if(ctx->gpr[11]!=348)fail();++calls;nx_lv2_dispatch(ctx);}
extern "C" void ps3_indirect_call(ppu_context*){fail();}
extern "C" void ps3_hle_call(unsigned,ppu_context*){fail();}
extern "C" uint64_t ppu_timebase_now(){fail();}
extern "C" int ppu_stwcx32(uint64_t,uint32_t,uint32_t){fail();}
extern "C" int ppu_stdcx64(uint64_t,uint64_t,uint64_t){fail();}
extern "C" int nx_vm_test(){
    bool ok=check("VM_INIT",vm_init()==CELL_OK);
    if(!ok)return 0;
    ok &= check("PPU_CONTEXT_ABI",nx_context_abi(sizeof(ppu_context),offsetof(ppu_context,vr),offsetof(ppu_context,cia),offsetof(ppu_context,reserve_valid)));
    const char* path="sdmc:/switch/demonbrandt-ppu-fixture.elf";
    FILE* f=std::fopen(path,"wb");bool saved=false;
    if(f){size_t n=std::fwrite(fixture,1,sizeof fixture,f);int c=std::fclose(f);saved=n==sizeof fixture&&c==0;}
    uint32_t opd=saved?nx_test_load_elf(path):0;
    ok &= check("ELF_OPD",opd==data);
    if(opd==data&&ok){
        uint32_t ea=vm_read32(opd),toc=vm_read32(opd+4);
        void(*entry)(ppu_context*)=nullptr;
        for(uint64_t i=0;i<function_table_count;++i)if(function_table[i].addr==ea)entry=function_table[i].func;
        ok &= check("GENERATED_FUNCTION_TABLE",ea==code&&toc==data+0x100&&entry);
        nx_lv2_init();
        vm_stack_alloc sa;vm_stack_alloc_init(&sa);
        uint32_t stack=vm_stack_allocate(&sa,VM_PPU_STACK_SIZE);
        ok &= check("GUEST_STACK",stack&&nx_vm_is_unmapped(VM_STACK_BASE));
        if(ok){
            ppu_context ctx{};
            ctx.gpr[1]=stack+VM_PPU_STACK_SIZE-48;ctx.gpr[2]=toc;ctx.gpr[3]=in;ctx.gpr[5]=out;
            nx_log("dispatch generated PPC function ea=%08x\n",ea);
            entry(&ctx);
            ok &= check("LIFTED_ARITHMETIC",vm_read32(out)==49&&ctx.gpr[6]==49);
            ok &= check("LIFTED_SYSCALL",calls==1&&ctx.gpr[3]==0&&vm_read32(out+4)==0x40000000);
            if(ok){
                vm_write32(0x40000000,0x12345678);
                ok &= check("LV2_ALLOCATED_MEMORY",vm_read32(0x40000000)==0x12345678);
                uint32_t bump=nx_bump();
                bool guard=nx_vm_guard(bump)==0;
                vm_write32(out+4,0xfeedface);vm_write32(in,100);
                ctx={};ctx.gpr[1]=stack+VM_PPU_STACK_SIZE-48;ctx.gpr[2]=toc;ctx.gpr[3]=in;ctx.gpr[5]=out;
                if(guard)entry(&ctx);
                ok &= check("LIFTED_SYSCALL_FAILURE",guard&&calls==2&&uint32_t(ctx.gpr[3])==uint32_t(CELL_ENOMEM)&&vm_read32(out)==107&&vm_read32(out+4)==0xfeedface&&nx_bump()==bump);
            }
        }
    }
    if(saved)ok &= check("FIXTURE_REMOVE",std::remove(path)==0);
    vm_shutdown();ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    return ok;
}
