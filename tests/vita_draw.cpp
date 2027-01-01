#include "platform/vita/DrawQueue.h"
#include "platform/vita/SkinRanges.h"
#include "platform/vita/CharacterShadow.h"
#include "platform/vita/FrameBudget.h"
#include "render/xd3d/VitaDrawPacket.h"
#include "render/xd3d/VitaLighting.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>
using namespace fut;
using namespace fut::render::xd3d;

static void SkinRanges(){
    struct Weight { unsigned vertex; };
    Weight weights[192];
    for(unsigned step:{1u,3u,51u}){
        for(unsigned i=0;i<192;++i)weights[i].vertex=(i*step)%137;
        for(unsigned lanes:{2u,3u})for(unsigned count:{1u,8u,128u,137u,400u}){
            const auto ranges=vita_cpu::SplitWeights(weights,192,count,lanes);
            for(unsigned lane=0;lane<lanes;++lane){
                const auto r=ranges[lane];
                assert(r.first<=r.end&&r.end<=192);
                for(unsigned i=0;i<192;++i){
                    const auto v=weights[i].vertex;
                    if(v>=count*lane/lanes&&v<count*(lane+1)/lanes)
                        assert(r.first<=i&&i<r.end);
                }
            }
        }
    }
    const auto empty=vita_cpu::SplitWeights(weights,0,100,3);
    assert(!empty[0].end&&!empty[1].end&&!empty[2].end);
}

static void Lighting(){
    D3DMATRIX world{};
    for(int i=0;i<4;++i)world.m[i][i]=1;
    world.m[3][2]=5;
    D3DMATERIAL8 m{};
    m.ambient[0]=.5f;m.diffuse[1]=.5f;m.diffuse[3]=.25f;m.emissive[2]=.125f;
    const float global[]={.25f,.25f,.25f};
    D3DLIGHT8 l[2]{};
    l[0].type=3;l[0].direction[2]=-4;l[0].diffuse[1]=.5f;
    l[1].type=1;l[1].position[2]=8;l[1].attenuation1=1;l[1].diffuse[1]=1;
    l[1].range=2;
    const VitaLighting::Color v{.25f,.5f,.75f,.625f};
    VitaLighting shade(world,m,global,0,true,l,2);
    auto c=shade.Shade({0,0,1},{0,0,2},v);
    assert(c==VitaLighting::Color({.125f,.5f,.125f,.25f}));
    c=shade.Shade({0,0,0},{0,0,1},v);
    assert(c[1]==.25f); // point outside range
    c=shade.Shade({0,0,1},{0,0,-1},v);
    assert(c[1]==0);
    c=VitaLighting(world,m,global,6,true,l,2).Shade({0,0,1},{0,0,1},v);
    assert(c==VitaLighting::Color({.0625f,.625f,.3125f,.625f}));
    c=VitaLighting(world,m,global,1,true,l,2).Shade({0,0,1},{},v);
    assert(c==VitaLighting::Color({.375f,.5f,.75f,.25f}));
    LightingKey key{};
    key.Store(world,m,l,2);
    assert(key.Matches(world,m,l,2)&&!key.Matches(world,m,l,1));
    m.diffuse[3]=0;
    assert(!key.Matches(world,m,l,2)); // pause fade
    m.diffuse[3]=.25f;
    world.m[3][2]=6;
    assert(!key.Matches(world,m,l,2));
    world.m[3][2]=5;
    l[1].position[0]=1;
    assert(!key.Matches(world,m,l,2));
    l[1].range=100;
    for(int i=-20;i<=20;++i){
        const float z=float(i)/4;
        c=VitaLighting(world,m,global,0,false,l+1,1).Shade({0,0,z},{0,0,1},v);
        const float dist=std::sqrt(1+(3-z)*(3-z));
        const float expected=.5f*std::max(0.f,(3-z)/dist)/dist;
        assert(std::abs(c[1]-expected)<1e-6f);
    }
    l[1].ambient[0]=.5f;
    c=VitaLighting(world,m,global,0,false,l+1,1).Shade({0,0,3},{0,0,1},v);
    assert(c[0]==.375f); // nonzero ambient needs the general path
    u32 ts[kNumTextureStates]{};
    ts[TSS_COLORARG1]=ts[TSS_ALPHAARG1]=2;
    ts[TSS_COLOROP]=ts[TSS_ALPHAOP]=4;
    assert(SimpleTextureEnv(0,ts)==SimpleEnv::Modulate);
    assert(SimpleTextureEnv(1,ts)==SimpleEnv::Custom);
    ts[TSS_COLORARG2]=ts[TSS_ALPHAARG2]=1;
    assert(SimpleTextureEnv(1,ts)==SimpleEnv::Modulate);
    ts[TSS_COLOROP]=5;
    assert(SimpleTextureEnv(0,ts)==SimpleEnv::Custom);
    ts[TSS_ALPHAOP]=ts[TSS_COLOROP]=2;
    assert(SimpleTextureEnv(0,ts)==SimpleEnv::Replace);
    ts[TSS_ALPHAARG1]|=0x10;
    assert(SimpleTextureEnv(0,ts)==SimpleEnv::Custom);
}

