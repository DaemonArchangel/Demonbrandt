#include "nx_fiber.h"
#include <string.h>
void nx_fiber_init(nx_fiber_context* c,void* stack,size_t size,void (*entry)(int,int),unsigned index)
{
    memset(c,0,sizeof *c);
    c->x[0]=index;
    c->x[1]=(uintptr_t)entry;
    c->x[11]=(uintptr_t)nx_fiber_bootstrap;
    c->sp=((uintptr_t)stack+size)&~(uintptr_t)15;
    __asm__ volatile("mrs %0,fpcr":"=r"(c->fpcr));
    __asm__ volatile("mrs %0,fpsr":"=r"(c->fpsr));
}
