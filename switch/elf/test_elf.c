// Synthetic ELF64 big-endian fixtures. No game data.
// C TU isolates ps3recomp types from libnx.
#include "runtime/memory/vm.h"
#include <stdio.h>
#include <inttypes.h>
uint8_t* vm_base=0;
uint32_t ppu_vm_size=0;
uint32_t ppu_hle_inject_base=0x20000000;
extern uint32_t nx_test_load_elf(const char*);
extern void nx_test_tls(uint32_t*,uint32_t*,uint32_t*);
static const char* path="sdmc:/switch/demonbrandt-test-elf.bin";
static int check(const char* n,int ok){nx_log("%s=%s\n",n,ok?"PASS":"FAIL");return ok;}
static void be(unsigned char* p,uint64_t v,unsigned n){while(n){p[--n]=(unsigned char)v;v>>=8;}}
static void ph(unsigned char* p,uint32_t type,uint64_t off,uint64_t va,uint64_t fs,uint64_t ms){
    be(p,type,4);be(p+4,6,4);be(p+8,off,8);be(p+16,va,8);be(p+24,va,8);
    be(p+32,fs,8);be(p+40,ms,8);be(p+48,4096,8);
}
enum { SEG=0x30000000, SECOND=0x30002000, GUARD=0x30004000 };
static int fixture(unsigned mode){
    unsigned char b[512]={0};
    b[0]=0x7f;b[1]='E';b[2]='L';b[3]='F';b[4]=2;b[5]=2;b[6]=1;
    be(b+16,2,2);be(b+18,21,2);be(b+20,1,4);
    be(b+24,SEG,8);be(b+32,64,8);be(b+52,64,2);be(b+54,56,2);be(b+56,3,2);
    ph(b+64,1,256,SEG,16,0x2000);
    ph(b+120,1,272,SECOND,16,0x1000);
    ph(b+176,7,256,SEG,8,16);
    for(unsigned i=0;i<32;i++)b[256+i]=(unsigned char)(0x40+i);
    switch(mode){
        case 1:be(b+120+32,0x2000,8);break; // filesz > memsz
        case 2:be(b+120+16,0x100000000ULL,8);break;
        case 3:be(b+120+16,0xfffff000,8);be(b+120+40,0x2000,8);break;
        case 4:be(b+120+8,510,8);break;
        case 5:be(b+32,0xfffffffffffffff0ULL,8);break;
        case 6:be(b+120+16,GUARD,8);break;
    }
    FILE* f=fopen(path,"wb");if(!f)return 0;
    size_t n=fwrite(b,1,sizeof b,f);int close=fclose(f);
    return n==sizeof b&&close==0;
}
int nx_vm_test(void){
    int ok=check("VM_INIT",vm_init()==CELL_OK);
    if(!ok)return 0;
    uint64_t before=nx_vm_backed_bytes();
    const char* names[]={"FILESZ_GT_MEMSZ_REJECTED","HIGH_EA_REJECTED","WRAP_REJECTED","FILE_RANGE_REJECTED","PH_TABLE_REJECTED"};
    for(unsigned i=1;i<=5;i++){
        int pass=fixture(i)&&nx_test_load_elf(path)==0&&nx_vm_backed_bytes()==before&&nx_vm_is_unmapped(SEG);
        ok &= check(names[i-1],pass);
    }
    int loaded=fixture(0)&&nx_test_load_elf(path)==SEG;
    ok &= check("ELF_ENTRY",loaded);
    if(loaded){
        const unsigned char* a=vm_to_host(SEG),*b=vm_to_host(SECOND);
        int data=1,zero=1;
        for(unsigned i=0;i<16;i++){data &= a[i]==0x40+i;data &= b[i]==0x50+i;}
        for(unsigned i=16;i<0x2000;i++)zero &= a[i]==0;
        for(unsigned i=16;i<0x1000;i++)zero &= b[i]==0;
        ok &= check("PT_LOAD_DATA",data);
        ok &= check("BSS_ZERO",zero);
        uint32_t va,fs,ms;nx_test_tls(&va,&fs,&ms);
        ok &= check("PT_TLS_METADATA",va==SEG&&fs==8&&ms==16);
        ok &= check("SPARSE_COMMIT",nx_vm_backed_bytes()==before+0x3000);
        ok &= check("EA_ROUNDTRIP",vm_to_guest(a)==SEG);
        // Idempotent reload must not create another backing allocation.
        uint64_t bytes=nx_vm_backed_bytes();
        ok &= check("RELOAD",nx_test_load_elf(path)==SEG&&nx_vm_backed_bytes()==bytes);
        int guard=nx_vm_guard(GUARD)==CELL_OK;
        ok &= check("COMMIT_FAILURE",guard&&fixture(6)&&nx_test_load_elf(path)==0&&nx_vm_is_unmapped(GUARD));
    }
    if(remove(path)!=0)ok &= check("FIXTURE_REMOVE",0);
    vm_shutdown();
    ok &= check("VM_SHUTDOWN",!vm_base&&!nx_vm_backed_bytes());
    return ok;
}
