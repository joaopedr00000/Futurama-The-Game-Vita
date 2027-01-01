#pragma once
#include "render/xd3d/XD3DTypes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace fut::render::xd3d {
// Vertex lighting uses world-space inputs. Camera motion alone does not
// require shading a stationary menu or object again. Keep all active lights,
// including their attenuation and range, and invalidate on any change.
struct LightingKey {
    D3DMATRIX world;
    D3DMATERIAL8 material;
    D3DLIGHT8 lights[8];
    unsigned count=0;
    bool Matches(const D3DMATRIX& w,const D3DMATERIAL8& m,const D3DLIGHT8* l,unsigned n)const{
        return count==n && n<=8 && std::memcmp(&world,&w,sizeof w)==0 &&
            std::memcmp(&material,&m,sizeof m)==0 && std::memcmp(lights,l,n*sizeof *l)==0;
    }
    void Store(const D3DMATRIX& w,const D3DMATERIAL8& m,const D3DLIGHT8* l,unsigned n){
        world=w;material=m;count=std::min(n,8u);
        std::copy_n(l,count,lights);
    }
};
// Opaque material and vertex colour sources are independent in D3D8. Compute
// the non-specular equation from fixedfunction.hlsl in world space; rotation
// into camera space would cancel from both sides of each dot product.
struct VitaLighting {
    using Vec=std::array<float,3>;
    using Color=std::array<float,4>;
    struct Light { Vec direction; const D3DLIGHT8* src; bool linear; };
    Light lights[8];
    Vec ambient;
    unsigned size, sources;
    bool normalize;
    const D3DMATERIAL8& mat;
    const D3DMATRIX& world;
    static float Dot(const Vec& a,const Vec& b){
        return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
    }
    static Vec Unit(Vec v){
        const float sq=Dot(v,v);
        if(!(sq>1e-20f))return {};
        const float inv=1.f/std::sqrt(sq);
        for(auto& a:v)a*=inv;
        return v;
    }
    VitaLighting(const D3DMATRIX& w,const D3DMATERIAL8& m,const float* global,unsigned flags,
                 bool norm,const D3DLIGHT8* src,unsigned count)
        :ambient{global[0],global[1],global[2]},size(std::min(8u,count)),sources(flags),
         normalize(norm),mat(m),world(w){
        for(unsigned i=0;i<size;++i){
            auto& l=lights[i];l.src=src+i;
            const auto& s=src[i];
            l.linear=s.type==1 && s.attenuation0==0 && s.attenuation1==1 && s.attenuation2==0 &&
                s.range>=0 && s.ambient[0]==0 && s.ambient[1]==0 && s.ambient[2]==0;
            const auto* d=src[i].direction;
            if(src[i].type==3)l.direction=Unit({-d[0],-d[1],-d[2]});
        }
    }
    Vec Transform(const Vec& a,float w)const{
        Vec v;
        for(unsigned c=0;c<3;++c)
            v[c]=a[0]*world.m[0][c]+a[1]*world.m[1][c]+a[2]*world.m[2][c]+w*world.m[3][c];
        return v;
    }
    Color Shade(const Vec& pos,const Vec& normal,const Color& vertex)const{
        const auto* e=sources&1?vertex.data():mat.emissive;
        const auto* a=sources&2?vertex.data():mat.ambient;
        const auto* d=sources&4?vertex.data():mat.diffuse;
        Vec n=Transform(normal,0);
        if(normalize)n=Unit(n);
        Vec amb=ambient,dif{};
        Vec p{};
        bool transformed=false;
        for(unsigned k=0;k<size;++k){
            const auto& l=*lights[k].src;
            float att=1;
            Vec dir;
            if(l.type==3)dir=lights[k].direction;
            else {
                if(!transformed){p=Transform(pos,1);transformed=true;}
                for(unsigned c=0;c<3;++c)dir[c]=l.position[c]-p[c];
                const float sq=Dot(dir,dir);
                if(lights[k].linear){
                    // The menu uses linear falloff. Both normalizing the
                    // direction and attenuating the light divide by distance.
                    const float dp=Dot(n,dir);
                    if(dp>0 && sq>1e-40f && sq<=l.range*l.range){
                        const float diffuse=dp/sq;
                        for(unsigned c=0;c<3;++c)dif[c]+=diffuse*l.diffuse[c];
                    }
                    continue;
                }
                const float dist=std::sqrt(sq);
                if(dist>l.range)continue;
                const float denom=l.attenuation0+l.attenuation1*dist+l.attenuation2*sq;
                if(denom>0)att=1.f/denom;
                const float inv=dist>1e-20f?1.f/dist:0.f;
                for(auto& v:dir)v*=inv;
            }
            const float diffuse=att*std::max(0.f,Dot(n,dir));
            for(unsigned c=0;c<3;++c){
                amb[c]+=att*l.ambient[c];
                dif[c]+=diffuse*l.diffuse[c];
            }
        }
        Color result;
        for(unsigned c=0;c<3;++c)result[c]=std::clamp(e[c]+amb[c]*a[c]+dif[c]*d[c],0.f,1.f);
        result[3]=std::clamp(d[3],0.f,1.f);
        return result;
    }
};

enum class SimpleEnv { Custom, Replace, Modulate };
inline SimpleEnv SimpleTextureEnv(unsigned stage,const u32* ts){
    if(ts[TSS_COLORARG1]!=2||ts[TSS_ALPHAARG1]!=2)return SimpleEnv::Custom;
    if(ts[TSS_COLOROP]==2&&ts[TSS_ALPHAOP]==2)return SimpleEnv::Replace;
    const auto previous=[stage](u32 arg){return arg==1||(!stage&&!arg);};
    if(ts[TSS_COLOROP]==4&&ts[TSS_ALPHAOP]==4&&previous(ts[TSS_COLORARG2])&&previous(ts[TSS_ALPHAARG2]))
        return SimpleEnv::Modulate;
    return SimpleEnv::Custom;
}
}
