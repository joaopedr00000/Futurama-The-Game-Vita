#pragma once
namespace fut::vita_input {
inline bool invertOrbit=false;
// Game thread only. Count simulation ticks, including attempts with no target.
struct LockStats {
    unsigned held=0, character=0, object=0;
    void Observe(bool locked,bool hasTarget,bool characterTarget){
        ++held;
        if(locked&&hasTarget)++(characterTarget?character:object);
    }
};
inline LockStats lockStats;
// Do not start a lock-on with a trigger carried across a level load.
struct LoadTrigger {
    bool blocked=false;
    bool Filter(bool down,bool loading){
        blocked=down&&(loading||blocked);
        return down&&!blocked;
    }
};
// Several simulation ticks can share one presentation timestamp. Consume
// elapsed time only at render, but take the button edge on the first tick.
struct DeathScreen {
    unsigned long long last=0;
    unsigned long long FrameTicks(unsigned long long now){
        const auto elapsed=now-last;
        last=now;
        return elapsed;
    }
    static constexpr bool Accept(int state,bool cross,bool start){
        return state==1&&(cross||start);
    }
};
constexpr float Pitch(float y,bool aiming,bool invert){
    return aiming||invert ? -y : y;
}
}
