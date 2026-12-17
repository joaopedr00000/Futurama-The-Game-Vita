// Experimental hardware backend for the original XD3DDevice stream.
// The public class name is retained for the PC ABI; this file contains no D3D11 code.
#include "render/xd3d/D3D11Device.h"
#include "platform/vita/Diagnostics.h"
#include "platform/vita/CpuProfile.h"
#include "platform/vita/PackWorker.h"
#include "platform/vita/BenchmarkConfig.h"
#include "platform/vita/CharacterShadow.h"
#include "platform/vita/CpuKernels.h"
#include "platform/vita/RenderEpoch.h"
#include <psp2/io/stat.h>
#include "engine/ni/NiObjects.h"
#include "render/TextureDecode.h"
#include "render/xd3d/VitaSwizzleBC.h"
#include <bit>
#include <vitaGL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <unordered_map>
namespace fut::render::xd3d {
namespace {
void Color(u32 argb,float* out) {
    out[0]=float((argb>>16)&255)/255;out[1]=float((argb>>8)&255)/255;
    out[2]=float(argb&255)/255;out[3]=float(argb>>24)/255;
}
float AsFloat(u32 x) { float f; std::memcpy(&f,&x,4); return f; }
void Enable(GLenum cap,bool on) { if(on) glEnable(cap); else glDisable(cap); }
GLenum Address(u32 v) { return v==2?GL_MIRRORED_REPEAT:v>=3?GL_CLAMP_TO_EDGE:GL_REPEAT; }
GLenum Compare(u32 v) { return v>=0x200&&v<=0x207?v:GL_ALWAYS; }
GLenum Blend(u32 v) { return v<=1||(v>=0x300&&v<=0x308)?v:GL_ONE; }
GLenum Stencil(u32 v) {
    switch(v) {case 0:case 0x1e01:case 0x1e02:case 0x1e03:case 0x150a:case 0x8507:case 0x8508:return v;default:return GL_KEEP;}
}
GLenum BlendEquation(u32 v) {
    switch(v) {case 0x800a:case 0x800b:case 0x8007:case 0x8008:return v;default:return GL_FUNC_ADD;}
}

// Map the game's D3D8 texture-stage arguments rather than assuming every layer
// multiplies texture and diffuse. Supported combinations fit one GPU pass.
GLenum ArgSource(u32 a) {
    switch(a&15u) {
    case 0:return GL_PRIMARY_COLOR;
    case 1:return GL_PREVIOUS;
    case 2:return GL_TEXTURE;
    case 3:return GL_CONSTANT;
    default:return GL_PREVIOUS; // specular/temp require a custom shader
    }
}
GLenum ArgOperand(u32 a,bool alpha) {
    const bool complement=a&0x10, replicate=alpha||(a&0x20);
    return replicate?(complement?GL_ONE_MINUS_SRC_ALPHA:GL_SRC_ALPHA):
                     (complement?GL_ONE_MINUS_SRC_COLOR:GL_SRC_COLOR);
}
void Combiner(const u32* ts,u32 factor) {
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_COMBINE);
    float constant[4]; Color(factor,constant);
    glTexEnvfv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_COLOR,constant);
    for(bool alpha : {false,true}) {
        const u32 op=ts[alpha?TSS_ALPHAOP:TSS_COLOROP];
        u32 a=ts[alpha?TSS_ALPHAARG1:TSS_COLORARG1];
        u32 b=ts[alpha?TSS_ALPHAARG2:TSS_COLORARG2];
        u32 z=ts[alpha?TSS_ALPHAARG0:TSS_COLORARG0];
        GLenum mode=GL_REPLACE; int scale=1;
        switch(op) {
        case 1:a=1;break; // disabled alpha retains current
        case 2:break;
        case 3:a=b;break;
        case 4:case 5:case 6:mode=GL_MODULATE;scale=op==5?2:op==6?4:1;break;
        case 7:mode=GL_ADD;break;
        case 8:case 9:mode=GL_ADD_SIGNED;scale=op==9?2:1;break;
        case 10:mode=GL_SUBTRACT;break;
        case 12:case 13:case 14:case 15:mode=GL_INTERPOLATE;z=(op==12?0:op==13?1:op==14?2:3)|0x20;break;
        case 22:if(!alpha)mode=GL_DOT3_RGB;break;
        case 24:mode=GL_INTERPOLATE;break;
        default:break; // remaining Xbox register combiners need a custom program
        }
        glTexEnvi(GL_TEXTURE_ENV,alpha?GL_COMBINE_ALPHA:GL_COMBINE_RGB,mode);
        glTexEnvi(GL_TEXTURE_ENV,alpha?GL_ALPHA_SCALE:GL_RGB_SCALE,scale);
        const GLenum sources[2][3]={{GL_SRC0_RGB,GL_SRC1_RGB,GL_SRC2_RGB},{GL_SRC0_ALPHA,GL_SRC1_ALPHA,GL_SRC2_ALPHA}};
        const GLenum operands[2][3]={{GL_OPERAND0_RGB,GL_OPERAND1_RGB,GL_OPERAND2_RGB},{GL_OPERAND0_ALPHA,GL_OPERAND1_ALPHA,GL_OPERAND2_ALPHA}};
        const u32 args[]={a,b,z};
        for(int i=0;i<3;++i) {
            glTexEnvi(GL_TEXTURE_ENV,sources[alpha][i],ArgSource(args[i]));
            glTexEnvi(GL_TEXTURE_ENV,operands[alpha][i],ArgOperand(args[i],alpha));
        }
    }
}

