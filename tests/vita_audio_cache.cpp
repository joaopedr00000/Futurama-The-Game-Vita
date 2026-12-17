#include "audio/vp/Vp.h"
#include <cassert>
#include <cstdio>
using namespace fut;
int main(){
    audio::vp::VpMemoryMap m;
    const u8 a[]={1,2,3,4,5,6}, b[]={7,8}, c[]={9,10,11};
    u8 out[8]{};
    m.MapAt(100,a,6);
    assert(m.Read(101,out,2)&&out[0]==2&&out[1]==3);
    assert(m.Read(104,out,2)&&out[0]==5&&out[1]==6);
    assert(!m.Read(105,out,3)&&out[0]==6&&out[1]==0&&out[2]==0);
    m.MapAt(103,b,2);
    assert(m.Read(102,out,2)&&out[0]==3&&out[1]==4);
    assert(m.Read(103,out,2)&&out[0]==7&&out[1]==8);
    assert(!m.Read(105,out,1)&&out[0]==0);
    m.Unmap(103);
    assert(m.Read(104,out,2)&&out[0]==5&&out[1]==6);
    m.MapAt(100,c,3);
    assert(m.Read(100,out,3)&&out[0]==9&&out[2]==11);
    m.Unmap(100);
    assert(!m.Read(100,out,2)&&out[0]==0&&out[1]==0);
    std::puts("Vita audio range cache: overlap, partial read and lifetime checks passed");
}
