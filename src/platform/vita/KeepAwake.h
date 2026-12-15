#pragma once
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <atomic>
#include <cstdio>
namespace fut::vita_lab {
// Keep alive even while the render thread is busy streaming or loading a level.
// No clock changes, no persistent power settings, no bypass of battery protection.
class KeepAwake {
    std::atomic<bool> running{false};
    SceUID worker=-1;
    static int Tick(SceSize size,void* data){
        if(size!=sizeof(KeepAwake*)||!data)return -1;
        auto* self=*static_cast<KeepAwake**>(data);
        unsigned count=0;
        while(self->running.load(std::memory_order_acquire)){
            const int rc=sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
            if(count==0 || (rc<0 && count%60==0))
                std::fprintf(stderr,"[lab][keepawake] tick=%u rc=0x%08X\n",count,unsigned(rc));
            ++count;
            sceKernelDelayThread(1000000);
        }
        return 0;
    }
public:
    explicit KeepAwake(bool enable){
        if(!enable)return;
        const int rc=sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        std::fprintf(stderr,"[lab][keepawake] startup rc=0x%08X all_idle_timers=reset\n",unsigned(rc));
        worker=sceKernelCreateThread("fut_lab_awake",Tick,0x10000100,0x4000,0,0,nullptr);
        if(worker<0){std::fprintf(stderr,"[lab][keepawake] create failed 0x%08X; frame fallback\n",unsigned(worker));return;}
        running.store(true,std::memory_order_release);
        auto* ptr=this;
        int start=sceKernelStartThread(worker,sizeof ptr,&ptr);
        if(start<0){running.store(false);sceKernelDeleteThread(worker);worker=-1;}
        std::fprintf(stderr,"[lab][keepawake] worker start=0x%08X\n",unsigned(start));
    }
    void Fallback(){if(worker<0)sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);}
    ~KeepAwake(){
        if(worker<0)return;
        running.store(false,std::memory_order_release);
        sceKernelWaitThreadEnd(worker,nullptr,nullptr);
        sceKernelDeleteThread(worker);
    }
    KeepAwake(const KeepAwake&)=delete;
    KeepAwake& operator=(const KeepAwake&)=delete;
};
}
