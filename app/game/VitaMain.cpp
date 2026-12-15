// Native Vita entry point: the original game App, not a separate launcher.
#include "core/Types.h"
#include "core/XbeImage.h"
#include "core/memory/MemoryManager.h"
#include "core/fs/Vfs.h"
#include "engine/ni/ScreenCanvas.h"
#include "game/app/App.h"
#include "game/app/Contexts.h"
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
#include <cstdint>
#include <malloc.h>
#include <system_error>
#include <exception>
#include <new>

// VitaSDK exports the SceAppMgr stub; the public header omits this function.
extern "C" int sceAppMgrGrowMemory(SceSize size, int killMiniApps);

extern "C" { unsigned int _newlib_heap_size_user = 224 * 1024 * 1024; }
using namespace fut;
namespace {
const char* stage = "entry";
void Stage(const char* s) { stage=s; std::fprintf(stderr,"[boot][bottleneck unknown] %s\n",s); }
constexpr const char* root = "ux0:data/futurama";
constexpr u64 kFrameUs = 1000000 / 30;
constexpr u64 kRamBudget = 381ull * 1024 * 1024;
constexpr u64 kVmemBudget = 112ull * 1024 * 1024;
// Monotonic wall clock; the engine retains its own original fixed simulation step.
u64 NowUs() { return sceKernelGetProcessTimeWide(); }
void WaitUntil(u64 deadline) {
    while (true) {
        const u64 now = NowUs();
        if (now >= deadline) return;
        const u64 left = deadline - now;
        // Sleep instead of spending a full core on a spin loop.
        sceKernelDelayThread(static_cast<unsigned int>(left > 2000 ? left - 500 : left));
    }
}
void LogMemory(const char* phase) {
    static u64 peakHeap = 0;
    const auto heap = mallinfo();
    const u64 used = static_cast<unsigned int>(heap.uordblks);
    peakHeap = std::max(peakHeap, used);
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof(info);
    const int ret = sceKernelGetFreeMemorySize(&info);
    if (ret >= 0)
        std::fprintf(stderr, "[RAM-bound][sample; pressure not established] %s heap_used=%llu KiB heap_sample_peak=%llu KiB USER_RW_free=%u KiB PHYCONT_free=%u KiB target=%llu MiB\n",
            phase, (unsigned long long)(used/1024), (unsigned long long)(peakHeap/1024),
            unsigned(info.size_user/1024), unsigned(info.size_phycont/1024), (unsigned long long)(kRamBudget/1048576));
    else
        std::fprintf(stderr, "[RAM-bound][unknown] %s free-memory query failed=0x%08X\n", phase, unsigned(ret));
    if (ret >= 0)
        std::fprintf(stderr, "[VMEM-bound][sample; pressure not established] %s CDRAM_free=%u KiB allocation_target=%llu MiB\n",
            phase, unsigned(info.size_cdram/1024), (unsigned long long)(kVmemBudget/1048576));
}

// Sample the existing session without driving the loader or changing the boot path.
void LogProgress(const game::app::App& app) {
    const auto* context = app.Current();
    if (!context) return;
    const auto* loaded = context == app.ingame ? app.ingame->Level() : nullptr;
    if (!loaded || !loaded->session || !loaded->level) {
        std::fprintf(stderr, "[boot] context=%s frame=%d\n", context->name.c_str(), int(app.frame));
        return;
    }
    const auto& session = *loaded->session;
    const auto& level = *loaded->level;
    const auto* request = session.SessionRequest();
    const bool missing = request && request->state == stream::State::Missing;
    std::fprintf(stderr, "[boot] context=%s level=%s kind=%d stages=%u ready=%d player=%d play_s=%.2f missing=%s\n",
        context->name.c_str(), level.name.c_str(), int(session.kind), unsigned(level.stages.size()),
        int(session.IsReady()), int(level.player != nullptr), double(session.playSeconds2),
        missing && request->path ? request->path->c_str() : "-");
}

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
int main() try {
    sceIoMkdir(root,0777);
    sceIoMkdir("ux0:data/futurama/saves",0777);
    std::freopen("ux0:data/futurama/boot.log","w",stderr);
    std::setvbuf(stderr,nullptr,_IONBF,0);
    std::fprintf(stderr,"Futurama native ARM 00.04; target 30 FPS; newlib heap 224 MiB\n");
    // SFO requests 365 MiB. DMR may grant 16 MiB more; never terminate mini apps.
    Stage("DMR optional request");
    const int grow = sceAppMgrGrowMemory(16u * 1024 * 1024, 0);
    if (grow < 0) std::fprintf(stderr,"[RAM-bound][budget request refused; no allocation failure] continuing at SFO budget; check DMR on supported firmware\n");
    std::fprintf(stderr,"[RAM-bound][budget request; pressure not established] DMR +16 MiB result=0x%08X; 381 MiB is a target, not a measured total\n",unsigned(grow));
    mem::SetHeapSize(64u * 1024 * 1024);
    LogMemory("startup");
    std::fprintf(stderr,"[CPU-bound][configuration; bottleneck unknown] CPU=%d MHz BUS=%d MHz target CPU=500 MHz; clocks are user-controlled\n",
        scePowerGetArmClockFrequency(),scePowerGetBusClockFrequency());
    std::fprintf(stderr,"[GPU-bound][configuration; bottleneck unknown] GPU=%d MHz target GPU=222 MHz\n",scePowerGetGpuClockFrequency());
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
    Stage("NiXBoxRenderer construction");
    render::nixbox::NiXBoxRenderer renderer(device);
    Stage("save storage construction");
    game::app::HostSaveStorage saves(std::filesystem::path("ux0:data/futurama/saves"));
    saves.readDisc=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
    platform::SdlSoundBackend::Options audioOptions;
    audioOptions.stepStatus=true;
    Stage("SDL sound construction");
    platform::SdlSoundBackend soundBackend(audioOptions);
    Stage("SDL audio init");
    const bool offline=!soundBackend.Init();
    if(offline) soundBackend.InitOffline();
    Stage("audio effects image");
    { std::vector<u8> data; if(vfs.ReadFile("xbox/dsstdfx.bin",data)) soundBackend.SetEffectsImage(data); }
    Stage("audio XBE tables");
    soundBackend.LoadXbeTables(xbeFile);
    Stage("movie construction");
    platform::MovieService movies(vfs,&soundBackend,xbeFile);
    Stage("XboxSound construction");
    sound::XboxSound sound(&soundBackend,[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);});
    input::GamepadState pad{};
    game::app::AppServices sv;
    sv.readFile=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
    sv.streamFile=sv.readFile; sv.sound=&sound; sv.movies=&movies;
    sv.readPad=[&](u32 port)->const input::GamepadState*{return port==0?&pad:nullptr;};
    sv.deviceChanges=[](u32& ins,u32& rem){ins=rem=0;return false;};
    sv.renderer=&renderer;sv.saves=&saves;sv.qpf=SDL_GetPerformanceFrequency();sv.pal=vfs.IsPal();
    Stage("app font");
    text::CreateAppFont(sv.readFile);
    Stage("App construction");
    game::app::App app(sv);
    const u64 base=SDL_GetPerformanceCounter();
    app.qpc=0;
    Stage("App::Init");
    if(!app.Init(nullptr)) return Fail("App::Init failed");
    std::fprintf(stderr,"App::Init completed\n");
    std::vector<s32> dropped;
    LogMemory("App::Init");
    u64 next = NowUs(), report = next, worst = 0, sum = 0, audioWorst = 0;
    unsigned frames = 0, misses = 0, steps = 0, remainder = 0;
    Stage("game frame loop");
    for(s32 f=0;;++f) {
        const u64 start = NowUs();
        pad=ReadPad(); app.frame=f; app.qpc=SDL_GetPerformanceCounter()-base;
        const auto* previous = app.Current();
        if(!app.Frame()) break;
        if(f==0 || previous!=app.Current()) LogProgress(app);
        if(f==0) std::fprintf(stderr,"First game frame completed\n");
        const u64 audioStart=NowUs();
        if(offline) { dropped.clear(); soundBackend.RenderFrames(25*app.lastSteps,dropped); }
        const u64 end=NowUs();
        if(offline) audioWorst=std::max(audioWorst,end-audioStart);
        const u64 work=end-start;
        worst=std::max(worst,work); sum+=work; ++frames; steps+=app.lastSteps;
        if(work>kFrameUs) ++misses;
        // Fractional carry avoids 1/3 us drift. Never render catch-up bursts after slow frames.
        next += kFrameUs;
        remainder += 1000000 % 30;
        if(remainder>=30) { ++next; remainder-=30; }
        if(end>next) { next=end; remainder=0; }
        WaitUntil(next);
        const u64 now=NowUs();
        if(now-report>=2000000) {
            const double fps=double(frames)*1000000.0/double(now-report);
            std::fprintf(stderr,"[CPU-bound][GPU-bound][unattributed wall time] fps=%.2f app_frame_mean=%.2f ms max=%.2f ms over_budget=%u/%u sim_steps=%u; includes graphics waits, no per-core or GPU attribution\n",
                fps,double(sum)/frames/1000.0,double(worst)/1000.0,misses,frames,steps);
            if(offline) std::fprintf(stderr,"[CPU-bound][offline audio work; not callback] max=%.3f ms\n",double(audioWorst)/1000.0);
            if(app.Current()==app.ingame) LogProgress(app);
            LogMemory("runtime");
            report=now; worst=sum=audioWorst=0; frames=misses=steps=0;
        }
    }
    return 0;
} catch (const std::system_error& e) {
    std::fprintf(stderr,"[CPU-bound][exception; bottleneck unknown] stage=%s category=%s code=%d what=%s\n",stage,e.code().category().name(),e.code().value(),e.what());
    return 2;
} catch (const std::bad_alloc& e) {
    std::fprintf(stderr,"[RAM-bound][allocation failed] stage=%s %s\n",stage,e.what());
    LogMemory(stage);
    return 3;
} catch (const std::exception& e) {
    std::fprintf(stderr,"[boot][exception; bottleneck unknown] stage=%s %s\n",stage,e.what());
    return 4;
}
