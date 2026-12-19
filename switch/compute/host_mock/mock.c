/* Host harness only; substitutes original C recurrence for the lift. */
#include "runtime/spu/spu_lifted_job.h"
#include "nx_dma_range.h"
#include "nx_vm.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
enum { BASE=0x0030b000, STRIDE=0x200 };
static unsigned char guest[STRIDE*3];
int nx_dma_range_rw(uint32_t a,size_t n){return a>=BASE&&a-BASE<=sizeof guest&&n<=sizeof guest-(a-BASE);}
int nx_vm_copy_from_guest(void*p,uint32_t a,size_t n){if(!nx_dma_range_rw(a,n))return 0;memcpy(p,guest+a-BASE,n);return 1;}
int nx_vm_copy_to_guest(uint32_t a,const void*p,size_t n){if(!nx_dma_range_rw(a,n))return 0;memcpy(guest+a-BASE,p,n);return 1;}
static uint32_t get(const unsigned char*p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put(unsigned char*p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
void spu_func_00001400(spu_context*p){(void)p;}
int spu_run_lifted_job(void(*f)(spu_context*),unsigned char*ls,uint32_t a){
    (void)f;uint32_t v[16];unsigned char in[64],out[64];
    if(!nx_vm_copy_from_guest(in,a,64))return 1;
    for(unsigned i=0;i<16;++i)v[i]=get(in+4*i);
    for(unsigned k=0;k<240000;++k)
        for(unsigned i=0;i<4;++i){v[i]+=v[4+i];v[4+i]^=v[i];v[8+i]+=v[12+i];v[12+i]^=v[8+i];}
    for(unsigned i=0;i<16;++i)put(out+4*i,v[i]);
    if(!nx_vm_copy_to_guest(a+128,out,64))return 1;
    for(unsigned i=0;i<16;i+=4)put(ls+0x300+i,0x1234);
    if(getenv("INJECT_FAIL"))ls[0x300]=0xff;
    return 0;
}
int nx_ppu_compute(uint64_t*v,uint32_t n){
    if(!n||n>4000000)return 0;
    for(unsigned i=0;i<n;++i){v[0]+=v[1];v[1]^=v[0];v[2]+=v[3];v[3]^=v[2];}
    return 1;
}
extern int nx_ppu_bounds_test(void);
extern int nx_compute_reuse_test(void);
int main(void){return nx_ppu_bounds_test()&&nx_compute_reuse_test()?0:1;}
