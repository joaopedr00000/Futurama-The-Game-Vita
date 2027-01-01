#pragma once
#include "platform/vita/BenchmarkConfig.h"
#include "game/input/Pad.h"
#include <vector>
#include <array>
namespace fut::vita_bench {
// Repeatable controller route for measuring changing views. Use normal
// collisions, level triggers and movement. Some levels constrain the camera.
inline input::GamepadState Explore(unsigned i) {
    input::GamepadState p{};
    if (i < 105) p.thumbLX = 30000;
    else if (i < 260) p.thumbLY = 30000;
    else if (i < 370) { p.thumbLX = -28000; p.thumbLY = 12000; }
    else if (i < 480) p.thumbRX = 24000;
    else if (i < 660) { p.thumbLY = 30000; p.thumbRX = -10500; }
    else if (i < 800) { p.thumbLX = -17000; p.thumbLY = -22000; }
    else p.thumbRX = -23000;
    for (unsigned tick : {60u, 190u, 315u, 560u, 728u})
        if (i >= tick && i < tick+8) p.analog[1] = 255;
    return p;
}
class Route {
    static constexpr unsigned warmup=120, length=900;
    std::vector<input::GamepadState> samples;
    input::GamepadState result{};
    bool valid_=true,finished_=false;
    unsigned ticks_=0;
    char routePath[128]{};
public:
    Route(){Reset();}
    void Reset(){
        samples.clear();result={};valid_=true;finished_=false;ticks_=0;
        if(!config.enabled)return;
        std::snprintf(routePath,sizeof routePath,"ux0:data/futurama/route_%s.bin",config.level);
        samples.reserve(length);
        if(!std::strcmp(config.mode,"scripted")){
            // Prefer a user-recorded route, if it passes the existing format checks.
            if(HasFile(routePath))std::strcpy(config.mode,"replay");
        }
        if(!std::strcmp(config.mode,"replay")){
            auto* f=std::fopen(routePath,"rb");if(!f){valid_=false;return;}
            unsigned magic=0,n=0;
            valid_=std::fread(&magic,sizeof magic,1,f)==1&&magic==0x46525432&&std::fread(&n,sizeof n,1,f)==1&&n==length;
            if(valid_){samples.resize(n);valid_=std::fread(samples.data(),sizeof(input::GamepadState),n,f)==n;}
            std::fclose(f);
        }
    }
    bool Valid()const{return valid_;}
    bool Measuring()const{return config.enabled&&ticks_>=warmup&&!finished_;}
    bool Done()const{return finished_;}
    unsigned Ticks()const{return ticks_;}
    const input::GamepadState* Poll(const input::GamepadState& physical,bool playing){
        if(!config.enabled||!playing)return &physical;
        result={};
        if(finished_)return &result;
        if(ticks_>=warmup){
            const unsigned i=ticks_-warmup;
            if(!std::strcmp(config.mode,"record")){result=physical;samples.push_back(result);}
            else if(!std::strcmp(config.mode,"explore"))result=Explore(i);
            else if(!std::strcmp(config.mode,"pilot"))result=physical;
            else if(!std::strcmp(config.mode,"replay")&&i<samples.size())result=samples[i];
            else if(!std::strcmp(config.mode,"scripted")){
                // Fixed tick-indexed local camera/movement probe, not AI navigation.
                // No attack, interaction or menu buttons, no teleportation.
                if(i>=120&&i<240)result.thumbLX=12000;
                else if(i>=300&&i<420)result.thumbLX=-12000;
                else if(i>=480&&i<600)result.thumbLY=12000;
                else if(i>=660&&i<780)result.thumbLY=-12000;
            }
        }
        if(++ticks_>=warmup+length)finished_=true;
        return &result;
    }
    bool Save(){
        if(!finished_||std::strcmp(config.mode,"record"))return true;
        if(samples.size()!=length)return false;
        auto* f=std::fopen(routePath,"wb");if(!f)return false;
        const unsigned magic=0x46525432,n=length;
        bool ok=std::fwrite(&magic,sizeof magic,1,f)==1&&std::fwrite(&n,sizeof n,1,f)==1&&std::fwrite(samples.data(),sizeof(input::GamepadState),n,f)==n;
        return std::fclose(f)==0&&ok;
    }
};
}
