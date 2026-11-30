#include <switch.h>
#include <thread>
#include <atomic>
#include <exception>
#include <cstdint>
extern "C" void nx_log(const char*,...);
extern "C" void nx_pair_worker(unsigned);
extern "C" void nx_pair_tick(){svcSleepThread(1000000);}
extern "C" uint64_t nx_pair_tid(){
    u64 tid=0;
    return R_SUCCEEDED(svcGetThreadId(&tid,CUR_THREAD_HANDLE))?tid:0;
}
extern "C" int nx_run_pair(){
    std::atomic<bool> start{false},cancel{false};
    std::jthread threads[2];
    auto launch=[&](unsigned i){
        while(!start.load(std::memory_order_acquire))svcSleepThread(1000000);
        if(!cancel.load(std::memory_order_acquire))nx_pair_worker(i);
    };
    try{for(unsigned i=0;i<2;++i)threads[i]=std::jthread(launch,i);}
    catch(const std::exception& e){nx_log("pair thread creation failure: %s\n",e.what());cancel.store(true);}
    start.store(true,std::memory_order_release);
    for(auto& t:threads)if(t.joinable())t.join();
    return !cancel.load();
}
