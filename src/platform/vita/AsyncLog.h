#pragma once
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace fut::vita_logs {
// One FILE producer, one low-priority consumer. The consumer uses only
// kernel I/O so it never needs the newlib FILE lock held by fflush/fclose.
class AsyncLog {
    static constexpr unsigned capacity=262144;
    char data[capacity];
    std::atomic<unsigned> head{0},tail{0};
    std::atomic<bool> quit{false},failed{false};
    SceUID file=-1,thread=-1,ready=-1;
    static int Write(void* ptr,const char* src,int count){
        auto& q=*static_cast<AsyncLog*>(ptr);
        const unsigned h=q.head.load(std::memory_order_relaxed);
        if(q.failed.load()||unsigned(count)>capacity-(h-q.tail.load(std::memory_order_acquire))){
            q.failed=true; // stop this log instead of stalling or splicing CSV rows
            return -1;
        }
        const unsigned pos=h&(capacity-1),first=std::min(capacity-pos,unsigned(count));
        std::memcpy(q.data+pos,src,first);
        std::memcpy(q.data,src+first,count-first);
        q.head.store(h+count,std::memory_order_release);
        sceKernelSignalSema(q.ready,1);
        return count;
    }
    static int Run(SceSize,void* arg){
        auto& q=**static_cast<AsyncLog**>(arg);
        for(;;){
            const bool stopping=q.quit.load(std::memory_order_acquire);
            const unsigned t=q.tail.load(std::memory_order_relaxed),pos=t&(capacity-1);
            const unsigned n=std::min(capacity-pos,q.head.load(std::memory_order_acquire)-t);
            if(!n){
                if(stopping)return 0;
                sceKernelWaitSema(q.ready,1,nullptr);
                continue;
            }
            const int wrote=sceIoWrite(q.file,q.data+pos,n);
            if(wrote<=0){q.failed=true;return -1;}
            q.tail.store(t+wrote,std::memory_order_release);
        }
    }
    static int Close(void* arg){
        auto& q=*static_cast<AsyncLog*>(arg);
        q.quit=true;
        if(q.thread>=0){
            sceKernelSignalSema(q.ready,1);
            sceKernelWaitThreadEnd(q.thread,nullptr,nullptr);
            sceKernelDeleteThread(q.thread);
        }
        if(q.ready>=0)sceKernelDeleteSema(q.ready);
        if(q.file>=0)sceIoClose(q.file);
        return q.failed?-1:0;
    }
public:
    FILE* Open(const char* path,bool append=false){
        file=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|(append?SCE_O_APPEND:SCE_O_TRUNC),0666);
        if(file<0)return std::fopen(path,append?"a":"w");
        ready=sceKernelCreateSema("fut_log_ready",0,0,1,nullptr);
        if(ready>=0)thread=sceKernelCreateThread("fut_log",Run,0x10000101,0x8000,0,0,nullptr);
        auto* self=this;
        if(thread>=0&&sceKernelStartThread(thread,sizeof self,&self)>=0){
            if(auto* stream=funopen(this,nullptr,Write,nullptr,Close))return stream;
        }else if(thread>=0){
            sceKernelDeleteThread(thread);thread=-1;
        }
        Close(this);
        return std::fopen(path,append?"a":"w");
    }
};
}
