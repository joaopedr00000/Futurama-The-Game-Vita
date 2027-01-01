#include "game/text/VitaPromptDetect.h"
#include "platform/vita/LabControls.h"
static_assert(fut::vita_lab::FailedEdgePenalty(0)==0.f);
static_assert(fut::vita_lab::FailedEdgePenalty(3)==60.f);
static_assert(fut::vita_lab::FailedEdgePenalty(99)==100.f);
#include "platform/vita/LogRetention.h"
// Standalone host checks for the Vita branches, no game data or SDK required.
#include "platform/sdl/VitaMix.h"
#include "platform/vita/CameraInput.h"
#include "engine/ni/NiMath.h"
#include "platform/vita/LabControls.h"
#include "platform/vita/LabPickup.h"
#include "render/xd3d/VitaSwizzleBC.h"
#include "game/input/VitaExtraButtons.h"
#include "render/nixbox/VitaTriangles.h"
#include "engine/ni/ScreenCanvas.h"
#include "render/xd3d/XD3DDevice.h"
#include <cassert>
#include <cstdio>

using namespace fut;

static void Audio() {
    using audio::vp::Vp;
    Vp::Bins bins{};
    std::array<s32, Vp::kFrame * 2 + 1> samples{};
    samples.back() = 12345;
    bins[0][0] = 100;
    bins[1][0] = -200;
    bins[6][0] = 1;
    bins[7][0] = 2;
    bins[8][0] = 64;
    bins[9][0] = -64;
    bins[10][0] = 999;  // room send must not reach dry mix
    for (auto& b : bins) {
        b[1] = -0x800000;
        b[2] = 0x7fffff;
    }
    platform::MixVita(bins, samples.data(), 2);
    assert(samples[0] == 146 && samples[1] == -243);
    assert(samples[2] == -0x800000 && samples[3] == -0x800000);
    assert(samples[4] == 0x7fffff && samples[5] == 0x7fffff);
    assert(samples[6] == 0 && samples.back() == 12345);
    platform::StereoLimiter limiter;
    assert(limiter.Push(bins,samples.data()));
    for(unsigned i=0;i<64;++i)assert(samples[i]==0);
    bins={};
    bins[0][0]=123456;
    assert(!limiter.Push(bins,samples.data()));
    assert(samples[2]<0&&samples[4]>0&&samples[4]<=0x7fffff);
    for(unsigned i=0;i<150;++i)limiter.Push(bins,samples.data());
    assert(samples[0]==123456&&samples[1]==0);
}

static void Geometry() {
    vita_input::DeathScreen death{100};
    unsigned long long elapsed=0;
    for(unsigned frame=1;frame<=91;++frame){
        for(unsigned step=0;step<2;++step)
            assert(death.Accept(1,step==0,false)==(step==0));
        elapsed+=death.FrameTicks(100+frame*33333);
    }
    assert(elapsed>3000000&&death.Accept(1,false,true));
    assert(!death.Accept(0,true,false)&&!death.Accept(2,true,true));
    vita_input::LoadTrigger trigger;
    vita_input::LockStats locks;
    locks.Observe(false,true,true);
    locks.Observe(true,false,false);
    locks.Observe(true,true,false);
    locks.Observe(true,true,true);
    assert(locks.held==4&&locks.character==1&&locks.object==1);
    assert(!trigger.Filter(true,true)&&!trigger.Filter(true,false));
    assert(!trigger.Filter(false,false)&&trigger.Filter(true,false));
    for(bool inverse:{false,true}){
        const float pitch=vita_input::Pitch(0.2f,true,inverse);
        assert(ni::MakeZRotation(pitch).m[1][0]>0);
        assert(ni::MakeZRotation(vita_input::Pitch(-0.2f,true,inverse)).m[1][0]<0);
        assert(vita_input::Pitch(.5f,false,inverse)==(inverse?-.5f:.5f));
    }
    using render::nixbox::VitaTriangles;
    std::vector<u16> out;
    const u16 strips[]={0,1,2,3,4, 5,6,7,8};
    const u16 lengths[]={5,4};
    assert(!VitaTriangles(strips,lengths,9,out));
    assert((out==std::vector<u16>{0,1,2,2,1,3,2,3,4,5,6,7,7,6,8}));
    const u16 degenerate[]={0,1,1,2,3,4};
    const u16 six[]={6};
    assert(!VitaTriangles(degenerate,six,5,out));
    assert((out==std::vector<u16>{1,2,3,3,2,4}));
    const u16 list[]={3,4,5,0,1,2,0,2,0};
    assert(VitaTriangles(list,{},5,out)==1);
    assert((out==std::vector<u16>{0,1,2}));
    assert(VitaTriangles(degenerate,lengths,5,out)==1);
    const u16 shortStrips[]={0,1,2,3};
    assert(!VitaTriangles(degenerate,shortStrips,5,out));
    assert((out==std::vector<u16>{2,3,4}));
}

