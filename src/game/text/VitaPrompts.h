#pragma once
#ifdef FUT_VITA
#include "game/text/TextLayout.h"
#include "game/text/VitaPromptDetect.h"
#include "game/input/VitaPromptMapping.h"
#include "engine/ni/NiObjects.h"
#include "render/TextureDecode.h"
#include <png.h>
#include <psp2/io/stat.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstdint>
#include <string>
namespace fut::text {
// Font atlases can also be BC1/2/3. Decode only when exporting/mapping;
// never change the original compressed texture or the game assets.
inline bool ExpandPromptBC(render::DecodedTexture& a){
    using K=render::DecodedTexture::Kind;
    if(a.kind==K::RGBA8)return true;
    if(a.levels.empty()||!a.width||!a.height||a.width>4096||a.height>4096)return false;
    const unsigned bw=(a.width+3)/4,bh=(a.height+3)/4,bs=a.kind==K::BC1?8:16;
    const auto& in=a.levels.front();
    if(in.size()!=size_t(bw)*bh*bs)return false;
    std::vector<u8> out(size_t(a.width)*a.height*4);
    auto read16=[](const u8* p){return unsigned(p[0])|(unsigned(p[1])<<8);};
    auto color=[](unsigned n,u8* c){unsigned r=(n>>11)&31,g=(n>>5)&63,b=n&31;c[0]=u8((r<<3)|(r>>2));c[1]=u8((g<<2)|(g>>4));c[2]=u8((b<<3)|(b>>2));c[3]=255;};
    for(unsigned by=0;by<bh;++by)for(unsigned bx=0;bx<bw;++bx){
        const u8* b=in.data()+(size_t(by)*bw+bx)*bs;
        const u8* c=b+(bs==8?0:8);
        unsigned c0=read16(c),c1=read16(c+2);
        u8 palette[4][4]{};color(c0,palette[0]);color(c1,palette[1]);
        if(bs!=8||c0>c1){
            for(int k=0;k<3;++k){palette[2][k]=u8((2*palette[0][k]+palette[1][k])/3);palette[3][k]=u8((palette[0][k]+2*palette[1][k])/3);}
            palette[2][3]=palette[3][3]=255;
        }else {for(int k=0;k<3;++k)palette[2][k]=u8((palette[0][k]+palette[1][k])/2);palette[2][3]=255;}
        u8 alpha[8]{};uint64_t abits=0;
        if(a.kind==K::BC3){
            alpha[0]=b[0];alpha[1]=b[1];
            if(alpha[0]>alpha[1])for(unsigned i=1;i<=6;++i)alpha[i+1]=u8(((7-i)*alpha[0]+i*alpha[1])/7);
            else {for(unsigned i=1;i<=4;++i)alpha[i+1]=u8(((5-i)*alpha[0]+i*alpha[1])/5);alpha[6]=0;alpha[7]=255;}
            for(unsigned i=0;i<6;++i)abits|=uint64_t(b[2+i])<<(8*i);
        }
        for(unsigned j=0;j<4;++j)for(unsigned i=0;i<4;++i){
            unsigned x=bx*4+i,y=by*4+j,k=j*4+i;
            if(x>=a.width||y>=a.height)continue;
            u8* dst=out.data()+(size_t(y)*a.width+x)*4;
            std::memcpy(dst,palette[(c[4+j]>>(2*i))&3],4);
            if(a.kind==K::BC2)dst[3]=u8(((b[k/2]>>((k&1)*4))&15)*17);
            if(a.kind==K::BC3)dst[3]=alpha[(abits>>(3*k))&7];
        }
    }
    a.levels.clear();a.levels.push_back(std::move(out));a.kind=K::RGBA8;return true;
}
inline void VitaPromptAtlas(ni::NiPointer<ni::NiObject>& texture,const std::vector<u8>& glyphs,bool gameplay){
#if defined(PNG_SIMPLIFIED_READ_SUPPORTED) && defined(PNG_SIMPLIFIED_WRITE_SUPPORTED)
    SceIoStat st{};
    const bool dump=sceIoGetstat("ux0:data/futurama/dump_buttons",&st)>=0;
    const bool mapped=sceIoGetstat("ux0:data/futurama/button_map.txt",&st)>=0;
    if(sceIoGetstat("ux0:data/futurama/original_buttons",&st)>=0)return;
    std::fprintf(stderr,"[prompts] mode=%s external_map=%d auto_detect=1\n",gameplay?"gameplay":"menu",int(mapped));
    LatinGlyphTable table;
    auto* src=dynamic_cast<ni::NiSourceTexture*>(texture.Get());
    if(!src || !src->pixelDataObj || !table.Load(glyphs)){std::fprintf(stderr,"[prompts] original font or glyph table unavailable\n");return;}
    render::DecodedTexture atlas;
    if(!render::DecodePixelData(*src->pixelDataObj,atlas) ||
       !ExpandPromptBC(atlas) || atlas.levels.empty() ||
       atlas.width!=table.uScale || atlas.height!=table.vScale){
        std::fprintf(stderr,"[prompts] unsupported atlas layout; original retained\n");return;
    }
    auto& pixels=atlas.levels[0];
    // Detect four unique face glyphs as a group. Never guess a numeric code.
    std::array<int,4> codes{-1,-1,-1,-1};
    for(unsigned code=128;code<256;++code){
        const unsigned x=table.X(code),y=table.Y(code),w=table.Width(code),h=table.Height(code);
        if(!w||!h||x>=atlas.width||y>=atlas.height||w>atlas.width-x||h>atlas.height-y)continue;
        const int k=XboxFaceGlyph(pixels.data()+4*(size_t(y)*atlas.width+x),atlas.width,w,h);
        if(k<0)continue;
        if(codes[k]==-1)codes[k]=int(code);else codes[k]=-2;
    }
    bool autoReady=std::all_of(codes.begin(),codes.end(),[](int v){return v>=0;});
    // Reject aliased rectangles, including an alias from a printable Latin glyph.
    if(autoReady)for(int code:codes)for(unsigned other=32;other<256;++other){
        if(other==unsigned(code)||!table.Width(other)||!table.Height(other))continue;
        const unsigned x=table.X(code),y=table.Y(code),w=table.Width(code),h=table.Height(code);
        const unsigned a=table.X(other),b=table.Y(other),ow=table.Width(other),oh=table.Height(other);
        if(ow<=atlas.width&&oh<=atlas.height&&a<atlas.width&&b<atlas.height&&
           x<a+ow&&a<x+w&&y<b+oh&&b<y+h)autoReady=false;
    }
    // Export once on explicit request or if identification is inconclusive.
    // Original game art stays local; nothing is sent over the network.
    const bool retail=RetailPromptRow(table);
    if(!gameplay&&(dump||(!mapped&&!retail&&!autoReady))){
        png_image im{};im.version=PNG_IMAGE_VERSION;im.width=atlas.width;im.height=atlas.height;im.format=PNG_FORMAT_RGBA;
        const int ok=png_image_write_to_file(&im,"ux0:data/futurama/font_atlas.png",0,pixels.data(),0,nullptr);
        if(!ok)std::fprintf(stderr,"[prompts] PNG write failed: %s\n",im.message);
        png_image_free(&im);
        if(auto* map=std::fopen("ux0:data/futurama/font_glyphs.tsv","w")){
            std::fprintf(map,"code\tx\ty\tw\th\n");
            for(unsigned i=0;i<256;++i)std::fprintf(map,"0x%02X\t%u\t%u\t%u\t%u\n",i,unsigned(table.X(i)),unsigned(table.Y(i)),unsigned(table.Width(i)),unsigned(table.Height(i)));
            std::fclose(map);
        }
        std::fprintf(stderr,"[prompts] atlas export result=%d\n",ok);
    }
    std::array<std::string,256> mappings{};
    if(retail){
        for(unsigned i=0;i<RetailIcons.size();++i)mappings[16+i]=RetailIcons[i];
    }else if(autoReady)for(unsigned i=0;i<4;++i)mappings[codes[i]]=XboxFaceNames[i];
    std::fprintf(stderr,"[prompts] auto_face_group=%d a=%d b=%d x=%d y=%d\n",int(autoReady),codes[0],codes[1],codes[2],codes[3]);
    if(mapped)if(auto* map=std::fopen("ux0:data/futurama/button_map.txt","r")){
        unsigned code=0;char name[24]{},line[128]{};
        while(std::fgets(line,sizeof line,map))
            if(std::sscanf(line,"%x %23s",&code,name)==2&&code<256)mappings[code]=name;
        std::fclose(map);
    }
    unsigned changed=0;
    for(unsigned code=0;code<256;++code){
        const auto& name=mappings[code];if(name.empty())continue;
        const auto icon=input::VitaPromptIcon(name,gameplay);
        if(!input::VitaPromptAllowed(icon))continue;
        const unsigned x=table.X(code),y=table.Y(code),w=table.Width(code),h=table.Height(code);
        if(!w||!h||x>=atlas.width||y>=atlas.height||w>atlas.width-x||h>atlas.height-y)continue;
        char path[96];std::snprintf(path,sizeof path,"app0:prompts/%.*s.png",int(icon.size()),icon.data());
        png_image im{};im.version=PNG_IMAGE_VERSION;
        if(!png_image_begin_read_from_file(&im,path)){std::fprintf(stderr,"[prompts] PNG open failed %s: %s\n",path,im.message);png_image_free(&im);continue;}
        if(!im.width||!im.height||im.width>256||im.height>256){png_image_free(&im);continue;}
        im.format=PNG_FORMAT_RGBA;
        const unsigned iw=im.width,ih=im.height;
        std::vector<u8> image(PNG_IMAGE_SIZE(im));
        if(!png_image_finish_read(&im,nullptr,image.data(),0,nullptr)){std::fprintf(stderr,"[prompts] PNG decode failed %s: %s\n",path,im.message);png_image_free(&im);continue;}
        png_image_free(&im);
        for(unsigned j=0;j<h;++j)for(unsigned i=0;i<w;++i){
            auto* dst=pixels.data()+4*(size_t(y+j)*atlas.width+x+i);
            const auto* from=image.data()+4*(size_t(j*ih/h)*iw+i*iw/w);
            std::memcpy(dst,from,4);
        }
        ++changed;
        std::fprintf(stderr,"[prompts] mode=%s mapped code=0x%02X original=%s icon=%.*s\n",gameplay?"gameplay":"menu",code,name.c_str(),int(icon.size()),icon.data());
    }
    if(auto* report=std::fopen("ux0:data/futurama/prompts_0031.log",gameplay?"a":"w")){
        std::fprintf(report,"mode=%s retail=%d mapped=%u\n",gameplay?"gameplay":"menu",int(retail),changed);
        std::fclose(report);
    }
    if(!changed){std::fprintf(stderr,"[prompts] no safe replacements; original retained\n");return;}
    // New texture object: do not mutate the already precached original font.
    auto* data=new ni::NiPixelData;
    data->format.format=1;data->format.bitsPerPixel=32;data->bytesPerPixel=4;
    data->format.channelMasks[0]=0xff;data->format.channelMasks[1]=0xff00;
    data->format.channelMasks[2]=0xff0000;data->format.channelMasks[3]=0xff000000u;
    data->mips.push_back({atlas.width,atlas.height,0});
    data->pixels=std::move(pixels);
    auto* replacement=new ni::NiSourceTexture;
    replacement->hasPixelData=true;replacement->pixelDataObj=data;
    replacement->pixelLayout=src->pixelLayout;replacement->mipMapFormat=src->mipMapFormat;
    replacement->alphaFormat=src->alphaFormat;replacement->isStatic=src->isStatic;
    texture=replacement;
    std::fprintf(stderr,"[prompts] active replacements=%u\n",changed);
#else
    (void)texture;(void)glyphs;(void)gameplay;
    std::fprintf(stderr,"[prompts] simplified PNG API unavailable; original retained\n");
#endif
}
}
#endif
