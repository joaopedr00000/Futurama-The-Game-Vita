// Experimental hardware backend for the original XD3DDevice stream.
// The public class name is retained for the PC ABI; this file contains no D3D11 code.
#include "render/xd3d/D3D11Device.h"
#include "render/xd3d/VitaDrawPacket.h"
#include "render/xd3d/VitaLighting.h"
#include "platform/vita/DrawQueue.h"
#include "platform/vita/Diagnostics.h"
#include "platform/vita/CpuProfile.h"
#include "platform/vita/PackWorker.h"
#include "platform/vita/BenchmarkConfig.h"
#include "platform/vita/CharacterShadow.h"
#include "platform/vita/FrameBudget.h"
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
    u64 drawWaitUs=0;
    unsigned queuedDraws=0;
    bool queueEnabled=false,pending=false;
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
        u32 sourceRevision=0;
        std::array<u32,16> key{};
        LightingKey lightKey;
        std::vector<u8> original;
        GLuint vbo=0;
        unsigned stable=0, vboBytes=0;
        u32 lastUse=0;
        std::array<size_t,5> offsets{};
    };
    Packed scratch;
    // The Stage2 capture has bursts of ~800 meshes per frame. Keep small
    // meshes separate and limit the largest menu meshes to eight entries.
    std::array<PackSlot,512+128+64+8> packCache;
    u32 cacheClock=0;
    struct IndexSlot {
        const u16* address=nullptr;
        std::vector<u16> source,rebased;
        u16 lo=0,hi=0;
    };
    std::array<IndexSlot,128> indexCache;
    unsigned indexHits=0,indexMisses=0,vboHits=0,vboUploads=0,vboBytes=0;
    bool useVbo=true,useIndexCache=true;
    unsigned frameUploads=0;
    u64 previousSwap=0,previousInterval=0;
    GLuint arrayBuffer=0;
    void BindArray(GLuint id){
        if(arrayBuffer!=id){glBindBuffer(GL_ARRAY_BUFFER,id);arrayBuffer=id;for(auto& x:pointerKnown)x=false;}
    }
    void DropVbo(PackSlot& s){
        if(s.vbo){BindArray(0);glDeleteBuffers(1,&s.vbo);s.vbo=0;vboBytes-=s.vboBytes;s.vboBytes=0;}
        s.stable=0;
    }
    GLuint RetainVbo(PackSlot& s,unsigned n,bool lit,bool tc,bool second,bool uniform){
        if(s.vbo){++vboHits;return s.vbo;}
        if(!useVbo||n<48||++s.stable<6||frameUploads>=2)return 0;
        const size_t sizes[]={size_t(n)*12,uniform?0:size_t(n)*16,lit?size_t(n)*12:0,tc?size_t(n)*8:0,second?size_t(n)*8:0};
        const void* parts[]={s.p.positions3.data(),s.p.colors.data(),s.p.normals.data(),s.p.uv.data(),s.p.uv1.data()};
        size_t bytes=0;for(unsigned i=0;i<5;++i){s.offsets[i]=bytes;bytes+=sizes[i];}
        // Keep a small bounded retained GPU cache. Allocate without copying,
        // then check the mapping before touching it (even on speedhack builds).
        if(vboBytes+bytes>6*1024*1024 || vglMemFree(VGL_MEM_VRAM)<12*1024*1024+bytes)return 0;
        ++frameUploads;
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
    bool constantColorUsed=false;
    float lastColor[4]{};
    bool colorKnown=false;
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
        colorKnown=false;
        if(constantColorUsed){glColor4f(1,1,1,1);constantColorUsed=false;}
        glBindBuffer(GL_ARRAY_BUFFER,0);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);arrayBuffer=0;
        for(auto& x:client)x=-1;
        for(auto& x:pointerKnown)x=false;
        textureEnabled[0]=textureEnabled[1]=-1;boundTex[0]=boundTex[1]=~GLuint(0);
    }
    void InvalidateState(){
        unitZeroKnown=false;
        colorKnown=false;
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
    bool unitZeroKnown=false;
    struct CombinerState { std::array<u32,9> key{};bool valid=false;SimpleEnv mode=SimpleEnv::Custom; };
    CombinerState combiner[2];
    unsigned combinerHits=0,combinerMisses=0;
    void SetCombiner(unsigned unit,const u32* ts,u32 factor){
        const std::array<u32,9> key={factor,ts[TSS_COLOROP],ts[TSS_COLORARG0],ts[TSS_COLORARG1],ts[TSS_COLORARG2],
            ts[TSS_ALPHAOP],ts[TSS_ALPHAARG0],ts[TSS_ALPHAARG1],ts[TSS_ALPHAARG2]};
        auto& state=combiner[unit];
        if(state.valid && state.key==key){++combinerHits;return;}
        // Preserve both RGB and alpha without inheriting a previous
        // GL_COMBINE scale or rewriting its sources for a basic texture.
        // Simple modes ignore texture factor and unused source operands.
        const auto mode=SimpleTextureEnv(unit,ts);
        if(state.valid&&mode!=SimpleEnv::Custom&&mode==state.mode){
            ++combinerHits;
            return;
        }
        state.mode=mode;
        switch(mode){
        case SimpleEnv::Replace:glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);break;
        case SimpleEnv::Modulate:glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);break;
        default:Combiner(ts,factor);break;
        }
        state.key=key;state.valid=true;++combinerMisses;
    }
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
    void Wrap(Tex& entry,GLenum s,GLenum t){
        if(entry.wrapS!=s){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,s);entry.wrapS=s;}
        if(entry.wrapT!=t){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,t);entry.wrapT=t;}
    }
    void ProjectorFilter(Tex& entry,const u32* ts,bool projected){
        // Base textures retain the existing linear policy. Projectors and
        // the 2x1 clipping mask honor Xbox point/linear, no mip chain.
        const GLenum min=projected&&ts[TSS_MINFILTER]==1?GL_NEAREST:GL_LINEAR;
        const GLenum mag=projected&&ts[TSS_MAGFILTER]==1?GL_NEAREST:GL_LINEAR;
        if(entry.minFilter!=min){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min);entry.minFilter=min;}
        if(entry.magFilter!=mag){glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mag);entry.magFilter=mag;}
    }
    GLuint GetTexture(Resource* r,Tex*& entry,bool queued) {
        // Queued textures were validated at submission. The producer fences
        // the final release; reading its reference count here would race.
        if(!r || (!queued&&!r->refs)) return 0;
        if(r->rendered){entry=&Target(r);return entry->id;}
        auto& t=tex[r];
        entry=&t;
        if(t.id&&t.rev==r->revision) {++vita_diag::hits;return t.id;}
        boundFbo=~GLuint(0);
        t.wrapS=t.wrapT=t.minFilter=t.magFilter=0;
        boundTex[0]=~GLuint(0);
        VD_SCOPE(Texture);
        auto fail=[&](const char* why){vita_diag::Error("texture",r->id.c_str(),why);return GLuint(0);};
        size_t uploaded=0;
        DecodedTexture dt;
        if(r->liquidType!=255){
            uploaded=size_t(r->width)*r->height*4;
            if(r->data.size()!=uploaded)return fail("invalid_liquid_surface");
            const bool first=!t.id;
            if(first)glGenTextures(1,&t.id);
            glBindTexture(GL_TEXTURE_2D,t.id);
            if(first)glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,r->width,r->height,0,GL_RGBA,GL_UNSIGNED_BYTE,r->data.data());
            else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,r->width,r->height,GL_RGBA,GL_UNSIGNED_BYTE,r->data.data());
        } else if(r->format==0x24) {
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
        t.minFilter=t.magFilter=GL_LINEAR;
        if(!t.id || !vglGetTexDataPointer(GL_TEXTURE_2D))return fail("GPU_storage_missing");
        const auto err=glGetError();if(err!=GL_NO_ERROR){vita_diag::Error("texture",r->id.c_str(),"GL_error_after_upload_or_prior_state",err);}
        ++vita_diag::uploads;vita_diag::uploadBytes+=uploaded;
        if(vita_diag::verbose)std::fprintf(stderr,"[diag][texture] id=%s format=0x%X %ux%u bytes=%u success=1\n",r->id.c_str(),r->format,r->width,r->height,unsigned(uploaded));
        t.rev=r->revision;r->resident=true;return t.id;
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
    // Destroy first, while the rest of the device is still available.
    bool portraitClip=false;
    vita_cpu::DrawQueue<QueuedDraw> queue;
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
    // Explicit user overrides take priority over automatic display sync.
    SceIoStat flag{};
    auto& policy=vita_perf::syncPolicy;
    policy.forced=sceIoGetstat("ux0:data/futurama/vsync",&flag)>=0;
    policy.disabled=sceIoGetstat("ux0:data/futurama/no_vsync",&flag)>=0;
    const bool vsync=policy.Choose(false,0,0,0);
    vglWaitVblankStart(vsync?GL_TRUE:GL_FALSE);
    impl_->fullPerf=sceIoGetstat("ux0:data/futurama/serial_pack",&flag)<0;
    impl_->cacheEnabled=sceIoGetstat("ux0:data/futurama/no_mesh_cache",&flag)<0;
    impl_->matrixCache=sceIoGetstat("ux0:data/futurama/legacy_gl_state",&flag)<0 && sceIoGetstat("ux0:data/futurama/legacy_matrices",&flag)<0;
    impl_->batchAllowed=sceIoGetstat("ux0:data/futurama/legacy_gl_state",&flag)<0;
    const bool legacy = vita_bench::HasFile("ux0:data/futurama/legacy_render");
    vita_perf::budget = {!legacy, !legacy && !vita_bench::HasFile("ux0:data/futurama/full_effects")};
    impl_->stateCache=impl_->batchAllowed && (!legacy || vita_bench::HasFile("ux0:data/futurama/experimental_gl_state"));
    impl_->useVbo=!legacy&&sceIoGetstat("ux0:data/futurama/no_vbo",&flag)<0;
    impl_->useIndexCache=sceIoGetstat("ux0:data/futurama/experimental_index_cache",&flag)>=0 && sceIoGetstat("ux0:data/futurama/no_index_cache",&flag)<0;
    if(vita_bench::config.enabled)ApplyBenchmarkProfile();
    std::fprintf(stderr,"[perf] optimized=%d adaptive=%d\n",int(vita_perf::budget.optimized),int(vita_perf::budget.adaptive));
    std::fprintf(stderr,"[perf][compat] state_cache=%d retained_vbo=%d index_cache=%d\n",int(impl_->stateCache),int(impl_->useVbo),int(impl_->useIndexCache));
    std::fprintf(stderr,"[perf][matrix_cache] conservative=%d client_cache=%d\n",int(impl_->matrixCache),int(impl_->stateCache));
    for(unsigned i=0;i<256;++i)impl_->colorLut[i]=float(i)/255.f;
    if(!legacy&&impl_->fullPerf&&!vita_bench::config.enabled&&vita_cpu::packMask==0x60000&&
       !vita_bench::HasFile("ux0:data/futurama/serial_render")){
        impl_->queueEnabled=impl_->queue.Start(this,[](void* p,const QueuedDraw& command){
            static_cast<D3D11Device*>(p)->SubmitDraw(command.packet,true,
                command.batch.indices.empty()?nullptr:&command.batch);
        });
    }
    const bool parallel=impl_->fullPerf&&impl_->packWorker.Start(vita_cpu::packMask);
    std::fprintf(stderr,"[perf] vsync=%d vsync_policy=%s parallel_pack=%d worker_mask=0x%X threshold_vertices=512\n",
        int(vsync),policy.disabled?"off":policy.forced?"on":"adaptive",int(parallel),vita_cpu::packMask);
    std::fprintf(stderr,"[boot] direct display=%ux%u logical=%ux%u MSAA=off\n",
        w,h,backBuffer()->width,backBuffer()->height);
    impl_->ready=true;return true;
}
void D3D11Device::ApplyBenchmarkProfile(){
    FinishDraws();
    auto& d=*impl_;
    // Drain GPU work before deleting retained buffers and invalidating bindings.
    glFinish();d.ResetClient();d.InvalidateState();
    for(auto& slot:d.packCache){d.DropVbo(slot);slot.src=nullptr;slot.original.clear();}
    for(auto& slot:d.indexCache){slot.address=nullptr;slot.source.clear();slot.rebased.clear();}
    const auto v=vita_bench::config.variant;
    using V = vita_bench::Variant;
    const bool optimized = v==V::Full || v==V::Adaptive || v==V::Stress;
    vita_perf::budget = {optimized, v==V::Adaptive};
    d.useVbo=v==V::Vbo;d.useIndexCache=v==V::Index;d.stateCache=optimized||v==V::State;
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
void D3D11Device::Resize(u32 w,u32 h){FinishDraws();impl_->width=w;impl_->height=h;impl_->InvalidateState();}
void D3D11Device::SetFilter(Filter f){impl_->filter=f;}
void D3D11Device::SetRenderScale(double f){impl_->scale=f>0?f:1;}
double D3D11Device::RenderScale()const{return impl_->scale;}
void D3D11Device::SetRenderTarget(Resource* color,Resource* depth){
    FinishDraws();
    // Liquid targets are not shadow masks. Only the cached state changes.
    if(impl_->ready && renderTarget!=color){
        impl_->ResetClient();impl_->InvalidateState();
    }
    XD3DDevice::SetRenderTarget(color,depth);
}
void D3D11Device::Clear(u32 count,const D3DRECT* rects,u32 flags,u32 color,f32 z,u32 stencil){
    FinishDraws();
    if(!impl_->ready)return;
    // A partial depth clear switches cameras (e.g. the HUD portrait).
    // vitaGL can change client state while drawing the clear rectangle.
    impl_->CheckExternal();
    if (count && rects && (flags&1) && !(flags&0xf0)) {
        impl_->ResetClient();
        impl_->InvalidateState();
    } else {
        if(impl_->batch)impl_->ResetClient();
        impl_->InvalidateRaster();
    }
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
    FinishDraws();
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
    auto& sync=vita_perf::syncPolicy;
    const bool wasEnabled=sync.enabled;
    if(sync.Choose(vita_perf::beforeSwap!=nullptr,vita_diag::Now(),vita_perf::swapTarget,
                   impl_->previousInterval)!=wasEnabled)
        vglWaitVblankStart(sync.enabled?GL_TRUE:GL_FALSE);
    if(auto pace=vita_perf::beforeSwap){
        vita_perf::beforeSwap=nullptr;
        pace();
    }
    { VD_SCOPE(SwapWait);vglSwapBuffers(GL_FALSE); }
    vita_perf::swapStamp=vita_diag::Now();
    impl_->previousInterval=impl_->previousSwap?vita_perf::swapStamp-impl_->previousSwap:0;
    impl_->previousSwap=vita_perf::swapStamp;
    impl_->frameUploads=0;
    vita_perf::retainedBytes=impl_->vboBytes;
    vita_perf::retainedHits=impl_->vboHits;
    impl_->InvalidateState();
    impl_->Sweep();
}
void D3D11Device::DrawVertices(u32 p,u32 start,u32 n){Draw(p,nullptr,n,start);}
void D3D11Device::DrawIndexedVertices(u32 p,u32 n,const u16* data){if(data)Draw(p,data,n,0);}
int D3D11Device::DrawThread()const{return impl_->queue.ThreadId();}
u32 D3D11Device::QueuedDraws()const{return impl_->queuedDraws;}
u64 D3D11Device::DrawWaitUs()const{return impl_->drawWaitUs;}
void D3D11Device::BeforeWrite(Resource* r){
    if(!r||!impl_->pending||!r->drawEpoch)return;
    const auto start=vita_diag::Now();
    if(impl_->queue.WaitThrough(r->drawEpoch)){
        ++vita_perf::writeDrains;
        impl_->drawWaitUs+=vita_diag::Now()-start;
    }
    r->drawEpoch=0;
}
void D3D11Device::FinishDraws(){
    auto& d=*impl_;
    if(!d.pending){
        if(d.portraitClip){
            glDisable(GL_SCISSOR_TEST);
            d.portraitClip=false;
        }
        return;
    }
    const auto start=vita_diag::Now();
    d.pending=false;
    d.queue.Drain();
    d.drawWaitUs+=vita_diag::Now()-start;
}
void D3D11Device::Draw(u32 primitive,const u16* list,u32 count,u32 start){
    auto& d=*impl_;
    // Only stable, resident indexed world and menu meshes cross threads. HUD,
    // first uploads, temporary index lists and target switches stay synchronous.
    // All vitaGL calls run in order with exactly one owner at any given time.
    const auto ready=[](Resource* t){return !t||(t->resident&&!t->rendered&&t->refs);};
    const bool shade=vita_perf::frontendPass||vita_perf::portraitPass||vita_perf::modelLighting;
    const bool flat=(vita_perf::worldPass&&vita_perf::modelLighting)||
        (vita_perf::SortMenu()&&vita_perf::menuBudget.tier==3&&!vita_bench::config.enabled&&
         !renderState[RS_ALPHABLENDENABLE]&&!renderState[RS_ALPHATESTENABLE]&&
         !renderState[RS_STENCILENABLE]&&renderState[RS_ZWRITEENABLE]&&!textures[1]&&!pixelShader);
    if(textures[0]&&textures[0]->liquidType!=255){
        switch(textures[0]->liquidType){
        case 0:++vita_perf::lavaDraws;break;
        case 4:++vita_perf::swampDraws;break;
        case 5:++vita_perf::sandDraws;break;
        default:++vita_perf::otherLiquidDraws;break;
        }
    }
    if(d.portraitClip&&!vita_perf::portraitPass)FinishDraws();
    if(d.queueEnabled&&(vita_perf::worldPass||vita_perf::frontendPass)&&!vita_diag::drawAudit&&
       !vita_perf::portraitPass&&!vita_perf::portraitMask&&
       renderTarget==d.screen&&streamSource&&list&&indices&&
       list==reinterpret_cast<const u16*>(indices->data.data())&&count<=indices->data.size()/2&&
       ready(textures[0])&&ready(textures[1])){
        const auto wait=d.queue.Full()?vita_diag::Now():0;
        auto& command=d.queue.Reserve();
        auto& p=command.packet;
        if(wait)d.drawWaitUs+=vita_diag::Now()-wait;
        p.Capture(*this,primitive,list,count,start,shade,vita_perf::platformPass,vita_perf::pausePass,flat);
        const bool menu=vita_perf::frontendPass&&!vita_perf::pausePass&&!vita_perf::loadMenu&&
            !vita_bench::config.enabled&&vita_perf::budget.optimized&&vita_perf::menuBudget.tier;
        command.canMerge=(menu&&p.count<=384&&!p.lightCount&&p.bounded)||
            (vita_perf::worldPass&&vita_perf::budget.optimized&&
            (!p.textures[0]||(p.count<=(vita_perf::budget.tier==3?768u:384u)&&vita_perf::budget.tier))&&
            (flat||(vita_perf::budget.tier>=2&&!p.lightCount&&p.bounded&&p.count<=(vita_perf::budget.tier==3?768u:384u))));
        if(command.canMerge){
            auto* prev=d.queue.Previous();
            if(prev&&prev->canMerge&&prev->batch.Merge(prev->packet,p)){
                ++vita_perf::mergedParts;
                return;
            }
        }
        command.batch.Clear();
        const bool copied=vita_perf::worldPass&&p.SnapshotVertices(command.vertices,vita_perf::streamVertices);
        if(copied)++vita_perf::vertexCopies;
        else streamSource->drawEpoch=d.queue.Ticket();
        if(!copied||!command.SnapshotIndices())indices->drawEpoch=d.queue.Ticket();
        for(auto* r:{p.textures[0],p.textures[1]})if(r)r->drawEpoch=d.queue.Ticket();
        d.pending=true;++d.queuedDraws;
        d.queue.Commit();
        return;
    }
    if(d.pending||!vita_perf::portraitPass)FinishDraws();
    VitaDrawPacket p;
    p.Capture(*this,primitive,list,count,start,shade,vita_perf::platformPass,vita_perf::pausePass,flat);
    if(vita_diag::drawAudit){
        std::copy_n(renderState,RS_ZFUNC,p.renderState);
        std::copy(renderState+RS_TEXTUREFACTOR+1,renderState+kNumRenderStates,p.renderState+RS_TEXTUREFACTOR+1);
    }
    SubmitDraw(p,false);
}
void D3D11Device::SubmitDraw(const VitaDrawPacket& p,bool threaded,const FlatBatch* merged){
    const auto& [primitive,count,start,list,bounded,minIndex,maxIndex,renderState,textureState,transforms,viewport,
                 textures,streamSource,renderTarget,streamStride,baseVertex,vertexShader,
                 pixelShader,material,materialSet,cpuLighting,screenSpaceOffset,lightCount,lights]=p;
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
    if(bounded){
        lo=u64(minIndex)+baseVertex;hi=u64(maxIndex)+baseVertex;
        // Bounds already known. Reuse the local index stream across frames,
        // validating contents even when an allocator recycled the address.
        if(!merged&&minIndex&&d.useIndexCache&&count>=96&&count<=4096&&primitive!=PT_QUADLIST){
            const auto key=reinterpret_cast<uintptr_t>(list);
            ix=&d.indexCache[((key>>5)^(key>>13)^count)&127u];
            if(ix->address==list&&ix->lo==minIndex&&ix->source.size()==count&&
               !std::memcmp(ix->source.data(),list,count*sizeof(u16)))++d.indexHits;
            else{
                ++d.indexMisses;
                ix->address=list;ix->lo=minIndex;ix->hi=maxIndex;
                ix->source.assign(list,list+count);
                ix->rebased.resize(count);
                fut_rebase_indices(ix->rebased.data(),list,count,minIndex);
            }
        }
    }else if(list){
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
    const u32 n=merged?u32(merged->xyz.size()):u32(hi-lo+1);
    if (!viewport.Width || !viewport.Height) return;
    const bool lighting=!rhw && renderState[RS_LIGHTING] && materialSet;
    const bool direct=lighting && hasN && lightCount;
    const bool shadeCpu=direct&&cpuLighting&&!renderState[RS_SPECULARENABLE];
    const bool lit=direct&&!shadeCpu;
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
    const bool uv0=merged?!merged->uv.empty():(tc||project0);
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
    const bool baked=lighting&&!direct;
    const unsigned flags=vertexEmission | (vertexAmbient<<1) | (vertexDiffuse<<2);
    // A uniform baked colour only needs one value, even for a large mesh.
    // No per-vertex colour stream or material-dependent geometry cache key.
    const bool uniform=!merged&&threaded&&d.stateCache&&simple&&!second&&baked&&!flags;
    const u32 normalOffset=12+(fvf&32?4:0);
    const u32 colorOffset=normalOffset+(hasN?12:0);
    const u32 texOffset=colorOffset+(hasD?4:0)+(hasS?4:0);
    const u8* source=streamSource->data.data()+size_t(lo)*streamStride;
    std::array<u32,16> cacheKey={u32(lo),n,streamStride,fvf,u32(lit),stage,second?set1+1:0};
    const bool fourWay=vita_perf::budget.optimized || (vita_bench::config.enabled&&vita_bench::config.variant==vita_bench::Variant::Cache4Way);
    const bool useCache=!streamSource->transient&&d.cacheEnabled&&simple&&n<=(shadeCpu?2048u:768u)&&streamStride<=64&&n>=(fourWay?8u:24u)&&!renderState[RS_STENCILENABLE];
    if(!useCache)++vita_diag::meshReasons[!d.cacheEnabled?7:!simple?4:renderState[RS_STENCILENABLE]?8:n<(fourWay?8u:24u)?5:6];
    if(pixelShader)++vita_diag::nonzeroPixelShader;
    // Separate small, medium and large meshes so small draws cannot evict large ones.
    // Lock2 fences queued draws and bumps the vertex buffer revision. A shared
    // page can change in another range; compare bytes after any such write.
    // Untracked buffers (including the optional merge buffer) always compare.
    Impl::PackSlot* slot=nullptr;bool cached=false;
    const size_t sourceBytes=size_t(n)*streamStride;
    if(useCache&&!merged){
        if(uniform){
            cacheKey[7]=32;
        }else if(shadeCpu){
            cacheKey[7]=16|flags;
            cacheKey[8]=renderState[RS_AMBIENT];
            cacheKey[9]=renderState[RS_NORMALIZENORMALS];
        }else if(baked){
            cacheKey[7]=8|flags;
            cacheKey[8]=renderState[RS_AMBIENT];
            std::memcpy(cacheKey.data()+9,material.emissive,12);
            std::memcpy(cacheKey.data()+12,material.ambient,12);
            std::memcpy(cacheKey.data()+15,&material.diffuse[3],4);
        }
        u32 hash=(reinterpret_cast<uintptr_t>(streamSource)>>4)^u32(lo*2654435761u)^u32(n*2246822519u)^fvf^(stage<<5)^(second?0x40u:0);
        hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;
        const unsigned ways=fourWay?4:2;
        const unsigned base=n<=64?0:n<=256?512:n<=768?640:704;
        const unsigned size=n<=64?512:n<=256?128:n<=768?64:8;
        const unsigned first=base+(hash&(size/ways-1))*ways;
        Impl::PackSlot* matching=nullptr;Impl::PackSlot* empty=nullptr;Impl::PackSlot* oldest=&d.packCache[first];
        for(unsigned i=0;i<ways;++i){
            auto* candidate=&d.packCache[first+i];
            if(candidate->src==streamSource&&candidate->key==cacheKey){
                matching=candidate;
                if(candidate->original.size()==sourceBytes&&
                   (!shadeCpu||candidate->lightKey.Matches(transforms[TS_WORLD],material,lights,lightCount))&&
                    ((streamSource->revision&&streamSource->revision==candidate->sourceRevision)||
                     std::memcmp(candidate->original.data(),source,sourceBytes)==0)){slot=candidate;cached=true;break;}
            }
            if(!candidate->src&&!empty)empty=candidate;
            if(u32(d.cacheClock-candidate->lastUse)>u32(d.cacheClock-oldest->lastUse))oldest=candidate;
        }
        if(!slot){slot=matching?matching:empty?empty:oldest;++vita_diag::meshReasons[matching?3:empty?1:2];}
        else ++vita_diag::meshReasons[0];
        slot->lastUse=++d.cacheClock;
        slot->sourceRevision=streamSource->revision;
        if(shadeCpu){
            if(cached)++vita_perf::lightingHits;
            else {
                ++vita_perf::lightingMisses;
                slot->lightKey.Store(transforms[TS_WORLD],material,lights,lightCount);
            }
        }
    }
    auto& arrays=slot?slot->p:d.scratch;
    if(cached)++d.cacheHits;
    else if(!merged){
    if(slot){++d.cacheMisses;d.DropVbo(*slot);}
    // Hoist immutable screen-space scales and render flags outside vertex loops.
    const float viewportW=float(std::max(1u,viewport.Width)), viewportH=float(std::max(1u,viewport.Height));
    const bool normalizeProjected=renderState[RS_NORMALIZENORMALS]!=0;
    if(rhw)arrays.positions.resize(n);else arrays.positions3.resize(n);
    if(!uniform)arrays.colors.resize(n);
    if(direct)arrays.normals.resize(n);
    if(uv0)arrays.uv.resize(n);
    if(second)arrays.uv1.resize(n);
    { VD_SCOPE(Pack);
    const bool bulk=!rhw&&!normalMap&&!video;
    auto pack=[&](unsigned begin,unsigned end){
    if(bulk){
        // A uniform ambient pass overwrites every RGBA lane. Avoid unpacking
        // vertex colours and filling white only to overwrite them immediately.
        const bool needColor=!uniform&&(!baked||flags);
        fut_pack_xyz(source,streamStride,begin,end,direct?int(normalOffset):-1,hasD?int(colorOffset):-1,
            tc&&!project0?int(texOffset+uvOffset):-1,4*std::min(2u,dims[stage]),
            second&&!project1?int(texOffset+uvOffset1):-1,second&&!project1?4*std::min(2u,dims[set1]):0,
            reinterpret_cast<float*>(arrays.positions3.data()),reinterpret_cast<float*>(arrays.normals.data()),needColor?reinterpret_cast<float*>(arrays.colors.data()):nullptr,
            reinterpret_cast<float*>(arrays.uv.data()),reinterpret_cast<float*>(arrays.uv1.data()),d.colorLut.data());
        if(baked&&!uniform)fut_ambient(reinterpret_cast<float*>(arrays.colors.data()),begin,end,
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
        if(hasN){if(direct) std::memcpy(arrays.normals[i].data(),p,12);p+=12;}
        if(hasD){u32 a;std::memcpy(&a,p,4);Color(a,color);p+=4;}
        else std::fill(color,color+4,1.0f);
        // Without directional/point lights the Xbox still adds emission and
        // global ambient. Avoid a normal-dependent lighting shader for this case.
        if (baked) {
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
    const unsigned threshold=vita_bench::config.enabled&&!vita_perf::budget.optimized?(vita_bench::config.variant==vita_bench::Variant::Pack256?256u:512u):(simple?256u:160u);
    // EnginePool has one producer (the game thread). The draw thread already
    // overlaps the next mesh's transforms, culling and skinning on that thread.
    auto prepare=[&](unsigned begin,unsigned end){
        pack(begin,end);
        if(shadeCpu){
            const VitaLighting shader(transforms[TS_WORLD],material,ambient,flags,normalizeProjected,lights,lightCount);
            for(unsigned i=begin;i<end;++i)
                arrays.colors[i]=shader.Shade(arrays.positions3[i],arrays.normals[i],arrays.colors[i]);
        }
    };
    if(threaded)prepare(0,n);
    else d.packWorker.Execute(n,prepare,vita_cpu::WorkKind::Draw,shadeCpu?96:threshold,shadeCpu?48:simple?128:80);
    }
    if(slot){slot->original.assign(source,source+sourceBytes);slot->src=streamSource;slot->key=cacheKey;}
    }
    GLenum mode=GL_TRIANGLES;
    switch(primitive){case PT_POINTLIST:mode=GL_POINTS;break;case PT_LINELIST:mode=GL_LINES;break;
        case PT_LINESTRIP:mode=GL_LINE_STRIP;break;case PT_LINELOOP:mode=GL_LINE_LOOP;break;
        case PT_TRIANGLELIST:break;case PT_TRIANGLESTRIP:mode=GL_TRIANGLE_STRIP;break;
        case PT_TRIANGLEFAN:case PT_POLYGON:mode=GL_TRIANGLE_FAN;break;case PT_QUADLIST:break;default:return;}
    d.indices.clear();
    auto at=[&](u32 i){return u16((list?u64(list[i])+baseVertex:u64(start)+i)-lo);};
    if(primitive==PT_QUADLIST && count<4) return;
    if(primitive==PT_QUADLIST){for(u32 i=0;i+3<count;i+=4)d.indices.insert(d.indices.end(),{at(i),at(i+1),at(i+2),at(i),at(i+2),at(i+3)});}
    else if(!merged && list && lo!=baseVertex && !ix){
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
    // The second sampler always restores both selectors before submission.
    if(!d.unitZeroKnown||!d.stateCache){
        glActiveTexture(GL_TEXTURE0);
        glClientActiveTexture(GL_TEXTURE0);
        d.unitZeroKnown=true;
    }
    // Sampling the active render target is undefined. Never let a stale
    // projected stage read the silhouette that is currently being written.
    // unordered_map keeps element addresses stable through rehashes. Sweep
    // only erases after a drain, so reuse the lookup for wrap and filter.
    Impl::Tex* sampler[2]={};
    auto sampleTexture=[&](unsigned unit)->GLuint{
        auto* texture=textures[unit];
        if(texture&&texture==surface){
            static unsigned reports=0;
            if(reports++<16)std::fprintf(stderr,"[shadow][feedback blocked] target=%s\n",texture->id.c_str());
            return 0;
        }
        return d.GetTexture(texture,sampler[unit],threaded);
    };
    GLuint tex=uv0 && textureState[0][TSS_COLOROP]!=1 ? sampleTexture(0) : 0;
    GLuint tex1=tex && second ? sampleTexture(1) : 0;
    // Texture creation binds unit 0; restore actual binding before applying
    // cached state. A target allocation can also disturb framebuffer state.
    if(second){d.boundTex[0]=~GLuint(0);}
    auto* target=d.Bind(renderTarget);if(!target)return;
    const auto vp=d.Rect(target,{s32(viewport.X),s32(viewport.Y),s32(viewport.X+viewport.Width),
                                  s32(viewport.Y+viewport.Height)});
    const std::array<s32,4> vk={vp.x1,d.Height(target)-vp.y2,vp.x2-vp.x1,vp.y2-vp.y1};
    if(!threaded&&vita_perf::portraitPass&&!d.portraitClip){
        const auto h=vita_perf::PortraitHeight(vk[3]);
        glEnable(GL_SCISSOR_TEST);
        glScissor(vk[0],vk[1]+vk[3]-h,vk[2],h);
        d.portraitClip=true;
    }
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
        // A change to one group (often just blending) need not invalidate
        // the other groups. Refresh everything around stencil, clear and FBOs.
        const auto& prev=d.rasterKey;
        const bool full=!d.rasterValid||!constantCache||!d.stateCache||prev[15];
        auto changed=[&](unsigned first,unsigned last){
            return full||!std::equal(raster.begin()+first,raster.begin()+last,prev.begin()+first);
        };
        if(changed(0,3)){
            Enable(GL_DEPTH_TEST,rs[RS_ZENABLE]);
            glDepthMask(rs[RS_ZWRITEENABLE]?GL_TRUE:GL_FALSE);
            glDepthFunc(Compare(rs[RS_ZFUNC]));
        }
        if(changed(3,7)){
            const bool bias=!rhw && rs[RS_SOLIDOFFSETENABLE];
            Enable(GL_POLYGON_OFFSET_FILL,bias);
            if(bias)glPolygonOffset(AsFloat(rs[RS_POLYGONOFFSETZSLOPESCALE]),AsFloat(rs[RS_POLYGONOFFSETZOFFSET]));
        }
        if(changed(7,10)||prev[23]!=raster[23]){
            Enable(GL_BLEND,rs[RS_ALPHABLENDENABLE]);
            glBlendFunc(Blend(rs[RS_SRCBLEND]),Blend(rs[RS_DESTBLEND]));
            glBlendEquation(BlendEquation(rs[RS_BLENDOP]));
        }
        if(changed(10,13)){
            Enable(GL_ALPHA_TEST,rs[RS_ALPHATESTENABLE]);
            glAlphaFunc(Compare(rs[RS_ALPHAFUNC]),float(rs[RS_ALPHAREF]&255)/255);
        }
        if(changed(13,15)){
            Enable(GL_CULL_FACE,rs[RS_CULLMODE]==0x900||rs[RS_CULLMODE]==0x901);
            glFrontFace(((rs[RS_CULLMODE]==0x900)!=(rs[RS_FRONTFACE]==0x901))?GL_CCW:GL_CW);
            glCullFace(GL_BACK);
        }
        if(changed(15,23)){
            Enable(GL_STENCIL_TEST,rs[RS_STENCILENABLE]);
            glStencilFunc(Compare(rs[RS_STENCILFUNC]),rs[RS_STENCILREF],rs[RS_STENCILMASK]);
            glStencilMask(rs[RS_STENCILWRITEMASK]);
            glStencilOp(Stencil(rs[RS_STENCILFAIL]),Stencil(rs[RS_STENCILZFAIL]),Stencil(rs[RS_STENCILPASS]));
        }
        if(full||prev[24]!=raster[24]){
            const u32 cw=rs[RS_COLORWRITEENABLE];
            glColorMask((cw&0x10000)!=0,(cw&0x100)!=0,(cw&1)!=0,(cw&0x1000000)!=0);
        }
        d.rasterKey=raster;d.rasterValid=true;++d.rasterMisses;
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
        if(!d.lightsValid||d.lightCount!=lightCount||std::memcmp(lights,d.cachedLights.data(),lightCount*sizeof(D3DLIGHT8))||
           std::memcmp(&d.lightView,&transforms[TS_VIEW],sizeof(D3DMATRIX))){
            // Positions are stored in view space. Reuse individual slots only
            // while the view is identical and the previous slot is enabled.
            const unsigned reusable=d.lightsValid&&constantCache&&
                !std::memcmp(&d.lightView,&transforms[TS_VIEW],sizeof(D3DMATRIX))?
                std::min<unsigned>(d.lightCount,d.enabledLights):0;
            d.lightsValid=true;d.lightCount=lightCount;d.lightView=transforms[TS_VIEW];++d.lightMisses;
        // GL light positions are transformed at upload. Use view only, not the object's world matrix.
        glLoadMatrixf(&transforms[TS_VIEW].m[0][0]);
        u32 k=0;
        while(k<lightCount){
            const auto& l=lights[k];
            if(k<reusable&&!std::memcmp(&l,&d.cachedLights[k],sizeof l)){
                ++k;
                continue;
            }
            d.cachedLights[k]=l;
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
    const GLuint gpuMesh=cached&&slot&&threaded&&!shadeCpu&&!second&&!lit&&
        !renderState[RS_ALPHABLENDENABLE]&&surface==d.screen?d.RetainVbo(*slot,n,lit,tc,second,uniform):0;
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
    d.TextureState(0,tex);
    if(tex&&uv0){d.Wrap(*sampler[0],Address(textureState[0][TSS_ADDRESSU]),Address(textureState[0][TSS_ADDRESSV]));
        d.ProjectorFilter(*sampler[0],textureState[0],project0||normalMap);
        d.SetCombiner(0,textureState[0],rs[RS_TEXTUREFACTOR]);}
    const void* vertexPtr=merged?merged->xyz.data():ptr(0,rhw?static_cast<const void*>(arrays.positions.data()):static_cast<const void*>(arrays.positions3.data()));
    const void* colorPtr=merged?merged->rgba.data():ptr(1,arrays.colors.data());
    const void* uvPtr=merged?merged->uv.data():ptr(3,arrays.uv.data());
    const void* uv1Ptr=ptr(4,arrays.uv1.data());
    d.Client(0,GL_VERTEX_ARRAY,true);if(d.Pointer(0,vertexPtr,rhw?4:3))glVertexPointer(rhw?4:3,GL_FLOAT,0,vertexPtr);
    d.Client(1,GL_COLOR_ARRAY,!uniform);
    if(uniform){
        float rgba[4];
        fut_ambient(rgba,0,1,material.emissive,material.ambient,ambient,material.diffuse[3],0);
        if(!d.colorKnown||std::memcmp(d.lastColor,rgba,sizeof rgba)){
            glColor4f(rgba[0],rgba[1],rgba[2],rgba[3]);
            std::memcpy(d.lastColor,rgba,sizeof rgba);
            d.colorKnown=true;
        }
        d.constantColorUsed=true;
        ++vita_perf::uniformDraws;
    }else{
        d.colorKnown=false;
        if(d.Pointer(1,colorPtr,4))glColorPointer(4,GL_FLOAT,0,colorPtr);
    }
    d.Client(3,GL_TEXTURE_COORD_ARRAY,tex&&uv0);
    if(tex&&uv0&&d.Pointer(3,uvPtr,2))glTexCoordPointer(2,GL_FLOAT,0,uvPtr);
    if(tex1||d.textureEnabled[1]!=0||d.client[4]!=0||(!d.stateCache&&!d.batch)) {
        glActiveTexture(GL_TEXTURE1);
        glClientActiveTexture(GL_TEXTURE1);
        d.TextureState(1,tex1);
        d.Client(4,GL_TEXTURE_COORD_ARRAY,tex1!=0);
        if(tex1){
        d.Wrap(*sampler[1],Address(ts1[TSS_ADDRESSU]),Address(ts1[TSS_ADDRESSV]));
        d.ProjectorFilter(*sampler[1],ts1,project1);
        d.SetCombiner(1,ts1,rs[RS_TEXTUREFACTOR]);
        if(d.Pointer(4,uv1Ptr,2))glTexCoordPointer(2,GL_FLOAT,0,uv1Ptr);
        }
        glActiveTexture(GL_TEXTURE0);
        glClientActiveTexture(GL_TEXTURE0);
    }
    { VD_SCOPE(Submit);
    if(merged)glDrawRangeElements(mode,0,n-1,merged->indices.size(),GL_UNSIGNED_SHORT,merged->indices.data());
    else if(!d.indices.empty()) glDrawRangeElements(mode,0,n-1,d.indices.size(),GL_UNSIGNED_SHORT,d.indices.data());
    else if(list) glDrawRangeElements(mode,0,n-1,count,GL_UNSIGNED_SHORT,retainedIndices);
    else glDrawArrays(mode,0,count);
    }
    if(!d.stateCache&&!d.batch)d.ResetClient();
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
            if(lightCount)candidate=vita_diag::HashMaterial(candidate,lights,lightCount*sizeof(D3DLIGHT8));
        }
        vita_diag::CountDraw(h,candidate);
    }
    ++draws_;
}
}
