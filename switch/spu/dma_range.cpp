// Conservative diagnostic guard; not synchronized against concurrent unmap.
#include <switch.h>
#include "nx_dma_range.h"
extern "C" uint8_t* vm_base;
extern "C" int nx_dma_range_rw(uint64_t ea,uint32_t size){
    constexpr uint64_t span=0x100000000ULL;
    if(!vm_base||!size||ea>=span||uint64_t(size)>span-ea)return 0;
    uint64_t at=reinterpret_cast<uintptr_t>(vm_base)+ea,end=at+size;
    while(at<end){
        MemoryInfo m{};u32 pi=0;
        if(R_FAILED(svcQueryMemory(&m,&pi,at))||m.type!=MemType_TransferMem||m.perm!=Perm_Rw||
           m.addr>at||m.size==0||m.addr+m.size<=at)return 0;
        at=m.addr+m.size;
    }
    return 1;
}
