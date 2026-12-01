#pragma once
#include <stdint.h>
#include <stddef.h>
// AAPCS64 cooperative context, not a preemptive exception frame.
typedef struct nx_fiber_context {
    uint64_t x[12]; // x19..x30
    uint64_t sp;
    uint64_t d[8]; // d8..d15
    uint64_t fpcr,fpsr;
} nx_fiber_context;
_Static_assert(offsetof(nx_fiber_context,sp)==96,"SP");
_Static_assert(offsetof(nx_fiber_context,d)==104,"SIMD");
_Static_assert(offsetof(nx_fiber_context,fpcr)==168,"FPCR");
_Static_assert(offsetof(nx_fiber_context,fpsr)==176,"FPSR");
void nx_fiber_swap(nx_fiber_context* from,const nx_fiber_context* to);
void nx_fiber_bootstrap(void);
void nx_fiber_init(nx_fiber_context* c,void* stack,size_t size,void (*entry)(int,int),unsigned index);
