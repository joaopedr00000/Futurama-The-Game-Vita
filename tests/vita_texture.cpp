// Build with FUT_VITA and link with the Ni engine and TextureDecode.
#include "engine/ni/NiObjects.h"
#include "render/TextureDecode.h"
#include "platform/vita/Lava.h"
#include <cassert>
#include <cstdio>
#include <string_view>

namespace {
using namespace fut;
using vita_lava::Surface;

void testLava(){
    render::DecodedTexture g,b;
    Surface s;
    assert(!s.Init(g,b));
    g.width=g.height=128;
    b.width=b.height=64;
    g.levels.emplace_back(128*128*4,0);
    b.levels.emplace_back(64*64*4,0);
    for(unsigned i=0;i<64*64;++i){
        auto* p=b.levels[0].data()+i*4;
        p[0]=u8(i%64+120);p[1]=u8(i/64);p[2]=7;p[3]=255;
    }
    for(unsigned i=0;i<128*128;++i)g.levels[0][4*i+1]=64;
    assert(s.Init(g,b));
    assert(s.Offset(-1.f/128)==127&&s.Offset(.9999f)==0&&s.Offset(1.25f)==32);
    Surface::Offsets ofs{};
    std::vector<u8> out;
    assert(!s.Compose(out,4,ofs));
    for(unsigned layers:{3u,5u}){
        ofs={};
        assert(s.Compose(out,layers,ofs));
        assert(!s.Compose(out,layers,ofs));
        ofs[layers-1]={1,127};
        assert(s.Compose(out,layers,ofs));
        for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){
            const auto* p=out.data()+4*(y*128+x);
            assert(p[0]==120+(((layers==3?127-x:x)+1)%128)/2);
            assert(p[1]==(layers==3?16:21)+((y+127)%128)/2);
            assert(p[2]==7&&p[3]==255);
        }
    }
    vita_lava::Waves w;
    for(int i=-10000;i<=10000;++i){
        const double t=i*.013,x=i*.27,z=-i*.51;
        const double ref=(std::cos(std::sin(t+x)*2.14f+z*.11f)+
                          std::sin(std::cos(t+z)*2.12f+x*.11f))*.2f+.6f;
        assert(std::abs(w.Value(t,x,z)-ref)<.000002);
    }
    std::puts("PASS lava RGB, UV wrap, 3/5 layers, reuse, waves");
}

void testLiquids(){
    for(unsigned type:{1u,2u,4u,5u,6u}){
        render::DecodedTexture g,b;
        g.width=g.height=type==2?32:128;
        b.width=b.height=type==4?256:type==5?16:32;
        g.levels.emplace_back(g.width*g.height*4,200);
        for(unsigned i=3;i<g.levels[0].size();i+=4)g.levels[0][i]=128;
        b.levels.emplace_back(b.width*b.height*4,10);
        if(type==4)b.levels[0][0]=50;
        Surface s;
        assert(!s.Init(g,b,7));
        assert(s.Init(g,b,type));
        std::vector<u8> out;
        const unsigned layers=type==2||type==4?3:5;
        assert(s.Compose(out,layers,{}));
        assert(!s.Compose(out,layers,{}));
        assert(out[0]==(layers==3?167:35)&&out[3]==255);
        if(type==4)assert(out[127*4]==177);
    }
    std::puts("PASS liquid alpha, normalization, 2x2 swamp filter and cache");
}

// Optional private fixture: pairs of 16-bit NiPixelData records on stdin,
// starting at format and ending at the last pixel (one mip, little endian).
void checkPair(unsigned type){
    const auto decode=[](){
        u32 h[15]{};
        assert(std::fread(h,sizeof(u32),15,stdin)==15);
        const u32 side=h[11];
        assert(side>=16&&side<=256);
        assert(h[5]==16&&h[9]==1&&h[10]==2&&h[11]==side&&h[12]==side&&h[13]==0&&h[14]==side*side*2);
        ni::NiPixelData pd;
        pd.format.format=h[0];
        pd.format.bitsPerPixel=h[5];
        std::copy_n(h+1,4,pd.format.channelMasks);
        pd.mips={{side,side,0}};
        pd.pixels.resize(h[14]);
        assert(std::fread(pd.pixels.data(),1,h[14],stdin)==h[14]);
        render::DecodedTexture t;
        assert(render::DecodePixelData(pd,t));
        return t;
    };
    auto g=decode(),b=decode();
    Surface s;
    assert(s.Init(g,b,type));
    for(unsigned n:{3u,5u}){
        if(n==5&&(type==2||type==4))continue;
        Surface::Offsets offsets{};
        std::vector<u8> pixels;
        assert(s.Compose(pixels,n,offsets));
        unsigned red=0,green=0,blue=0;
        for(unsigned i=0;i<pixels.size();i+=4){
            red+=pixels[i];green+=pixels[i+1];blue+=pixels[i+2];
            assert(pixels[i+3]==255);
        }
        assert(red+green+blue>128*128*30);
        if(!type)assert(red>green&&red>blue&&red>128*128*100);
        auto old=pixels;
        offsets[0]={7,11};
        assert(s.Compose(pixels,n,offsets)&&pixels!=old);
        std::printf("PASS type %u, %u layers: average RGB %.1f %.1f %.1f\n",type,n,red/16384.,green/16384.,blue/16384.);
    }
}
}

int main(int argc,char** argv) {
    using namespace fut;
    testLava();
    testLiquids();
    if(argc>=2&&std::string_view(argv[1])=="--ntsc"){
        if(argc==2)checkPair(0);
        for(int i=2;i<argc;++i){
            assert(std::string_view(argv[i]).size()==1);
            checkPair(argv[i][0]-'0');
        }
    }
    for (u32 fmt : {1, 4, 5, 6}) {
        for (u32 w : {1, 2, 4, 8, 64, 512}) {
            for (u32 h : {1, 2, 4, 8, 32, 256}) {
                ni::NiPixelData pd;
                pd.format.format = fmt;
                pd.format.bitsPerPixel = 32;
                const u32 size = fmt == 1 ? w*h*4 : ((w+3)/4)*((h+3)/4)*(fmt==4 ? 8 : 16);
                pd.mips = {{w,h,0}, {1,1,size}};
                pd.pixels.assign(size + 16, 0x55);
                render::DecodedTexture dst;
                assert(DecodePixelData(pd, dst));
                assert(dst.levels.size() == 1 && dst.levels[0].size() == size);
                pd.pixels.resize(size - 1);
                assert(!DecodePixelData(pd, dst));
                pd.mips[0].offset = 0xffffffff;
                assert(!DecodePixelData(pd, dst));
                pd.mips[0] = {0xffffffff, h, 0};
                assert(!DecodePixelData(pd, dst));
            }
        }
    }
    std::puts("PASS base-level RGBA, BC1/2/3, thin, truncated and oversized textures");
}
