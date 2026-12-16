#pragma once
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <atomic>
#include <cstdio>
namespace fut::vita_cpu {
// Single persistent worker. Job reads immutable draw state and writes a
// disjoint range of already sized arrays. All vitaGL calls stay on main.
class PackWorker {
    SceUID thread=-1, work=-1, done=-1;
    std::atomic<bool> stopping{false}, finished{true};
    void* job=nullptr;
    void (*run)(void*,unsigned,unsigned)=nullptr;
    unsigned first=0,last=0;
    static int Entry(SceSize size,void* arg){
        if(size!=sizeof(PackWorker*)||!arg)return -1;
        auto* self=*static_cast<PackWorker**>(arg);
        for(;;){
            if(sceKernelWaitSema(self->work,1,nullptr)<0)return -1;
            if(self->stopping.load(std::memory_order_acquire))return 0;
            // Atomic handshake also provides a C++ happens-before edge.
            if(!self->finished.load(std::memory_order_acquire)){
                self->run(self->job,self->first,self->last);
                self->finished.store(true,std::memory_order_release);
                sceKernelSignalSema(self->done,1);
            }
        }
    }
    void Cleanup(){
        if(work>=0)sceKernelDeleteSema(work);
        if(done>=0)sceKernelDeleteSema(done);
        work=done=-1;
    }
public:
    unsigned jobs=0,serial=0;
    unsigned long long mainUs=0,waitUs=0;
    bool Start(int mask){
        work=sceKernelCreateSema("fut_pack_work",0,0,1,nullptr);
        done=sceKernelCreateSema("fut_pack_done",0,0,1,nullptr);
        if(work<0||done<0){Cleanup();return false;}
        thread=sceKernelCreateThread("fut_vertex_pack",Entry,0x10000100,0x8000,0,mask,nullptr);
        if(thread<0){Cleanup();return false;}
        auto* ptr=this;
        if(sceKernelStartThread(thread,sizeof ptr,&ptr)<0){
            sceKernelDeleteThread(thread);thread=-1;Cleanup();return false;
        }
        return true;
    }
    template<class F> void Execute(unsigned n,F& f){
        if(thread<0||n<1024){++serial;f(0,n);return;}
        const unsigned split=n/2;
        job=&f;first=split;last=n;
        run=[](void* p,unsigned a,unsigned b){(*static_cast<F*>(p))(a,b);};
        finished.store(false,std::memory_order_release);
        if(sceKernelSignalSema(work,1)<0){
            finished.store(true,std::memory_order_release);++serial;f(0,n);return;
        }
        ++jobs;
        auto begin=sceKernelGetProcessTimeWide();f(0,split);
        auto end=sceKernelGetProcessTimeWide();mainUs+=end-begin;
        // Never return while the worker can still reference the draw's stack.
        if(sceKernelWaitSema(done,1,nullptr)<0)
            while(!finished.load(std::memory_order_acquire))sceKernelDelayThread(100);
        (void)finished.load(std::memory_order_acquire);
        waitUs+=sceKernelGetProcessTimeWide()-end;
    }
    ~PackWorker(){
        if(thread>=0){
            stopping.store(true,std::memory_order_release);
            sceKernelSignalSema(work,1);
            sceKernelWaitThreadEnd(thread,nullptr,nullptr);
            sceKernelDeleteThread(thread);
        }
        Cleanup();
    }
    PackWorker()=default;
    PackWorker(const PackWorker&)=delete;
    PackWorker& operator=(const PackWorker&)=delete;
};
}
