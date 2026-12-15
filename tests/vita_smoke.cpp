// Standalone host checks for the Vita branches, no game data or SDK required.
#include "platform/sdl/VitaMix.h"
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

int main() {
    Audio();
    Graphics();
    std::puts("Vita mixer, HUD and texture lifetime checks passed");
}
