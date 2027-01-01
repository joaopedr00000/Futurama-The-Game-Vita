#pragma once
#include <array>
#include <atomic>
#include <cstring>
#include <algorithm>
namespace fut::vita_audio {
struct PcmRing {
    static constexpr unsigned capacity=4096;
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::array<float,capacity> data{};
    std::atomic<unsigned> head{0},tail{0};
    unsigned ready() const {
        return head.load(std::memory_order_acquire)-tail.load(std::memory_order_acquire);
    }
    bool push(const float* src,unsigned n){
        const unsigned h=head.load(std::memory_order_relaxed);
        if(n>capacity-(h-tail.load(std::memory_order_acquire)))return false;
        const unsigned pos=h&(capacity-1),first=std::min(n,capacity-pos);
        std::memcpy(data.data()+pos,src,first*sizeof(float));
        std::memcpy(data.data(),src+first,(n-first)*sizeof(float));
        head.store(h+n,std::memory_order_release);
        return true;
    }
    unsigned pop(float* dst,unsigned n){
        const unsigned t=tail.load(std::memory_order_relaxed);
        n=std::min(n,head.load(std::memory_order_acquire)-t);
        const unsigned pos=t&(capacity-1),first=std::min(n,capacity-pos);
        std::memcpy(dst,data.data()+pos,first*sizeof(float));
        std::memcpy(dst+first,data.data(),(n-first)*sizeof(float));
        tail.store(t+n,std::memory_order_release);
        return n;
    }
};
}
