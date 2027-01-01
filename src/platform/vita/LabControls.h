#pragma once
#include "game/input/Pad.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
namespace fut::vita_lab {
// Consume every R edge, including during loading, so holding R cannot
// queue another transition when the next session becomes ready.
struct LabButton {
    bool down=false;
    bool Press(bool pressed,bool ready){
        const bool edge=pressed&&!down;
        down=pressed;
        return edge&&ready;
    }
};
struct NextLevelButton : LabButton {
    const char* Poll(bool pressed,bool ready,const std::vector<std::string>& levels,const std::string& current,bool wrap=false){
        if(!Press(pressed,ready))return nullptr;
        for(size_t i=0;i+1<levels.size();++i)
            if(levels[i]==current)return levels[i+1].c_str();
        if(wrap&&levels.size()>1&&levels.back()==current)return levels.front().c_str();
        return nullptr;
    }
};
struct ManualControls {
    NextLevelButton next;
    LabButton weapons;
    struct Action { const char* level; bool grant; };
    Action Poll(input::GamepadState& pad,bool playing,bool ready,
                const std::vector<std::string>& levels,const std::string& current){
        const bool left=pad.analog[6]!=0,right=pad.analog[7]!=0;
        const bool eligible=playing&&ready&&!(pad.buttons&48);
        const char* target=next.Poll(right,eligible,levels,current,true);
        const bool grant=weapons.Press(left,eligible&&!right);
        // Consume raw shoulder edges even during a chord or a load. Releasing
        // Select before R must not skip a level at the end of a shot.
        if(playing){
            if((pad.buttons&32)&&(left||right))pad.buttons&=~32u;
            else pad.analog[6]=pad.analog[7]=0;
        }
        return {target,grant};
    }
};
struct Stick { float x=0,y=0; };
// Solve world direction = forward * Y + right * X, even for skew camera axes.
inline Stick CameraStick(float dx,float dz,float ax,float az,float bx,float bz,float speed){
    const float det=ax*bz-az*bx;
    if(std::fabs(det)<=0.05f)return {};
    const float sy=(dx*bz-dz*bx)/det, sx=(ax*dz-az*dx)/det;
    const float norm=std::max(1.f,std::sqrt(sx*sx+sy*sy));
    return {sx/norm*speed,sy/norm*speed};
}
inline bool ApplyButton(input::GamepadState& pad,unsigned b){
    if(b>=16)return false;
    constexpr unsigned digital[]={4,8,1,2,0,0,0,0,0,0,16,32,64,128,0,0};
    constexpr unsigned analog[]={99,99,99,99,2,1,3,0,6,7,99,99,99,99,5,4};
    if(digital[b])pad.buttons|=digital[b];
    else if(analog[b]<8)pad.analog[analog[b]]=255;
    return true;
}
// A non-negative penalty retains the admissibility of the Euclidean A* heuristic.
constexpr float FailedEdgePenalty(unsigned failures){return 20.f*float(std::min(5u,failures));}
inline bool GapJump(bool grounded,bool landing,bool climbing,float rise,float distance,unsigned attempts,unsigned long long elapsed){
    return grounded&&landing&&!climbing&&rise>=-1.5f&&rise<=1.0f&&distance>=1.0f&&distance<=4.0f&&attempts<2&&elapsed>1500000;
}
inline bool StepJump(bool grounded,bool supportedAhead,bool climbing,float rise,float length,unsigned attempts,unsigned long long elapsed){
    return grounded&&supportedAhead&&!climbing&&rise>0.6f&&length<4.f&&length>0.35f&&!attempts&&elapsed>1500000;
}
}
