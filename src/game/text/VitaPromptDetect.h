#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <string_view>
namespace fut::text {
// Identify only highly saturated, approximately circular Xbox face-button art.
// Ordinary letters and ambiguous candidates must never be replaced automatically.
inline int XboxFaceGlyph(const uint8_t* rgba,unsigned stride,unsigned w,unsigned h) {
    if(!rgba||w<8||h<8||w>128||h>128)return -1;
    std::array<unsigned,4> counts{};
    unsigned colored=0, opaque=0,minx=w,miny=h,maxx=0,maxy=0;
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
        const auto* p=rgba+4*(size_t(y)*stride+x);
        if(p[3]<100)continue;
        ++opaque;
        const int r=p[0],g=p[1],b=p[2];
        if(std::max({r,g,b})-std::min({r,g,b})<65)continue;
        int k=-1;
        if(g>=r+45&&g>=b+45)k=0; // A green
        else if(r>=g+45&&r>=b+45)k=1; // B red
        else if(b>=r+45&&b>=g+35)k=2; // X blue
        else if(r>=b+65&&g>=b+65&&r>=100&&g>=100&&std::abs(r-g)<95)k=3; // Y yellow
        if(k<0)continue;
        ++counts[k];++colored;
        minx=std::min(minx,x);miny=std::min(miny,y);maxx=std::max(maxx,x);maxy=std::max(maxy,y);
    }
    if(!colored||colored*100<w*h*15||colored*100<opaque*40)return -1;
    const unsigned bw=maxx-minx+1,bh=maxy-miny+1;
    if(bw<7||bh<7||bw*100<bh*72||bh*100<bw*72)return -1;
    if(colored*100<bw*bh*42||colored*100>bw*bh*94)return -1;
    const auto it=std::max_element(counts.begin(),counts.end());
    if(*it*100<colored*92)return -1;
    return int(it-counts.begin());
}
inline constexpr std::array<std::string_view,4> XboxFaceNames{"a","b","x","y"};
}

namespace fut::text {
// Latin1 NTSC control row, verified against the exported 512x256 atlas.
// The small Y/X/A/B series has a different order from the large one.
inline constexpr std::array<std::string_view,10> RetailIcons{
    "a","b","x","y","white","black","y","x","a","b"};
template<class Table> bool RetailPromptRow(const Table& t){
    constexpr unsigned x[]={225,250,275,301,326,354,382,416,440,471};
    constexpr unsigned w[]={23,23,24,23,26,26,32,22,29,23};
    if(t.uScale!=512||t.vScale!=256)return false;
    for(unsigned i=0;i<RetailIcons.size();++i){
        const auto c=char16_t(16+i);
        if(t.X(c)!=x[i]||t.Y(c)!=235||t.Width(c)!=w[i]||t.Height(c)!=21)return false;
    }
    return true;
}
}