struct TestDevice : XD3DDevice {
    vita_cpu::DrawQueue<VitaDrawPacket> queue;
    unsigned consumed=0;
    void BeforeWrite(Resource* r)override{
        if(r)queue.WaitThrough(r->drawEpoch);
    }
    void Check(){
        static_assert(vita_shadow::Monkey("MonkeyShape"));
        static_assert(vita_shadow::Mesh("Guenter_shadowShape1"));
        static_assert(!vita_shadow::Mesh("MonkeyShape"));
        static_assert(!vita_shadow::Monkey("HermesLocker"));
        static_assert(vita_shadow::FixedProp("Hermes_Slug_Mesh"));
        static_assert(vita_shadow::FixedProp("Hermes_LockerShape:1"));
        static_assert(vita_shadow::FixedProp("Prison_CageShape:2"));
        static_assert(!vita_shadow::FixedProp("Sounds/MetalLockerOpens.wav"));
        {
            Resource page,copy;
            page.data.resize(48);page.data[12]=42;
            VitaDrawPacket p{};
            p.streamSource=&page;p.streamStride=12;p.baseVertex=1;p.bounded=true;p.maxIndex=2;
            assert(p.SnapshotVertices(copy,3));
            assert(!p.baseVertex&&copy.data.size()==36&&copy.data[0]==42);
        }
        {
            QueuedDraw q;
            u16 src[]={1,2,0};
            q.packet.list=src;q.packet.count=3;
            assert(!q.SnapshotIndices());
            q.packet.bounded=true;
            assert(q.SnapshotIndices());
            src[1]=0;
            assert(q.packet.list[1]==2);
        }
        auto* vb=CreateVertexBuffer2(12);
        auto* ib=CreateIndexBuffer2(6);
        SetStreamSource(0,vb,12);SetIndices(ib,0);
        for(unsigned i=0;i<12;++i)LightEnable(i,true);
        renderState[RS_LIGHTING]=1;
        for(auto name:{"shadow","shadow:Animation (Translational)","Shadow_Anim","ShadowsGRP",
                       "Mine_ShadowShape","gunswitch_shadowShape9","Casing_Shadow","shutter_shadow:Pivot"})
            assert(vita_shadow::Mesh(name));
        for(auto name:{"Mine","shutter","gunswitch","shadowDoor","RoomShadow","NiShadeProperty","LavaGlow.tga"})
            assert(!vita_shadow::Mesh(name));
        assert(vita_shadow::Texture("shadow.tga")&&!vita_shadow::Texture("LavaBack.tga"));
        assert(vita_shadow::Texture("a/Shadow.tga")&&vita_shadow::Texture("FX\\NEWSHADE.TGA"));
        assert(!vita_shadow::Texture("myshadow.tga"));
        const auto rev=vb->revision;
        Lock2(vb,0);
        assert(vb->revision==rev+1);
        for(auto name:{"PlatformShape1:0","PlatformShape1:1","PlatformShape1:2","PlatformShape1:3","PlatformShape1:4"})
            assert(vita_perf::HoverPart(name));
        assert(!vita_perf::HoverPart("PlatformShape1:5")&&!vita_perf::HoverPart("PlatformShape1:01"));
        for(char digit='1';digit<='4';++digit){
            assert(vita_perf::MissileNode(std::string("missile")+digit));
            for(auto suffix:{":0",":1"})
                assert(vita_perf::MissilePart(std::string("Missile_0Shape")+digit+suffix));
        }
        assert(!vita_perf::MissileNode("missile5")&&!vita_perf::MissilePart("RocketShape"));
        assert(!vita_perf::MissilePart("Missile_0Shape1:2"));
        D3DMATERIAL8 painted{};
        painted.diffuse[2]=.54f;painted.diffuse[3]=.65f;
        SetMaterial(painted);
        VitaDrawPacket sample{};
        {
            vita_perf::FlagScope rocket(vita_perf::unshaded);
            renderState[RS_COLORVERTEX]=1;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true);
            assert(!sample.lightCount&&!sample.renderState[RS_COLORVERTEX]);
            assert(sample.material.ambient[2]==.54f&&sample.material.diffuse[3]==.65f);
            assert(renderState[RS_COLORVERTEX]&&material.ambient[2]==0);
            renderState[RS_COLORVERTEX]=0;
        }
        ib->boundedIndices=3;
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,true);
        assert(sample.bounded&&sample.lightCount==0&&sample.material.ambient[2]==.54f);
        assert(sample.material.diffuse[3]==.65f&&sample.renderState[RS_AMBIENT]==0xffffffffu);
        sample.Capture(*this,PT_TRIANGLELIST,indexData,2,0,true);
        assert(!sample.bounded&&sample.lightCount==8&&sample.material.ambient[2]==0);
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,false,true);
        assert(sample.lightCount==0&&sample.material.ambient[2]==.54f&&sample.material.diffuse[3]==.65f);
        assert(material.ambient[2]==0);
        renderState[RS_ALPHABLENDENABLE]=renderState[RS_DESTBLEND]=1;
        renderState[RS_AMBIENT]=0xff303030;
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,false,true);
        assert(!sample.lightCount&&sample.renderState[RS_AMBIENT]==0xff303030);
        renderState[RS_ALPHABLENDENABLE]=0;
        Lock2(ib,0);
        assert(!ib->boundedIndices);
        auto* tex=CreateTexture2(4,4,1,0,6);
        SetTexture(0,tex);
        tex->liquidType=0;
        SetTexture(1,tex);
        textureState[0][TSS_TEXTURETRANSFORMFLAGS]=2;
        textureState[0][TSS_TEXCOORDINDEX]=0x20000;
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
        assert(!sample.lightCount&&!sample.renderState[RS_LIGHTING]&&renderState[RS_LIGHTING]);
        assert(SimpleTextureEnv(0,sample.textureState[0])==SimpleEnv::Modulate);
        assert(!sample.textures[1]&&textures[1]==tex);
        assert(!sample.textureState[0][TSS_TEXTURETRANSFORMFLAGS]&&!sample.textureState[0][TSS_TEXCOORDINDEX]);
        assert(textureState[0][TSS_TEXCOORDINDEX]==0x20000);
        SetTexture(1,nullptr);
        for(unsigned type:{2u,4u,5u}){
            tex->liquidType=type;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(SimpleTextureEnv(0,sample.textureState[0])==SimpleEnv::Replace);
        }
        tex->liquidType=255;
        {
            vita_perf::DialogScope save;
            SetTexture(0,nullptr);
            const auto old=vertexShader;
            vertexShader=2;
            renderState[RS_COLORVERTEX]=1;
            for(unsigned lighting:{0u,1u}){
                renderState[RS_LIGHTING]=lighting;
                sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
                assert(sample.renderState[RS_LIGHTING]&&!sample.renderState[RS_COLORVERTEX]);
                assert(!sample.lightCount&&sample.material.ambient[2]==.54f);
                assert(sample.material.diffuse[3]==.65f&&material.ambient[2]==0);
            }
            vertexShader=66;
            renderState[RS_LIGHTING]=0;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(!sample.renderState[RS_LIGHTING]&&sample.renderState[RS_COLORVERTEX]);
            vertexShader=old;
            renderState[RS_LIGHTING]=1;
            renderState[RS_COLORVERTEX]=0;
            SetTexture(0,tex);
        }
        assert(!vita_perf::overlayPass&&!vita_perf::dialogPass);
        {
            vita_perf::FlagScope menu(vita_perf::frontendPass);
            for(int i=0;i<6;++i)vita_perf::menuBudget.Observe(true,42000,40000);
            assert(vita_perf::SortMenu());
            vita_perf::FlagScope load(vita_perf::loadMenu);
            assert(!vita_perf::SortMenu());
            vita_perf::menuBudget={};
        }
        {
            vita_perf::FlagScope panel(vita_perf::resultsPass);
            vita_perf::FlagScope overlay(vita_perf::overlayPass);
            SetTexture(0,nullptr);
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(!sample.lightCount&&sample.material.emissive[0]==0);
            assert(sample.material.ambient[0]==material.diffuse[0]&&sample.material.diffuse[3]==.65f);
            SetTexture(0,tex);
        }
        {
            vita_perf::FlagScope overlay(vita_perf::overlayPass);
            renderState[RS_ALPHABLENDENABLE]=1;
            renderState[RS_DESTBLEND]=0x303;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true);
            assert(!sample.lightCount&&!sample.renderState[RS_FOGENABLE]);
            assert(sample.textureState[0][TSS_ALPHAOP]==4);
            assert(sample.renderState[RS_SRCBLEND]==0x302);
            renderState[RS_ALPHABLENDENABLE]=0;
            renderState[RS_DESTBLEND]=1;
        }
        {
            vita_perf::FlagScope panel(vita_perf::loadMenu);
            auto saved=transforms[TS_PROJECTION];
            transforms[TS_PROJECTION].m[2][3]=1;
            transforms[TS_PROJECTION].m[2][1]=0;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,true);
            assert(sample.transforms[TS_PROJECTION].m[2][1]==0);
            assert(!sample.lightCount&&sample.material.diffuse[3]==.65f&&sample.textures[0]==tex);
            transforms[TS_PROJECTION]=saved;
        }
        static_assert(vita_perf::WalkerArm("Joy_stick_handleShape:0"));
        static_assert(!vita_perf::WalkerArm("aimShape3"));
        static_assert(vita_shadow::Mesh("shadShape")&&vita_shadow::Owl("CharacterDef::Owl"));
        static_assert(vita_shadow::Trap("Pendel1Shape")&&vita_shadow::Trap("SpinnerShape:2"));
        {
            vita_perf::FlagScope ink(vita_perf::ink);
            vita_perf::FlagScope portrait(vita_perf::portraitPass);
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true);
            assert(!sample.textures[0]&&!sample.lightCount&&sample.renderState[RS_ALPHABLENDENABLE]);
            assert(!sample.material.emissive[0]&&!sample.material.ambient[0]);
            assert(sample.renderState[RS_DIFFUSEMATERIALSOURCE]==1);
        }
        {
            vita_perf::FlagScope world(vita_perf::worldPass);
            fut::ni::NiBound b{};
            b.radius=1;b.center.x=20;
            assert(vita_perf::SkipOutline(b,{}));
            b.center.x=2;
            assert(!vita_perf::SkipOutline(b,{}));
        }
        assert(vita_perf::WalkerArm("Fry_Right_armShape:0")&&vita_perf::WalkerArm("Fry_Left_arm1Shape:2"));
        assert(!vita_perf::WalkerArm("HandsShape:0")&&!vita_perf::WalkerArm("Fry_Left_arm1Shape:3"));
        painted.ambient[0]=1;painted.ambient[1]=.82f;painted.ambient[2]=.63f;
        painted.emissive[0]=1;
        SetMaterial(painted);
        {
            vita_perf::FlagScope scope(vita_perf::walkerArm);
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,false,true);
            assert(!sample.textures[0]&&!sample.lightCount&&!sample.renderState[RS_COLORVERTEX]);
            assert(sample.material.ambient[1]==.82f&&sample.material.ambient[2]==.63f);
            assert(sample.material.diffuse[3]==.65f&&!sample.material.emissive[0]&&material.emissive[0]==1);
        }
        viewport.MaxZ=1;
        static_assert(vita_perf::PortraitHeight(156)==125);
        static_assert(vita_perf::PortraitHeight(177)==142);
        transforms[TS_PROJECTION].m[3][2]=-.1f;
        {
            vita_perf::FlagScope scope(vita_perf::portraitMask);
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(sample.renderState[RS_ZENABLE]&&sample.renderState[RS_ZWRITEENABLE]);
            assert(sample.renderState[RS_ZFUNC]==0x207&&!sample.renderState[RS_COLORWRITEENABLE]);
            assert(sample.renderState[RS_ALPHAFUNC]==0x203&&sample.renderState[RS_ALPHAREF]==64);
            assert(!sample.viewport.MaxZ&&!sample.transforms[TS_PROJECTION].m[3][2]);
            assert(SimpleTextureEnv(0,sample.textureState[0])==SimpleEnv::Replace);
        }
        {
            vita_perf::FlagScope scope(vita_perf::portraitPass);
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true);
            assert(sample.renderState[RS_ZENABLE]&&sample.renderState[RS_ZFUNC]==0x203);
            assert(sample.viewport.MaxZ==1&&sample.transforms[TS_PROJECTION].m[3][2]==-.1f);
            assert(sample.textures[0]==tex&&sample.lightCount==8);
        }
        assert(vita_perf::VertexOnly(5,7,7,3,3)&&vita_perf::VertexOnly(8,7,7,3,3));
        assert(!vita_perf::VertexOnly(255,7,7,3,3)&&!vita_perf::VertexOnly(1,7,6,3,3));
        assert(!vita_perf::VertexOnly(4,7,7,3,2));
        Resource scratch;
        assert(!sample.SnapshotVertices(scratch,2)&&!sample.SnapshotVertices(scratch,3000));
        sample.baseVertex=1;
        assert(!sample.SnapshotVertices(scratch,1));
        renderState[RS_ZWRITEENABLE]=renderState[RS_ALPHABLENDENABLE]=1;
        renderState[RS_SRCBLEND]=0x302;renderState[RS_DESTBLEND]=0x303;
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,true);
        assert(sample.renderState[RS_ALPHATESTENABLE]&&sample.renderState[RS_ALPHAFUNC]==0x204);
        assert(sample.renderState[RS_ALPHAREF]==0&&!renderState[RS_ALPHATESTENABLE]);
        {
            vita_perf::FlagScope world(vita_perf::worldPass);
            renderState[RS_ZENABLE]=1;renderState[RS_COLORWRITEENABLE]=0x1010101;
            renderState[RS_STENCILENABLE]=renderState[RS_BLENDOP]=0;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(sample.renderState[RS_ALPHATESTENABLE]);
            renderState[RS_STENCILENABLE]=1;
            sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
            assert(!sample.renderState[RS_ALPHATESTENABLE]);
            renderState[RS_STENCILENABLE]=0;
        }
        renderState[RS_ALPHATESTENABLE]=1;renderState[RS_ALPHAREF]=128;
        sample.Capture(*this,PT_TRIANGLELIST,indexData,3,0,true,false,true);
        assert(sample.renderState[RS_ALPHAREF]==128);
        SetTexture(0,nullptr);
        Release(tex);
        {
            Resource data;
            data.data.resize(4*16);
            const float x=2;
            const u32 red=0xffff0000u;
            std::memcpy(data.data.data()+16,&x,4);
            std::memcpy(data.data.data()+28,&red,4);
            u16 ids[]={1,3,2};
            VitaDrawPacket a{};
            a.streamSource=&data;a.streamStride=16;a.vertexShader=66;
            a.primitive=PT_TRIANGLELIST;a.list=ids;a.bounded=true;
            a.count=3;a.minIndex=1;a.maxIndex=3;
            a.materialSet=true;a.material.diffuse[3]=1;
            a.renderState[RS_LIGHTING]=a.renderState[RS_COLORVERTEX]=1;
            a.renderState[RS_EMISSIVEMATERIALSOURCE]=1;
            for(int j=0;j<4;++j)a.transforms[TS_WORLD].m[j][j]=1;
            a.transforms[TS_WORLD].m[3][0]=4;
            auto b=a;
            FlatBatch pack;
            b.renderState[RS_ALPHABLENDENABLE]=1;
            assert(!pack.Merge(a,b));
            b=a;b.renderState[RS_ZFUNC]^=1;
            assert(!pack.Merge(a,b));
            b=a;b.renderState[RS_AMBIENT]^=0xffffff;
            assert(pack.Merge(a,b));
            pack.Clear();
            b=a;b.material.diffuse[3]=.75f;
            assert(pack.Merge(a,b));
            assert((pack.indices==std::vector<u16>{0,2,1,3,5,4}));
            assert(pack.rgba[0][0]==1&&pack.rgba[0][1]==0&&pack.rgba[3][3]==.75f);
            b.transforms[TS_WORLD].m[3][0]=-1;
            assert(!pack.Merge(a,b));
            vita_perf::budget.tier=1;
            assert(pack.Merge(a,b)&&pack.Merge(a,b));
            assert(pack.xyz[0][0]==6&&pack.xyz[3][0]==6&&pack.xyz[6][0]==1&&pack.xyz[9][0]==1);
            assert(!a.transforms[TS_WORLD].m[3][0]);
            pack.Clear();assert(!pack.worldSpace&&pack.indices.empty());
            {
                auto flat=a;
                flat.renderState[RS_COLORVERTEX]=0;
                flat.material.emissive[1]=.375f;
                auto next=flat;
                next.material.diffuse[3]=.25f;
                assert(pack.Merge(flat,next)&&pack.rgba.size()==6);
                for(unsigned i=0;i<6;++i)
                    assert(pack.rgba[i][1]==.375f&&pack.rgba[i][3]==(i<3?1.f:.25f));
                pack.Clear();
            }
            {
                Resource texture,other,verts;
                verts.data.resize(4*24);
                const float st[]={.25f,.75f};
                std::memcpy(verts.data.data()+40,st,sizeof st);
                auto t=a;
                t.streamSource=&verts;t.streamStride=24;t.vertexShader=0x142;
                t.textures[0]=&texture;t.textureState[0][TSS_COLOROP]=4;
                auto u=t;
                u.textures[0]=&other;
                assert(!pack.Merge(t,u));
                u=t;u.textureState[0][TSS_ADDRESSU]=2;
                assert(!pack.Merge(t,u));
                u=t;u.textureState[0][TSS_TEXTURETRANSFORMFLAGS]=2;
                assert(!pack.Merge(t,u));
                u=t;
                assert(pack.Merge(t,u)&&pack.uv.size()==6);
                assert(pack.uv[0][0]==.25f&&pack.uv[3][1]==.75f);
                pack.Clear();assert(pack.uv.empty());
            }
            vita_perf::FlagScope world(vita_perf::worldPass);
            vita_perf::FlagScope player(vita_perf::havePlayer);
            vita_perf::playerEye={};
            vita_perf::visibleNpcs=3;
            vita_perf::npcRoots[0]=&b;
            fut::ni::NiBound bound{};
            bound.center.x=20;
            assert(!vita_perf::ReduceCrowdShell(bound,&b));
            vita_perf::budget.tier=2;
            assert(vita_perf::ReduceCrowdShell(bound,&b));
            assert(!vita_perf::ReduceCrowdShell(bound,&a));
            bound.center.x=2;
            assert(!vita_perf::ReduceCrowdShell(bound,&b));
            vita_perf::visibleNpcs=0;
            vita_perf::budget.tier=0;
        }
        {
            vita_cpu::DrawQueue<QueuedDraw> clones;
            unsigned seen=0;
            assert(clones.Start(&seen,[](void* counter,const QueuedDraw& command){
                unsigned i=(*static_cast<unsigned*>(counter))++;
                assert(command.packet.streamSource==&command.vertices&&command.vertices.transient);
                assert(command.vertices.data.size()==12&&command.vertices.data[0]==u8(i));
            }));
            for(unsigned i=0;i<10007;++i){
                Lock2(vb,0)[0]=u8(i);
                auto& command=clones.Reserve();
                assert(bool(clones.Previous())==bool(i%8));
                command.packet.Capture(*this,PT_TRIANGLELIST,indexData,3,0,false);
                assert(command.packet.SnapshotVertices(command.vertices,1));
                clones.Commit();
            }
            clones.Drain();
            assert(seen==10007);
        }
        assert(queue.Start(this,[](void* owner,const VitaDrawPacket& p){
            const unsigned i=static_cast<TestDevice*>(owner)->consumed++;
            assert(p.start==i&&p.count==3&&p.list[0]==0);
            assert(p.renderState[RS_AMBIENT]==i&&p.textureState[1][TSS_COLOROP]==i+1);
            assert(p.transforms[TS_WORLD].m[3][2]==float(i));
            assert(p.lightCount==8&&p.lights[0].position[2]==float(i));
            assert(p.streamSource->data[0]==u8(i/117));
            assert(p.cpuLighting==bool(i%2));
        }));
        for(unsigned i=0;i<50003;++i){
            if(i%117==0)Lock2(vb,0)[0]=u8(i/117);
            renderState[RS_AMBIENT]=i;textureState[1][TSS_COLOROP]=i+1;
            transforms[TS_WORLD].m[3][2]=float(i);
            lights[11].position[2]=float(i);
            queue.Reserve().Capture(*this,PT_TRIANGLELIST,indexData,3,i,i%2);
            vb->drawEpoch=ib->drawEpoch=queue.Ticket();
            queue.Commit();
        }
        Release(ib);
        assert(consumed==50003);
        queue.Drain();
    }
};

