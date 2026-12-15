#pragma once
#include "core/Types.h"
#include <span>
#include <vector>

namespace fut::render::nixbox {
// A vertex buffer may contain unrelated meshes. Validate against this mesh,
// not the full buffer. Preserve strip parity even across degenerate triangles.
inline unsigned VitaTriangles(std::span<const u16> src, std::span<const u16> lengths,
                              u32 vertices, std::vector<u16>& out) {
    unsigned invalid = 0;
    out.clear();
    auto triangle = [&](u16 a, u16 b, u16 c) {
        if (a >= vertices || b >= vertices || c >= vertices) { ++invalid; return; }
        if (a == b || b == c || a == c) return;
        out.push_back(a);
        out.push_back(b);
        out.push_back(c);
    };
    if (lengths.empty()) {
        for (size_t i = 2; i < src.size(); i += 3) triangle(src[i-2], src[i-1], src[i]);
        return invalid + (src.size() % 3 != 0);
    }
    for (u16 n : lengths) {
        if (n > src.size()) return invalid + 1;
        for (u32 i = 2; i < n; ++i) {
            const u32 odd = i & 1;
            triangle(src[i-2+odd], src[i-1-odd], src[i]);
        }
        src = src.subspan(n);
    }
    return invalid;
}
}
