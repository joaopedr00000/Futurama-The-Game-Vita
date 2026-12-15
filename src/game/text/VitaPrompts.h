#pragma once
#ifdef FUT_VITA
#include "game/text/TextLayout.h"
#include "game/input/VitaPromptMapping.h"
#include "engine/ni/NiObjects.h"
#include "render/TextureDecode.h"
#include <png.h>
#include <psp2/io/stat.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
namespace fut::text {
inline void VitaPromptAtlas(ni::NiPointer<ni::NiObject>& texture,const std::vector<u8>& glyphs,bool gameplay){
#if defined(PNG_SIMPLIFIED_READ_SUPPORTED) && defined(PNG_SIMPLIFIED_WRITE_SUPPORTED)
    SceIoStat st{};
    const bool dump=sceIoGetstat("ux0:data/futurama/dump_buttons",&st)>=0 ||
        sceIoGetstat("ux0:data/futurama/font_atlas.png",&st)<0;
    const bool mapped=sceIoGetstat("ux0:data/futurama/button_map.txt",&st)>=0;
    if(!dump && !mapped)return; // zero texture-decode overhead during normal boot
    LatinGlyphTable table;
    auto* src=dynamic_cast<ni::NiSourceTexture*>(texture.Get());
    if(!src || !src->pixelDataObj || !table.Load(glyphs))return;
    render::DecodedTexture atlas;
    if(!render::DecodePixelData(*src->pixelDataObj,atlas) ||
       atlas.kind!=render::DecodedTexture::Kind::RGBA8 || atlas.levels.empty() ||
       atlas.width!=table.uScale || atlas.height!=table.vScale){
        std::fprintf(stderr,"[prompts] unsupported atlas layout; original retained\n");return;
    }
    auto& pixels=atlas.levels[0];
    // Export only on request. Original game art remains local on the user's console.
    if(dump && !gameplay){
        png_image im{};im.version=PNG_IMAGE_VERSION;im.width=atlas.width;im.height=atlas.height;im.format=PNG_FORMAT_RGBA;
        const int ok=png_image_write_to_file(&im,"ux0:data/futurama/font_atlas.png",0,pixels.data(),0,nullptr);
        png_image_free(&im);
        if(auto* map=std::fopen("ux0:data/futurama/font_glyphs.tsv","w")){
            std::fprintf(map,"code\tx\ty\tw\th\n");
            for(unsigned i=0;i<256;++i)std::fprintf(map,"0x%02X\t%u\t%u\t%u\t%u\n",i,unsigned(table.X(i)),unsigned(table.Y(i)),unsigned(table.Width(i)),unsigned(table.Height(i)));
            std::fclose(map);
        }
        std::fprintf(stderr,"[prompts] atlas export result=%d\n",ok);
    }
    if(!mapped){if(!gameplay)std::fprintf(stderr,"[prompts] no verified button_map.txt; original glyphs retained; export font_atlas.png and font_glyphs.tsv\n");return;}
    auto* map=std::fopen("ux0:data/futurama/button_map.txt","r");
    if(!map)return;
    unsigned code=0,changed=0;
    char name[24]{},line[128]{};
    while(std::fgets(line,sizeof line,map)){
        if(std::sscanf(line,"%x %23s",&code,name)!=2 || code>255)continue;
        const auto icon=input::VitaPromptIcon(name,gameplay);
        if(!input::VitaPromptAllowed(icon))continue;
        const unsigned x=table.X(code),y=table.Y(code),w=table.Width(code),h=table.Height(code);
        if(!w||!h||x>=atlas.width||y>=atlas.height||w>atlas.width-x||h>atlas.height-y)continue;
        char path[96];std::snprintf(path,sizeof path,"app0:prompts/%.*s.png",int(icon.size()),icon.data());
        png_image im{};im.version=PNG_IMAGE_VERSION;
        if(!png_image_begin_read_from_file(&im,path)){png_image_free(&im);continue;}
        if(!im.width||!im.height||im.width>256||im.height>256){png_image_free(&im);continue;}
        im.format=PNG_FORMAT_RGBA;
        const unsigned iw=im.width,ih=im.height;
        std::vector<u8> image(PNG_IMAGE_SIZE(im));
        if(!png_image_finish_read(&im,nullptr,image.data(),0,nullptr)){png_image_free(&im);continue;}
        png_image_free(&im);
        for(unsigned j=0;j<h;++j)for(unsigned i=0;i<w;++i){
            auto* dst=pixels.data()+4*(size_t(y+j)*atlas.width+x+i);
            const auto* from=image.data()+4*(size_t(j*ih/h)*iw+i*iw/w);
            std::memcpy(dst,from,4);
        }
        ++changed;
        std::fprintf(stderr,"[prompts] mode=%s mapped code=0x%02X original=%s icon=%.*s\n",gameplay?"gameplay":"menu",code,name,int(icon.size()),icon.data());
    }
    std::fclose(map);
    if(!changed)return;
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
