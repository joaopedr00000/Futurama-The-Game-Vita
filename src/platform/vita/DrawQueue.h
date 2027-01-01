#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <semaphore>
#include <thread>
#endif

namespace fut::vita_cpu {
// Single producer, single consumer. Two semaphore operations per batch on
// each side, never per triangle. Only the producer can reserve or drain.
template<class Packet, unsigned Width=8, unsigned Depth=4>
class DrawQueue {
    static_assert(Width && Depth>1);
    struct Batch {
        std::array<Packet,Width> packets{};
        unsigned count=0;
        std::atomic<bool> published{false};
    };
    std::array<Batch,Depth> batches{};
    unsigned head=0, outstanding=0;
    uint64_t reclaimed=0;
    void* context=nullptr;
    using Fn=void(*)(void*,const Packet&);
    Fn consume=nullptr;
    std::exception_ptr error;
#ifdef __vita__
    SceUID thread=-1, ready=-1, done=-1;
    static int Entry(SceSize,void* args){
        (*static_cast<DrawQueue**>(args))->Loop();
        return 0;
    }
    static void Post(SceUID id){if(sceKernelSignalSema(id,1)<0)std::terminate();}
    static void Wait(SceUID id){if(sceKernelWaitSema(id,1,nullptr)<0)std::terminate();}
#else
    std::thread thread;
    using Sem=std::counting_semaphore<Depth>;
    Sem ready{0},done{0};
    static void Post(Sem& s){s.release();}
    static void Wait(Sem& s){s.acquire();}
#endif
    void Loop(){
        unsigned tail=0;
        for(;;){
            Wait(ready);
            auto& b=batches[tail];
            if(!b.published.load(std::memory_order_acquire))std::terminate();
            if(!b.count)return;
            try {
                if(!error)for(unsigned i=0;i<b.count;++i)consume(context,b.packets[i]);
            } catch(...){error=std::current_exception();}
            b.count=0;
            b.published.store(false,std::memory_order_release);
            Post(done);
            tail=(tail+1)%Depth;
        }
    }
    void Publish(){
        batches[head].published.store(true,std::memory_order_release);
        Post(ready);
        head=(head+1)%Depth;
        ++outstanding;
    }
    void Reclaim(){
        Wait(done);
        if(batches[(head+Depth-outstanding)%Depth].published.load(std::memory_order_acquire))
            std::terminate();
        --outstanding;
        ++reclaimed;
    }
    void Finish(){
        if(outstanding<Depth && batches[head].count)Publish();
        while(outstanding)Reclaim();
    }
public:
    DrawQueue()=default;
    DrawQueue(const DrawQueue&)=delete;
    bool Start(void* owner,Fn fn){
        if(consume||!fn)return false;
        context=owner;consume=fn;
#ifdef __vita__
        ready=sceKernelCreateSema("fut_draw_ready",0,0,Depth,nullptr);
        done=sceKernelCreateSema("fut_draw_done",0,0,Depth,nullptr);
        // Short geometry jobs on this core unblock the producer. Give them
        // priority over a long sequence of driver calls.
        if(ready>=0&&done>=0)
            thread=sceKernelCreateThread("fut_draw",Entry,0x10000101,512*1024,0,0x20000,nullptr);
        auto* self=this;
        if(thread<0||sceKernelStartThread(thread,sizeof self,&self)<0){
            if(thread>=0)sceKernelDeleteThread(thread);
            if(ready>=0)sceKernelDeleteSema(ready);
            if(done>=0)sceKernelDeleteSema(done);
            thread=-1;consume=nullptr;return false;
        }
#else
        try { thread=std::thread([this]{Loop();}); }
        catch(...){consume=nullptr;return false;}
#endif
        return true;
    }
#ifdef __vita__
    int ThreadId()const{return thread;}
#endif
    bool Full()const{return outstanding==Depth;}
    // Only valid between Reserve and Commit. Published slots belong to the worker.
    Packet* Previous(){
        auto& b=batches[head];
        return outstanding<Depth&&b.count?&b.packets[b.count-1]:nullptr;
    }
    Packet& Reserve(){
        if(outstanding==Depth)Reclaim();
        auto& b=batches[head];
        return b.packets[b.count];
    }
    void Commit(){if(++batches[head].count==Width)Publish();}
    // Producer only. Stamp a resource between Reserve and Commit. A CPU
    // rewrite needs the last reader, not every unrelated batch after it.
    uint64_t Ticket()const{return reclaimed+outstanding+1;}
    bool WaitThrough(uint64_t ticket){
        if(ticket<=reclaimed)return false;
        if(ticket==Ticket()&&outstanding<Depth&&batches[head].count)Publish();
        if(ticket>reclaimed+outstanding)std::terminate();
        while(reclaimed<ticket)Reclaim();
        // Only Drain may inspect the worker's exception after all work stops.
        return true;
    }
    void Drain(){
        Finish();
        if(error)std::rethrow_exception(error);
    }
    ~DrawQueue(){
        if(!consume)return;
        Finish();
        Publish(); // empty sentinel
#ifdef __vita__
        sceKernelWaitThreadEnd(thread,nullptr,nullptr);
        sceKernelDeleteThread(thread);
        sceKernelDeleteSema(ready);
        sceKernelDeleteSema(done);
#else
        thread.join();
#endif
    }
};
}
