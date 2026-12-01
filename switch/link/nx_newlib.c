// Newlib compatibility: POSIX aligned allocation, no ownership tricks.
#include <stdlib.h>
#include <malloc.h>
#include <errno.h>
#include <stddef.h>
int posix_memalign(void **out,size_t alignment,size_t size)
{
    if(!out||alignment<sizeof(void*)||(alignment&(alignment-1)))return EINVAL;
    void* p=memalign(alignment,size?size:1);
    if(!p)return ENOMEM;
    *out=p;return 0;
}
