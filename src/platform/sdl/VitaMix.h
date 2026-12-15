#pragma once
#include "audio/vp/Vp.h"
#include <algorithm>

namespace fut::platform {

// Keep the VP (including pitch, HRTF, stream notifiers and headroom). Mix its
// signed 24-bit bins directly instead of interpreting the Xbox DSP at 1500 Hz.
// 6/8 are the left ear, 7/9 the right. Bin 10 is the omitted room effect.
inline void MixVita(const audio::vp::Vp::Bins& bins, s32* dst, u32 channels) {
    auto limit = [](s32 v) { return std::clamp(v, -0x800000, 0x7fffff); };
    for (u32 i = 0; i < audio::vp::Vp::kFrame; ++i) {
        const s32 left = bins[0][i] + bins[6][i], right = bins[1][i] + bins[7][i];
        const s32 rearL = bins[4][i] + bins[8][i], rearR = bins[5][i] + bins[9][i];
        if (channels == 6) {
            *dst++ = limit(left);
            *dst++ = limit(right);
            *dst++ = bins[2][i];
            *dst++ = bins[3][i];
            *dst++ = limit(rearL);
            *dst++ = limit(rearR);
        } else {
            // Fold centre and rear channels into stereo at approximately -3 dB.
            *dst++ = limit(left + ((bins[2][i] + rearL) * 45 >> 6));
            *dst++ = limit(right + ((bins[2][i] + rearR) * 45 >> 6));
        }
    }
}
}  // namespace fut::platform