bool DecodeXboxTexels(const Resource& r, DecodedTexture& out) {
    struct Masks { u32 a, r, g, b, bytes; };
    Masks m{};
    switch (r.format) {
    case 0x02: m = {0x8000, 0x7C00, 0x03E0, 0x001F, 2}; break;   // A1R5G5B5
    case 0x03: m = {0, 0x7C00, 0x03E0, 0x001F, 2}; break;        // X1R5G5B5
    case 0x04: m = {0xF000, 0x0F00, 0x00F0, 0x000F, 2}; break;   // A4R4G4B4
    case 0x05: m = {0, 0xF800, 0x07E0, 0x001F, 2}; break;        // R5G6B5
    case 0x06: m = {0xFF000000u, 0xFF0000, 0xFF00, 0xFF, 4}; break;   // A8R8G8B8
    case 0x07: m = {0, 0xFF0000, 0xFF00, 0xFF, 4}; break;        // X8R8G8B8
    case 0x0C: case 0x0E: case 0x0F: break;
    default: return false;
    }
    out = DecodedTexture();
    out.width = r.width, out.height = r.height;
    const bool block = r.format == 0x0C || r.format == 0x0E || r.format == 0x0F;
    if (block) out.kind = r.format == 0x0C ? DecodedTexture::Kind::BC1 : r.format == 0x0E ? DecodedTexture::Kind::BC2
                                                                                        : DecodedTexture::Kind::BC3;
    auto channelSlow = [](u32 v, u32 mask, u8 empty) {
        if (!mask) return empty;
        u32 shift = 0;
        while (!((mask >> shift) & 1)) ++shift;
        u32 bits = 0;
        for (u32 k = mask >> shift; k & 1; k >>= 1) ++bits;
        const u32 max = (1u << bits) - 1, x = (v & mask) >> shift;
        return static_cast<u8>((x * 255 + max / 2) / max);
    };
    struct ChannelMap {u32 mask=0,shift=0;std::array<u8,256> lut{};};
    auto makeMap=[&](u32 mask,u8 empty){ChannelMap map{};map.mask=mask;map.shift=mask?std::countr_zero(mask):0;for(u32 i=0;i<256;++i)map.lut[i]=channelSlow(i<<map.shift,mask,empty);return map;};
    const auto red=makeMap(m.r,0),green=makeMap(m.g,0),blue=makeMap(m.b,0),alpha=makeMap(m.a,255);
    auto channel=[](u32 v,const ChannelMap& map){return map.lut[(v&map.mask)>>map.shift];};
    if (!r.width || !r.height || r.width > 4096 || r.height > 4096) return false;
    {
        const u32 w = r.width, h = r.height;
        const size_t bytes = LevelBytes(r.format, w, h);
        if (bytes > r.data.size()) return false;
        const u8* src = r.data.data();
        if (block) {
            out.levels.emplace_back(src, src + bytes);
        } else {
            u32 xmask = 0, ymask = 0;                 // (0x001556F0)
            for (u32 k = 1, bit = 1;; k <<= 1) {
                bool used = false;
                if (k < w) xmask |= bit, bit <<= 1, used = true;
                if (k < h) ymask |= bit, bit <<= 1, used = true;
                if (!used) break;
            }
            std::vector<u8> rgba(size_t(w) * h * 4);
            u32 yoff = 0;
            for (u32 y = 0; y < h; ++y) {
                u32 xoff = 0;
                for (u32 x = 0; x < w; ++x) {
                    const size_t off=size_t(xoff | yoff)*m.bytes;
                    if(off+m.bytes>bytes) return false;
                    const u8* p = src + off;
                    const u32 v = m.bytes == 2 ? u32(p[0] | p[1] << 8) : u32(p[0] | p[1] << 8 | p[2] << 16 | u32(p[3]) << 24);
                    u8* d = &rgba[(size_t(y) * w + x) * 4];
                    d[0]=channel(v,red);d[1]=channel(v,green);d[2]=channel(v,blue);d[3]=channel(v,alpha);
                    xoff = (xoff - xmask) & xmask;
                }
                yoff = (yoff - ymask) & ymask;
            }
            out.levels.push_back(std::move(rgba));
        }
    }
    return true;
}

}
struct D3D11Device::Impl {
    struct Tex { GLuint id=0, fbo=0, depth=0; u32 rev=~0u; GLenum wrapS=0,wrapT=0,minFilter=0,magFilter=0; };
    std::unordered_map<Resource*,Tex> tex;
    // vitaGL copies count*stride separately for every client attribute.
    // Tight arrays avoid redundant copies and overreading the final vertex.
    struct Packed {
        std::vector<std::array<float,4>> positions,colors;
        std::vector<std::array<float,3>> positions3,normals;
        std::vector<std::array<float,2>> uv,uv1;
    };
    struct PackSlot {
        Packed p;
        Resource* src=nullptr;
        std::array<u32,16> key{};
        std::vector<u8> original;
        GLuint vbo=0;
        unsigned stable=0, vboBytes=0;
        u32 lastUse=0;
        std::array<size_t,5> offsets{};
    };
    Packed scratch;
    std::array<PackSlot,352> packCache;
    u32 cacheClock=0;
    struct IndexSlot {
        const u16* address=nullptr;
        std::vector<u16> source,rebased;
        u16 lo=0,hi=0;
    };
    std::array<IndexSlot,128> indexCache;
    unsigned indexHits=0,indexMisses=0,vboHits=0,vboUploads=0,vboBytes=0;
    bool useVbo=true,useIndexCache=true;
    GLuint arrayBuffer=0;
    void BindArray(GLuint id){
        if(arrayBuffer!=id){glBindBuffer(GL_ARRAY_BUFFER,id);arrayBuffer=id;for(auto& x:pointerKnown)x=false;}
    }
    void DropVbo(PackSlot& s){
        if(s.vbo){BindArray(0);glDeleteBuffers(1,&s.vbo);s.vbo=0;vboBytes-=s.vboBytes;s.vboBytes=0;}
        s.stable=0;
    }
    GLuint RetainVbo(PackSlot& s,unsigned n,bool lit,bool tc,bool second){
        if(s.vbo){++vboHits;return s.vbo;}
        if(!useVbo||++s.stable<2)return 0;
        const size_t sizes[]={size_t(n)*12,size_t(n)*16,lit?size_t(n)*12:0,tc?size_t(n)*8:0,second?size_t(n)*8:0};
        const void* parts[]={s.p.positions3.data(),s.p.colors.data(),s.p.normals.data(),s.p.uv.data(),s.p.uv1.data()};
        size_t bytes=0;for(unsigned i=0;i<5;++i){s.offsets[i]=bytes;bytes+=sizes[i];}
        // Keep a small bounded retained GPU cache. Allocate without copying,
        // then check the mapping before touching it (even on speedhack builds).
        if(vboBytes+bytes>3*1024*1024 || vglMemFree(VGL_MEM_VRAM)+vglMemFree(VGL_MEM_RAM)<8*1024*1024+bytes)return 0;
        GLuint id=0;glGenBuffers(1,&id);if(!id)return 0;
        BindArray(id);glBufferData(GL_ARRAY_BUFFER,GLsizei(bytes),nullptr,GL_STATIC_DRAW);
        void* ptr=glMapBuffer(GL_ARRAY_BUFFER,GL_WRITE_ONLY);
        if(!ptr){BindArray(0);glDeleteBuffers(1,&id);return 0;}
        for(unsigned i=0;i<5;++i)if(sizes[i])std::memcpy(static_cast<u8*>(ptr)+s.offsets[i],parts[i],sizes[i]);
        if(!glUnmapBuffer(GL_ARRAY_BUFFER)){BindArray(0);glDeleteBuffers(1,&id);return 0;}
        s.vbo=id;s.vboBytes=unsigned(bytes);vboBytes+=s.vboBytes;++vboUploads;
        return id;
    }
    unsigned cacheHits=0,cacheMisses=0,cKernelCalls=0;
    bool cacheEnabled=true;
    std::array<float,256> colorLut{};
    std::vector<u16> indices;
    std::vector<u8> rgba;
    unsigned enabledLights=0;
    vita_cpu::PackWorker& packWorker=vita_cpu::EnginePool();
    bool lightsValid=false;
    D3DMATRIX lightView{};
    std::array<D3DLIGHT8,8> cachedLights{};
    unsigned lightCount=0,lightHits=0,lightMisses=0;
    bool lightMaterialValid=false;
    D3DMATERIAL8 cachedMaterial{};
    std::array<u32,4> materialKey{};
    unsigned materialHits=0,materialMisses=0;
    bool fullPerf=true;
    std::array<u32,25> rasterKey{};
    bool stateCache=true;
    bool batchAllowed=false, batch=false;
    bool matrixCache=true;
    unsigned externalSeen=0, stateHits=0,stateWrites=0,matrixHits=0,matrixWrites=0;
    int client[5]={-1,-1,-1,-1,-1};
    const void* pointers[5]={};
    int sizes[5]={};
    bool pointerKnown[5]={};
    int lightingState=-1;
    int textureEnabled[2]={-1,-1};
    GLuint boundTex[2]={~GLuint(0),~GLuint(0)};
    std::array<s32,4> viewportKey{};
    std::array<u32,2> depthKey{};
    bool viewportValid=false,depthValid=false,projectionValid=false,modelValid=false,fogValid=false;
    std::array<u32,5> projectionKey{};
    D3DMATRIX oldProjection{},oldView{},oldWorld{};
    bool oldModelRhw=false;
    std::array<u32,6> fogKey{};
    void Client(unsigned i,GLenum cap,bool enable){
        if((!stateCache&&!batch)||client[i]!=int(enable)){
            if(enable)glEnableClientState(cap);else glDisableClientState(cap);
            client[i]=int(enable);++stateWrites;++vita_diag::stateWriteKinds[0];
        }else ++stateHits;
    }
    bool Pointer(unsigned i,const void* ptr,int size){
        if(stateCache&&pointerKnown[i]&&pointers[i]==ptr&&sizes[i]==size){++stateHits;return false;}
        pointers[i]=ptr;sizes[i]=size;pointerKnown[i]=true;++stateWrites;++vita_diag::stateWriteKinds[1];return true;
    }
    void TextureState(unsigned unit,GLuint id){
        const bool on=id!=0;
        if((!stateCache&&!batch)||textureEnabled[unit]!=int(on)){Enable(GL_TEXTURE_2D,on);textureEnabled[unit]=int(on);++stateWrites;++vita_diag::stateWriteKinds[0];}
        else ++stateHits;
        if(!stateCache||boundTex[unit]!=id){glBindTexture(GL_TEXTURE_2D,id);boundTex[unit]=id;++stateWrites;++vita_diag::stateWriteKinds[2];}
        else ++stateHits;
    }
    void ResetClient(){
        batch=false;
        // Raw movie and next frame must see the legacy clean client state.
        glActiveTexture(GL_TEXTURE1);glClientActiveTexture(GL_TEXTURE1);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);glDisable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,0);
        glActiveTexture(GL_TEXTURE0);glClientActiveTexture(GL_TEXTURE0);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);glDisableClientState(GL_NORMAL_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);glDisableClientState(GL_VERTEX_ARRAY);
        glBindBuffer(GL_ARRAY_BUFFER,0);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);arrayBuffer=0;
        for(auto& x:client)x=-1;
        for(auto& x:pointerKnown)x=false;
        textureEnabled[0]=textureEnabled[1]=-1;boundTex[0]=boundTex[1]=~GLuint(0);
    }
    void InvalidateState(){
        InvalidateRaster();
        viewportValid=depthValid=projectionValid=modelValid=fogValid=false;
        lightingState=-1;
        for(auto& x:client)x=-1;
        for(auto& x:pointerKnown)x=false;
        textureEnabled[0]=textureEnabled[1]=-1;boundTex[0]=boundTex[1]=~GLuint(0);
        lightsValid=lightMaterialValid=false;
        for(auto& x:combiner)x.valid=false;
    }
    void CheckExternal(){
        if(externalSeen!=vita_render::externalEpoch){externalSeen=vita_render::externalEpoch;ResetClient();InvalidateState();}
    }
    bool rasterValid=false;
    unsigned rasterHits=0,rasterMisses=0;
    GLuint boundFbo=~GLuint(0);
    unsigned fboHits=0,fboMisses=0;
    void InvalidateRaster(){rasterValid=false;boundFbo=~GLuint(0);}
    struct CombinerState { std::array<u32,9> key{};bool valid=false; };
    CombinerState combiner[2];
    unsigned combinerHits=0,combinerMisses=0;
    void SetCombiner(unsigned unit,const u32* ts,u32 factor){
        const std::array<u32,9> key={factor,ts[TSS_COLOROP],ts[TSS_COLORARG0],ts[TSS_COLORARG1],ts[TSS_COLORARG2],
            ts[TSS_ALPHAOP],ts[TSS_ALPHAARG0],ts[TSS_ALPHAARG1],ts[TSS_ALPHAARG2]};
        auto& state=combiner[unit];
        if(state.valid && state.key==key){++combinerHits;return;}
        Combiner(ts,factor);state.key=key;state.valid=true;++combinerMisses;
    }
    unsigned shadowMaskDraws=0;
    bool ready=false;
    Resource* screen=nullptr;
    // Offscreen targets keep their own dimensions. Mapping edges independently
    // keeps adjacent viewports contiguous at the physical screen resolution.
    D3DRECT Rect(Resource* r, D3DRECT q) const {
        if (r != screen) return q;
        auto scaleEdge=[](s32 v,u32 from,u32 to) {
            return s32(std::lround(float(v) * float(to) / float(from)));
        };
        return {scaleEdge(q.x1,r->width,width),scaleEdge(q.y1,r->height,height),
                scaleEdge(q.x2,r->width,width),scaleEdge(q.y2,r->height,height)};
    }
    s32 Height(Resource* r) const { return s32(r==screen ? height : r->height); }
    u32 width=960,height=544;
    double scale=1;
    Filter filter=Filter::Linear;
    void Wrap(Resource* r,GLenum s,GLenum t){
        auto it=tex.find(r);
        if(it==tex.end())return;
        auto& entry=it->second;
        if(entry.wrapS!=s){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,s);entry.wrapS=s;}
        if(entry.wrapT!=t){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,t);entry.wrapT=t;}
    }
    void ProjectorFilter(Resource* r,const u32* ts,bool projected){
        auto it=tex.find(r);if(it==tex.end())return;
        auto& entry=it->second;
        // Base textures retain the existing linear policy. Projectors and
        // the 2x1 clipping mask honor Xbox point/linear, no mip chain.
        const GLenum min=projected&&ts[TSS_MINFILTER]==1?GL_NEAREST:GL_LINEAR;
        const GLenum mag=projected&&ts[TSS_MAGFILTER]==1?GL_NEAREST:GL_LINEAR;
        if(entry.minFilter!=min){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min);entry.minFilter=min;}
        if(entry.magFilter!=mag){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mag);entry.magFilter=mag;}
    }
    GLuint GetTexture(Resource* r) {
        if(!r || !r->refs) return 0;
        if(r->rendered) {boundFbo=~GLuint(0);return Target(r).id;}
        auto& t=tex[r];
        if(t.id&&t.rev==r->revision) {++vita_diag::hits;return t.id;}
        boundFbo=~GLuint(0);
        t.wrapS=t.wrapT=t.minFilter=t.magFilter=0;
        boundTex[0]=~GLuint(0);
        VD_SCOPE(Texture);
        auto fail=[&](const char* why){vita_diag::Error("texture",r->id.c_str(),why);return GLuint(0);};
        size_t uploaded=0;
        DecodedTexture dt;
        if(r->format==0x24) {
            const u32 w=r->width&~1u,h=r->height;
            if(!w||!h||r->data.size()<size_t(w)*h*2) return fail("invalid_YUY2");
            uploaded=size_t(w)*h*4;
            rgba.resize(size_t(w)*h*4);
            auto cl=[](int x){return u8(std::clamp(x,0,255));};
            for(size_t i=0,j=0;i<size_t(w)*h*2;i+=4,j+=8) {
                const int u=int(r->data[i+1])-128,v=int(r->data[i+3])-128;
                for(int k=0;k<2;k++){
                    const int y=std::max(0,int(r->data[i+2*k])-16)*298;
                    rgba[j+4*k]=cl((y+409*v+128)>>8);
                    rgba[j+4*k+1]=cl((y-100*u-208*v+128)>>8);
                    rgba[j+4*k+2]=cl((y+516*u+128)>>8);
                    rgba[j+4*k+3]=255;
                }
            }
            const bool first=!t.id;
            if(first) glGenTextures(1,&t.id);
            glBindTexture(GL_TEXTURE_2D,t.id);
            if(first)glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
        } else {
            const auto* st=dynamic_cast<const ni::NiSourceTexture*>(static_cast<const ni::NiObject*>(r->source));
            { VD_SCOPE(TextureDecode);
              const bool xbox=r->revision && !r->data.empty() && DecodeXboxTexels(*r,dt);
              if(!xbox&&(!st||!st->pixelDataObj||!DecodePixelData(*st->pixelDataObj,dt))) return fail("decode_failed"); }
            // Only level zero is sampled. Growing a compressed mip chain in
            // vitaGL reallocates the destination of earlier GXM transfers.
            const u32 w=dt.width, h=dt.height;
            if (dt.levels.empty() || !w || !h || w>4096 || h>4096) return fail("invalid_dimensions");
            const auto& data=dt.levels.front();
            const bool bc=dt.kind!=DecodedTexture::Kind::RGBA8;
            const size_t bytes=bc ? ((w+3)/4)*((h+3)/4)*(dt.kind==DecodedTexture::Kind::BC1 ? 8u : 16u)
                                  : w*h*4u;
            if (data.size()!=bytes) return fail("size_mismatch");
            uploaded=bytes;
            if(!t.id) glGenTextures(1,&t.id);
            if(!t.id) return fail("glGenTextures_failed");
            glBindTexture(GL_TEXTURE_2D,t.id);
            if (!bc) {
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
            } else {
                const GLenum fmt=dt.kind==DecodedTexture::Kind::BC1?GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
                    dt.kind==DecodedTexture::Kind::BC2?GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
                const unsigned blockBytes=dt.kind==DecodedTexture::Kind::BC1?8:16;
                const size_t padded=size_t(std::bit_ceil((w+3)/4))*std::bit_ceil((h+3)/4)*blockBytes;
                // Allocate the GPU's compressed storage; write the explicit block
                // layout synchronously. No transient GPU transfer source or NPOT stride guess.
                glCompressedTexImage2D(GL_TEXTURE_2D,0,fmt,w,h,0,bytes,nullptr);
                void* dst=vglGetTexDataPointer(GL_TEXTURE_2D);
                if(!VitaSwizzleBC(dst,padded,data.data(),data.size(),w,h,blockBytes)) {
                    std::fprintf(stderr,"[VMEM-bound][compressed upload rejected] %ux%u bytes=%u\n",unsigned(w),unsigned(h),unsigned(bytes));
                    glDeleteTextures(1,&t.id); t.id=0; return fail("BC_upload_failed");
                }

            }
        }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        if(!t.id || !vglGetTexDataPointer(GL_TEXTURE_2D))return fail("GPU_storage_missing");
        const auto err=glGetError();if(err!=GL_NO_ERROR){vita_diag::Error("texture",r->id.c_str(),"GL_error_after_upload_or_prior_state",err);}
        ++vita_diag::uploads;vita_diag::uploadBytes+=uploaded;
        if(vita_diag::verbose)std::fprintf(stderr,"[diag][texture] id=%s format=0x%X %ux%u bytes=%u success=1\n",r->id.c_str(),r->format,r->width,r->height,unsigned(uploaded));
        t.rev=r->revision; return t.id;
    }
    Tex& Target(Resource* r) {
        auto& t=tex[r];
        if(t.fbo) return t;
        boundTex[0]=~GLuint(0);boundFbo=~GLuint(0);
        glGenTextures(1,&t.id);glBindTexture(GL_TEXTURE_2D,t.id);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,r->width,r->height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glGenFramebuffers(1,&t.fbo);glBindFramebuffer(GL_FRAMEBUFFER,t.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.id,0);
        glGenRenderbuffers(1,&t.depth);glBindRenderbuffer(GL_RENDERBUFFER,t.depth);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,r->width,r->height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,t.depth);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_RENDERBUFFER,t.depth);
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
            std::fprintf(stderr,"Incomplete Vita FBO %s\n",r->id.c_str());
        return t;
    }
    Resource* Bind(Resource* r) {
        if(!r) return nullptr;
        if(r->parent) r=r->parent;
        const GLuint fbo=r==screen?0:Target(r).fbo;
        if(boundFbo!=fbo){glBindFramebuffer(GL_FRAMEBUFFER,fbo);boundFbo=fbo;viewportValid=false;depthValid=false;++fboMisses;}else ++fboHits;
        return r;
    }
    void Sweep() {
        boundFbo=~GLuint(0);
        for(auto& slot:packCache)if(slot.src&&!slot.src->refs){DropVbo(slot);slot.src=nullptr;slot.original.clear();}
        for(auto i=tex.begin();i!=tex.end();) {
            if(i->first->refs){++i;continue;}
            auto& t=i->second;
            if(t.fbo)glDeleteFramebuffers(1,&t.fbo);
            if(t.depth)glDeleteRenderbuffers(1,&t.depth);
            if(t.id)glDeleteTextures(1,&t.id);
            i=tex.erase(i);
        }
    }
};
D3D11Device::D3D11Device():impl_(std::make_unique<Impl>()){}
D3D11Device::~D3D11Device()=default;
bool D3D11Device::Init(HWND__*,u32 w,u32 h,std::string& error) {
    impl_->width=w;impl_->height=h;
    impl_->screen=backBuffer();
    // Default vglInit requests 4x MSAA. Avoid that fill/VRAM overhead on the boot build.
    // The return value indicates resolution fallback, NOT success.
    // The immediate-mode pool is reserved inside the per-frame vertex pool.
    // Only the four-vertex movie quad uses glBegin. Leave room for world meshes.
    constexpr int MiB = 1024 * 1024;
    vglSetCircularPoolSize(36*MiB);
    // Leave the physically contiguous pool to SceAvPlayer's decoded surfaces.
    const GLboolean fallback=vglInitWithCustomThreshold(64*1024,w,h,32*MiB,4*MiB,32*MiB,0x7FFFFFFF,SCE_GXM_MULTISAMPLE_NONE);
    if(fallback) { error="vitaGL display resolution fallback"; return false; }
    if(!vglMemTotal(VGL_MEM_VRAM) && !vglMemTotal(VGL_MEM_RAM)) {
        error="vitaGL returned no usable memory pools"; return false;
    }
    std::fprintf(stderr,"[VMEM-bound][pool sample; bottleneck unknown] vitaGL VRAM total=%u free=%u KiB; RAM total=%u free=%u KiB\n",
        unsigned(vglMemTotal(VGL_MEM_VRAM)/1024),unsigned(vglMemFree(VGL_MEM_VRAM)/1024),unsigned(vglMemTotal(VGL_MEM_RAM)/1024),unsigned(vglMemFree(VGL_MEM_RAM)/1024));
    // The main loop paces 30 FPS; allow the display callback to synchronize each buffer.
    SceIoStat flag{};
    const bool vsync=sceIoGetstat("ux0:data/futurama/vsync",&flag)>=0;
    vglWaitVblankStart(vsync?GL_TRUE:GL_FALSE);
    impl_->fullPerf=sceIoGetstat("ux0:data/futurama/serial_pack",&flag)<0;
    impl_->cacheEnabled=sceIoGetstat("ux0:data/futurama/no_mesh_cache",&flag)<0;
    impl_->matrixCache=sceIoGetstat("ux0:data/futurama/legacy_gl_state",&flag)<0 && sceIoGetstat("ux0:data/futurama/legacy_matrices",&flag)<0;
    impl_->batchAllowed=sceIoGetstat("ux0:data/futurama/legacy_gl_state",&flag)<0;
    impl_->stateCache=sceIoGetstat("ux0:data/futurama/experimental_gl_state",&flag)>=0 && sceIoGetstat("ux0:data/futurama/legacy_gl_state",&flag)<0;
    impl_->useVbo=sceIoGetstat("ux0:data/futurama/experimental_vbo",&flag)>=0 && sceIoGetstat("ux0:data/futurama/no_vbo",&flag)<0;
    impl_->useIndexCache=sceIoGetstat("ux0:data/futurama/experimental_index_cache",&flag)>=0 && sceIoGetstat("ux0:data/futurama/no_index_cache",&flag)<0;
    if(vita_bench::config.enabled)ApplyBenchmarkProfile();
    std::fprintf(stderr,"[perf][compat] state_cache=%d retained_vbo=%d index_cache=%d\n",int(impl_->stateCache),int(impl_->useVbo),int(impl_->useIndexCache));
    std::fprintf(stderr,"[perf][matrix_cache] conservative=%d client_cache=%d\n",int(impl_->matrixCache),int(impl_->stateCache));
    for(unsigned i=0;i<256;++i)impl_->colorLut[i]=float(i)/255.f;
    const bool parallel=impl_->fullPerf&&impl_->packWorker.Start(vita_cpu::packMask);
    std::fprintf(stderr,"[perf] vsync=%d parallel_pack=%d worker_mask=0x%X threshold_vertices=512\n",int(vsync),int(parallel),vita_cpu::packMask);
    std::fprintf(stderr,"[boot] direct display=%ux%u logical=%ux%u MSAA=off\n",
        w,h,backBuffer()->width,backBuffer()->height);
    impl_->ready=true;return true;
}
void D3D11Device::ApplyBenchmarkProfile(){
    auto& d=*impl_;
    // Drain GPU work before deleting retained buffers and invalidating bindings.
    glFinish();d.ResetClient();d.InvalidateState();
    for(auto& slot:d.packCache){d.DropVbo(slot);slot.src=nullptr;slot.original.clear();}
    for(auto& slot:d.indexCache){slot.address=nullptr;slot.source.clear();slot.rebased.clear();}
    const auto v=vita_bench::config.variant;
    d.useVbo=v==vita_bench::Variant::Vbo;d.useIndexCache=v==vita_bench::Variant::Index;d.stateCache=v==vita_bench::Variant::State;
    d.matrixCache=true;d.batchAllowed=true;d.fullPerf=true;d.cacheEnabled=true;
    vglWaitVblankStart(GL_FALSE);
    std::fprintf(stderr,"[CPU-bound][GPU-bound][benchmark profile; bottleneck unknown] retained_vbo=%d index_cache=%d state_cache=%d pack_threshold=%u\n",
        int(d.useVbo),int(d.useIndexCache),int(d.stateCache),v==vita_bench::Variant::Pack256?256u:512u);
}
D3D11Device::CpuRenderCounters D3D11Device::GetCpuRenderCounters() const {
    return {impl_->stateHits,impl_->stateWrites,impl_->matrixHits,impl_->matrixWrites,impl_->cacheHits,impl_->cacheMisses};
}
void D3D11Device::LogResources() const {
    std::fprintf(stderr,"[diag][combiner_cache] cumulative_hits=%u cumulative_misses=%u\n",impl_->combinerHits,impl_->combinerMisses);
    std::fprintf(stderr,"[diag][raster_cache] hits=%u misses=%u fbo_hits=%u fbo_misses=%u\n",impl_->rasterHits,impl_->rasterMisses,impl_->fboHits,impl_->fboMisses);
    std::fprintf(stderr,"[perf][renderer] light_hits=%u light_misses=%u material_hits=%u material_misses=%u pack_parallel=%u pack_serial=%u pack_main_us=%llu pack_wait_us=%llu\n",
        impl_->lightHits,impl_->lightMisses,impl_->materialHits,impl_->materialMisses,impl_->packWorker.stats[0].jobs,impl_->packWorker.stats[0].serial,impl_->packWorker.stats[0].mainUs,impl_->packWorker.stats[0].waitUs);
    impl_->packWorker.Log();
    std::fprintf(stderr,"[perf][gl_state] enabled=%d hits=%u writes=%u matrix_hits=%u matrix_writes=%u\n",int(impl_->stateCache),impl_->stateHits,impl_->stateWrites,impl_->matrixHits,impl_->matrixWrites);
    std::fprintf(stderr,"[perf][retained] index_hits=%u index_misses=%u vbo_hits=%u uploads=%u bytes=%u\n",impl_->indexHits,impl_->indexMisses,impl_->vboHits,impl_->vboUploads,impl_->vboBytes);
    size_t cacheBytes=0;
    for(const auto& e:impl_->packCache)cacheBytes+=e.original.capacity()+e.p.positions3.capacity()*12+e.p.normals.capacity()*12+e.p.colors.capacity()*16+e.p.uv.capacity()*8+e.p.uv1.capacity()*8;
    std::fprintf(stderr,"[perf][mesh_cache] hits=%u misses=%u c_kernel=%u bytes=%u\n",impl_->cacheHits,impl_->cacheMisses,impl_->cKernelCalls,unsigned(cacheBytes));
    uint64_t live[6]{}, dead[6]{};
    unsigned count[6]{};
    for(const auto& ptr:resources_){
        const auto& r=*ptr;const auto k=unsigned(r.kind);if(k>=6)continue;
        ++count[k];(r.refs?live[k]:dead[k])+=r.data.capacity();
    }
    constexpr const char* names[]={"vertex","index","texture","surface","palette","cube"};
    for(unsigned k=0;k<6;++k)std::fprintf(stderr,"[diag][resource_ram] type=%s handles=%u live_capacity=%llu dead_capacity=%llu\n",names[k],count[k],(unsigned long long)live[k],(unsigned long long)dead[k]);
    std::fprintf(stderr,"[diag][gpu_objects] texture_cache=%u staging_capacity=%u\n",unsigned(impl_->tex.size()),unsigned(impl_->scratch.positions.capacity()*sizeof(impl_->scratch.positions[0])+impl_->scratch.positions3.capacity()*sizeof(impl_->scratch.positions3[0])+impl_->scratch.colors.capacity()*sizeof(impl_->scratch.colors[0])+impl_->scratch.normals.capacity()*sizeof(impl_->scratch.normals[0])+impl_->scratch.uv.capacity()*sizeof(impl_->scratch.uv[0])+impl_->scratch.uv1.capacity()*sizeof(impl_->scratch.uv1[0])+impl_->indices.capacity()*sizeof(u16)+impl_->rgba.capacity()));
}
void D3D11Device::Resize(u32 w,u32 h){impl_->width=w;impl_->height=h;impl_->InvalidateState();}
void D3D11Device::SetFilter(Filter f){impl_->filter=f;}
void D3D11Device::SetRenderScale(double f){impl_->scale=f>0?f:1;}
double D3D11Device::RenderScale()const{return impl_->scale;}
void D3D11Device::SetRenderTarget(Resource* color,Resource* depth){
    // Character silhouettes are 128x128 rendered textures. Finish that
    // offscreen scene once before the game uses its texture as a projector.
    // No per-draw waits and no forced wait on ordinary screen rendering.
    auto* prior=renderTarget&&renderTarget->parent?renderTarget->parent:renderTarget;
    auto* next=color&&color->parent?color->parent:color;
    if(impl_->ready&&prior&&prior!=next&&prior->rendered&&prior->width==128&&prior->height==128){
        static const bool asyncShadow=vita_bench::HasFile("ux0:data/futurama/shadow_async");
        if(!asyncShadow){VD_SCOPE(GpuDrainWait);glFinish();}
        // Capture two real caster masks, once after startup and once later.
        // Never read back every frame. BMP can be viewed on PC without tools.
        static unsigned captures=0,lastCapture=0;
        if(impl_->shadowMaskDraws&&captures<2&&vita_diag::frame>=120&&(!captures||vita_diag::frame-lastCapture>=180)){
            auto it=impl_->tex.find(prior);
            if(it!=impl_->tex.end()&&it->second.fbo){
                static std::array<u8,128*128*4> pixels{};
                glBindFramebuffer(GL_READ_FRAMEBUFFER,it->second.fbo);
                const GLenum priorError=glGetError();
                glReadPixels(0,0,128,128,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                const GLenum error=glGetError();
                unsigned dark=0,borderDark=0,gray=0;
                for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){
                    const auto* p=&pixels[(y*128+x)*4];
                    const bool d=p[0]<245||p[1]<245||p[2]<245;
                    dark+=d;gray+=p[0]==p[1]&&p[1]==p[2];
                    if(x==0||x==127||y==0||y==127)borderDark+=d;
                }
                char name[96];std::snprintf(name,sizeof name,"ux0:data/futurama/shadow_mask_0039_%u.bmp",captures);
                bool saved=false;
                if(error==GL_NO_ERROR){
                    if(FILE* out=std::fopen(name,"wb")){
                        // 128x128, 24-bit, bottom-up; rows already 4-byte aligned.
                        const u8 header[54]={0x42,0x4d,0x36,0xc0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,128,0,0,0,128,0,0,0,1,0,24,0,0,0,0,0,0,0xc0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
                        saved=std::fwrite(header,1,sizeof header,out)==sizeof header;
                        std::array<u8,128*3> row{};
                        for(unsigned y=0;y<128;++y){
                            for(unsigned x=0;x<128;++x){auto* p=&pixels[(y*128+x)*4];row[x*3]=p[2];row[x*3+1]=p[1];row[x*3+2]=p[0];}
                            saved=std::fwrite(row.data(),1,row.size(),out)==row.size()&&saved;
                        }
                        saved=std::fclose(out)==0&&saved;
                    }
                }
                std::fprintf(stderr,"[shadow][mask capture] frame=%u draws=%u dark=%u/16384 border_dark=%u gray=%u prior_gl=0x%X read_gl=0x%X saved=%d path=%s\n",vita_diag::frame,impl_->shadowMaskDraws,dark,borderDark,gray,unsigned(priorError),unsigned(error),int(saved),name);
                ++captures;lastCapture=vita_diag::frame;
            }
        }
        impl_->shadowMaskDraws=0;
        impl_->ResetClient();impl_->InvalidateState();
        static unsigned reports=0;
        if(reports++<12)std::fprintf(stderr,"[shadow][target] completed 128x128 sync=%d\n",int(!asyncShadow));
    }
    XD3DDevice::SetRenderTarget(color,depth);
}
void D3D11Device::Clear(u32 count,const D3DRECT* rects,u32 flags,u32 color,f32 z,u32 stencil){
    if(!impl_->ready)return;
    impl_->CheckExternal();if(impl_->batch)impl_->ResetClient();impl_->InvalidateRaster();
    auto* r=impl_->Bind(renderTarget);if(!r)return;
    float c[4];Color(color,c);glClearColor(c[0],c[1],c[2],c[3]);
    glClearDepthf(z);glClearStencil(stencil);glDepthMask(GL_TRUE);glStencilMask(255);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    const GLbitfield mask=(flags&0xf0?GL_COLOR_BUFFER_BIT:0)|(flags&1?GL_DEPTH_BUFFER_BIT:0)|(flags&2?GL_STENCIL_BUFFER_BIT:0);
    const D3DRECT vp={s32(viewport.X),s32(viewport.Y),s32(viewport.X+viewport.Width),s32(viewport.Y+viewport.Height)};
    if(!mask) return;
    glDisable(GL_SCISSOR_TEST);
    const bool partial=rects && count;
    for(u32 i=0;i<(partial?count:1);++i){
        const auto q=impl_->Rect(r,partial?rects[i]:vp);
        if(q.x2<=q.x1 || q.y2<=q.y1) continue;
        const bool full=q.x1==0 && q.y1==0 && q.x2==s32(r==impl_->screen ? impl_->width : r->width)
                        && q.y2==impl_->Height(r);
        if(!full){
            glEnable(GL_SCISSOR_TEST);
            glScissor(q.x1,impl_->Height(r)-q.y2,q.x2-q.x1,q.y2-q.y1);
        }
        glClear(mask);
        if(!full) glDisable(GL_SCISSOR_TEST);
    }
}
void D3D11Device::Swap(u32){
    if(!impl_->ready)return;
    // The back buffer is vitaGL's display surface. No screen-sized FBO or blit.
    impl_->ResetClient();
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    // Diagnostic only: force completion of queued GXM work before presentation.
    // Includes scene termination/driver overhead and only the unfinished tail,
    // not GPU execution time. Never use this profile for the normal game.
    if(vita_bench::config.enabled&&vita_bench::config.variant==vita_bench::Variant::GpuDrain){
        VD_SCOPE(GpuDrainWait);glFinish();
    }
    { VD_SCOPE(SwapWait);vglSwapBuffers(GL_FALSE); }
    impl_->InvalidateState();
    impl_->Sweep();
}
void D3D11Device::DrawVertices(u32 p,u32 start,u32 n){Draw(p,nullptr,n,start);}
void D3D11Device::DrawIndexedVertices(u32 p,u32 n,const u16* data){if(data)Draw(p,data,n,0);}
void D3D11Device::Draw(u32 primitive,const u16* list,u32 count,u32 start){
    VD_SCOPE(Draw);
    auto reject=[&](const char* reason){++vita_diag::skipped;vita_diag::Error("draw",streamSource?streamSource->id.c_str():"-",reason);};
    if(!impl_->ready||!streamSource||!streamStride||!count||count>1000000){reject("invalid_stream_or_count");return;}
    auto& d=*impl_;d.CheckExternal();const u32 fvf=vertexShader;const bool rhw=(fvf&14)==4,hasN=fvf&16,hasD=fvf&64,hasS=fvf&128;
    const u32 tc=std::min((fvf>>8)&15,4u);
    u32 dims[4]={};u32 bytes=(rhw?16:12)+(fvf&32?4:0)+(hasN?12:0)+(hasD?4:0)+(hasS?4:0);
    for(u32 t=0;t<tc;++t){const u32 a=(fvf>>(16+2*t))&3;dims[t]=a==0?2:a==1?3:a==2?4:1;bytes+=4*dims[t];}
    if(bytes>streamStride){reject("FVF_stride_mismatch");return;}
    u64 lo=start,hi=u64(start)+count-1;
    Impl::IndexSlot* ix=nullptr;bool indexHit=false;
    if(list){
        u16 mn=0,mx=0;
        if(d.useIndexCache&&count<=4096){
            ix=&d.indexCache[((reinterpret_cast<uintptr_t>(list)>>1)^count)&127u];
            indexHit=ix->address==list&&ix->source.size()==count&&std::memcmp(ix->source.data(),list,size_t(count)*2)==0;
        }
        if(indexHit){mn=ix->lo;mx=ix->hi;++d.indexHits;}
        else {
            fut_index_bounds(list,count,&mn,&mx);++d.indexMisses;
            if(ix){ix->address=list;ix->lo=mn;ix->hi=mx;ix->source.assign(list,list+count);ix->rebased.clear();
                if(mn){ix->rebased.resize(count);fut_rebase_indices(ix->rebased.data(),list,count,mn);}}
        }
        lo=u64(mn)+baseVertex;hi=u64(mx)+baseVertex;
    }
    if(hi>=streamSource->data.size()/streamStride||hi-lo>=65536){reject("vertex_index_out_of_range");return;}
    const u32 n=u32(hi-lo+1);
    if (!viewport.Width || !viewport.Height) return;
    const bool shadowMask=vita_shadow::silhouette&&!rhw;
    const bool lighting=!shadowMask&&!rhw && renderState[RS_LIGHTING] && materialSet;
    const bool lit=lighting && hasN && !activeLights.empty();
    const bool cv=hasD && renderState[RS_COLORVERTEX];
    const bool vertexEmission=cv && renderState[RS_EMISSIVEMATERIALSOURCE]==1;
    const bool vertexAmbient=cv && renderState[RS_AMBIENTMATERIALSOURCE]==1;
    const bool vertexDiffuse=cv && renderState[RS_DIFFUSEMATERIALSOURCE]==1;
    float ambient[4]; Color(renderState[RS_AMBIENT],ambient);
    // D3D8's half-pixel and 1/32 edge bias, in logical coordinates.
    const auto* surface=renderTarget && renderTarget->parent ? renderTarget->parent : renderTarget;
    const float dx=screenSpaceOffset[0]+0.53125f*(surface==d.screen ? float(surface->width)/d.width : 1.f);
    const float dy=screenSpaceOffset[1]+0.53125f*(surface==d.screen ? float(surface->height)/d.height : 1.f);
    const auto* ts1=textureState[1];
    const u32 op1=ts1[TSS_COLOROP], set1=ts1[TSS_TEXCOORDINDEX];
    // Use a second fixed-function sampler for mesh UVs. Generated projectors
    // must not use an unrelated base UV set as a substitute.
    const bool project0=!rhw && textures[0] && textureState[0][TSS_COLOROP]!=1 && (textureState[0][TSS_TEXCOORDINDEX]>>16)==2 &&
        textureState[0][TSS_TEXTURETRANSFORMFLAGS]==2;
    const bool uv0=tc||project0;
    const bool project1=!rhw && (set1>>16)==2 && ts1[TSS_TEXTURETRANSFORMFLAGS]==2;
    const bool second=uv0 && textures[0] && textures[1] &&
        (project1 || (set1<tc && !ts1[TSS_TEXTURETRANSFORMFLAGS])) && textureState[0][TSS_COLOROP]!=1 &&
        (op1>=2 && op1<=24);
    const u32 stage=tc ? std::min(textureState[0][TSS_TEXCOORDINDEX]&0xffff,tc-1) : 0;
    const bool video=tc && !project0 && textures[0] && textures[0]->format==0x24;
    const float uScale=video ? 1.f/std::max(1u,textures[0]->width) : 1.f;
    const float vScale=video ? 1.f/std::max(1u,textures[0]->height) : 1.f;
    u32 uvOffset1=0;
    if(second&&!project1) for(u32 t=0;t<set1;++t) uvOffset1+=dims[t]*4;
    const u32 generated=textureState[0][TSS_TEXCOORDINDEX]>>16;
    const bool normalMap=tc&&!rhw&&generated==1&&hasN&&textureState[0][TSS_TEXTURETRANSFORMFLAGS]==2;
    const bool projected=project0||normalMap||(second&&project1);
    u32 uvOffset=0;
    for(u32 t=0;t<stage;++t) uvOffset+=dims[t]*4;
    const bool simple=!rhw&&!projected&&!video;
    const bool baked=lighting&&!lit;
    const unsigned flags=vertexEmission | (vertexAmbient<<1) | (vertexDiffuse<<2);
    const u32 normalOffset=12+(fvf&32?4:0);
    const u32 colorOffset=normalOffset+(hasN?12:0);
    const u32 texOffset=colorOffset+(hasD?4:0)+(hasS?4:0);
    const u8* source=streamSource->data.data()+size_t(lo)*streamStride;
    std::array<u32,16> cacheKey={u32(lo),n,streamStride,fvf,u32(lit),stage,second?set1+1:0};
    const bool fourWay=vita_bench::config.enabled&&vita_bench::config.variant==vita_bench::Variant::Cache4Way;
    const bool useCache=!shadowMask&&d.cacheEnabled&&simple&&n<=768&&streamStride<=64&&n>=(fourWay?8u:24u)&&!renderState[RS_STENCILENABLE];
    if(!useCache)++vita_diag::meshReasons[!d.cacheEnabled?7:!simple?4:renderState[RS_STENCILENABLE]?8:n<(fourWay?8u:24u)?5:6];
    if(pixelShader)++vita_diag::nonzeroPixelShader;
    // Separate small, medium and large meshes so small draws cannot evict large ones.
    // Exact byte comparison remains mandatory (dynamic meshes share addresses).
    Impl::PackSlot* slot=nullptr;bool cached=false;
    const size_t sourceBytes=size_t(n)*streamStride;
    if(useCache){
        if(baked){
            cacheKey[7]=8|flags;
            cacheKey[8]=renderState[RS_AMBIENT];
            std::memcpy(cacheKey.data()+9,material.emissive,12);
            std::memcpy(cacheKey.data()+12,material.ambient,12);
            std::memcpy(cacheKey.data()+15,&material.diffuse[3],4);
        }
        u32 hash=(reinterpret_cast<uintptr_t>(streamSource)>>4)^u32(lo*2654435761u)^u32(n*2246822519u)^fvf^(stage<<5)^(second?0x40u:0);
        hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;
        const unsigned ways=fourWay?4:2;
        const unsigned base=n<=64?0:n<=256?256:320;
        const unsigned size=n<=64?256:n<=256?64:32;
        const unsigned first=base+(hash&(size/ways-1))*ways;
        Impl::PackSlot* matching=nullptr;Impl::PackSlot* empty=nullptr;Impl::PackSlot* oldest=&d.packCache[first];
        for(unsigned i=0;i<ways;++i){
            auto* candidate=&d.packCache[first+i];
            if(candidate->src==streamSource&&candidate->key==cacheKey){
                matching=candidate;
                if(candidate->original.size()==sourceBytes&&std::memcmp(candidate->original.data(),source,sourceBytes)==0){slot=candidate;cached=true;break;}
            }
            if(!candidate->src&&!empty)empty=candidate;
            if(u32(d.cacheClock-candidate->lastUse)>u32(d.cacheClock-oldest->lastUse))oldest=candidate;
        }
        if(!slot){slot=matching?matching:empty?empty:oldest;++vita_diag::meshReasons[matching?3:empty?1:2];}
        else ++vita_diag::meshReasons[0];
        slot->lastUse=++d.cacheClock;
    }
    auto& arrays=slot?slot->p:d.scratch;
    if(cached)++d.cacheHits;
    else {
    if(slot){++d.cacheMisses;d.DropVbo(*slot);}
    // Hoist immutable screen-space scales and render flags outside vertex loops.
    const float viewportW=float(std::max(1u,viewport.Width)), viewportH=float(std::max(1u,viewport.Height));
    const bool normalizeProjected=renderState[RS_NORMALIZENORMALS]!=0;
    if(rhw)arrays.positions.resize(n);else arrays.positions3.resize(n);
    arrays.colors.resize(n);
    if(lit)arrays.normals.resize(n);
    if(uv0)arrays.uv.resize(n);
    if(second)arrays.uv1.resize(n);
    { VD_SCOPE(Pack);
    const bool bulk=!rhw&&!normalMap&&!video;
    auto pack=[&](unsigned begin,unsigned end){
    if(bulk){
        fut_pack_xyz(source,streamStride,begin,end,lit?int(normalOffset):-1,hasD?int(colorOffset):-1,
            tc&&!project0?int(texOffset+uvOffset):-1,4*std::min(2u,dims[stage]),
            second&&!project1?int(texOffset+uvOffset1):-1,second&&!project1?4*std::min(2u,dims[set1]):0,
            reinterpret_cast<float*>(arrays.positions3.data()),reinterpret_cast<float*>(arrays.normals.data()),reinterpret_cast<float*>(arrays.colors.data()),
            reinterpret_cast<float*>(arrays.uv.data()),reinterpret_cast<float*>(arrays.uv1.data()),d.colorLut.data());
        if(baked)fut_ambient(reinterpret_cast<float*>(arrays.colors.data()),begin,end,
            material.emissive,material.ambient,ambient,material.diffuse[3],flags);
        // D3D samples the top row at V=0, vitaGL FBOs store the bottom row first.
        auto project=[&](unsigned unit,auto& dst){
            fut_project_uv(reinterpret_cast<const float*>(arrays.positions3.data()),
                reinterpret_cast<float*>(dst.data()),begin,end,transforms[TS_WORLD].m,
                transforms[TS_VIEW].m,transforms[TS_TEXTURE0+unit].m,textures[unit]&&textures[unit]->rendered);
        };
        if(project0)project(0,arrays.uv);
        if(second&&project1)project(1,arrays.uv1);
        return;
    }
    for(u32 i=begin;i<end;++i){
        auto* pos=rhw?arrays.positions[i].data():arrays.positions3[i].data();
        auto* color=arrays.colors[i].data();
        const u8* p=streamSource->data.data()+size_t(lo+i)*streamStride;
        std::memcpy(pos,p,rhw?16:12);p+=rhw?16:12;
        if(fvf&32)p+=4;
        const u8* normal=p;
        if(hasN){if(lit) std::memcpy(arrays.normals[i].data(),p,12);p+=12;}
        if(hasD){u32 a;std::memcpy(&a,p,4);Color(a,color);p+=4;}
        else std::fill(color,color+4,1.0f);
        // Without directional/point lights the Xbox still adds emission and
        // global ambient. Avoid a normal-dependent lighting shader for this case.
        if (lighting && !lit) {
            for (int c=0;c<3;++c) {
                const float e=vertexEmission ? color[c] : material.emissive[c];
                const float a=vertexAmbient ? color[c] : material.ambient[c];
                color[c]=std::clamp(e+ambient[c]*a,0.f,1.f);
            }
            if (!vertexDiffuse) color[3]=material.diffuse[3];
        }
        if(hasS)p+=4;
        if(tc){
            auto* uv=arrays.uv[i].data();
            if(dims[stage]==1) uv[1]=0;
            std::memcpy(uv,p+uvOffset,4*std::min(2u,dims[stage]));
            if(normalMap) {
                float v[4]={pos[0],pos[1],pos[2],1};
                std::memcpy(v,normal,12);v[3]=0;
                for(u32 transform : {TS_WORLD,TS_VIEW}) {
                    const auto& m=transforms[transform].m;
                    const float x=v[0],y=v[1],z=v[2];
                    for(int c=0;c<3;++c) v[c]=x*m[0][c]+y*m[1][c]+z*m[2][c]+v[3]*m[3][c];
                }
                if(normalizeProjected) {
                    const float len=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
                    if(len>0) for(int c=0;c<3;++c)v[c]/=len;
                }
                const auto& m=transforms[TS_TEXTURE0].m;
                for(int c=0;c<2;++c) uv[c]=v[0]*m[0][c]+v[1]*m[1][c]+v[2]*m[2][c]+m[3][c];
            }
            if(second&&project1){
                fut_project_uv(pos,arrays.uv1[i].data(),0,1,transforms[TS_WORLD].m,
                    transforms[TS_VIEW].m,transforms[TS_TEXTURE1].m,textures[1]->rendered);
            }else if(second) {
                auto& secondUV=arrays.uv1[i];
                secondUV[1]=0;
                std::memcpy(secondUV.data(),p+uvOffset1,4*std::min(2u,dims[set1]));
            }
            if(video){uv[0]*=uScale;uv[1]*=vScale;}
        }
        if(rhw){
            const float w=pos[3]!=0?1/pos[3]:1;
            pos[0]=(2*(pos[0]+dx-viewport.X)/viewportW-1)*w;
            pos[1]=(1-2*(pos[1]+dy-viewport.Y)/viewportH)*w;
            pos[2]=(2*pos[2]-1)*w;pos[3]=w;
        }
    }
    };
    if(bulk)++d.cKernelCalls;
    const unsigned threshold=vita_bench::config.enabled?(vita_bench::config.variant==vita_bench::Variant::Pack256?256u:512u):(simple?768u:384u);
    d.packWorker.Execute(n,pack,vita_cpu::WorkKind::Draw,threshold,simple?192:96);
    }
    if(slot){slot->original.assign(source,source+sourceBytes);slot->src=streamSource;slot->key=cacheKey;}
    }
    if(shadowMask)for(auto& c:arrays.colors)c={0.8f,0.8f,0.8f,0.75f};
    GLenum mode=GL_TRIANGLES;
    switch(primitive){case PT_POINTLIST:mode=GL_POINTS;break;case PT_LINELIST:mode=GL_LINES;break;
        case PT_LINESTRIP:mode=GL_LINE_STRIP;break;case PT_LINELOOP:mode=GL_LINE_LOOP;break;
        case PT_TRIANGLELIST:break;case PT_TRIANGLESTRIP:mode=GL_TRIANGLE_STRIP;break;
        case PT_TRIANGLEFAN:case PT_POLYGON:mode=GL_TRIANGLE_FAN;break;case PT_QUADLIST:break;default:return;}
    d.indices.clear();
    auto at=[&](u32 i){return u16((list?u64(list[i])+baseVertex:u64(start)+i)-lo);};
    if(primitive==PT_QUADLIST && count<4) return;
    if(primitive==PT_QUADLIST){for(u32 i=0;i+3<count;i+=4)d.indices.insert(d.indices.end(),{at(i),at(i+1),at(i+2),at(i),at(i+2),at(i+3)});}
    else if(list && lo!=baseVertex && !ix){
        d.indices.resize(count);
        const u16 shift=u16(lo-baseVertex);
        fut_rebase_indices(d.indices.data(),list,count,shift);
    }
    const u16* retainedIndices=ix&&!ix->rebased.empty()?ix->rebased.data():list;
    // Reuse enable flags only across ordinary single-texture screen draws.
    // Pointers and texture bindings are always refreshed in the default path.
    const bool batch=d.batchAllowed&&!d.stateCache&&simple&&!second&&surface==d.screen&&
        !renderState[RS_STENCILENABLE]&&(!textures[0]||!textures[0]->rendered);
    if(d.batch&&!batch)d.ResetClient();
    d.batch=batch;
    // Create texture objects before binding the destination (FBO creation changes current target).
    glActiveTexture(GL_TEXTURE0);
    glClientActiveTexture(GL_TEXTURE0);
    // Sampling the active render target is undefined. Never let a stale
    // projected stage read the silhouette that is currently being written.
    auto sampleTexture=[&](Resource* texture)->GLuint{
        if(texture&&texture==surface){
            static unsigned reports=0;
            if(reports++<16)std::fprintf(stderr,"[shadow][feedback blocked] target=%s\n",texture->id.c_str());
            return 0;
        }
        return d.GetTexture(texture);
    };
    GLuint tex=!shadowMask&&uv0 && textureState[0][TSS_COLOROP]!=1 ? sampleTexture(textures[0]) : 0;
    GLuint tex1=tex && second ? sampleTexture(textures[1]) : 0;
    // Texture creation binds unit 0; restore actual binding before applying
    // cached state. A target allocation can also disturb framebuffer state.
    if(second){d.boundTex[0]=~GLuint(0);}
    auto* target=d.Bind(renderTarget);if(!target)return;
    const auto vp=d.Rect(target,{s32(viewport.X),s32(viewport.Y),s32(viewport.X+viewport.Width),
                                  s32(viewport.Y+viewport.Height)});
    const std::array<s32,4> vk={vp.x1,d.Height(target)-vp.y2,vp.x2-vp.x1,vp.y2-vp.y1};
    const std::array<u32,2> dk={std::bit_cast<u32>(viewport.MinZ),std::bit_cast<u32>(viewport.MaxZ)};
    // Keep stencil/projector and offscreen draws on the fully refreshed path.
    const bool constantCache=d.matrixCache && !projected && !rhw && target==d.screen && !renderState[RS_STENCILENABLE];
    if(!constantCache||!d.viewportValid||d.viewportKey!=vk){glViewport(vk[0],vk[1],vk[2],vk[3]);d.viewportKey=vk;d.viewportValid=true;++d.stateWrites;++vita_diag::stateWriteKinds[3];}else ++d.stateHits;
    if(!constantCache||!d.depthValid||d.depthKey!=dk){glDepthRangef(viewport.MinZ,viewport.MaxZ);d.depthKey=dk;d.depthValid=true;++d.stateWrites;++vita_diag::stateWriteKinds[3];}else ++d.stateHits;
    auto* rs=renderState;
    const std::array<u32,25> raster={rs[RS_ZENABLE],rs[RS_ZWRITEENABLE],rs[RS_ZFUNC],u32(rhw),
        rs[RS_SOLIDOFFSETENABLE],rs[RS_POLYGONOFFSETZSLOPESCALE],rs[RS_POLYGONOFFSETZOFFSET],
        rs[RS_ALPHABLENDENABLE],rs[RS_SRCBLEND],rs[RS_DESTBLEND],rs[RS_ALPHATESTENABLE],rs[RS_ALPHAFUNC],rs[RS_ALPHAREF],
        rs[RS_CULLMODE],rs[RS_FRONTFACE],rs[RS_STENCILENABLE],rs[RS_STENCILFUNC],rs[RS_STENCILREF],rs[RS_STENCILMASK],
        rs[RS_STENCILWRITEMASK],rs[RS_STENCILFAIL],rs[RS_STENCILZFAIL],rs[RS_STENCILPASS],rs[RS_BLENDOP],rs[RS_COLORWRITEENABLE]};
    if(!d.rasterValid||d.rasterKey!=raster||rs[RS_STENCILENABLE]){
    d.rasterKey=raster;d.rasterValid=true;++d.rasterMisses;
    Enable(GL_DEPTH_TEST,rs[RS_ZENABLE]);glDepthMask(rs[RS_ZWRITEENABLE]?GL_TRUE:GL_FALSE);glDepthFunc(Compare(rs[RS_ZFUNC]));
    const bool bias=!rhw && rs[RS_SOLIDOFFSETENABLE];
    Enable(GL_POLYGON_OFFSET_FILL,bias);
    if (bias) glPolygonOffset(AsFloat(rs[RS_POLYGONOFFSETZSLOPESCALE]), AsFloat(rs[RS_POLYGONOFFSETZOFFSET]));
    Enable(GL_BLEND,rs[RS_ALPHABLENDENABLE]);glBlendFunc(Blend(rs[RS_SRCBLEND]),Blend(rs[RS_DESTBLEND]));
    Enable(GL_ALPHA_TEST,rs[RS_ALPHATESTENABLE]);glAlphaFunc(Compare(rs[RS_ALPHAFUNC]),float(rs[RS_ALPHAREF]&255)/255);
    Enable(GL_CULL_FACE,rs[RS_CULLMODE]==0x900||rs[RS_CULLMODE]==0x901);
    glFrontFace(((rs[RS_CULLMODE]==0x900)!=(rs[RS_FRONTFACE]==0x901))?GL_CCW:GL_CW);glCullFace(GL_BACK);
    Enable(GL_STENCIL_TEST,rs[RS_STENCILENABLE]);glStencilFunc(Compare(rs[RS_STENCILFUNC]),rs[RS_STENCILREF],rs[RS_STENCILMASK]);
    glStencilMask(rs[RS_STENCILWRITEMASK]);
    glStencilOp(Stencil(rs[RS_STENCILFAIL]),Stencil(rs[RS_STENCILZFAIL]),Stencil(rs[RS_STENCILPASS]));
    glBlendEquation(BlendEquation(rs[RS_BLENDOP]));
    const u32 cw=rs[RS_COLORWRITEENABLE];
    glColorMask((cw&0x10000)!=0,(cw&0x100)!=0,(cw&1)!=0,(cw&0x1000000)!=0);
    }else ++d.rasterHits;
    const std::array<u32,5> pk={u32(rhw),std::bit_cast<u32>(dx),std::bit_cast<u32>(dy),viewport.Width,viewport.Height};
    if(!constantCache||!d.projectionValid||d.projectionKey!=pk||(!rhw&&std::memcmp(&d.oldProjection,&transforms[TS_PROJECTION],sizeof(D3DMATRIX)))){
    d.projectionValid=true;d.projectionKey=pk;d.oldProjection=transforms[TS_PROJECTION];++d.matrixWrites;
    glMatrixMode(GL_PROJECTION);glLoadIdentity();
    if(!rhw){D3DMATRIX z{};z.m[0][0]=z.m[1][1]=z.m[3][3]=1;z.m[2][2]=2;z.m[3][2]=-1;
        z.m[3][0]=2*dx/viewport.Width;
        z.m[3][1]=-2*dy/viewport.Height;
        glLoadMatrixf(&z.m[0][0]);glMultMatrixf(&transforms[TS_PROJECTION].m[0][0]);}
    }else ++d.matrixHits;
    glMatrixMode(GL_MODELVIEW);
    if(!constantCache||!d.modelValid||d.oldModelRhw!=rhw||(!rhw&&(std::memcmp(&d.oldView,&transforms[TS_VIEW],sizeof(D3DMATRIX))||std::memcmp(&d.oldWorld,&transforms[TS_WORLD],sizeof(D3DMATRIX))))){
        d.modelValid=true;d.oldModelRhw=rhw;d.oldView=transforms[TS_VIEW];d.oldWorld=transforms[TS_WORLD];++d.matrixWrites;
        if(rhw)glLoadIdentity();else {glLoadMatrixf(&transforms[TS_VIEW].m[0][0]);glMultMatrixf(&transforms[TS_WORLD].m[0][0]);}
    }else ++d.matrixHits;
    // Fixed-function approximation of the original material and world-space light state.
    if(!constantCache||d.lightingState!=int(lit)){Enable(GL_LIGHTING,lit);d.lightingState=int(lit);++d.stateWrites;++vita_diag::stateWriteKinds[4];}else ++d.stateHits;
    if(lit){
        const std::array<u32,4> mk={rs[RS_AMBIENT],rs[RS_NORMALIZENORMALS],rs[RS_SPECULARENABLE],u32(vertexEmission)|(u32(vertexAmbient)<<1)|(u32(vertexDiffuse)<<2)};
        if(!d.lightMaterialValid||d.materialKey!=mk||std::memcmp(&d.cachedMaterial,&material,sizeof material)){
            d.lightMaterialValid=true;d.materialKey=mk;d.cachedMaterial=material;++d.materialMisses;
        // Stop tracking before updating constants. Otherwise vitaGL ignores
        // material writes to properties tracked by the previous mesh.
        glDisable(GL_COLOR_MATERIAL);
        Enable(GL_NORMALIZE,rs[RS_NORMALIZENORMALS]);
        const float black[4]={0,0,0,1};
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT,ambient);
        glMaterialfv(GL_FRONT_AND_BACK,GL_DIFFUSE,material.diffuse);
        glMaterialfv(GL_FRONT_AND_BACK,GL_AMBIENT,material.ambient);
        glMaterialfv(GL_FRONT_AND_BACK,GL_EMISSION,material.emissive);
        glMaterialfv(GL_FRONT_AND_BACK,GL_SPECULAR,rs[RS_SPECULARENABLE]?material.specular:black);
        glMaterialf(GL_FRONT_AND_BACK,GL_SHININESS,std::clamp(material.power,0.0f,128.0f));
        if (vertexEmission || vertexAmbient || vertexDiffuse) {
            glColorMaterial(GL_FRONT_AND_BACK,vertexEmission ? GL_EMISSION :
                vertexAmbient && vertexDiffuse ? GL_AMBIENT_AND_DIFFUSE : vertexAmbient ? GL_AMBIENT : GL_DIFFUSE);
            glEnable(GL_COLOR_MATERIAL);
        }

        }else ++d.materialHits;
        std::array<D3DLIGHT8,8> currentLights{};
        unsigned currentCount=0;
        for(u32 index:activeLights){if(currentCount==8)break;currentLights[currentCount++]=lights.at(index);}
        if(!d.lightsValid||d.lightCount!=currentCount||std::memcmp(currentLights.data(),d.cachedLights.data(),currentCount*sizeof(D3DLIGHT8))||
           std::memcmp(&d.lightView,&transforms[TS_VIEW],sizeof(D3DMATRIX))){
            d.lightsValid=true;d.lightCount=currentCount;d.cachedLights=currentLights;d.lightView=transforms[TS_VIEW];++d.lightMisses;
        // GL light positions are transformed at upload. Use view only, not the object's world matrix.
        glLoadMatrixf(&transforms[TS_VIEW].m[0][0]);
        u32 k=0;
        for(u32 index:activeLights){
            if(k==8)break;
            const auto& l=lights.at(index);
            const GLenum slot=GL_LIGHT0+k++;
            float p[4]={l.position[0],l.position[1],l.position[2],1};
            if(l.type==3){p[0]=-l.direction[0];p[1]=-l.direction[1];p[2]=-l.direction[2];p[3]=0;}
            glLightfv(slot,GL_POSITION,p);glLightfv(slot,GL_DIFFUSE,l.diffuse);
            glLightfv(slot,GL_AMBIENT,l.ambient);glLightfv(slot,GL_SPECULAR,l.specular);
            const bool point=l.type!=3 && (l.attenuation0 || l.attenuation1 || l.attenuation2);
            const float attenuation[]={point ? l.attenuation0 : 1.f,point ? l.attenuation1 : 0.f,
                                       point ? l.attenuation2 : 0.f};
            glLightfv(slot,GL_CONSTANT_ATTENUATION,attenuation);
            glLightfv(slot,GL_LINEAR_ATTENUATION,attenuation+1);
            glLightfv(slot,GL_QUADRATIC_ATTENUATION,attenuation+2);
            glEnable(slot);
        }
        for(unsigned old=k;old<d.enabledLights;++old)glDisable(GL_LIGHT0+old);
        d.enabledLights=k;


            glMultMatrixf(&transforms[TS_WORLD].m[0][0]);
        }else ++d.lightHits;
    }
    const GLuint gpuMesh=cached&&slot?d.RetainVbo(*slot,n,lit,tc,second):0;
    d.BindArray(gpuMesh);
    const auto ptr=[&](unsigned i,const void* p)->const void*{return gpuMesh?reinterpret_cast<const void*>(slot->offsets[i]):p;};
    const void* normalPtr=ptr(2,arrays.normals.data());
    d.Client(2,GL_NORMAL_ARRAY,lit);
    if(lit&&d.Pointer(2,normalPtr,3))glNormalPointer(GL_FLOAT,0,normalPtr);
    const bool fog=!rhw&&rs[RS_FOGENABLE]&&rs[RS_FOGTABLEMODE];
    const std::array<u32,6> fk={u32(fog),rs[RS_FOGCOLOR],rs[RS_FOGTABLEMODE],rs[RS_FOGSTART],rs[RS_FOGEND],rs[RS_FOGDENSITY]};
    if(!constantCache||!d.fogValid||d.fogKey!=fk){d.fogValid=true;d.fogKey=fk;++d.stateWrites;++vita_diag::stateWriteKinds[4];
    Enable(GL_FOG,fog);
    if(fog){
        float fc[4];Color(rs[RS_FOGCOLOR],fc);
        glFogfv(GL_FOG_COLOR,fc);
        glFogi(GL_FOG_MODE,rs[RS_FOGTABLEMODE]==3?GL_LINEAR:rs[RS_FOGTABLEMODE]==2?GL_EXP2:GL_EXP);
        glFogf(GL_FOG_START,AsFloat(rs[RS_FOGSTART]));
        glFogf(GL_FOG_END,AsFloat(rs[RS_FOGEND]));
        glFogf(GL_FOG_DENSITY,std::max(0.0f,AsFloat(rs[RS_FOGDENSITY])));
    }
    }else ++d.stateHits;
    glActiveTexture(GL_TEXTURE0);d.TextureState(0,tex);
    if(tex&&uv0){d.Wrap(textures[0],Address(textureState[0][TSS_ADDRESSU]),Address(textureState[0][TSS_ADDRESSV]));
        d.ProjectorFilter(textures[0],textureState[0],project0||normalMap);
        d.SetCombiner(0,textureState[0],rs[RS_TEXTUREFACTOR]);}
    const void* vertexPtr=ptr(0,rhw?static_cast<const void*>(arrays.positions.data()):static_cast<const void*>(arrays.positions3.data()));
    const void* colorPtr=ptr(1,arrays.colors.data());
    const void* uvPtr=ptr(3,arrays.uv.data());
    const void* uv1Ptr=ptr(4,arrays.uv1.data());
    d.Client(0,GL_VERTEX_ARRAY,true);if(d.Pointer(0,vertexPtr,rhw?4:3))glVertexPointer(rhw?4:3,GL_FLOAT,0,vertexPtr);
    d.Client(1,GL_COLOR_ARRAY,true);if(d.Pointer(1,colorPtr,4))glColorPointer(4,GL_FLOAT,0,colorPtr);
    d.Client(3,GL_TEXTURE_COORD_ARRAY,tex&&uv0);
    if(tex&&uv0&&d.Pointer(3,uvPtr,2))glTexCoordPointer(2,GL_FLOAT,0,uvPtr);
    if(tex1||d.textureEnabled[1]!=0||d.client[4]!=0||(!d.stateCache&&!d.batch)) {
        glActiveTexture(GL_TEXTURE1);
        glClientActiveTexture(GL_TEXTURE1);
        d.TextureState(1,tex1);
        d.Client(4,GL_TEXTURE_COORD_ARRAY,tex1!=0);
        if(tex1){
        d.Wrap(textures[1],Address(ts1[TSS_ADDRESSU]),Address(ts1[TSS_ADDRESSV]));
        d.ProjectorFilter(textures[1],ts1,project1);
        d.SetCombiner(1,ts1,rs[RS_TEXTUREFACTOR]);
        if(d.Pointer(4,uv1Ptr,2))glTexCoordPointer(2,GL_FLOAT,0,uv1Ptr);
        }
        glActiveTexture(GL_TEXTURE0);
        glClientActiveTexture(GL_TEXTURE0);
    }
    if(shadowMask){
        // The mask is geometry coverage, not the character's shaded material.
        // Do not inherit alpha, stencil, depth bias, fog or color masks.
        glDisable(GL_LIGHTING);glDisable(GL_FOG);glDisable(GL_BLEND);
        glDisable(GL_ALPHA_TEST);glDisable(GL_STENCIL_TEST);glDisable(GL_POLYGON_OFFSET_FILL);
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        ++d.shadowMaskDraws;
    }
    { VD_SCOPE(Submit);
    if(!d.indices.empty()) glDrawRangeElements(mode,0,n-1,d.indices.size(),GL_UNSIGNED_SHORT,d.indices.data());
    else if(list) glDrawRangeElements(mode,0,n-1,count,GL_UNSIGNED_SHORT,retainedIndices);
    else glDrawArrays(mode,0,count);
    }
    if(shadowMask){d.ResetClient();d.InvalidateState();}
    else if(!d.stateCache&&!d.batch)d.ResetClient();
    if(!constantCache){d.projectionValid=d.modelValid=d.viewportValid=d.depthValid=d.fogValid=false;d.lightingState=-1;}
    if(vita_diag::drawAudit){
        VD_SCOPE(DrawAudit);
        uint64_t h=1469598103934665603ull;
        h=vita_diag::HashMaterial(h,&material,sizeof material);
        h=vita_diag::HashMaterial(h,&tex,sizeof tex);h=vita_diag::HashMaterial(h,&tex1,sizeof tex1);
        h=vita_diag::HashMaterial(h,&raster,sizeof raster);
        h=vita_diag::HashMaterial(h,textureState[0],sizeof(textureState[0]));
        if(second)h=vita_diag::HashMaterial(h,textureState[1],sizeof(textureState[1]));
        uint64_t candidate=0;
        // Only a potential consecutive merge: same complete state and transform,
        // ordinary opaque triangle list. No claim that matching hashes prove
        // buffer compatibility, resource lifetime, or legal batching.
        if(simple&&primitive==PT_TRIANGLELIST&&target==d.screen&&!rs[RS_ALPHABLENDENABLE]&&!rs[RS_STENCILENABLE]&&!rs[RS_ALPHATESTENABLE]&&vita_diag::passOrdinal==1&&
           (vita_diag::drawKind==vita_diag::DrawKind::Rigid||vita_diag::drawKind==vita_diag::DrawKind::Character)){
            candidate=vita_diag::HashMaterial(h,rs,sizeof(renderState));
            candidate=vita_diag::HashMaterial(candidate,&fvf,sizeof fvf);
            candidate=vita_diag::HashMaterial(candidate,&transforms[TS_WORLD],sizeof(D3DMATRIX));
            candidate=vita_diag::HashMaterial(candidate,&transforms[TS_VIEW],sizeof(D3DMATRIX));
            candidate=vita_diag::HashMaterial(candidate,&transforms[TS_PROJECTION],sizeof(D3DMATRIX));
            candidate=vita_diag::HashMaterial(candidate,&viewport,sizeof viewport);
            if(!activeLights.empty())candidate=vita_diag::HashMaterial(candidate,activeLights.data(),activeLights.size()*sizeof(activeLights[0]));
        }
        vita_diag::CountDraw(h,candidate);
    }
    ++draws_;
}
}
