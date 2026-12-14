// Native Vita entry point: the original game App, not a separate launcher.
#include "core/Types.h"
#include "core/XbeImage.h"
#include "core/memory/MemoryManager.h"
#include "core/fs/Vfs.h"
#include "engine/ni/ScreenCanvas.h"
#include "game/app/App.h"
#include "game/app/SaveStorage.h"
#include "game/sound/GameSound.h"
#include "game/text/TextObject.h"
#include "platform/sdl/MovieService.h"
#include "platform/sdl/SdlSoundBackend.h"
#include "render/nixbox/NiXBoxRenderer.h"
#include "render/xd3d/D3D11Device.h"
#include <vitasdk.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

extern "C" { unsigned int _newlib_heap_size_user = 224 * 1024 * 1024; }
using namespace fut;
namespace {
constexpr const char* root = "ux0:data/futurama";
input::GamepadState ReadPad() {
    SceCtrlData p{};
    input::GamepadState s{};
    if (sceCtrlPeekBufferPositive(0, &p, 1) <= 0) return s;
    auto b = [&](unsigned m) { return (p.buttons & m) != 0; };
    s.buttons = (b(SCE_CTRL_UP)?1:0)|(b(SCE_CTRL_DOWN)?2:0)|(b(SCE_CTRL_LEFT)?4:0)|
                (b(SCE_CTRL_RIGHT)?8:0)|(b(SCE_CTRL_START)?16:0)|(b(SCE_CTRL_SELECT)?32:0);
    s.analog[0] = b(SCE_CTRL_CROSS)?255:0;
    s.analog[1] = b(SCE_CTRL_CIRCLE)?255:0;
    s.analog[2] = b(SCE_CTRL_SQUARE)?255:0;
    s.analog[3] = b(SCE_CTRL_TRIANGLE)?255:0;
    s.analog[6] = b(SCE_CTRL_LTRIGGER)?255:0;
    s.analog[7] = b(SCE_CTRL_RTRIGGER)?255:0;
    // Select + shoulder supplies the original Xbox White/Black buttons.
    if (b(SCE_CTRL_SELECT)) {
        s.analog[5]=s.analog[6]; s.analog[4]=s.analog[7];
        if(s.analog[4]||s.analog[5]) { s.analog[6]=s.analog[7]=0; s.buttons &= ~32u; }
    }
    auto axis=[](int a){return s16(std::clamp((a-128)*256,-32768,32767));};
    s.thumbLX=axis(p.lx); s.thumbLY=axis(255-p.ly);
    s.thumbRX=axis(p.rx); s.thumbRY=axis(255-p.ry);
    return s;
}
int Fail(const std::string& s) { std::fprintf(stderr,"BOOT ERROR: %s\n",s.c_str()); return 1; }
}
int main() {
    sceIoMkdir(root,0777);
    sceIoMkdir("ux0:data/futurama/saves",0777);
    std::freopen("ux0:data/futurama/boot.log","w",stderr);
    std::setvbuf(stderr,nullptr,_IONBF,0);
    std::fprintf(stderr,"Futurama native ARM boot; newlib heap 224 MiB\n");
    mem::SetHeapSize(64u * 1024 * 1024);
    SceKernelFreeMemorySizeInfo memInfo{};
    memInfo.size=sizeof(memInfo);
    if(sceKernelGetFreeMemorySize(&memInfo)>=0)
        std::fprintf(stderr,"Free system memory after startup: USER_RW=%u KiB, CDRAM=%u KiB, PHYCONT=%u KiB\n",
            unsigned(memInfo.size_user/1024),unsigned(memInfo.size_cdram/1024),unsigned(memInfo.size_phycont/1024));
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(166);
    scePowerSetGpuClockFrequency(222);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    fs::Vfs vfs;
    std::string error;
    std::vector<u8> xbeData;
    bool mounted=false;
    for (const char* path : {"ux0:data/futurama/game.iso","ux0:data/futurama/game","ux0:data/futurama"}) {
        std::fprintf(stderr,"Trying %s\n",path);
        if(vfs.Open(path,error)&&vfs.ReadFile("default.xbe",xbeData)&&xbe::LoadGameImage(std::move(xbeData),&error)) {
            mounted=true; break;
        }
        std::fprintf(stderr,"Rejected: %s\n",error.c_str());
    }
    if(!mounted) return Fail("Copy your Xbox NTSC-U/PAL game.iso or extracted game directory to ux0:data/futurama/");
    std::fprintf(stderr,"Game archives and XBE validated\n");
    const auto& xbeFile=xbe::GameImage().Bytes();
    render::xd3d::D3D11Device device;
    device.SetCanvasSize(640,480);
    if(!device.Init(nullptr,960,544,error)) return Fail(error);
    std::fprintf(stderr,"vitaGL initialized\n");
    render::nixbox::NiXBoxRenderer renderer(device);
    game::app::HostSaveStorage saves(std::filesystem::path("ux0:data/futurama/saves"));
    saves.readDisc=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
    platform::SdlSoundBackend::Options audioOptions;
    audioOptions.stepStatus=true;
    platform::SdlSoundBackend soundBackend(audioOptions);
    const bool offline=!soundBackend.Init();
    if(offline) soundBackend.InitOffline();
    { std::vector<u8> data; if(vfs.ReadFile("xbox/dsstdfx.bin",data)) soundBackend.SetEffectsImage(data); }
    soundBackend.LoadXbeTables(xbeFile);
    platform::MovieService movies(vfs,&soundBackend,xbeFile);
    sound::XboxSound sound(&soundBackend,[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);});
    input::GamepadState pad{};
    game::app::AppServices sv;
    sv.readFile=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
    sv.streamFile=sv.readFile; sv.sound=&sound; sv.movies=&movies;
    sv.readPad=[&](u32 port)->const input::GamepadState*{return port==0?&pad:nullptr;};
    sv.deviceChanges=[](u32& ins,u32& rem){ins=rem=0;return false;};
    sv.renderer=&renderer;sv.saves=&saves;sv.qpf=SDL_GetPerformanceFrequency();sv.pal=vfs.IsPal();
    text::CreateAppFont(sv.readFile);
    game::app::App app(sv);
    const u64 base=SDL_GetPerformanceCounter();
    app.qpc=0;
    if(!app.Init(nullptr)) return Fail("App::Init failed");
    std::fprintf(stderr,"App::Init completed\n");
    std::vector<s32> dropped;
    for(s32 f=0;;++f) {
        pad=ReadPad(); app.frame=f; app.qpc=SDL_GetPerformanceCounter()-base;
        if(!app.Frame()) break;
        if(f==0) std::fprintf(stderr,"First game frame completed\n");
        if(offline) { dropped.clear(); soundBackend.RenderFrames(25*app.lastSteps,dropped); }
    }
    return 0;
}
