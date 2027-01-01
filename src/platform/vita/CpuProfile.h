#pragma once
#ifdef FUT_VITA
#include <psp2/kernel/threadmgr.h>
#include <cstdio>
#include <atomic>
namespace fut::vita_cpu {
inline std::atomic<int> audioMask{0x40000};
inline std::atomic<int> audioThreadId{-1};
inline std::atomic<int> mixThreadId{-1};
inline std::atomic<unsigned> mixBlocks{0};
inline int mainMask=0x30000;
inline int packMask=0x20000;
inline int Probe(SceSize,void*) {
    SceKernelThreadInfo info{};info.size=sizeof info;
    int rc=sceKernelGetThreadInfo(sceKernelGetThreadId(),&info);
    return rc<0?rc:(info.currentCpuId==3 || info.lastExecutedCpuId==3 ? 3 : -2);
}
inline void Detect(){
    const int id=sceKernelCreateThread("fut_core3_probe",Probe,0x10000100,0x4000,0,0x80000,nullptr);
    int start=-1, wait=-1, result=-1;
    if(id>=0){
        start=sceKernelStartThread(id,0,nullptr);
        if(start>=0){ SceUInt timeout=200000;wait=sceKernelWaitThreadEnd(id,&result,&timeout); }
        // A timed-out probe may still execute; do not delete a running thread.
        if(start<0 || wait>=0)sceKernelDeleteThread(id);
    }
    const bool four=id>=0 && start>=0 && wait>=0 && result==3;
    mainMask=0x10000;
    packMask=four?0x60000:0x20000;
    audioMask.store(four?0x80000:0x40000,std::memory_order_release);
    std::fprintf(stderr,"[cpu][capability] profile=%s core3_execution=%d create=0x%08X start=0x%08X wait=0x%08X exit=0x%08X main_target=0x%X audio_target=0x%X plugin_identity=not_verified\n",four?"4-core":"3-core",int(four),unsigned(id),unsigned(start),unsigned(wait),unsigned(result),mainMask,audioMask.load());
}
inline void Apply(const char* role,int mask){
    const int tid=sceKernelGetThreadId();
    const int before=sceKernelGetThreadCpuAffinityMask(tid);
    const int rc=sceKernelChangeThreadCpuAffinityMask(tid,mask);
    const int after=sceKernelGetThreadCpuAffinityMask(tid);
    std::fprintf(stderr,"[cpu][affinity] role=%s tid=0x%X requested=0x%X before=0x%X result=0x%X effective=0x%X\n",role,unsigned(tid),mask,unsigned(before),unsigned(rc),unsigned(after));
}
inline void Audio(){Apply("SDL_audio",audioMask.load(std::memory_order_acquire));audioThreadId.store(sceKernelGetThreadId(),std::memory_order_release);}
inline void Main(){Apply("game_main",mainMask);}
}
#endif
