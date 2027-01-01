#pragma once
#include "audio/vp/Vp.h"
#include <algorithm>

namespace fut::platform {

// One block of lookahead (0.67 ms). Ramp both ears together before a
// transient and recover slowly. Quiet blocks pass through at unity gain.
struct StereoLimiter {
    std::array<s32,64> pending{};
    float gain=1, ceiling=1;
    bool Push(const audio::vp::Vp::Bins& b,s32* out){
        std::array<s32,64> next;
        s32 peak=0;
        for(unsigned i=0;i<32;++i){
            for(unsigned c=0;c<2;++c){
                const s32 v=b[c][i]+b[6+c][i]+((b[2][i]+b[4+c][i]+b[8+c][i])*45>>6);
                next[2*i+c]=v;
                peak=std::max(peak,std::abs(v));
            }
        }
        constexpr s32 max=0x7fffff;
        const float limit=peak>max?float(max)/peak:1.f;
        const float target=std::min({ceiling,limit,gain+.008f});
        const float step=(target-gain)/32.f;
        for(unsigned i=0;i<32;++i){
            const float g=gain+step*float(i+1);
            for(unsigned c=0;c<2;++c)
                out[2*i+c]=std::clamp(s32(pending[2*i+c]*g),-max-1,max);
        }
        pending=next;gain=target;ceiling=limit;
        return peak>max;
    }
};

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
