#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <algorithm>
namespace fut::vita_bench {
enum class Variant { Baseline,Vbo,Index,State,Pack256,ReuseUI,GpuDrain,Cache4Way,MeshBatch,OpaqueSort,Full,Adaptive,Stress };
inline const char* Name(Variant v){switch(v){case Variant::Full:return "full";case Variant::Adaptive:return "adaptive";case Variant::Stress:return "stress";case Variant::Vbo:return "retained_vbo";case Variant::Index:return "index_cache";case Variant::State:return "state_cache";case Variant::Pack256:return "pack256";case Variant::ReuseUI:return "reuse_ui";case Variant::GpuDrain:return "gpu_drain";case Variant::Cache4Way:return "cache4way";case Variant::MeshBatch:return "mesh_batch";case Variant::OpaqueSort:return "opaque_sort";default:return "baseline";}}
inline bool Parse(const char* s,Variant& v){for(auto x:{Variant::Baseline,Variant::Full,Variant::Adaptive,Variant::Stress,Variant::Vbo,Variant::Index,Variant::State,Variant::Pack256,Variant::ReuseUI,Variant::GpuDrain,Variant::Cache4Way,Variant::MeshBatch,Variant::OpaqueSort})if(!std::strcmp(s,Name(x))){v=x;return true;}return false;}
inline bool LevelSyntax(const char* p){return std::strlen(p)==8&&!std::strncmp(p,"Level",5)&&p[5]>='1'&&p[5]<='5'&&p[6]=='-'&&p[7]>='1'&&p[7]<='7';}
struct Config {bool enabled=false;char level[16]="Level1-3";Variant variant=Variant::Baseline;char mode[16]="idle";};
inline Config config;
inline constexpr const char* scenes[]={"Level1-1","Level3-5","Level5-2"};
inline constexpr Variant variants[]={Variant::Baseline,Variant::Full,Variant::Adaptive};
inline constexpr unsigned variantsPerScene=sizeof(variants)/sizeof(variants[0]);
inline constexpr unsigned suiteSize=3*variantsPerScene;
inline bool Select(unsigned index){
    if(index>=suiteSize)return false;
    config.enabled=true;std::strcpy(config.level,scenes[index/variantsPerScene]);config.variant=variants[index%variantsPerScene];
    std::strcpy(config.mode,"scripted");return true;
}
inline bool HasFile(const char* path){auto* f=std::fopen(path,"rb");if(!f)return false;std::fclose(f);return true;}
inline bool ReadConfig(){
    auto* f=std::fopen("ux0:data/futurama/benchmark.txt","r");if(!f)return false;
    char level[16]{},variant[32]{},mode[16]="idle";
    const int n=std::fscanf(f,"%15s %31s %15s",level,variant,mode);std::fclose(f);
    Variant v{};if(n<2||!LevelSyntax(level)||!Parse(variant,v)||
        (std::strcmp(mode,"idle")&&std::strcmp(mode,"record")&&std::strcmp(mode,"replay")&&
         std::strcmp(mode,"explore")&&std::strcmp(mode,"pilot"))||
        (!std::strcmp(mode,"record")&&v!=Variant::Baseline))return false;
    config.enabled=true;std::strcpy(config.level,level);config.variant=v;std::strcpy(config.mode,mode);return true;
}
// Absolute 30 Hz presentation clock. The simulation remains at 60 Hz.
struct Deadline {
    uint64_t next=0;unsigned fraction=0;
    uint64_t Advance(uint64_t start,uint64_t end){
        if(!next||start>=next+33333){next=start;fraction=0;}
        next+=33333;++fraction;
        if(fraction>=3){++next;fraction-=3;}
        if(end>next){next=end;fraction=0;}
        return next;
    }
};
}
