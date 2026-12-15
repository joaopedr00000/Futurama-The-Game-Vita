// Standalone host checks for the Vita branches, no game data or SDK required.
#include "platform/sdl/VitaMix.h"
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
}

static void Geometry() {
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
int main() {
    TextureBlocks();
    PhysicalControls();
    Audio();
    Geometry();
    Graphics();
    std::puts("Vita mixer, geometry, HUD and texture lifetime checks passed");
}
