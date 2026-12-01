#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// UINT64_MAX means unsupported or failed. Never substitute elapsed wall time.
uint64_t nx_thread_cpu_ns(void);
int nx_thread_stack_range(uintptr_t* lo, uintptr_t* hi);
int nx_low_guest_window_clear(void);
int nx_query_region(uint64_t address,uint64_t* base,uint64_t* size,uint32_t* perm,int* mapped);
uint64_t nx_core_mask(void);
uint64_t nx_address_max(void);
#ifdef __cplusplus
}
#endif