static void Graphics() {
    using namespace render::xd3d;
    using namespace ni;
    XD3DDevice d;
    ScreenCanvas::width = 848;
    d.SetCanvasSize(ScreenCanvas::width, ScreenCanvas::kHeight);
    assert(d.backBuffer()->width == 848 && d.depthBuffer()->height == 480);
    assert(ScreenCanvas::X(0, ScreenAnchor::Left) == 0);
    assert(ScreenCanvas::X(1, ScreenAnchor::Right) == 1);
    assert(ScreenCanvas::X(.5f, ScreenAnchor::Centre) == .5f);
    assert(ScreenCanvas::BandLeft(ScreenAnchor::Centre) == 104);
    assert(ScreenCanvas::StretchPixelX(-.5f,848)==-.5f);
    assert(ScreenCanvas::StretchPixelX(639.5f,848)==847.5f);
    assert(ScreenCanvas::StretchPixelX(255.5f,848)==338.7f);
    for(unsigned i=0;i<100;++i){
        auto* vb=d.CreateVertexBuffer2(65536);
        auto* ib=d.CreateIndexBuffer2(2048);
        d.SetStreamSource(0,vb,32);d.SetIndices(ib,3);
        d.AddRef(vb);d.Release(vb);
        assert(vb->data.size()==65536&&d.streamSource==vb);
        d.Release(ib);d.Release(vb);
        assert(!d.indexData&&!d.indices&&!d.streamSource);
        assert(!ib->data.capacity()&&!vb->data.capacity());
    }

    for (u32 fmt : {0xC, 0xE, 0xF, 0x24}) {
        Resource* t = d.CreateTexture2(64, 32, 3, 0, fmt);
        assert(t->data.empty());
        auto* surface = d.GetSurfaceLevel2(t, 1);
        assert(t->refs == 2);
        u8* p = d.LockRect(surface);
        assert(p && p == t->data.data() + LevelBytes(fmt, 64, 32));
        const size_t total = LevelBytes(fmt, 64, 32) + LevelBytes(fmt, 32, 16) + LevelBytes(fmt, 16, 8);
        assert(t->data.size() == total);
        *p = 23;
        d.Release(t);
        assert(t->refs == 1 && *d.LockRect(surface) == 23);
        d.Release(surface);
        assert(!t->refs && t->data.empty());
        d.Release(surface);
        assert(!t->refs);
    }
}

