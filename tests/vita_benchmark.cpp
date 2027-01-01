#include "platform/vita/BenchmarkConfig.h"
#include "platform/vita/FrameBudget.h"
#include "platform/vita/BenchmarkRoute.h"
#include <cassert>
int main(){
    using namespace fut::vita_bench;
    Deadline d;uint64_t t=1000;for(unsigned i=0;i<30;++i)t=d.Advance(t,t+100);
    assert(t==1001000);
    assert(d.Advance(t,t+50000)==t+50000);
    assert(d.Advance(t+50000,t+50100)==t+83333);
    Deadline gameplay;
    t=500;
    for(unsigned i=0;i<600;++i)t=gameplay.Advance(t,t+21000);
    assert(t==20000500);
    assert(gameplay.Advance(t,t+41000)==t+41000);
    assert(gameplay.Advance(t+41000,t+42000)==t+74333);
    for(unsigned i=0;i<suiteSize;++i){assert(Select(i));assert(!std::strcmp(config.level,scenes[i/variantsPerScene]));assert(config.variant==variants[i%variantsPerScene]);}
    assert(suiteSize==9&&!Select(suiteSize));
    assert(!std::strcmp(scenes[0],"Level1-1"));
    for(auto variant:{Variant::Adaptive,Variant::Full,Variant::Stress})
        assert(Parse(Name(variant),config.variant)&&config.variant==variant);
    assert(Parse("reuse_ui",config.variant)&&config.variant==Variant::ReuseUI);
    assert(Parse("gpu_drain",config.variant)&&config.variant==Variant::GpuDrain);
    assert(Parse("mesh_batch",config.variant)&&config.variant==Variant::MeshBatch);
    assert(Parse("cache4way",config.variant)&&config.variant==Variant::Cache4Way);
    assert(Parse("opaque_sort",config.variant)&&config.variant==Variant::OpaqueSort);
    Variant v;assert(Parse("pack256",v)&&v==Variant::Pack256);
    assert(!Parse("bad",v)&&LevelSyntax("Level3-5")&&!LevelSyntax("../x"));
    config.enabled=true;
    std::strcpy(config.mode,"explore");
    Route route;
    for(unsigned i=0;i<1020;++i){
        const auto& p=*route.Poll({},true);
        assert(p.buttons==0);
        if(i<120)assert(!p.thumbLX&&!p.thumbLY&&!p.thumbRX);
        if(i==180)assert(p.thumbLX>0&&p.analog[1]);
        if(i==510)assert(p.thumbRX>0);
    }
    assert(route.Done());
    using namespace fut::vita_perf;
    SyncPolicy sync;
    for(int i=0;i<59;++i)assert(!sync.Choose(true,26000,33333,33334));
    assert(sync.Choose(true,26000,33333,33334));
    assert(!sync.Choose(true,34000,33333,33334));
    for(int i=0;i<60;++i)sync.Choose(true,30000,33333,33334);
    assert(sync.enabled&&!sync.Choose(true,30000,33333,36000));
    sync.forced=true;assert(sync.Choose(true,39000,33333,40000));
    sync.disabled=true;assert(!sync.Choose(true,26000,33333,33334));
    for(int i=0;i<10;++i)budget.Observe(true,65000,11000);
    assert(!budget.tier);
    budget.Observe(true,50000,40000);
    for(int i=0;i<3;++i)budget.Observe(true,13000,9000);
    assert(!budget.tier);
    for(unsigned tier=1;tier<=3;++tier){
        for(int i=0;i<6;++i)budget.Observe(true,32000,18000);
        assert(budget.tier==tier);
    }
    for(int i=0;i<89;++i)budget.Observe(true,13000,9000);
    assert(budget.tier==3);
    budget.Observe(true,13000,9000);
    assert(budget.tier==2);
    fut::ni::NiBound sphere{{12,0,0},1};
    assert(!SkipOutline(sphere,{}));
    worldPass=true;
    assert(Tiny({{100,0,0},.1f},{},{1,0,0},.35f));
    assert(!Tiny({{25,0,0},.1f},{},{1,0,0},.35f));
    assert(!Tiny({{100,0,0},3.f},{},{1,0,0},.35f));
    assert(SkipOutline(sphere,{}));
    BeginFrame(false);
    assert(!budget.tier&&!SkipOutline(sphere,{}));
    const fut::ni::NiPoint3 offset{.5f,.5f,0};
    fut::ni::NiMatrix3 m;
    assert(OutsideMask(sphere,m,offset));
    sphere.center.x=1.51f;
    assert(!OutsideMask(sphere,m,offset));
    sphere.center={0,-3,0};
    assert(OutsideMask(sphere,m,offset));
    m.m[1][1]=.1f;
    assert(!OutsideMask(sphere,m,offset));
    sphere.radius=0;
    assert(!OutsideMask(sphere,{},offset));
}
