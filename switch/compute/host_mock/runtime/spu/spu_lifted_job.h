#include <stdint.h>
#define SPU_LS_SIZE (256*1024)
typedef struct spu_context spu_context;
int spu_run_lifted_job(void(*f)(spu_context*),unsigned char*,uint32_t);
