#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t nx_vm_reserve(uint8_t** base);
int32_t nx_vm_release(void);
int32_t nx_vm_commit(uint32_t addr, uint32_t size);
int32_t nx_vm_protect(uint32_t addr, uint32_t size,int read,int write,int exec);
int32_t nx_vm_guard(uint32_t addr);
uint64_t nx_vm_backed_bytes(void);
int nx_vm_is_unmapped(uint32_t addr);
// Return 1 on complete copy, 0 on rejection without modifying destination.
// Guest EA is checked at full width; zero page is not a valid HLE pointer.
// Host buffer validity/lifetime is the caller's responsibility.
int nx_vm_copy_from_guest(void* dst,uint64_t ea,size_t n);
int nx_vm_copy_to_guest(uint64_t ea,const void* src,size_t n);
void nx_log(const char* fmt,...);
#ifdef __cplusplus
}
#endif
