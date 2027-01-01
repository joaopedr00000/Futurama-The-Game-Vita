#pragma once
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <atomic>
#include <algorithm>
#include <array>
#include <cstdio>
#include <initializer_list>
namespace fut::vita_cpu {
// Single-producer pool. SDL uses its own instance, never the game pool.
// No allocation, game scripts, resource ownership, GL, or nested dispatch on workers.
enum class WorkKind : unsigned { Draw, Geometry, Skin, Audio, Count };
struct WorkStats {
    unsigned jobs=0,serial=0,mainItems=0,workerItems=0;
    unsigned long long mainUs=0,waitUs=0,workerUs=0;
};
class PackWorker {
    struct Lane {
        PackWorker* owner=nullptr;
        SceUID thread=-1,work=-1,done=-1;
        std::atomic<bool> finished{true},stop{false};
        unsigned items=0;
        unsigned long long us=0;
    };
    std::array<Lane,2> lanes{};
    unsigned workers=0;
    bool started=false;
    void* job=nullptr;
    void (*run)(void*,unsigned,unsigned)=nullptr;
    std::atomic<unsigned> next{0};
    unsigned last=0,chunk=1;
    unsigned Drain(){
        unsigned items=0;
        for(;;){unsigned a=next.fetch_add(chunk,std::memory_order_relaxed);if(a>=last)break;
            const unsigned b=std::min(a+chunk,last);run(job,a,b);items+=b-a;}
        return items;
    }
    static int Entry(SceSize size,void* arg){
        if(size!=sizeof(Lane*)||!arg)return -1;
        auto* lane=*static_cast<Lane**>(arg);
        for(;;){
            if(sceKernelWaitSema(lane->work,1,nullptr)<0)return -1;
            if(lane->stop.load(std::memory_order_acquire))return 0;
            if(!lane->finished.load(std::memory_order_acquire)){
                const auto begin=sceKernelGetProcessTimeWide();
                lane->items=lane->owner->Drain();
                lane->us=sceKernelGetProcessTimeWide()-begin;
                lane->finished.store(true,std::memory_order_release);
                sceKernelSignalSema(lane->done,1);
            }
        }
    }
    void Cleanup(Lane& l){
        if(l.work>=0)sceKernelDeleteSema(l.work);
        if(l.done>=0)sceKernelDeleteSema(l.done);
        l.work=l.done=-1;
    }
    bool StartLane(int mask,bool mixer){
        auto& l=lanes[workers];l.owner=this;
        l.work=sceKernelCreateSema("fut_engine_work",0,0,1,nullptr);
        l.done=sceKernelCreateSema("fut_engine_done",0,0,1,nullptr);
        if(l.work<0||l.done<0){Cleanup(l);return false;}
        l.thread=sceKernelCreateThread(mixer?"fut_voice_mix":"fut_engine_worker",Entry,0x10000100,0x10000,0,mask,nullptr);
        if(l.thread<0){Cleanup(l);return false;}
        auto* ptr=&l;
        if(sceKernelStartThread(l.thread,sizeof ptr,&ptr)<0){
            sceKernelDeleteThread(l.thread);l.thread=-1;Cleanup(l);return false;}
        ++workers;return true;
    }
public:
    std::array<WorkStats,unsigned(WorkKind::Count)> stats{};
    unsigned Count() const{return workers;}
    SceUID ThreadId(unsigned i)const{return i<workers?lanes[i].thread:-1;}
    bool Start(int mask,bool mixer=false){
        if(started)return workers!=0;started=true;
        for(int bit:{0x20000,0x40000})if(mask&bit)StartLane(bit,mixer);
        std::fprintf(stderr,"[engine][pool] mixer=%d workers=%u mask=0x%X\n",int(mixer),workers,mask);
        return workers!=0;
    }
    template<class F> void Execute(unsigned n,F& f,WorkKind kind=WorkKind::Draw,unsigned threshold=512,unsigned grain=128){
        auto& s=stats[unsigned(kind)];
        if(!workers||n<threshold||n<2){++s.serial;f(0,n);return;}
        // Keep small batches on core 1 plus the producer; core 2 can be
        // processing a live audio block and would delay a short barrier.
        const unsigned available=((kind==WorkKind::Draw||kind==WorkKind::Geometry)&&n<512)
            ||kind==WorkKind::Audio ? 1u : workers;
        chunk=std::max(1u,std::min(grain,(n+available)/(available+1)));
        const unsigned active=std::min(available,(n-1)/chunk);
        job=&f;last=n;next.store(0,std::memory_order_relaxed);
        run=[](void* p,unsigned a,unsigned b){(*static_cast<F*>(p))(a,b);};
        unsigned signaled=0;
        for(unsigned i=0;i<active;++i){
            auto& l=lanes[i];l.items=0;l.us=0;l.finished.store(false,std::memory_order_release);
            if(sceKernelSignalSema(l.work,1)<0){l.finished.store(true,std::memory_order_release);continue;}
            signaled|=1u<<i;
        }
        ++s.jobs;
        const auto begin=sceKernelGetProcessTimeWide();s.mainItems+=Drain();
        const auto end=sceKernelGetProcessTimeWide();s.mainUs+=end-begin;
        for(unsigned i=0;i<active;++i)if(signaled&(1u<<i)){
            auto& l=lanes[i];
            if(sceKernelWaitSema(l.done,1,nullptr)<0)
                while(!l.finished.load(std::memory_order_acquire))sceKernelDelayThread(100);
            (void)l.finished.load(std::memory_order_acquire);
            s.workerItems+=l.items;s.workerUs+=l.us;
        }
        s.waitUs+=sceKernelGetProcessTimeWide()-end;
    }
    void Log()const{
        const char* names[]={"draw","geometry","skin","audio"};
        for(unsigned i=0;i<stats.size();++i){
            const auto& s=stats[i];
            std::fprintf(stderr,"[engine][pool] kind=%s jobs=%u serial=%u main_items=%u worker_items=%u main_us=%llu worker_us=%llu wait_us=%llu\n",names[i],s.jobs,s.serial,s.mainItems,s.workerItems,s.mainUs,s.workerUs,s.waitUs);
        }
    }
    ~PackWorker(){
        for(unsigned i=0;i<workers;++i){
            auto& l=lanes[i];l.stop.store(true,std::memory_order_release);
            sceKernelSignalSema(l.work,1);sceKernelWaitThreadEnd(l.thread,nullptr,nullptr);
            sceKernelDeleteThread(l.thread);Cleanup(l);
        }
    }
    PackWorker()=default;
    PackWorker(const PackWorker&)=delete;
    PackWorker& operator=(const PackWorker&)=delete;
};
inline PackWorker& EnginePool(){static PackWorker pool;return pool;}
}
