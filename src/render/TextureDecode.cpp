// NiPixelData decoding; see TextureDecode.h.
#include "render/TextureDecode.h"

#include "engine/ni/NiObjects.h"

#include <bit>
#include <array>
#include <cstring>

namespace fut::render {
namespace {

// Expands the masked channel of `pixel` to 8 bits (0xFF when the mask is empty).
u8 Channel(u32 pixel, u32 mask, u8 empty) {
    if (!mask) return empty;
    const int shift = std::countr_zero(mask);
    const u32 bits = static_cast<u32>(std::popcount(mask));
    const u32 v = (pixel & mask) >> shift;
    const u32 max = (1u << bits) - 1;
    return static_cast<u8>((v * 255 + max / 2) / max);
}


}  // namespace

bool DecodePixelData(const ni::NiPixelData& pd, DecodedTexture& out, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    out = DecodedTexture();
    if (pd.mips.empty()) return fail("no mip levels");
    out.width = pd.mips[0].width;
    out.height = pd.mips[0].height;
#ifdef FUT_VITA
    // GL_LINEAR samples only the base image. Bound sizes before 32-bit arithmetic.
    if (!out.width || !out.height || out.width > 4096 || out.height > 4096)
        return fail("invalid Vita texture dimensions");
#endif
    const u32 fmt = pd.format.format;
    if (fmt == 4 || fmt == 5 || fmt == 6) {
        out.kind = fmt == 4 ? DecodedTexture::Kind::BC1 : fmt == 5 ? DecodedTexture::Kind::BC2 : DecodedTexture::Kind::BC3;
        const u32 blockBytes = fmt == 4 ? 8 : 16;
        for (const auto& m : pd.mips) {
            const u32 bw = (m.width + 3) / 4, bh = (m.height + 3) / 4;
            const size_t bytes = static_cast<size_t>(bw) * bh * blockBytes;
            if (m.offset > pd.pixels.size() || bytes > pd.pixels.size() - m.offset) break;
            out.levels.emplace_back(pd.pixels.begin() + m.offset, pd.pixels.begin() + m.offset + bytes);
#ifdef FUT_VITA
            break;
#endif
        }
        return !out.levels.empty() || fail("truncated DXT data");
    }
    if (fmt != 0 && fmt != 1) return fail("unsupported pixel format " + std::to_string(fmt));
    const u32 bpp = pd.format.bitsPerPixel;
    if (bpp != 16 && bpp != 32) return fail("unsupported bits per pixel " + std::to_string(bpp));
    const u32 bytesPer = bpp / 8;
    const u32* masks = pd.format.channelMasks;
#ifdef FUT_VITA
    struct Map {u32 mask=0,shift=0,max=0;u8 empty=0;std::array<u8,256> lut{};};
    Map maps[4]{};
    for(unsigned i=0;i<4;++i){
        auto& a=maps[i];a.mask=masks[i];a.empty=i==3?255:0;
        if(!a.mask)continue;
        a.shift=std::countr_zero(a.mask);const unsigned bits=std::popcount(a.mask);
        a.max=bits==32?0xffffffffu:((1u<<bits)-1);
        if(a.max<256)for(u32 j=0;j<=a.max;++j)a.lut[j]=u8((j*255+a.max/2)/a.max);
    }
    auto expand=[&](u32 pixel,unsigned i)->u8{const auto& a=maps[i];if(!a.mask)return a.empty;
        const u32 n=(pixel&a.mask)>>a.shift;
        return a.max<256 && n<=a.max?a.lut[n]:u8((uint64_t(n)*255+a.max/2)/a.max);
    };
#endif
    out.kind = DecodedTexture::Kind::RGBA8;
    for (const auto& m : pd.mips) {
        const size_t count = static_cast<size_t>(m.width) * m.height;
        if (m.offset > pd.pixels.size() || count * bytesPer > pd.pixels.size() - m.offset) break;
        std::vector<u8> rgba(count * 4);
        for (u32 y = 0; y < m.height; ++y)
            for (u32 x = 0; x < m.width; ++x) {
                const size_t src = static_cast<size_t>(y) * m.width + x;
                u32 pixel = 0;
                std::memcpy(&pixel, &pd.pixels[m.offset + src * bytesPer], bytesPer);
                u8* d = &rgba[(static_cast<size_t>(y) * m.width + x) * 4];
#ifdef FUT_VITA
                d[0]=expand(pixel,0);d[1]=expand(pixel,1);d[2]=expand(pixel,2);d[3]=expand(pixel,3);
#else
                d[0] = Channel(pixel, masks[0], 0);
                d[1] = Channel(pixel, masks[1], 0);
                d[2] = Channel(pixel, masks[2], 0);
                d[3] = Channel(pixel, masks[3], 0xFF);
#endif
            }
        out.levels.push_back(std::move(rgba));
#ifdef FUT_VITA
        break;
#endif
    }
    return !out.levels.empty() || fail("truncated pixel data");
}

}  // namespace fut::render
