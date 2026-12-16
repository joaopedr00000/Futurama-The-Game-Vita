#pragma once
#include <cstdint>
#include <cmath>
#include <cstdio>
namespace fut::vita_lab {
// Same strict geometric bounds as Stage::Update; no pickup rules are changed.
inline bool PickupHeightOK(float dy){return dy>-1.f && dy<10.f;}
inline bool PickupInRange(float dx,float dy,float dz){
    return PickupHeightOK(dy) && dx*dx+dz*dz<25.f;
}
// Ranking of eligible items on the current floor. Required items get a
// finite bonus, so an unreachable objective cannot outrank every nearby task.
inline float PickupRank(float horizontal,float dy,bool required,bool scriptRequired,unsigned failures){
    const float heightPenalty=PickupHeightOK(dy)?0.f:120.f+8.f*std::fabs(dy);
    return horizontal+heightPenalty+float(failures)*80.f-(scriptRequired?65.f:required?40.f:0.f);
}
enum class PickupResult { None, NotCollectable, Height, Distance, Collision, Rejected, Collected };
#ifdef FUT_VITA
struct PickupProbe {
    std::uintptr_t target=0;
    PickupResult result=PickupResult::None;
    float dx=0,dy=0,dz=0,ray=0;
    unsigned checks=0,collections=0;
    unsigned selectedCollections=0;
    FILE* file=nullptr;
};
inline PickupProbe pickupProbe;
inline void ObservePickup(const void* ptr,PickupResult result,float dx,float dy,float dz,float ray,
                          const char* stage,const char* name,const char* label,unsigned id){
    auto& p=pickupProbe;
    if(!p.file)return;
    const bool selected=p.target==reinterpret_cast<std::uintptr_t>(ptr);
    if(result==PickupResult::Collected){++p.collections;if(selected)++p.selectedCollections;}
    if(!selected && result!=PickupResult::Collected)return;
    const bool changed=result!=p.result;
    if(selected){p.result=result;p.dx=dx;p.dy=dy;p.dz=dz;p.ray=ray;++p.checks;}
    if(changed||result==PickupResult::Collected||(selected&&p.checks%60==0)){
        std::fprintf(p.file,"stage=%s item=%s label=%s id=%u selected=%d result=%u dx=%.3f dy=%.3f dz=%.3f ray=%.3f checks=%u collections=%u\n",
            stage,name,label,id,int(selected),unsigned(result),dx,dy,dz,ray,p.checks,p.collections);
        std::fflush(p.file);
    }
}
inline void SelectPickup(std::uintptr_t p){
    pickupProbe.target=p;pickupProbe.result=PickupResult::None;pickupProbe.checks=0;
}
#endif
}
