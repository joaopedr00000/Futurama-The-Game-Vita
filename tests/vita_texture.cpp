// Build with FUT_VITA and link with the Ni engine and TextureDecode.
#include "engine/ni/NiObjects.h"
#include "render/TextureDecode.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace fut;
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