int main(){
    SkinRanges();
    Lighting();
    TestDevice device;device.Check();
    {
        unsigned seen=0;
        vita_cpu::DrawQueue<unsigned,2,3> q;
        assert(q.Start(&seen,[](void* p,const unsigned& i){assert((*static_cast<unsigned*>(p))++==i);}));
        for(unsigned i=0;i<5;++i){q.Reserve()=i;q.Commit();}
        assert(q.WaitThrough(1)&&!q.WaitThrough(1));
        assert(q.WaitThrough(2)&&seen==4); // fifth packet is still unpublished
        assert(q.WaitThrough(3)&&seen==5);
        for(unsigned i=5;i<11;++i){q.Reserve()=i;q.Commit();}
        assert(q.Full()&&q.WaitThrough(4)&&!q.Full());
        q.Drain();
        assert(seen==11&&!q.WaitThrough(6));
    }
    vita_cpu::DrawQueue<unsigned,2,2> fault;
    assert(fault.Start(nullptr,[](void*,const unsigned& i){if(i==2)throw std::runtime_error("test");}));
    for(unsigned i=0;i<15;++i){fault.Reserve()=i;fault.Commit();}
    try{fault.Drain();assert(false);}catch(const std::runtime_error&){}
    std::puts("PASS lighting, cockpit, HUD, liquids, 10007 snapshots, 50003 ordered packets, fences, worker failure");
}