static void TextureBlocks() {
    using render::xd3d::VitaSwizzleBC;
    for(unsigned b:{8u,16u}) {
        unsigned char src[8*16]{},dst[8*16]{};
        for(unsigned i=0;i<8;++i) for(unsigned j=0;j<b;++j)src[i*b+j]=i+1;
        assert(VitaSwizzleBC(dst,8*b,src,8*b,16,8,b));
        const unsigned order[]={1,5,2,6,3,7,4,8};
        for(unsigned i=0;i<8;++i)assert(dst[i*b]==order[i]);
        assert(!VitaSwizzleBC(dst,8*b-1,src,8*b,16,8,b));
        assert(VitaSwizzleBC(dst,8*b,src,6*b,12,8,b));
        assert(dst[6*b]==3 && dst[7*b]==6);
    }
}
static void PhysicalControls() {
    using input::VitaPromptIcon;
    assert(VitaPromptIcon("white",true)=="dpad_left");
    assert(VitaPromptIcon("black",true)=="dpad_right");
    assert(VitaPromptIcon("r3",true)=="dpad_up");
    assert(VitaPromptIcon("l3",true)=="dpad_down");
    assert(VitaPromptIcon("white",false)=="select_l");
    assert(VitaPromptIcon("black",false)=="select_r");
    assert(VitaPromptIcon("r3",false).empty());
    assert(VitaPromptIcon("lt",true)=="l" && VitaPromptIcon("rt",true)=="r");
    input::GamepadState s{};
    s.buttons=15; s.analog[6]=255;
    input::VitaExtraButtons(s,false);
    assert(s.buttons==15 && s.analog[4]==0);
    input::VitaExtraButtons(s,true);
    assert(s.buttons==0xc0 && s.analog[4]==255 && s.analog[5]==255 && s.analog[6]==255);
}
static void LabControls(){
    using namespace vita_lab;
    LabButton weapons;
    assert(weapons.Press(true,true));
    assert(!weapons.Press(true,true));
    assert(!weapons.Press(false,true));
    assert(!weapons.Press(true,false));
    assert(!weapons.Press(true,true));
    assert(!weapons.Press(false,true));
    assert(weapons.Press(true,true));
    NextLevelButton next;
    const std::vector<std::string> levels={"Level1-1","Level1-3","Level2-1"};
    assert(next.Poll(true,true,levels,levels[0])==levels[1]);
    assert(!next.Poll(true,true,levels,levels[1]));
    assert(!next.Poll(false,true,levels,levels[1]));
    assert(!next.Poll(true,false,levels,levels[1]));
    assert(!next.Poll(true,true,levels,levels[1]));
    next.Poll(false,true,levels,levels[1]);
    assert(next.Poll(true,true,levels,levels[1])==levels[2]);
    next.Poll(false,true,levels,levels[2]);
    assert(!next.Poll(true,true,levels,levels[2]));
    ManualControls human;
    input::GamepadState physical{};
    auto poll=[&](bool l,bool r,unsigned buttons,bool playing,bool ready,unsigned current){
        physical.buttons=buttons;physical.analog[6]=l?255:0;physical.analog[7]=r?255:0;
        return human.Poll(physical,playing,ready,levels,levels[current]);
    };
    assert(poll(false,true,0,true,true,0).level==levels[1]);
    assert(!physical.analog[7]);
    assert(!poll(false,true,0,false,false,1).level);
    assert(!poll(false,true,0,true,true,1).level);
    poll(false,false,0,true,true,1);
    assert(!poll(false,true,32,true,true,1).level&&physical.analog[7]==255&&!physical.buttons);
    assert(!poll(false,true,0,true,true,1).level);
    poll(false,false,0,true,true,1);
    assert(poll(true,false,0,true,true,1).grant&&!physical.analog[6]);
    assert(!poll(true,false,0,true,true,1).grant);
    poll(false,false,0,true,true,1);
    assert(!poll(true,false,32,true,true,1).grant&&physical.analog[6]==255);
    assert(!poll(true,false,0,true,true,1).grant);
    poll(false,false,0,true,true,2);
    auto both=poll(true,true,0,true,true,2);
    assert(!both.grant&&both.level==levels.front());
    poll(false,false,0,false,false,0);
    assert(!poll(false,true,0,true,false,0).level);
    assert(!poll(false,true,0,true,true,0).level);
    // One tour of the retail campaign, with held R through each load.
    std::vector<std::string> campaign;
    unsigned chapter=0;
    for(unsigned count:{7u,6u,6u,1u,3u}){
        ++chapter;
        for(unsigned i=1;i<=count;++i)
            campaign.push_back("Level"+std::to_string(chapter)+"-"+std::to_string(i));
    }
    assert(campaign.size()==23);
    for(size_t i=0;i<campaign.size();++i){
        const auto& current=campaign[i];
        const auto& dest=campaign[(i+1)%campaign.size()];
        physical={};
        human.Poll(physical,true,true,campaign,current);
        physical.analog[7]=255;
        auto jump=human.Poll(physical,true,true,campaign,current);
        assert(jump.level&&jump.level==dest&&!jump.grant);
        physical.analog[7]=255;
        assert(!human.Poll(physical,false,false,campaign,dest).level);
        assert(!human.Poll(physical,true,true,campaign,dest).level);
    }
    auto a=CameraStick(1,0,1,0,0,1,1);
    assert(a.x==0 && a.y==1);
    auto b=CameraStick(0,1,1,0,0.6f,0.8f,0.7f);
    assert(std::fabs(b.y+0.6f*b.x)<1e-5f && b.x>0);
    auto c=CameraStick(1,0,1,0,1,0,1);
    assert(c.x==0 && c.y==0);
    input::GamepadState p{};
    assert(ApplyButton(p,input::kButtonY)&&p.analog[3]==255);
    assert(ApplyButton(p,input::kButtonB)&&p.analog[1]==255);
    assert(ApplyButton(p,input::kDPadLeft)&&p.buttons==4);
    assert(!ApplyButton(p,255));
    assert(!StepJump(true,true,false,0,2,0,2000000));
    assert(!StepJump(true,true,false,1,2,1,2000000));
    assert(!StepJump(true,false,false,1,2,0,2000000));
    assert(StepJump(true,true,false,1,2,0,2000000));
}
static void PromptDetection(){
    struct Row{
        unsigned uScale=512,vScale=256;
        unsigned X(unsigned i)const{
            constexpr unsigned at[]={225,250,275,301,326,354,382,416,440,471,496};
            return at[i-16];
        }
        unsigned Width(unsigned i)const{return X(i+1)-X(i)-2;}
        unsigned Height(unsigned)const{return 21;}
        unsigned Y(unsigned)const{return 235;}
    } row;
    assert(text::RetailPromptRow(row));
    row.vScale=512;
    assert(!text::RetailPromptRow(row));
    const char* expected[]={"cross","circle","square","triangle","dpad_left","dpad_right","triangle","square","cross","circle"};
    for(unsigned i=0;i<10;++i)
        assert(input::VitaPromptIcon(text::RetailIcons[i],true)==expected[i]);
    std::array<uint8_t,24*24*4> pixels{};
    const unsigned char colors[4][3]={{20,200,20},{210,20,20},{20,40,220},{210,200,20}};
    for(int k=0;k<4;++k){
        pixels.fill(0);
        for(int y=0;y<24;++y)for(int x=0;x<24;++x){
            const int dx=x-12,dy=y-12;if(dx*dx+dy*dy>100)continue;
            auto* p=&pixels[4*(y*24+x)];for(int j=0;j<3;++j)p[j]=colors[k][j];p[3]=255;
            if(x==12||y==12)p[0]=p[1]=p[2]=255;
        }
        assert(text::XboxFaceGlyph(pixels.data(),24,24,24)==k);
    }
    pixels.fill(255);assert(text::XboxFaceGlyph(pixels.data(),24,24,24)==-1);
    pixels.fill(0);assert(text::XboxFaceGlyph(pixels.data(),24,24,24)==-1);
}
int main() {
    PromptDetection();
    LabControls();
    assert(vita_lab::PickupInRange(3,0,3));
    assert(!vita_lab::PickupInRange(5,0,0));
    assert(!vita_lab::PickupInRange(0,-1,0));
    assert(!vita_lab::PickupInRange(0,10,0));
    assert(vita_lab::PickupInRange(0,9.99f,0));
    assert(vita_lab::PickupRank(10,3,true,false,0)<vita_lab::PickupRank(2,27,true,true,0));
    assert(vita_lab::PickupRank(10,3,true,false,0)<vita_lab::PickupRank(10,3,true,false,2));
    TextureBlocks();
    PhysicalControls();
    Audio();
    Geometry();
    Graphics();
    std::puts("Vita mixer, geometry, HUD and texture lifetime checks passed");
}
