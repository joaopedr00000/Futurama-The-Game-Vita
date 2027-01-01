#pragma once
#include "render/TextureDecode.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace fut::vita_lava {
// Visual waves only. Linear interpolation bounds the error of each sine
// lookup to about 1.2e-6; retain double phase for large world coordinates.
struct Waves {
    static constexpr int size=2048;
    static constexpr double scale=size/6.283185307179586;
    std::array<float,size+1> table;
    Waves(){
        for(int i=0;i<size;++i)table[i]=float(std::sin(i/scale));
        table[size]=table[0];
    }
    float Sin(double phase)const{
        const double pos=phase*scale;
        if(!(pos>-2147483647.0&&pos<2147483647.0))return float(std::sin(phase));
        const int t=int(pos);
        const int base=t-(pos<t);
        const unsigned i=unsigned(base)&(size-1);
        return table[i]+float(pos-base)*(table[i+1]-table[i]);
    }
    double Value(double t,double x,double z)const{
        constexpr double quarter=1.5707963267948966;
        const double a=Sin(Sin(t+x)*double(2.14f)+z*double(.11f)+quarter);
        const double b=Sin(Sin(t+z+quarter)*double(2.12f)+x*double(.11f));
        return (a+b)*double(.2f)+double(.6f);
    }
};

// Normalize the shipped 16..256 square layers once on load. The original
// liquid render target is 128x128. Average the four swamp pixels per texel.
struct Surface {
    static constexpr unsigned side=128;
    using Offsets=std::array<std::array<unsigned,2>,5>;
    std::vector<u8> glow,back;
    Offsets last{};
    unsigned layers=0;
    bool alphaMask=false;

    static bool Supported(unsigned type){
        return type==0||type==1||type==2||type==4||type==5||type==6;
    }
    static std::vector<u8> Normalize(render::DecodedTexture& t){
        auto& src=t.levels.front();
        if(t.width==side)return std::move(src);
        std::vector<u8> dst(side*side*4);
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
            const unsigned p=4*((y*t.width/side)*t.width+x*t.width/side);
            for(unsigned c=0;c<4;++c){
                const unsigned i=p+c;
                dst[4*(y*side+x)+c]=t.width<side?src[i]:
                    u8((src[i]+src[i+4]+src[i+4*t.width]+src[i+4*t.width+4]+2)/4);
            }
        }
        return dst;
    }
    bool Init(render::DecodedTexture& g,render::DecodedTexture& b,unsigned type=0){
        const auto valid=[](const auto& t){
            const unsigned size=t.width;
            return t.kind==render::DecodedTexture::Kind::RGBA8&&size==t.height&&
                size>=16&&size<=256&&!(size&(size-1))&&!t.levels.empty()&&
                t.levels.front().size()==size*size*4;
        };
        if(!Supported(type)||!valid(g)||!valid(b))return false;
        glow=Normalize(g);
        back=Normalize(b);
        alphaMask=type==1||type==5||type==6;
        layers=0;
        return true;
    }
    static unsigned Offset(float uv){
        if(!std::isfinite(uv))return 0;
        return unsigned(std::lround((uv-std::floor(uv))*side))&(side-1);
    }
    static unsigned Mul(unsigned a,unsigned b){return (a*b+127)/255;}
    // Mode 3: ONE/SRCCOLOR. Mode 2: ZERO/SRCCOLOR. Final pass: ONE/ONE.
    bool Compose(std::vector<u8>& out,unsigned count,const Offsets& offset){
        if((count!=3&&count!=5)||glow.empty()||back.empty())return false;
        if(layers==count&&last==offset&&out.size()==side*side*4)return false;
        layers=count;last=offset;
        out.resize(side*side*4);
        if(count==3)Blend<false,false>(out,offset);
        else if(alphaMask)Blend<true,true>(out,offset);
        else Blend<true,false>(out,offset);
        return true;
    }
    template<bool five,bool alpha>
    void Blend(std::vector<u8>& out,const Offsets& offset)const{
        constexpr unsigned mask=side-1,background=five?4:2;
        for(unsigned y=0;y<side;++y){
            const auto row=[&](unsigned i,bool reverse){
                return glow.data()+4*side*(((reverse?mask-y:y)+offset[i][1])&mask);
            };
            const u8 *a=row(0,false),*b=row(1,true),*c=row(2,false),*d=row(3,true);
            const u8* base=back.data()+4*side*((y+offset[background][1])&mask);
            for(unsigned x=0;x<side;++x){
                const unsigned i=4*((x+offset[0][0])&mask),j=4*((mask-x+offset[1][0])&mask);
                const unsigned k=4*((mask-x+offset[2][0])&mask),l=4*((x+offset[3][0])&mask);
                const unsigned bg=4*(((five?x:mask-x)+offset[background][0])&mask);
                u8* dst=out.data()+4*(y*side+x);
                for(unsigned ch=0;ch<3;++ch){
                    // Sand, slime and alien fluid multiply by source alpha
                    // in passes 2, 3 and 4 (ZERO/SRCALPHA).
                    unsigned v=Mul(a[i+ch],b[j+(alpha?3:ch)]);
                    if constexpr(alpha){
                        v=Mul(Mul(v,c[k+3]),d[l+3]);
                    }else if constexpr(five){
                        v=std::min(255u,v+b[j+ch]);
                        v=std::min(255u,Mul(v,c[k+ch])+c[k+ch]);
                        v=Mul(v,d[l+ch]);
                    }
                    dst[ch]=u8(std::min(255u,v+base[bg+ch]));
                }
                dst[3]=255;
            }
        }
    }
};
}
