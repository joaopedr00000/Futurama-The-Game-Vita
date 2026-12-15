#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <cstddef>

namespace fut::render::xd3d {
// GXM compressed textures use Y-first Morton order within square tiles.
// Rectangular images concatenate square tiles along the longer axis.
// The destination is the padded power-of-two block grid owned by vitaGL.
inline bool VitaSwizzleBC(void* dst, size_t capacity, const void* src, size_t bytes,
                         unsigned w, unsigned h, unsigned blockBytes) {
    if (!dst || !src || !w || !h || w>4096 || h>4096 || (blockBytes!=8 && blockBytes!=16)) return false;
    const unsigned bw=(w+3)/4, bh=(h+3)/4;
    const unsigned pw=std::bit_ceil(bw), ph=std::bit_ceil(bh);
    const unsigned tile=std::min(pw,ph);
    if(bytes!=size_t(bw)*bh*blockBytes || capacity<size_t(pw)*ph*blockBytes) return false;
    auto* out=static_cast<unsigned char*>(dst);
    const auto* in=static_cast<const unsigned char*>(src);
    for(unsigned y=0;y<ph;++y) for(unsigned x=0;x<pw;++x) {
        unsigned z=0;
        for(unsigned b=1,i=0;b<tile;b<<=1,i+=2)
            z|=((y&b)?1u<<i:0u)|((x&b)?2u<<i:0u);
        const unsigned square=pw>ph?x/tile:y/tile;
        const size_t target=(size_t(square)*tile*tile+z)*blockBytes;
        const size_t source=(size_t(std::min(y,bh-1))*bw+std::min(x,bw-1))*blockBytes;
        std::memcpy(out+target,in+source,blockBytes);
    }
    return true;
}
}
