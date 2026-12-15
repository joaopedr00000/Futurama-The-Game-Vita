#pragma once
#include "core/Types.h"
#include <arm_neon.h>

namespace fut::audio::vp {
// 31 signed 8-bit coefficients, a zero pad and signed 16-bit PCM.
// Even 31 * 128 * 32768 fits in signed 32 bits, including delayed samples.
inline s32 VitaFir(const s16* samples, const s16* taps) {
    int32x4_t lo = vdupq_n_s32(0), hi = lo;
    for (unsigned j = 0; j < 32; j += 8) {
        const auto x = vld1q_s16(samples + j), t = vld1q_s16(taps + j);
        lo = vmlal_s16(lo, vget_low_s16(x), vget_low_s16(t));
        hi = vmlal_s16(hi, vget_high_s16(x), vget_high_s16(t));
    }
    const auto sum = vaddq_s32(lo, hi);
    const auto pair = vadd_s32(vget_low_s32(sum), vget_high_s32(sum));
    return vget_lane_s32(vpadd_s32(pair, pair), 0);
}
}  // namespace fut::audio::vp
