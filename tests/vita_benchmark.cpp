#include "platform/vita/BenchmarkConfig.h"
#include <cassert>
int main(){
    using namespace fut::vita_bench;
    Deadline d;uint64_t t=1000;for(unsigned i=0;i<30;++i)t=d.Advance(t,t+100);
    assert(t==1001000);
    assert(d.Advance(t,t+50000)==t+50000);
    assert(d.Advance(t+50000,t+50100)==t+83333);
    for(unsigned i=0;i<suiteSize;++i){assert(Select(i));assert(!std::strcmp(config.level,scenes[i/variantsPerScene]));assert(config.variant==variants[i%variantsPerScene]);}
    assert(suiteSize==21&&!Select(suiteSize));
    assert(Parse("reuse_ui",config.variant)&&config.variant==Variant::ReuseUI);
    assert(Parse("gpu_drain",config.variant)&&config.variant==Variant::GpuDrain);
    assert(Parse("mesh_batch",config.variant)&&config.variant==Variant::MeshBatch);
    assert(Parse("cache4way",config.variant)&&config.variant==Variant::Cache4Way);
    assert(Parse("opaque_sort",config.variant)&&config.variant==Variant::OpaqueSort);
    Variant v;assert(Parse("pack256",v)&&v==Variant::Pack256);
    assert(!Parse("bad",v)&&LevelSyntax("Level3-5")&&!LevelSyntax("../x"));
}
