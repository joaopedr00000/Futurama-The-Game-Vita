#pragma once

#include "engine/ni/NiMath.h"
#include <cstdint>
#include <string_view>

namespace fut::vita_perf {

// The game thread owns this state. Decisions apply to the next render only;
// simulation, controller polling and audio keep their original clocks.
struct Budget {
    bool optimized = true, adaptive = true;
    unsigned tier = 0, pressure = 0, spare = 0;

    void Observe(bool playing, uint64_t workUs, uint64_t renderUs) {
        if (!playing || !adaptive) {
            pressure = spare = tier = 0;
            return;
        }
        // Ignore isolated loads and simulation spikes. Do not include cap sleep.
        if (workUs > 31000 && renderUs >= 16000) {
            spare = 0;
            pressure += workUs >= 38000 ? 2 : 1;
            if (pressure >= 6) {
                if (tier < 3) ++tier;
                pressure = 0;
            }
        } else {
            if (pressure) --pressure;
            if (tier && workUs < 26000) {
                if (++spare >= 90) { --tier; spare = 0; }
            } else if (spare) {
                spare = spare > 3 ? spare - 3 : 0;
            }
        }
    }
};
inline Budget budget;
// Game thread only. Consumed once, after the last render fence.
inline void (*beforeSwap)()=nullptr;
inline uint64_t swapStamp=0,capUs=0,swapTarget=0;
struct SyncPolicy {
    bool enabled=false,forced=false,disabled=false;
    unsigned spare=0;
    bool Choose(bool playing,uint64_t now,uint64_t target,uint64_t previous){
        if(disabled||forced)return enabled=forced&&!disabled;
        if(!playing||now>=target||(previous&&previous>35000)){
            spare=0;
            return enabled=false;
        }
        if(!enabled){
            if(target-now>=2000)++spare;
            else spare=0;
            enabled=spare>=60;
        }
        return enabled;
    }
};
inline SyncPolicy syncPolicy;
inline unsigned retainedBytes=0,retainedHits=0;
inline bool worldPass = false;
inline bool hoverStage=false, frontendPass=false, portraitPass=false, modelLighting=false;
inline bool platformPass=false,pausePass=false;
inline bool overlayPass=false,resultsPass=false,loadMenu=false;
inline bool dialogPass=false;
inline Budget menuBudget;
inline bool SortMenu(){
    return frontendPass&&!pausePass&&!loadMenu&&budget.optimized&&menuBudget.tier>=2;
}
inline bool denseStage=false;
inline unsigned meleeSweeps=0,propHits=0,zeroTips=0;
inline bool portraitMask=false,walkerArm=false;
inline bool walkerStage=false,unshaded=false;
inline bool ink=false,loadingTiles=false,temple=false;
inline unsigned tinyCulled=0;
// Diameter in pixels estimated from camera-space depth. Keep nearby details
// and all active models; this affects only the visual pass for distant props.
inline bool Tiny(const ni::NiBound& b,const ni::NiPoint3& eye,
                 const ni::NiPoint3& dir,float halfHeight){
    if(!worldPass||!budget.tier||!(b.radius>0&&b.radius<2.f)||!(halfHeight>0))return false;
    const float depth=(b.center.x-eye.x)*dir.x+(b.center.y-eye.y)*dir.y+(b.center.z-eye.z)*dir.z;
    const float pixels=float(budget.tier)*((hoverStage||denseStage)?3.f:2.f);
    return depth>45.f && b.radius*544.f < pixels*halfHeight*(depth-b.radius);
}
inline ni::NiPoint3 playerEye{};
inline bool havePlayer=false;
// The 156-unit camera includes part of the torso. In head_mask.nif,
// the opening spans rows 0..31 starting at HUD y=93. Round up so the
// last row of the curved edge is still controlled by the depth mask.
constexpr int PortraitHeight(int cameraHeight){
    return (cameraHeight*(93+32)+155)/156;
}
inline unsigned streamVertices=0;
inline unsigned mergedParts=0;
struct VertexScope {
    unsigned saved=streamVertices;
    explicit VertexScope(unsigned n){streamVertices=n;}
    ~VertexScope(){streamVertices=saved;}
};
inline unsigned menuFrames=0,submenuFrames=0,pauseFrames=0,modelDraws=0;
// Read by the game thread only after EndScene has drained the queue.
inline unsigned lightingHits=0,lightingMisses=0,uniformDraws=0;
constexpr bool HoverPart(std::string_view name){
    return name=="PlatformShape1" || (name.size()==16 && name.starts_with("PlatformShape1:") &&
        name.back()>='0' && name.back()<='4');
}
inline unsigned hiddenHoverGroups=0,platformDraws=0;
inline unsigned missileDraws=0,missileShells=0;
inline unsigned visibleNpcs=0,crowdShells=0;
inline const void* npcRoots[64]{};
inline bool ReduceCrowdShell(const ni::NiBound& b,const void* root){
    if(!worldPass||!havePlayer||visibleNpcs<3||budget.tier<2)return false;
    const float x=b.center.x-playerEye.x,y=b.center.y-playerEye.y,z=b.center.z-playerEye.z;
    const float keep=b.radius+(budget.tier==3?4.f:8.f);
    if(x*x+y*y+z*z<=keep*keep)return false;
    for(unsigned i=0;i<visibleNpcs;++i)if(npcRoots[i]==root)return true;
    return false;
}
constexpr bool MissileNode(std::string_view name){
    return name.size()==8&&name.starts_with("missile")&&name[7]>='1'&&name[7]<='4';
}
constexpr bool MissilePart(std::string_view name){
    return name.size()==17&&name.starts_with("Missile_0Shape")&&name[14]>='1'&&
           name[14]<='4'&&name[15]==':'&&(name[16]=='0'||name[16]=='1');
}
inline unsigned hiddenShadowMeshes=0,lavaDraws=0,lavaUpdates=0;
inline unsigned liquidUpdates=0,sandDraws=0,swampDraws=0,otherLiquidDraws=0;
inline unsigned armDraws=0,maskPasses=0,vertexCopies=0,writeDrains=0,indexReuses=0;
constexpr bool WalkerArm(std::string_view name){
    if(name=="Joy_stick_handleShape:0"||name=="Joy_stick_handleShape:1"||
       name=="Joy_stickkShape"||name=="stickShape1"||name=="stickShape2")return true;
    return name.size()==20&&(name.starts_with("Fry_Right_armShape:")||
        name.starts_with("Fry_Left_arm1Shape:"))&&name.back()>='0'&&name.back()<='2';
}
constexpr bool VertexOnly(unsigned dirty,unsigned previousVertices,unsigned vertices,
                          unsigned previousTriangles,unsigned triangles){
    // Positions, colours and UVs each have a dirty bit. Emitters can
    // regenerate topology and set 0xff instead.
    return dirty && !(dirty&~13u) && previousVertices==vertices && previousTriangles==triangles;
}
struct FlagScope {
    bool& flag;
    bool previous;
    explicit FlagScope(bool& f,bool value=true):flag(f),previous(f){f=value;}
    ~FlagScope(){flag=previous;}
};
struct DialogScope {
    FlagScope overlay{overlayPass};
    FlagScope panel{dialogPass};
};
inline unsigned shadowCulled = 0, outlineSkipped = 0, maskDraws = 0;
inline void BeginFrame(bool playing) {
    if (!playing) budget.Observe(false, 0, 0);
    shadowCulled = outlineSkipped = maskDraws = 0;
    visibleNpcs=crowdShells=0;
}

// A character mask is cleared white and sampled with CLAMP on both axes.
// The projection of a bounding sphere on row r is dot(r, center)+t
// plus/minus radius*length(r). Leave a margin for interpolation and rounding.
inline bool OutsideMask(const ni::NiBound& b, const ni::NiMatrix3& m, const ni::NiPoint3& t) {
    if (!(b.radius > 0)) return false;
    const auto& c = b.center;
    for (int axis = 0; axis < 2; ++axis) {
        const auto& r = m.m[axis];
        const float coord = r[0]*c.x + r[1]*c.y + r[2]*c.z + (axis ? t.y : t.x);
        const float gap = std::fabs(coord - .5f) - .52f;
        const float norm2 = r[0]*r[0] + r[1]*r[1] + r[2]*r[2];
        if (gap > 0 && std::isfinite(gap) && norm2 > 0 && gap*gap > b.radius*b.radius*norm2)
            return true;
    }
    return false;
}

inline bool SkipOutline(const ni::NiBound& b, const ni::NiPoint3& eye) {
    if (!worldPass) return false;
    const auto& origin=havePlayer?playerEye:eye;
    const float dx = b.center.x-origin.x, dy = b.center.y-origin.y, dz = b.center.z-origin.z;
    const float limit = b.radius * (budget.tier == 0 ? 18.f : budget.tier == 1 ? 10.f : budget.tier==2?5.f:3.f);
    return limit > 0 && dx*dx + dy*dy + dz*dz > limit*limit;
}
}
