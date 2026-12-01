#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// UINT64_MAX means unsupported or failed. Never substitute elapsed wall time.
uint64_t nx_thread_cpu_ns(void);
int nx_thread_stack_range(uintptr_t* lo, uintptr_t* hi);
#ifdef __cplusplus
}
#endif
