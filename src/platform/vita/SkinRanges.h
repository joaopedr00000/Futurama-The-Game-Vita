#pragma once
#include <array>

namespace fut::vita_cpu {
// The worker still checks the vertex number in this interval: NTSC
// weights are not always sorted and a vertex can appear more than once.
struct WeightRange {
    unsigned first=0, end=0;
};
using WeightRanges=std::array<WeightRange,3>;
template<class Weight>
WeightRanges SplitWeights(const Weight* weights,unsigned size,unsigned vertices,unsigned lanes){
    WeightRanges ranges{};
    if(lanes>ranges.size())return ranges;
    for(unsigned lane=0;lane<lanes;++lane){
        const unsigned first=vertices*lane/lanes,end=vertices*(lane+1)/lanes;
        auto& r=ranges[lane];
        for(unsigned i=0;i<size;++i){
            const unsigned v=weights[i].vertex;
            if(v<first||v>=end)continue;
            if(!r.end)r.first=i;
            r.end=i+1;
        }
    }
    return ranges;
}
}
