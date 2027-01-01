#include "audio/vp/Vp.h"
#include "platform/vita/PcmRing.h"
#include "audio/Wav.h"
#include <cassert>
#include <cstdio>
#include <thread>

using namespace fut;
using namespace fut::audio::vp;

static void PcmParity(){
    static VpFrontEnd original,preloaded;
    static VpMemoryMap a,b;
    static Vp adpcm(original,a),pcm(preloaded,b);
    for(unsigned ch:{1u,2u}){
        std::vector<u8> source(36*ch*12);
        for(unsigned i=0;i<source.size();++i)source[i]=u8(i*29+3);
        std::vector<s16> decoded;
        assert(audio::DecodeData(0x69,ch,4,source,decoded));
        a.MapAt(0,source.data(),source.size());
        b.MapAt(0,reinterpret_cast<const u8*>(decoded.data()),decoded.size()*2);
        auto& v=original.MutableVoice(0);
        v.on=true;v.paused=false;
        v.r.fmt=0xa2000000u|(ch==2?1u<<27:0);
        v.r.bufEbo=767;v.r.bufLbo=12;
        v.r.vbin=32;
        v.r.vol[0]=0x200f300f;
        for(unsigned pitch:{0u,512u,4096u,4608u}){
            ++v.generation;
            v.r.pitch=pitch<<16;
            auto& w=preloaded.MutableVoice(0);
            w=v;
            w.r.fmt=(v.r.fmt&0xfffffff)|0x50000000u;
            Vp::Bins x{},y{};
            bool audible=false;
            for(unsigned n=0;n<80;++n){
                adpcm.RenderFrame(x);pcm.RenderFrame(y);
                assert(x==y&&adpcm.Position(0)==pcm.Position(0));
                for(auto sample:x[0])audible|=sample!=0;
            }
            assert(audible);
        }
        a.Unmap(0);b.Unmap(0);
    }
    std::puts("640 blocks: ADPCM and preloaded PCM identical");
}
int main() {
    PcmParity();
    vita_audio::PcmRing ring;
    ring.head=ring.tail=0xfffffe00u;
    std::array<float,4096> block{};
    assert(ring.push(block.data(),4096)&&!ring.push(block.data(),1));
    assert(ring.pop(block.data(),4096)==4096&&!ring.pop(block.data(),1));
    constexpr unsigned samplesToSend=2000000;
    std::thread writer([&]{
        float input[512];
        for(unsigned i=0;i<samplesToSend;){
            const auto n=std::min(512u,samplesToSend-i);
            for(unsigned j=0;j<n;++j)input[j]=float(i+j);
            if(ring.push(input,n))i+=n;
            else std::this_thread::yield();
        }
    });
    for(unsigned i=0;i<samplesToSend;){
        unsigned got=ring.pop(block.data(),733);
        for(unsigned j=0;j<got;++j)assert(block[j]==float(i+j));
        i+=got;
        if(!got)std::this_thread::yield();
    }
    writer.join();
    assert(!ring.ready());
    std::puts("PCM ring: 2M samples, wrap, full and empty passed");
    static VpFrontEnd fe;
    static VpMemoryMap a,b;
    static Vp reference(fe,a), split(fe,b);
    VpNotifierMemory n0,n1;
    reference.SetNotifiers(&n0);
    split.SetNotifiers(&n1);
    unsigned jobs=0;
    split.SetMixer([](void* owner,void (*mix)(void*,unsigned),void* data) {
        ++*static_cast<unsigned*>(owner);
        std::thread worker(mix,data,1);
        mix(data,0);
        worker.join();
    },&jobs);
    std::array<u8,4096> samples{};
    for(unsigned i=0;i<samples.size();++i)samples[i]=u8(i*13+17);
    a.MapAt(0,samples.data(),samples.size());
    b.MapAt(0,samples.data(),samples.size());
    fe.Write(pio::kHrir,0x18084022);
    fe.Write(pio::kSslSegmentOffset,2048);
    fe.Write(pio::kSslSegmentLength,37|(1u<<16));
    for(unsigned i=0;i<16;++i) {
        auto& v=fe.MutableVoice(i);
        v.on=true; v.paused=false; v.generation=1;
        v.r.fmt=((i%3)<<30) | (i%2?1u<<27:0u) | (i!=3?1u<<25:0u);
        v.r.vol[0]=0x200f300f;
        v.r.vbin=i|((i+1)<<5);
        v.r.bufBase=i*64;
        v.r.bufEbo=210;
        v.r.bufLbo=14;
        v.r.pitch=(i*64)<<16;
        if(i%3==0){v.r.hrtf=0;v.r.misc=3<<16;v.r.fcb=0x20403040;}
        if(i==5||i==9){v.r.fmt=kFmtStream;v.r.ssl[0]=1;}
    }
    Vp::Bins r{},s{};
    bool audible=false,interrupt=false;
    for(unsigned f=0;f<120;++f) {
        if(f==22)for(unsigned i=4;i<16;++i)fe.MutableVoice(i).paused=true;
        if(f==29)for(unsigned i=4;i<16;++i)fe.MutableVoice(i).paused=false;
        if(f==42){++fe.MutableVoice(3).generation;fe.MutableVoice(3).paused=true;}
        if(f==45)fe.MutableVoice(3).paused=false;
        if(f==60){a.Unmap(0);b.Unmap(0);}
        if(f==62){a.MapAt(0,samples.data(),2048);b.MapAt(0,samples.data(),2048);}
        const unsigned count=f%3?10:32;
        reference.RenderFrame(r,count);
        Vp::Bins r2{},s2{};
        reference.RenderFrame(r2,count);
        split.RenderPair(s,s2,count);
        assert(r2==s2&&reference.Frames()==split.Frames());
        assert(r==s);
        for(auto x:s[1])audible|=x!=0;
        const bool irq=reference.TakeInterrupt();
        assert(irq==split.TakeInterrupt());
        interrupt|=irq;
        for(unsigned i=0;i<16;++i){
            assert(reference.Position(i)==split.Position(i));
            assert(reference.Ended(i)==split.Ended(i));
            assert(n0.Status(i,0)==n1.Status(i,0));
        }
    }
    assert(audible && interrupt && jobs>90 && jobs<120);
    std::printf("240 matching mixer blocks, %u pairs split across two threads\n",jobs);
}
