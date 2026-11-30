#pragma once
#include <stdint.h>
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
void nx_log(const char* fmt,...);
#ifdef __cplusplus
}
#endif
