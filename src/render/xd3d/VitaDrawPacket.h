#pragma once
#include "render/xd3d/XD3DDevice.h"
#include "platform/vita/FrameBudget.h"
#include <algorithm>
#include <array>
#include <cstring>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace fut::render::xd3d {
// Snapshot all mutable driver inputs. Resource handles have stable addresses;
// the producer drains outstanding reads before modifying their backing bytes.
struct VitaDrawPacket {
    u32 primitive, count, start;
    const u16* list;
    bool bounded;
    u16 minIndex,maxIndex;
    u32 renderState[kNumRenderStates];
    u32 textureState[2][kNumTextureStates];
    D3DMATRIX transforms[TS_WORLD+1];
    D3DVIEWPORT8 viewport;
    Resource *textures[2], *streamSource, *renderTarget;
    u32 streamStride, baseVertex, vertexShader, pixelShader;
    D3DMATERIAL8 material;
    bool materialSet,cpuLighting;
    f32 screenSpaceOffset[2];
    unsigned lightCount;
    D3DLIGHT8 lights[8];
    void Capture(const XD3DDevice& d,u32 type,const u16* idx,u32 n,u32 first,bool shade,bool platform=false,bool pause=false,bool flat=false){
        cpuLighting=shade;
        primitive=type;list=idx;count=n;start=first;
        bounded=idx && d.indices && n && n==d.indices->boundedIndices &&
            idx==reinterpret_cast<const u16*>(d.indices->data.data()) && n==d.indices->data.size()/2;
        if(bounded){minIndex=d.indices->minIndex;maxIndex=d.indices->maxIndex;}
        // The fixed-function Vita backend only consumes states 57..148.
        // Retain the full snapshot for the single-threaded draw audit.
        constexpr unsigned firstState=RS_ZFUNC,lastState=RS_TEXTUREFACTOR;
        std::memcpy(renderState+firstState,d.renderState+firstState,(lastState-firstState+1)*sizeof(u32));
        std::memcpy(textureState,d.textureState,sizeof textureState);
        std::memcpy(transforms,d.transforms,2*sizeof(D3DMATRIX));
        transforms[TS_WORLD]=d.transforms[TS_WORLD];
        for(unsigned i=0;i<2;++i)
            if(textureState[i][TSS_TEXTURETRANSFORMFLAGS])transforms[TS_TEXTURE0+i]=d.transforms[TS_TEXTURE0+i];
        viewport=d.viewport;streamSource=d.streamSource;renderTarget=d.renderTarget;
        textures[0]=d.textures[0];textures[1]=d.textures[1];
        streamStride=d.streamStride;baseVertex=d.baseVertex;
        vertexShader=d.vertexShader;pixelShader=d.pixelShader;
        material=d.material;materialSet=d.materialSet;
        std::memcpy(screenSpaceOffset,d.screenSpaceOffset,sizeof screenSpaceOffset);
        // Scene text defaults to depth writes. Fully transparent pixels in
        // the glyph quads must not occlude the dimmer or panels behind them.
        const bool worldCutout=vita_perf::worldPass&&textures[0]&&textures[0]->liquidType==255&&
            !textures[0]->rendered&&!textures[1]&&renderState[RS_ZENABLE]&&
            !renderState[RS_STENCILENABLE]&&renderState[RS_COLORWRITEENABLE]&&
            (!renderState[RS_BLENDOP]||renderState[RS_BLENDOP]==0x8006);
        if((pause||vita_perf::overlayPass||worldCutout) && textures[0] && renderState[RS_ZWRITEENABLE] &&
           renderState[RS_ALPHABLENDENABLE] && !renderState[RS_ALPHATESTENABLE] &&
           renderState[RS_SRCBLEND]==0x302 && renderState[RS_DESTBLEND]==0x303){
            renderState[RS_ALPHATESTENABLE]=1;
            renderState[RS_ALPHAFUNC]=0x204; // GREATER
            renderState[RS_ALPHAREF]=0;
        }
        if(vita_perf::portraitMask){
            // The original cutout writes depth where alpha <= 64. Its
            // colour must never replace the dial or depend on a room light.
            renderState[RS_ZENABLE]=renderState[RS_ZWRITEENABLE]=1;
            renderState[RS_ZFUNC]=0x207;
            renderState[RS_COLORWRITEENABLE]=renderState[RS_ALPHABLENDENABLE]=0;
            renderState[RS_LIGHTING]=renderState[RS_STENCILENABLE]=0;
            renderState[RS_CULLMODE]=renderState[RS_SOLIDOFFSETENABLE]=0;
            renderState[RS_ALPHATESTENABLE]=1;
            renderState[RS_ALPHAFUNC]=0x203;
            renderState[RS_ALPHAREF]=64;
            // PackScreenPolygon puts these quads exactly on the near
            // plane. Keep Z/W inside the clip volume even with rounding,
            // then map the surviving pixels to the closest depth.
            transforms[TS_PROJECTION].m[2][2]=0.5f;
            transforms[TS_PROJECTION].m[3][2]=0.f;
            viewport.MinZ=viewport.MaxZ=0.f;
            auto* s=textureState[0];
            s[TSS_COLOROP]=s[TSS_ALPHAOP]=s[TSS_COLORARG1]=s[TSS_ALPHAARG1]=2;
            s[TSS_ADDRESSU]=s[TSS_ADDRESSV]=3;
            s[TSS_TEXCOORDINDEX]=s[TSS_TEXTURETRANSFORMFLAGS]=0;
            textures[1]=nullptr;
            lightCount=0;
            return;
        }
        if(vita_perf::portraitPass){
            renderState[RS_ZENABLE]=1;
            renderState[RS_ZFUNC]=0x203;
        }
        if(vita_perf::ink){
            // Black RGB, retaining strip alpha (including transparent joins).
            materialSet=true;
            material={};
            material.diffuse[3]=1;
            renderState[RS_LIGHTING]=1;
            renderState[RS_SPECULARENABLE]=renderState[RS_FOGENABLE]=0;
            renderState[RS_COLORVERTEX]=1;
            renderState[RS_AMBIENTMATERIALSOURCE]=renderState[RS_EMISSIVEMATERIALSOURCE]=0;
            renderState[RS_DIFFUSEMATERIALSOURCE]=1;
            if(vita_perf::portraitPass){
                renderState[RS_ZWRITEENABLE]=0;
                renderState[RS_ALPHABLENDENABLE]=1;
                renderState[RS_SRCBLEND]=0x302;
                renderState[RS_DESTBLEND]=0x303;
            }
            textures[0]=textures[1]=nullptr;
            lightCount=0;
            return;
        }
        if(vita_perf::loadingTiles&&textures[0]){
            renderState[RS_LIGHTING]=renderState[RS_FOGENABLE]=0;
            auto* s=textureState[0];
            s[TSS_COLOROP]=s[TSS_ALPHAOP]=4;
            s[TSS_COLORARG1]=s[TSS_ALPHAARG1]=2;
            s[TSS_COLORARG2]=s[TSS_ALPHAARG2]=0;
            textures[1]=nullptr;
            lightCount=0;
            return;
        }
        if(vita_perf::unshaded&&materialSet&&renderState[RS_LIGHTING]){
            renderState[RS_LIGHTING]=1;
            renderState[RS_SPECULARENABLE]=renderState[RS_COLORVERTEX]=0;
            renderState[RS_AMBIENT]=0xffffffffu;
            std::copy_n(material.diffuse,3,material.ambient);
            std::fill_n(material.emissive,3,0.f);
            textures[1]=nullptr;
            lightCount=0;
            return;
        }
        if(vita_perf::walkerArm&&materialSet){
            // ChickenCockpit.nif has separate skin and sleeve materials.
            // Keep their authored ambient RGB, without inherited vertex
            // emission, scene fog or a texture from the cockpit instruments.
            renderState[RS_LIGHTING]=1;
            renderState[RS_COLORVERTEX]=renderState[RS_SPECULARENABLE]=renderState[RS_FOGENABLE]=0;
            renderState[RS_AMBIENT]=0xffffffffu;
            std::fill_n(material.emissive,3,0.f);
            textures[0]=textures[1]=nullptr;
            lightCount=0;
            return;
        }
        if(textures[0]&&textures[0]->liquidType!=255){
            // Only lava, slime and alien fluid animate vertex tints. The
            // other surfaces may carry black vertices inherited from a room.
            const auto kind=textures[0]->liquidType;
            renderState[RS_LIGHTING]=renderState[RS_SPECULARENABLE]=0;
            auto* s=textureState[0];
            s[TSS_COLOROP]=s[TSS_ALPHAOP]=(kind==0||kind==1||kind==6)?4:2;
            s[TSS_COLORARG1]=s[TSS_ALPHAARG1]=2;
            s[TSS_COLORARG2]=s[TSS_ALPHAARG2]=0;
            s[TSS_TEXCOORDINDEX]=s[TSS_TEXTURETRANSFORMFLAGS]=0;
            s[TSS_ADDRESSU]=s[TSS_ADDRESSV]=1;
            textures[1]=nullptr;
            lightCount=0;
            return;
        }
        // Preserve textured panel RGB and animated material alpha without
        // accumulating the two menu lights on top of the painted highlights.
        // A plain XYZ panel without a diffuse vertex stream would otherwise
        // default to opaque white on the unlit path. Leave glyphs and authored
        // vertex-only colours alone.
        const bool panel=pause||vita_perf::loadMenu||vita_perf::dialogPass||vita_perf::resultsPass;
        const bool plainPanel=panel&&!textures[0]&&(vertexShader&14)==2&&!(vertexShader&64);
        if((panel||vita_perf::overlayPass)&&(textures[0]||panel)&&materialSet&&
           (renderState[RS_LIGHTING]||plainPanel)&&
           !(renderState[RS_ALPHABLENDENABLE]&&renderState[RS_DESTBLEND]==1)){
            renderState[RS_LIGHTING]=1;
            renderState[RS_COLORVERTEX]=0;
            renderState[RS_SPECULARENABLE]=renderState[RS_FOGENABLE]=0;
            renderState[RS_AMBIENT]=0xffffffffu;
            std::copy_n(material.diffuse,3,material.ambient);
            std::fill_n(material.emissive,3,0.f);
            lightCount=0;
            textures[1]=nullptr;
            if(!textures[0])return;
            auto* s=textureState[0];
            s[TSS_COLOROP]=4;
            s[TSS_COLORARG1]=2;
            s[TSS_COLORARG2]=0;
            if(vita_perf::overlayPass){
                s[TSS_ALPHAOP]=4;
                s[TSS_ALPHAARG1]=2;
                s[TSS_ALPHAARG2]=0;
                if(renderState[RS_ALPHABLENDENABLE]){
                    renderState[RS_SRCBLEND]=0x302;
                    renderState[RS_DESTBLEND]=0x303;
                }
            }
            textures[1]=nullptr;
            lightCount=0;
            return;
        }
        // Keep the dimmer used by additive death fades.
        const bool additive=renderState[RS_ALPHABLENDENABLE]&&renderState[RS_DESTBLEND]==1;
        if(materialSet&&(platform||(flat&&renderState[RS_LIGHTING]))){
            // PrepareModelLighting stores the painted colour in diffuse.
            // Isolate these five parts from moving blue and white lights.
            // This changes only the packet, never the shared material.
            renderState[RS_LIGHTING]=1;
            if(!additive||platform)renderState[RS_AMBIENT]=0xffffffffu;
            if(platform)renderState[RS_COLORVERTEX]=0;
            renderState[RS_SPECULARENABLE]=0;
            std::copy_n(material.diffuse,3,material.ambient);
            lightCount=0;
            return;
        }
        lightCount=renderState[RS_LIGHTING]&&materialSet?std::min<size_t>(8,d.activeLights.size()):0;
        for(unsigned i=0;i<lightCount;++i)lights[i]=d.lights.at(d.activeLights[i]);
    }
    // A later clone can immediately deform the shared VB again. Store the
    // active prefix in the reserved queue slot, released only by the consumer.
    bool SnapshotVertices(Resource& storage,unsigned vertices){
        constexpr unsigned limit=32*1024;
        if(!vertices||!streamSource||!streamStride||vertices>limit/streamStride)return false;
        if(baseVertex&&(!bounded||maxIndex>=vertices))return false;
        const auto bytes=vertices*streamStride;
        if(u64(baseVertex)+vertices>streamSource->data.size()/streamStride)return false;
        const auto begin=streamSource->data.begin()+size_t(baseVertex)*streamStride;
        storage.data.assign(begin,begin+bytes);
        baseVertex=0;
        storage.transient=true;
        streamSource=&storage;
        return true;
    }
};
// Batch adjacent opaque, untextured character parts. Keep triangle order
// and store final RGBA as floats, without requantizing.
struct FlatBatch {
    std::vector<std::array<float,3>> xyz;
    std::vector<std::array<float,2>> uv;
    std::vector<std::array<float,4>> rgba;
    std::vector<u16> indices;
    static bool Eligible(const VitaDrawPacket& p){
        const auto* s=p.renderState;
        if(p.textures[0]){
            const auto* t=p.textureState[0];
            if(((p.vertexShader>>8)&15)!=1||(p.vertexShader&0x30000)||
               t[TSS_TEXCOORDINDEX]||t[TSS_TEXTURETRANSFORMFLAGS]||t[TSS_COLOROP]==1||
               p.textures[0]->liquidType!=255||p.textures[0]->format==0x24||
               p.streamStride<20+((p.vertexShader&32)?4:0)+((p.vertexShader&16)?12:0)+
                   ((p.vertexShader&64)?4:0)+((p.vertexShader&128)?4:0))return false;
        }
        return p.bounded&&p.list&&p.count&&p.count%3==0&&p.count<=3072&&
            p.primitive==PT_TRIANGLELIST&&!p.textures[1]&&!p.pixelShader&&
            (p.vertexShader&14)==2&&p.materialSet&&!p.lightCount&&s[RS_LIGHTING]&&
            !s[RS_STENCILENABLE]&&!s[RS_ALPHABLENDENABLE]&&!s[RS_ALPHATESTENABLE]&&
            p.streamSource&&p.streamStride>=12+((p.vertexShader&32)?4:0)+
                ((p.vertexShader&16)?12:0)+((p.vertexShader&64)?4:0)&&
            p.maxIndex>=p.minIndex&&p.maxIndex-p.minIndex<512&&
            u64(p.baseVertex)+p.maxIndex<p.streamSource->data.size()/p.streamStride;
    }
    void Append(const VitaDrawPacket& p){
        const unsigned base=xyz.size();
        const unsigned vertices=unsigned(p.maxIndex)-p.minIndex+1;
        // Grow once per stream. Each slot keeps its capacity across frames.
        auto grow=[](auto& buffer,size_t n){
            const auto needed=buffer.size()+n;
            if(needed>buffer.capacity())buffer.reserve(std::max(needed,buffer.capacity()*2));
        };
        grow(xyz,vertices);
        if(p.textures[0])grow(uv,vertices);
        grow(rgba,vertices);
        grow(indices,p.count);
        const auto* s=p.renderState;
        const bool cv=(p.vertexShader&64)&&s[RS_COLORVERTEX];
        const bool ve=cv&&s[RS_EMISSIVEMATERIALSOURCE]==1;
        const bool va=cv&&s[RS_AMBIENTMATERIALSOURCE]==1;
        const bool vd=cv&&s[RS_DIFFUSEMATERIALSOURCE]==1;
        const unsigned offset=12+((p.vertexShader&32)?4:0)+((p.vertexShader&16)?12:0);
        const auto& m=p.material;
        const auto channel=[](u32 v,unsigned shift){return float((v>>shift)&255)/255.f;};
        const u32 a=s[RS_AMBIENT];
        const float light[]={channel(a,16),channel(a,8),channel(a,0)};
        std::array<float,4> color{};
        const bool varying=ve||va||vd;
        if(!varying){
            for(unsigned j=0;j<3;++j)
                color[j]=std::clamp(m.emissive[j]+light[j]*m.ambient[j],0.f,1.f);
            color[3]=m.diffuse[3];
            rgba.insert(rgba.end(),vertices,color);
        }
        for(unsigned i=p.minIndex;i<=p.maxIndex;++i){
            auto* src=p.streamSource->data.data()+(size_t(p.baseVertex)+i)*p.streamStride;
            std::array<float,3> pos;
            std::memcpy(pos.data(),src,12);
            xyz.push_back(pos);
            if(p.textures[0]){
                const auto at=offset+((p.vertexShader&64)?4:0)+((p.vertexShader&128)?4:0);
                std::memcpy(uv.emplace_back().data(),src+at,8);
            }
            if(varying){
                u32 v=0;
                std::memcpy(&v,src+offset,4);
                for(unsigned j=0;j<3;++j){
                    float c=channel(v,16-j*8);
                    color[j]=std::clamp((ve?c:m.emissive[j])+light[j]*(va?c:m.ambient[j]),0.f,1.f);
                }
                color[3]=vd?channel(v,24):m.diffuse[3];
                rgba.push_back(color);
            }
        }
        for(unsigned i=0;i<p.count;++i)indices.push_back(u16(base+p.list[i]-p.minIndex));
    }
    bool worldSpace=false;
    void Clear(){
        xyz.clear();uv.clear();rgba.clear();indices.clear();worldSpace=false;
    }
    void Transform(size_t first,const D3DMATRIX& matrix){
        const auto& m=matrix.m;
        size_t i=first;
#ifdef __ARM_NEON
        static_assert(sizeof(xyz[0])==3*sizeof(float));
        for(;i+4<=xyz.size();i+=4){
            const auto p=vld3q_f32(xyz[i].data());
            float32x4x3_t r;
            for(unsigned k=0;k<3;++k){
                auto v=vmulq_n_f32(p.val[0],m[0][k]);
                v=vmlaq_n_f32(v,p.val[1],m[1][k]);
                v=vmlaq_n_f32(v,p.val[2],m[2][k]);
                r.val[k]=vaddq_f32(v,vdupq_n_f32(m[3][k]));
            }
            vst3q_f32(xyz[i].data(),r);
        }
#endif
        for(;i<xyz.size();++i){
            const auto v=xyz[i];
            for(unsigned j=0;j<3;++j)
                xyz[i][j]=v[0]*m[0][j]+v[1]*m[1][j]+v[2]*m[2][j]+m[3][j];
        }
    }
    bool Merge(VitaDrawPacket& a,const VitaDrawPacket& b){
        if(!Eligible(b)||(indices.empty()&&!Eligible(a))||
           xyz.size()+b.maxIndex-b.minIndex+1>1024||indices.size()+b.count>6144||
           a.renderTarget!=b.renderTarget||a.textures[0]!=b.textures[0]||
           (a.textures[0]&&std::memcmp(a.textureState[0],b.textureState[0],sizeof a.textureState[0]))||
           std::memcmp(&a.viewport,&b.viewport,sizeof a.viewport)||
           std::memcmp(a.screenSpaceOffset,b.screenSpaceOffset,sizeof a.screenSpaceOffset)||
           // Append resolves each part's colour and material independently.
           // Keep raster, blend, depth, fog and stencil identical.
           std::memcmp(a.renderState+RS_ZFUNC,b.renderState+RS_ZFUNC,(RS_LIGHTING-RS_ZFUNC)*sizeof(u32))||
           std::memcmp(a.renderState+RS_POINTSIZE,b.renderState+RS_POINTSIZE,(RS_TEXTUREFACTOR-RS_POINTSIZE+1)*sizeof(u32))||
           std::memcmp(a.transforms,b.transforms,2*sizeof(D3DMATRIX)))return false;
        auto& world=a.transforms[TS_WORLD];
        const bool different=worldSpace||std::memcmp(&world,&b.transforms[TS_WORLD],sizeof world);
        // Only pay for CPU transforms on small rigid parts under pressure.
        if(different&&((!vita_perf::budget.tier&&!vita_perf::SortMenu())||b.maxIndex-b.minIndex>=128||
           (!worldSpace&&(xyz.size()>128||a.maxIndex-a.minIndex>=128))))return false;
        if(indices.empty())Append(a);
        if(different&&!worldSpace){
            Transform(0,world);
            world={};
            for(unsigned i=0;i<4;++i)world.m[i][i]=1;
            worldSpace=true;
        }
        const auto start=xyz.size();
        Append(b);
        if(worldSpace)Transform(start,b.transforms[TS_WORLD]);
        return true;
    }
};
struct QueuedDraw {
    VitaDrawPacket packet{};
    Resource vertices;
    std::vector<u16> indexCopy;
    bool SnapshotIndices(){
        if(!packet.bounded||!packet.list||!packet.count||packet.count>4096)return false;
        indexCopy.assign(packet.list,packet.list+packet.count);
        packet.list=indexCopy.data();
        return true;
    }
    FlatBatch batch;
    bool canMerge=false;
};
}
