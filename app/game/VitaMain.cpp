// Native Vita entry point: the original game App, not a separate launcher.
#include "core/Types.h"
#include "platform/vita/CpuProfile.h"
#include "platform/vita/CameraInput.h"
#include "platform/vita/PackWorker.h"
#include "platform/vita/Diagnostics.h"
#include "platform/vita/LogRetention.h"
#include "platform/vita/AsyncLog.h"
#include "platform/vita/FrameBudget.h"
#include "platform/vita/LabPilot.h"
#include "platform/vita/KeepAwake.h"
#include "platform/vita/BenchmarkRoute.h"
#include "platform/vita/CharacterShadow.h"
#include "core/XbeImage.h"
#include "core/memory/MemoryManager.h"
#include "core/fs/Vfs.h"
#include "engine/ni/ScreenCanvas.h"
#include "game/app/App.h"
#include "game/app/Contexts.h"
#include "game/app/Breakdown.h"
#include "game/app/MemoryCards.h"
#include "game/app/PauseMenu.h"
#include "game/input/VitaExtraButtons.h"
#include "game/app/SaveStorage.h"
#include "game/sound/GameSound.h"
#include "game/text/TextObject.h"
#include "platform/sdl/MovieService.h"
#include "platform/sdl/SdlSoundBackend.h"
#include "render/nixbox/NiXBoxRenderer.h"
#include "render/xd3d/D3D11Device.h"
#include <vitasdk.h>
#include <vitaGL.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>
#include <cstdint>
#include <malloc.h>
#include <cstring>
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
void CleanOldDiagnostics() {
    SceIoStat opt{};
    if (sceIoGetstat("ux0:data/futurama/keep_logs",&opt)>=0) {
        std::fprintf(stderr,"[logs][cleanup] disabled by keep_logs\n");
        return;
    }
    const SceUID dir=sceIoDopen(root);
    if (dir<0) { std::fprintf(stderr,"[logs][cleanup] open failed=0x%08X\n",unsigned(dir)); return; }
    std::vector<std::string> candidates;
    int rc=0;
    SceIoDirent entry{};
    while ((rc=sceIoDread(dir,&entry))>0) {
        if (SCE_S_ISREG(entry.d_stat.st_mode) && vita_logs::Obsolete(entry.d_name))
            candidates.emplace_back(entry.d_name);
        entry={};
    }
    sceIoDclose(dir);
    if (rc<0) { std::fprintf(stderr,"[logs][cleanup] scan failed=0x%08X; no files removed\n",unsigned(rc)); return; }
    unsigned removed=0, failed=0;
    for (const auto& name:candidates) {
        const std::string path=std::string(root)+"/"+name;
        SceIoStat stat{};
        if (sceIoGetstat(path.c_str(),&stat)<0 || !SCE_S_ISREG(stat.st_mode)) { ++failed; continue; }
        const int result=sceIoRemove(path.c_str());
        if (result>=0) ++removed;
        else { ++failed; std::fprintf(stderr,"[logs][cleanup] failed %s: 0x%08X\n",name.c_str(),unsigned(result)); }
    }
    std::fprintf(stderr,"[logs][cleanup] build=%04u removed=%u failed=%u\n",vita_logs::build,removed,failed);
}

constexpr u64 kRamBudget = 381ull * 1024 * 1024;
constexpr u64 kVmemBudget = 112ull * 1024 * 1024;
// Monotonic wall clock; the engine retains its own original fixed simulation step.
u64 NowUs() { return sceKernelGetProcessTimeWide(); }
void WaitUntil(u64 deadline) {
    while (true) {
        const u64 now = NowUs();
        if (now >= deadline) return;
        const u64 left = deadline - now;
        // Yield the core until the last half millisecond.
        // Slow frames never spin, and simulation time is unchanged.
        if(left>500)sceKernelDelayThread(static_cast<unsigned int>(left-500));
    }
}
void LogMemory(const char* phase) {
    const auto gameHeap=mem::GetStats();
    std::fprintf(stderr,"[diag][game_heap] phase=%s used=%u free=%u peak=%u low=%u high=%u (contained in host heap if allocated)\n",phase,gameHeap.bytesUsed,gameHeap.bytesFree,gameHeap.peakBytesUsed,gameHeap.lowCursor,gameHeap.highCursor);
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

// Kernel idle clocks include other processes. The mask does not demonstrate
// that this title has CapUnlocker or that every core is available to the game.
void LogCores() {
    static SceKernelSystemInfo previous{};
    static u64 start = 0;
    SceKernelSystemInfo info{};
    info.size = sizeof info;
    const u64 now = NowUs();
    if (sceKernelGetSystemInfo(&info) < 0) {
        std::fprintf(stderr, "[CPU-bound][system idle counters unavailable]\n");
        return;
    }
    if (start && now > start) {
        int busy[4] = {-1,-1,-1,-1}, low = 100, high = 0;
        for (unsigned i = 0; i < 4; ++i) {
            if (!(info.activeCpuMask & previous.activeCpuMask & (0x10000u << i))) continue;
            const auto idle = info.cpuInfo[i].idleClock;
            const auto last = previous.cpuInfo[i].idleClock;
            if (idle < last) continue;
            busy[i] = 100 - int(100 * std::min<u64>(idle - last, now - start) / (now - start));
            low = std::min(low, busy[i]);
            high = std::max(high, busy[i]);
        }
        std::fprintf(stderr, "[CPU-bound][system sample, game attribution unknown] mask=%x busy_pct=%d,%d,%d,%d imbalance_60pp=%d\n",
            unsigned(info.activeCpuMask), busy[0], busy[1], busy[2], busy[3], int(high-low >= 60));
    }
    previous = info;
    start = now;
}

void LogMainThread(){
    static u64 previous=0,last=0;
    SceKernelThreadInfo info{};info.size=sizeof info;
    const auto now=NowUs();
    const int rc=sceKernelGetThreadInfo(sceKernelGetThreadId(),&info);
    if(rc<0){std::fprintf(stderr,"[diag][main_thread] query_error=0x%X\n",unsigned(rc));return;}
    u64 clocks=0;
    static_assert(sizeof clocks==sizeof info.runClocks);
    std::memcpy(&clocks,&info.runClocks,sizeof clocks);
    if(last && clocks>=previous)std::fprintf(stderr,"[diag][main_thread] run_clock_delta=%llu interval_us=%llu cpu=%d last_cpu=%d preemptions=%u migrations=%d affinity=0x%X (raw kernel clocks, not GPU time)\n",(unsigned long long)(clocks-previous),(unsigned long long)(now-last),info.currentCpuId,info.lastExecutedCpuId,info.threadPreemptCount,info.changeCpuCount,unsigned(info.currentCpuAffinityMask));
    previous=clocks;last=now;
}
// Run-clock deltas for the tracked application threads. The SDK
// documents raw kernel clocks, not a portable conversion to microseconds.
// Record affinity and last core; no claim of total core utilization.
struct BenchThreadClocks {
    struct Sample {SceUID tid=-1;u64 clocks=0;int mask=0,lastCpu=-1;bool ok=false;};
    std::array<Sample,6> prev{};
    u64 last=0;
    void Reset(){prev={};last=0;}
    void Write(FILE* out,bool sample,bool normal=false,int drawThread=-1){
        const unsigned count=normal?6:4;
        if(!sample){for(unsigned i=0;i<2+3*count;++i)std::fputs(",",out);return;}
        const u64 now=NowUs();
        const auto& pool=vita_cpu::EnginePool();
        const SceUID ids[]={sceKernelGetThreadId(),pool.ThreadId(0),pool.ThreadId(1),vita_cpu::audioThreadId.load(std::memory_order_acquire),vita_cpu::mixThreadId.load(std::memory_order_acquire),drawThread};
        unsigned valid=0;std::array<Sample,6> current{};
        for(unsigned i=0;i<count;++i){
            auto& s=current[i];s.tid=ids[i];SceKernelThreadInfo info{};info.size=sizeof info;
            if(s.tid<0||sceKernelGetThreadInfo(s.tid,&info)<0)continue;
            std::memcpy(&s.clocks,&info.runClocks,sizeof s.clocks);s.mask=info.currentCpuAffinityMask;s.lastCpu=info.lastExecutedCpuId;s.ok=true;
            if(last&&prev[i].ok&&s.tid==prev[i].tid&&s.clocks>=prev[i].clocks)valid|=1u<<i;
        }
        std::fprintf(out,",%llu,%u",(unsigned long long)(last?now-last:0),valid);
        for(unsigned i=0;i<count;++i){
            const auto& s=current[i];
            if(valid&(1u<<i))std::fprintf(out,",%llu",(unsigned long long)(s.clocks-prev[i].clocks));else std::fputs(",",out);
            if(s.ok)std::fprintf(out,",%d,%d",s.mask,s.lastCpu);else std::fputs(",,",out);
        }
        prev=current;last=now;
    }
};
void LogGraphicsMemory() {
    static size_t peakRam = 0, peakVram = 0;
    const size_t ram = vglMemTotal(VGL_MEM_RAM) - vglMemFree(VGL_MEM_RAM);
    const size_t vram = vglMemTotal(VGL_MEM_VRAM) - vglMemFree(VGL_MEM_VRAM);
    peakRam = std::max(ram, peakRam);
    peakVram = std::max(vram, peakVram);
    std::fprintf(stderr, "[VMEM-bound][RAM-bound][vitaGL pools only, sampled] VRAM_KiB=%u peak=%u RAM_KiB=%u peak=%u budget_exceeded=%d\n",
        unsigned(vram/1024), unsigned(peakVram/1024), unsigned(ram/1024), unsigned(peakRam/1024),
        int(peakVram > kVmemBudget || peakRam + _newlib_heap_size_user > kRamBudget));
}

// Sample the existing session without driving the loader or changing the boot path.
void LogProgress(const game::app::App& app) {
    const auto* context = app.Current();
    if (!context) return;
    const bool movie = app.movie && !app.movie->Finished();
    const auto* loaded = context == app.ingame ? app.ingame->Level() : nullptr;
    if (!loaded || !loaded->session || !loaded->level) {
        std::fprintf(stderr, "[boot] context=%s frame=%d movie=%d\n", context->name.c_str(), int(app.frame), int(movie));
        return;
    }
    const auto& session = *loaded->session;
    const auto& level = *loaded->level;
    const auto* request = session.SessionRequest();
    const bool missing = request && request->state == stream::State::Missing;
    std::fprintf(stderr, "[boot] context=%s level=%s kind=%d stages=%u ready=%d player=%d play_s=%.2f movie=%d cutscene=%s pause=%d card=%d missing=%s\n",
        context->name.c_str(), level.name.c_str(), int(session.kind), unsigned(level.stages.size()),
        int(session.IsReady()), int(level.player != nullptr), double(session.playSeconds2),
        int(movie), app.intermission.active ? app.intermission.movieName.c_str() : "-",
        int(app.pause && app.pause->shown), int(app.memoryCards && app.memoryCards->running),
        missing && request->path ? request->path->c_str() : "-");
}

input::GamepadState ReadPad(bool gameplay,bool manualLab) {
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
    if (!manualLab && b(SCE_CTRL_SELECT)) {
        s.analog[5]=s.analog[6]; s.analog[4]=s.analog[7];
        if(s.analog[4]||s.analog[5]) { s.analog[6]=s.analog[7]=0; s.buttons &= ~32u; }
    }
    auto axis=[](int a){return s16(std::clamp((a-128)*256,-32768,32767));};
    s.thumbLX=axis(p.lx); s.thumbLY=axis(255-p.ly);
    s.thumbRX=axis(p.rx); s.thumbRY=axis(255-p.ry);
    input::VitaExtraButtons(s,gameplay);
    return s;
}
int Fail(const std::string& s) { std::fprintf(stderr,"BOOT ERROR: %s\n",s.c_str()); return 1; }
}
int main() try {
    sceIoMkdir(root,0777);
    sceIoMkdir("ux0:data/futurama/saves",0777);
    SceIoStat labFlag{};
    const bool labMode=sceIoGetstat("app0:lab.enable",&labFlag)>=0;
    const bool manualLab=labMode&&sceIoGetstat("app0:lab.manual",&labFlag)>=0;
    const char* bootPath=labMode?"ux0:data/futurama/lab_boot_0056.log":"ux0:data/futurama/boot_0056.log";
    // Some retail configurations stop forwarding stderr after vitaGL starts.
    if(auto* boot=std::fopen(bootPath,"w")){
        std::fputs("Futurama Vita 00.56 starting\n",boot);
        std::fclose(boot);
    }
    const bool logReady=std::freopen(bootPath,"a",stderr)!=nullptr;
    if (logReady) {
        std::setvbuf(stderr,nullptr,_IONBF,0);
        std::fprintf(stderr,"Futurama native ARM 00.56; gameplay target 30 FPS; newlib heap 224 MiB; dynamic_shadows=off\n");
        CleanOldDiagnostics();
    }
    vita_lab::KeepAwake awake(labMode);
    // SFO requests 365 MiB. DMR may grant 16 MiB more; never terminate mini apps.
    { SceIoStat flag{}; vita_diag::verbose=sceIoGetstat("ux0:data/futurama/trace_all",&flag)>=0; }
    vita_cpu::Detect();
    vita_cpu::Main();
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
    unsigned suiteIndex=0;bool autoSuite=false;
    if(labMode&&!manualLab&&!vita_bench::HasFile("ux0:data/futurama/benchmark.txt")&&!vita_bench::HasFile("ux0:data/futurama/lab_campaign")&&!vita_bench::HasFile("ux0:data/futurama/lab_survey")){
        autoSuite=true;vita_bench::Select(suiteIndex);
    }
    auto available=[&](const char* level){
        return game::app::LevelRecords::Index(level)>=0&&vfs.Exists(std::string("scripts\\")+level+".Ful")&&vfs.Exists(std::string("Levels\\")+level+"\\"+level+".nif");
    };
    if(autoSuite)for(const char* scene:vita_bench::scenes)if(!available(scene))return Fail(std::string("automatic benchmark level absent: ")+scene);
    if(labMode&&!manualLab){SceIoStat bs{};if(sceIoGetstat("ux0:data/futurama/benchmark.txt",&bs)>=0){
        if(!vita_bench::ReadConfig())return Fail("invalid benchmark.txt");
        const char* level=vita_bench::config.level;
        if(game::app::LevelRecords::Index(level)<0||!vfs.Exists(std::string("scripts\\")+level+".Ful")||!vfs.Exists(std::string("Levels\\")+level+"\\"+level+".nif"))return Fail("benchmark level absent");
        std::fprintf(stderr,"[CPU-bound][benchmark config; not a bottleneck claim] level=%s variant=%s route=%s\n",level,vita_bench::Name(vita_bench::config.variant),vita_bench::config.mode);
    }}
    vita_bench::Route route;
    if(!route.Valid())return Fail("benchmark replay route absent or invalid");
    bool routePlaying=false;
    render::xd3d::D3D11Device device;
    // Match the engine's widescreen mode. Pixel-based UI layout stays in 480-line units.
    ni::ScreenCanvas::width = 848; // nearest even width to 480 * 960 / 544
    device.SetCanvasSize(ni::ScreenCanvas::width, ni::ScreenCanvas::kHeight);
    const unsigned renderW=960,renderH=544;
    std::fprintf(stderr,"[perf] framebuffer=%ux%u goal_fps=30 cap_fps=30 menu_fps=30\n",renderW,renderH);
    if(!device.Init(nullptr,renderW,renderH,error)) return Fail(error);
    std::fprintf(stderr,"vitaGL initialized\n");
    Stage("NiXBoxRenderer construction");
    render::nixbox::NiXBoxRenderer renderer(device);
    Stage("save storage construction");
    std::unique_ptr<game::app::MemorySaveStorage> saves;
    if(labMode) saves=std::make_unique<game::app::MemorySaveStorage>();
    else saves=std::make_unique<game::app::HostSaveStorage>(std::filesystem::path("ux0:data/futurama/saves"));
    saves->readDisc=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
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
    vita_input::LoadTrigger loadTrigger;
    game::app::AppServices sv;
    sv.readFile=[&](const std::string& p,std::vector<u8>& out){return vfs.ReadFile(p,out);};
    sv.streamFile=sv.readFile; sv.sound=&sound; sv.movies=&movies;
    sv.readPad=[&](u32 port)->const input::GamepadState*{return port==0?route.Poll(pad,routePlaying):nullptr;};
    sv.deviceChanges=[](u32& ins,u32& rem){ins=rem=0;return false;};
    sv.renderer=&renderer;sv.saves=saves.get();sv.qpf=SDL_GetPerformanceFrequency();sv.pal=vfs.IsPal();
    Stage("app font");
    text::CreateAppFont(sv.readFile);
    Stage("App construction");
    game::app::App app(sv);
    // Use the existing skip input even on the first viewing of the two Level1-1 movies.
    // End() still closes the stream, restores audio and hands control back to the script.
    app.intermission.skipAll = true;
    const u64 base=SDL_GetPerformanceCounter();
    app.qpc=0;
    Stage("App::Init");
    std::unique_ptr<vita_lab::Pilot> pilot;
    if(labMode) pilot=std::make_unique<vita_lab::Pilot>(vfs,manualLab);
    if(!app.Init(vita_bench::config.enabled?vita_bench::config.level:(pilot?pilot->First():nullptr))) return Fail("App::Init failed");
    std::fprintf(stderr,"App::Init completed\n");
    std::vector<s32> dropped;
    LogMemory("App::Init");
    vita_bench::Deadline deadline;
    u64 report=NowUs(), worst=0,sum=0,audioWorst=0,lastStart=0;
    unsigned frames=0,misses=0,misses33=0,steps=0;
    unsigned gameplayFrames=0;
    if(auto* boot=std::fopen(bootPath,"a")){
        std::fprintf(boot,"App initialized. CPU=%d GPU=%d draw_thread=%d shadow=%d sphere_map=%d offline_audio=%d\n",
            scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),device.DrawThread(),
            int(vita_shadow::characterShadows),int(vita_shadow::characterSphereMap),int(offline));
        std::fclose(boot);
    }
    static vita_logs::AsyncLog frameWriter,perfWriter,bootWriter;
    // newlib stderr is per thread. Keep startup diagnostics synchronous,
    // then send the main loop's messages to the kernel writer.
    FILE* startupLog=stderr;
    FILE* runtimeLog=logReady?bootWriter.Open(bootPath,true):nullptr;
    if(runtimeLog){
        std::setvbuf(runtimeLog,nullptr,_IONBF,0);
        stderr=runtimeLog;
    }
    FILE* pacing=manualLab?frameWriter.Open("ux0:data/futurama/lab_frames_0056.csv"):nullptr;
    static char frameBuffer[131072],perfBuffer[16384];
    unsigned reportsPending=0;
    if(pacing){
        std::setvbuf(pacing,frameBuffer,_IOFBF,sizeof frameBuffer);
        std::fputs("frame,playing,level,stage,swap_interval_us,work_us,cap_us,swap_us,update_us,render_us,draw_wait_us,skin_us,stream_us,audio_wait_us,draws,merged_parts,steps,previous_report_us,vsync,vbo_bytes,vbo_hits,tiny_culled,missile_draws,missile_shells,visible_npcs,crowd_shells,audio_service_us,ai_us,physics_us,objects_us,cull_us\n",pacing);
    }
    u64 lastSwap=0,reportCost=0;
    FILE* perf=perfWriter.Open(manualLab?"ux0:data/futurama/lab_perf_0056.csv":"ux0:data/futurama/perf_0056.csv");
    if(perf)std::setvbuf(perf,perfBuffer,_IOFBF,sizeof perfBuffer);
    if(perf){std::fprintf(perf,"build,lab,render_w,render_h,fps,mean_ms,max_ms,over40ms,frames,sim_steps,draws_per_frame,over33ms,update_ms,services_ms,render_ms,present_ms,skin_ms,pilot_ms,sampled_frames,draw_sample_ms,pack_sample_ms,submit_sample_ms,gameplay_frames,state_hits,state_writes,matrix_hits,matrix_writes,mesh_hits,mesh_misses,input_service_ms,audio_service_ms,save_service_ms,stream_ms,sound_requests_ms,audio_voices_ms,audio_spatial_ms,audio_publish_ms,audio_work_ms,audio_status_ms,pool_draw_jobs,pool_draw_worker_items,pool_geometry_jobs,pool_geometry_worker_items,pool_skin_jobs,pool_skin_worker_items,pool_audio_jobs,pool_audio_worker_items,pool_wait_ms,audio_work_wait_ms,audio_work_held_ms,"
        "level,stage,x,y,z,quality_tier,mask_draws,mix_worker_blocks,thread_interval_us,thread_valid_mask,"
        "main_run_clocks,main_affinity,main_last_cpu,worker0_run_clocks,worker0_affinity,worker0_last_cpu,worker1_run_clocks,worker1_affinity,worker1_last_cpu,audio_run_clocks,audio_affinity,audio_last_cpu,mixer_run_clocks,mixer_affinity,mixer_last_cpu,"
        "renderer_run_clocks,renderer_affinity,renderer_last_cpu,queued_draws,draw_wait_ms,hidden_hover_groups,platform_draws,render_objects_ms,cull_scene_ms,pipeline_build_sample_ms,pipeline_pass_sample_ms,geometry_buffers_sample_ms,errors,skipped_draws,"
        "menu_frames,submenu_frames,pause_frames,model_draws,lighting_hits,lighting_misses,shadow_meshes_hidden,lava_draws,lava_updates,"
        "sand_draws,swamp_draws,other_liquid_draws,liquid_updates,walker_arm_draws,portrait_masks,vertex_snapshots,write_drains,index_reuses,uniform_draws,audio_late_callbacks,limited_blocks,audio_peak_us,pcm_underruns,melee_sweeps,prop_hits,zero_tips,"
        "ai_ms,physics_ms,char0_ms,char1_ms,objects_ms,stages_ms,script_ms,lights_ms,npc_peak,"
        "lock_held_ticks,lock_character_ticks,lock_object_ticks,r_blocked_frames\n");std::fflush(perf);}
    unsigned npcPeak=0,blockedFrames=0;
    FILE* benchmark=nullptr;
    FILE* summary=autoSuite?std::fopen("ux0:data/futurama/benchmark_0056_summary.csv","w"):nullptr;
    if(autoSuite&&!summary)return Fail("benchmark summary open failed");
    if(summary){std::fprintf(summary,"run,level,variant,mode,status,frames,ticks,fps,render_ms,update_ms,draws_per_frame,over33_work,over33_interval,stage,x,y,z\n");std::fflush(summary);}
    BenchThreadClocks threadClocks,perfClocks;
    auto openBenchmark=[&](){
        threadClocks.Reset();
        if(benchmark){std::fclose(benchmark);benchmark=nullptr;}
        if(!vita_bench::config.enabled)return true;
        char path[192];std::snprintf(path,sizeof path,"ux0:data/futurama/benchmark_0056_%s_%s_%s.csv",vita_bench::config.level,vita_bench::Name(vita_bench::config.variant),vita_bench::config.mode);
        benchmark=std::fopen(path,"w");if(!benchmark)return false;
        std::setvbuf(benchmark,nullptr,_IOFBF,32*1024);
        std::fprintf(benchmark,"level,variant,mode,frame,tick_start,tick_end,stage,start_us,interval_us,work_us,wait_us,render_ms,update_ms,draws,pack_sample_ms,submit_sample_ms,sampled,rigid_draws,character_draws,effect_draws,ui_draws,unknown_draws,repeated_material_fingerprints,material_overflow,file_ms,disc_ms,object_create_ms,object_link_ms,texture_decode_ms,texture_total_ms,io_bytes,uploads,audit_sampled,character_later_pass,rigid_later_pass,character_adjacent_candidate,rigid_adjacent_candidate,cull_visited,cull_rejected,ui_pipeline_creates,update_anim_ms,update_ai_ms,update_stages_ms,update_char0_ms,update_objects_ms,update_physics_ms,update_dialogue_ms,update_char1_ms,update_camera_hud_ms,update_script_ms,stage_streaming_ms,render_objects_ms,cull_scene_ms,pipeline_build_sample_ms,pipeline_pass_sample_ms,geometry_buffers_sample_ms,audit_sample_ms,gpu_drain_wait_ms,swap_wait_ms,gpu_drain_calls,swap_calls,cpu_mhz,gpu_mhz,thread_interval_us,thread_valid_mask,main_run_clocks,main_affinity,main_last_cpu,worker0_run_clocks,worker0_affinity,worker0_last_cpu,worker1_run_clocks,worker1_affinity,worker1_last_cpu,audio_run_clocks,audio_affinity,audio_last_cpu,mesh_hit,mesh_cold,mesh_conflict,mesh_changed,mesh_bypass_special,mesh_bypass_small,mesh_bypass_large,mesh_bypass_disabled,mesh_bypass_stencil,state_enable_writes,state_pointer_writes,state_texture_writes,state_viewport_depth_writes,state_light_fog_writes,merged_meshes,merged_batches,merge_fallbacks,sorted_objects,nonzero_pixel_shader,quality_tier,shadow_culled,outline_skipped,mask_draws,x,y,z,services_ms,audio_ms\n");
        vita_diag::drawAudit=false;
        return true;
    };
    if(!openBenchmark())return Fail("benchmark CSV open failed");
    u64 runStart=NowUs(), firstMeasure=0,lastMeasure=0, measuredRender=0,measuredUpdate=0,measuredDraws=0;
    unsigned measured=0,overWork=0,overInterval=0;
    u32 lastDraws = device.draws();
    u32 lastQueued=device.QueuedDraws(),windowMasks=0;
    u64 lastDrawWait=device.DrawWaitUs();
    auto lastCounters=device.GetCpuRenderCounters();
    vita_cpu::Main();
    Stage("game frame loop");
    LogCores();
    LogMainThread();
    for(s32 f=0;;++f) {
        const u64 start=NowUs(),interval=lastStart?start-lastStart:0;lastStart=start;
        const auto drawStart=device.draws();const auto ioStart=vita_diag::ioBytes;const auto uploadStart=vita_diag::uploads;
        vita_diag::drawAudit=benchmark&&(f%8==0)&&std::strcmp(vita_bench::config.level,"Level3-5")==0;
        vita_diag::Begin(unsigned(f));
        const bool playing=app.Current()==app.ingame && app.ingame->Level() && app.ingame->Level()->session &&
            app.ingame->Level()->session->IsReady() && !(app.pause && app.pause->shown) &&
            !(app.memoryCards && app.memoryCards->running) && !app.intermission.active && !(app.breakdown && app.breakdown->open);
        text::SetVitaPromptGameplay(playing);
        pad=ReadPad(playing,manualLab); app.frame=f; app.qpc=SDL_GetPerformanceCounter()-base;
        vita_input::invertOrbit=app.options.invert;
        const auto* beforeLevel=app.ingame?app.ingame->Level():nullptr;
        const bool loading=app.Current()==app.ingame&&
            ((!beforeLevel||!beforeLevel->session||!beforeLevel->session->IsReady())||
             (app.LevelName()[0]&&!(app.breakdown&&app.breakdown->open)));
        // Let the manual pilot observe physical edges even when the game
        // must ignore a held R. Select+R in live gameplay stays available.
        const bool allowR=loadTrigger.Filter(pad.analog[7]!=0,loading);
        const bool blockR=pad.analog[7]&&!allowR;
        const bool correctLevel=beforeLevel&&beforeLevel->level&&beforeLevel->level->name==vita_bench::config.level&&!app.LevelName()[0];
        routePlaying=playing&&(!vita_bench::config.enabled||correctLevel);
        const bool measuring=route.Measuring()&&routePlaying;
        const unsigned tickStart=route.Ticks();
        vita_perf::BeginFrame(playing);
        const auto menusBefore=vita_perf::menuFrames;
        if (playing && vita_bench::config.enabled && vita_bench::config.variant==vita_bench::Variant::Stress)
            vita_perf::budget.tier = 1 + (tickStart/340)%3;
        const unsigned tier = vita_perf::budget.tier;
        if(vita_bench::config.enabled&&playing&&(pad.buttons&48)==48){std::fprintf(stderr,"[benchmark] aborted by user\n");break;}
        if(pilot){
            VD_SCOPE(Pilot);
            awake.Fallback();
            if(!vita_bench::config.enabled||!playing||!std::strcmp(vita_bench::config.mode,"pilot"))
                pad=pilot->Drive(app,playing,pad);
        }
        if(blockR){pad.analog[7]=0;++blockedFrames;}
        const auto* previous = app.Current();
        const auto waitStart=device.DrawWaitUs();
        vita_perf::mergedParts=vita_perf::tinyCulled=0;
        vita_perf::missileDraws=vita_perf::missileShells=0;
        vita_perf::capUs=vita_perf::swapStamp=0;
        // Schedule presentation, not the beginning of variable-cost game work.
        // Leave scripted benchmark timing and menu/movie paths unchanged.
        const bool paced=playing&&!vita_bench::config.enabled;
        if(paced){
            vita_perf::swapTarget=deadline.Advance(start,start);
            vita_perf::beforeSwap=[](){
                const auto t=NowUs();
                // Leave a submission margin when the display is synchronized.
                WaitUntil(vita_perf::swapTarget-(vita_perf::syncPolicy.enabled?1000:0));
                vita_perf::capUs=NowUs()-t;
            };
        }
        { VD_SCOPE(Frame); if(!app.Frame()) break; }
        vita_perf::beforeSwap=nullptr;
        if(f==0 || previous!=app.Current()) LogProgress(app);
        if(f==0) std::fprintf(stderr,"First game frame completed\n");
        const u64 audioStart=NowUs();
        if(offline) { dropped.clear(); soundBackend.RenderFrames(25*app.lastSteps,dropped); }
        const u64 end=NowUs();
        if(offline) audioWorst=std::max(audioWorst,end-audioStart);
        const u64 cap=vita_perf::capUs;
        const u64 work=end-start-cap;
        if(cap){
            for(auto phase:{vita_diag::Present,vita_diag::Frame}){
                for(auto* s:{&vita_diag::frameStats[phase],&vita_diag::stats[phase]})
                    if(s->total>=cap)s->total-=cap;
            }
        }
        windowMasks+=vita_perf::maskDraws;
        npcPeak=std::max(npcPeak,vita_perf::visibleNpcs);
        vita_perf::budget.Observe(playing,work,vita_diag::frameStats[vita_diag::Render].total);
        vita_perf::menuBudget.Observe(vita_perf::menuFrames!=menusBefore,work,vita_diag::frameStats[vita_diag::Render].total);
        vita_diag::Slow(work);
        worst=std::max(worst,work); sum+=work; ++frames; steps+=app.lastSteps;if(playing)++gameplayFrames;
        if(work>40000) ++misses;
        if(work>33333)++misses33;
        if(!paced)WaitUntil(deadline.Advance(start,end));
        else if(!vita_perf::swapStamp)WaitUntil(vita_perf::swapTarget);
        else if(vita_perf::swapStamp>deadline.next+1500){
            deadline.next=vita_perf::swapStamp;
            deadline.fraction=0;
        }
        const u64 now=NowUs();
        if(pacing){
            const auto* loaded=app.Current()==app.ingame&&app.ingame?app.ingame->Level():nullptr;
            const auto* scene=loaded?loaded->level.get():nullptr;
            const auto us=[](vita_diag::Phase p){return unsigned(vita_diag::frameStats[p].total);};
            const auto stamp=vita_perf::swapStamp;
            std::fprintf(pacing,"%d,%d,%s,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                int(f),int(playing),scene?scene->name.c_str():"-",
                scene&&scene->currentStage?scene->currentStage->name.c_str():"-",
                unsigned(lastSwap&&stamp>lastSwap?stamp-lastSwap:0),unsigned(work),unsigned(cap),
                us(vita_diag::SwapWait),us(vita_diag::Update),us(vita_diag::Render),
                unsigned(device.DrawWaitUs()-waitStart),us(vita_diag::Skin),us(vita_diag::StageStreaming),
                us(vita_diag::AudioWorkWait),unsigned(device.draws()-drawStart),vita_perf::mergedParts,
                unsigned(app.lastSteps),unsigned(reportCost),int(vita_perf::syncPolicy.enabled),
                vita_perf::retainedBytes,vita_perf::retainedHits,vita_perf::tinyCulled,
                vita_perf::missileDraws,vita_perf::missileShells,vita_perf::visibleNpcs,vita_perf::crowdShells,
                us(vita_diag::AudioService),us(vita_diag::UpdateAI),us(vita_diag::UpdatePhysics),
                us(vita_diag::RenderObjects),us(vita_diag::CullScene));
            lastSwap=stamp;
            reportCost=0;
        }
        if(benchmark&&(measuring||(!playing&&vita_bench::config.enabled))){
            const auto ms=[](vita_diag::Phase p){return double(vita_diag::frameStats[p].total)/1000.;};
            const auto* loaded=app.ingame?app.ingame->Level():nullptr;
            const auto* level=loaded?loaded->level.get():nullptr;
            const char* stageName=level&&level->currentStage?level->currentStage->name.c_str():"-";
            // tick_start/end identify warmup/loading and the final partial frame.
            const auto& k=vita_diag::drawKinds;
            std::fprintf(benchmark,"%s,%s,%s,%d,%u,%u,%s,%llu,%llu,%llu,%llu,%.3f,%.3f,%u,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%u",
                vita_bench::config.level,vita_bench::Name(vita_bench::config.variant),vita_bench::config.mode,f,tickStart,route.Ticks(),stageName,
                (unsigned long long)start,(unsigned long long)interval,(unsigned long long)work,(unsigned long long)(now-end),
                ms(vita_diag::Render),ms(vita_diag::Update),device.draws()-drawStart,ms(vita_diag::Pack),ms(vita_diag::Submit),unsigned(f%8==0||vita_diag::verbose),
                k[1],k[2],k[3],k[4],k[0],vita_diag::repeatedMaterials,vita_diag::materialOverflow,
                ms(vita_diag::File),ms(vita_diag::Disc),ms(vita_diag::ObjectCreate),ms(vita_diag::ObjectLink),ms(vita_diag::TextureDecode),ms(vita_diag::Texture),
                (unsigned long long)(vita_diag::ioBytes-ioStart),vita_diag::uploads-uploadStart);
            const auto& lp=vita_diag::laterPasses;const auto& ac=vita_diag::adjacentCandidates;
            std::fprintf(benchmark,",%u,%u,%u,%u,%u,%u,%u,%u",unsigned(vita_diag::drawAudit),lp[2],lp[1],ac[2],ac[1],vita_diag::cullVisited,vita_diag::cullRejected,vita_diag::uiPipelineCreates);
            for(auto phase:{vita_diag::UpdateAnim,vita_diag::UpdateAI,vita_diag::UpdateStages,vita_diag::UpdateCharacters0,vita_diag::UpdateObjects,vita_diag::UpdatePhysics,vita_diag::UpdateDialogue,vita_diag::UpdateCharacters1,vita_diag::UpdateCameraHud,vita_diag::UpdateScript,vita_diag::StageStreaming,vita_diag::RenderObjects,vita_diag::CullScene,vita_diag::PipelineBuild,vita_diag::PipelinePass,vita_diag::GeometryBuffers,vita_diag::DrawAudit})std::fprintf(benchmark,",%.3f",ms(phase));
            std::fprintf(benchmark,",%.3f,%.3f,%u,%u,%d,%d",ms(vita_diag::GpuDrainWait),ms(vita_diag::SwapWait),vita_diag::frameStats[vita_diag::GpuDrainWait].count,vita_diag::frameStats[vita_diag::SwapWait].count,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency());
            threadClocks.Write(benchmark,f%8==0);
            for(auto n:vita_diag::meshReasons)std::fprintf(benchmark,",%u",n);
            for(auto n:vita_diag::stateWriteKinds)std::fprintf(benchmark,",%u",n);
            std::fprintf(benchmark,",%u,%u,%u,%u,%u",vita_diag::mergedMeshes,vita_diag::mergedBatches,vita_diag::mergeFallbacks,vita_diag::sortedObjects,vita_diag::nonzeroPixelShader);
            const auto pos=level&&level->player ? level->player->GetWorldPosition() : ni::NiPoint3{};
            std::fprintf(benchmark,",%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f\n",
                tier,vita_perf::shadowCulled,vita_perf::outlineSkipped,vita_perf::maskDraws,
                pos.x,pos.y,pos.z,ms(vita_diag::Services),ms(vita_diag::AudioService));
        }
        if(measuring){
            if(!measured)firstMeasure=start;
            else if(interval>33334)++overInterval;
            lastMeasure=now;++measured;overWork+=work>33333;
            measuredRender+=vita_diag::frameStats[vita_diag::Render].total;
            measuredUpdate+=vita_diag::frameStats[vita_diag::Update].total;
            measuredDraws+=device.draws()-drawStart;
        }
        const bool timedOut=benchmark&&now-runStart>180000000ull;
        if(benchmark&&(route.Done()||timedOut)){
            const bool complete=route.Done();
            const bool saved=complete&&route.Save();
            const auto* loaded=app.ingame?app.ingame->Level():nullptr;
            const auto* scene=loaded?loaded->level.get():nullptr;
            ni::NiPoint3 pos{};if(scene&&scene->player)pos=scene->player->GetWorldPosition();
            const char* status=complete&&saved?"complete":timedOut?"timeout":"save_failed";
            std::fprintf(stderr,"[benchmark] run=%u/%u level=%s variant=%s status=%s ticks=%u\n",suiteIndex+1,vita_bench::suiteSize,vita_bench::config.level,vita_bench::Name(vita_bench::config.variant),status,route.Ticks());
            if(summary){
                const double fps=measured&&lastMeasure>firstMeasure?double(measured)*1e6/double(lastMeasure-firstMeasure):0.;
                const double n=measured?measured:1;
                std::fprintf(summary,"%u,%s,%s,%s,%s,%u,%u,%.3f,%.3f,%.3f,%.3f,%u,%u,%s,%.3f,%.3f,%.3f\n",
                    suiteIndex+1,vita_bench::config.level,vita_bench::Name(vita_bench::config.variant),vita_bench::config.mode,status,measured,route.Ticks(),fps,
                    measuredRender/n/1000.,measuredUpdate/n/1000.,measuredDraws/n,overWork,overInterval,
                    scene&&scene->currentStage?scene->currentStage->name.c_str():"-",pos.x,pos.y,pos.z);
                std::fflush(summary);
            }
            std::fflush(benchmark);LogGraphicsMemory();LogMemory("benchmark end");
            if(!autoSuite||++suiteIndex>=vita_bench::suiteSize)break;
            // Normal engine level transition destroys previous session and flushes renderer.
            // If the engine left the gameplay context, stop rather than fake a successful test.
            if(app.Current()!=app.ingame||(app.breakdown&&app.breakdown->open)){
                std::fprintf(stderr,"[benchmark] suite stopped: gameplay context no longer available\n");break;
            }
            vita_bench::Select(suiteIndex);route.Reset();
            if(!route.Valid()){std::fprintf(stderr,"[benchmark] invalid route; suite stopped\n");break;}
            device.ApplyBenchmarkProfile();
            app.carry={};app.lives=5;app.records={};app.SetLevelName(vita_bench::config.level);
            routePlaying=false;pad={};
            if(!openBenchmark()){std::fprintf(stderr,"[benchmark] next CSV failed\n");break;}
            measured=overWork=overInterval=0;firstMeasure=lastMeasure=measuredRender=measuredUpdate=measuredDraws=0;
            runStart=NowUs();deadline={};lastStart=0;
            std::fprintf(stderr,"[benchmark] next run=%u/%u level=%s variant=%s mode=%s\n",suiteIndex+1,vita_bench::suiteSize,vita_bench::config.level,vita_bench::Name(vita_bench::config.variant),vita_bench::config.mode);
        }
        if(now-report>=2000000 && !measuring) {
            const double fps=double(frames)*1000000.0/double(now-report);
            if(vita_diag::verbose||autoSuite){
            std::fprintf(stderr,"[CPU-bound][GPU-bound][unattributed wall time] fps=%.2f app_frame_mean=%.2f ms max=%.2f ms over_budget=%u/%u sim_steps=%u; includes graphics waits, GPU time unknown\n",
                fps,double(sum)/frames/1000.0,double(worst)/1000.0,misses,frames,steps);
            if(offline) std::fprintf(stderr,"[CPU-bound][offline audio work; not callback] max=%.3f ms\n",double(audioWorst)/1000.0);
            if(!offline) soundBackend.LogAudio(frames);
            std::fprintf(stderr,"[perf] tier=%u shadow_culled=%u outline_skipped=%u mask_draws=%u\n",
                tier,vita_perf::shadowCulled,vita_perf::outlineSkipped,vita_perf::maskDraws);
            LogProgress(app);
            std::fprintf(stderr, "[GPU-bound][submission count, GPU time unknown] draws/frame=%.1f\n",
                double(device.draws()-lastDraws)/frames);
            }
            const auto counters=device.GetCpuRenderCounters();
            if(perf){
                const auto per=[&](vita_diag::Phase p){return double(vita_diag::stats[p].total)/frames/1000.;};
                const auto sample=[&](vita_diag::Phase p){return vita_diag::sampledFrames?double(vita_diag::stats[p].total)/vita_diag::sampledFrames/1000.:0.;};
                std::fprintf(perf,"00.56,%d,%u,%u,%.3f,%.3f,%.3f,%u,%u,%u,%.2f,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%u,"
                    "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f",int(labMode),renderW,renderH,fps,double(sum)/frames/1000.,double(worst)/1000.,misses,frames,steps,double(device.draws()-lastDraws)/frames,misses33,per(vita_diag::Update),per(vita_diag::Services),per(vita_diag::Render),per(vita_diag::Present),per(vita_diag::Skin),per(vita_diag::Pilot),vita_diag::sampledFrames,sample(vita_diag::Draw),sample(vita_diag::Pack),sample(vita_diag::Submit),gameplayFrames,counters.stateHits-lastCounters.stateHits,counters.stateWrites-lastCounters.stateWrites,counters.matrixHits-lastCounters.matrixHits,counters.matrixWrites-lastCounters.matrixWrites,counters.meshHits-lastCounters.meshHits,counters.meshMisses-lastCounters.meshMisses,per(vita_diag::InputService),per(vita_diag::AudioService),per(vita_diag::SaveService),per(vita_diag::Stream),per(vita_diag::SoundRequests),per(vita_diag::AudioVoices),per(vita_diag::AudioSpatial),per(vita_diag::AudioPublish),per(vita_diag::AudioWork),per(vita_diag::AudioStatus));
                {static std::array<vita_cpu::WorkStats,4> lastPool{};
                 const auto& ps=vita_cpu::EnginePool().stats;unsigned long long wait=0;
                 for(unsigned i=0;i<ps.size();++i){
                    std::fprintf(perf,",%u,%u",ps[i].jobs-lastPool[i].jobs,ps[i].workerItems-lastPool[i].workerItems);
                    wait+=ps[i].waitUs-lastPool[i].waitUs;lastPool[i]=ps[i];
                 }
                 std::fprintf(perf,",%.3f,%.3f,%.3f",double(wait)/frames/1000.,per(vita_diag::AudioWorkWait),per(vita_diag::AudioWorkHeld));}
                const auto* loaded=app.Current()==app.ingame && app.ingame?app.ingame->Level():nullptr;
                const auto* scene=loaded?loaded->level.get():nullptr;
                const auto pos=scene&&scene->player?scene->player->GetWorldPosition():ni::NiPoint3{};
                std::fprintf(perf,",%s,%s,%.3f,%.3f,%.3f,%u,%u,%u",scene?scene->name.c_str():"-",
                    scene&&scene->currentStage?scene->currentStage->name.c_str():"-",pos.x,pos.y,pos.z,
                    tier,windowMasks,vita_cpu::mixBlocks.exchange(0,std::memory_order_relaxed));
                perfClocks.Write(perf,true,true,device.DrawThread());
                std::fprintf(perf,",%u,%.3f,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u",
                    device.QueuedDraws()-lastQueued,double(device.DrawWaitUs()-lastDrawWait)/frames/1000.,
                    vita_perf::hiddenHoverGroups,vita_perf::platformDraws,per(vita_diag::RenderObjects),
                    per(vita_diag::CullScene),sample(vita_diag::PipelineBuild),sample(vita_diag::PipelinePass),
                    sample(vita_diag::GeometryBuffers),vita_diag::errors.load(),vita_diag::skipped);
                std::fprintf(perf,",%u,%u,%u,%u,%u,%u",vita_perf::menuFrames,vita_perf::submenuFrames,
                    vita_perf::pauseFrames,vita_perf::modelDraws,vita_perf::lightingHits,vita_perf::lightingMisses);
                std::fprintf(perf,",%u,%u,%u",vita_perf::hiddenShadowMeshes,vita_perf::lavaDraws,vita_perf::lavaUpdates);
                const auto audio=soundBackend.TakeAudioStats();
                std::fprintf(perf,",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",vita_perf::sandDraws,vita_perf::swampDraws,
                    vita_perf::otherLiquidDraws,vita_perf::liquidUpdates,vita_perf::armDraws,vita_perf::maskPasses,
                    vita_perf::vertexCopies,vita_perf::writeDrains,vita_perf::indexReuses,vita_perf::uniformDraws,
                    audio.late,audio.limited,audio.peakUs,audio.underruns,
                    vita_perf::meleeSweeps,vita_perf::propHits,vita_perf::zeroTips);
                std::fprintf(perf,",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u\n",
                    per(vita_diag::UpdateAI),per(vita_diag::UpdatePhysics),per(vita_diag::UpdateCharacters0),
                    per(vita_diag::UpdateCharacters1),per(vita_diag::UpdateObjects),per(vita_diag::UpdateStages),
                    per(vita_diag::UpdateScript),per(vita_diag::Lights),npcPeak,
                    vita_input::lockStats.held,vita_input::lockStats.character,vita_input::lockStats.object,blockedFrames);
                vita_input::lockStats={};
                npcPeak=blockedFrames=0;
                vita_perf::meleeSweeps=vita_perf::propHits=vita_perf::zeroTips=0;
                std::fflush(perf);
            }
            lastDraws=device.draws();lastCounters=counters;
            lastQueued=device.QueuedDraws();lastDrawWait=device.DrawWaitUs();
            windowMasks=vita_perf::hiddenHoverGroups=vita_perf::platformDraws=0;
            vita_perf::menuFrames=vita_perf::submenuFrames=vita_perf::pauseFrames=0;
            vita_perf::modelDraws=vita_perf::lightingHits=vita_perf::lightingMisses=0;
            vita_perf::hiddenShadowMeshes=vita_perf::lavaDraws=vita_perf::lavaUpdates=0;
            vita_perf::sandDraws=vita_perf::swampDraws=vita_perf::otherLiquidDraws=vita_perf::liquidUpdates=0;
            vita_perf::armDraws=vita_perf::maskPasses=vita_perf::vertexCopies=vita_perf::writeDrains=0;
            vita_perf::indexReuses=vita_perf::uniformDraws=0;
            if (vita_diag::verbose || (labMode&&!manualLab)) {
                LogCores();
                LogMainThread();
                device.LogResources();
                LogGraphicsMemory();
                LogMemory("runtime");
            }
            vita_diag::Report(frames, (labMode&&!manualLab) || vita_diag::verbose);
            if(pacing){
                if(!playing||++reportsPending>=4){
                    if(perf)std::fflush(perf);
                    std::fflush(pacing);
                    reportsPending=0;
                }
                reportCost=NowUs()-now;
            }
            report=now; worst=sum=audioWorst=0; frames=misses=misses33=steps=gameplayFrames=0;
        }
    }
    if(benchmark)std::fclose(benchmark);
    if(summary)std::fclose(summary);
    if(perf)std::fclose(perf);
    if(pacing)std::fclose(pacing);
    if(runtimeLog){stderr=startupLog;std::fclose(runtimeLog);}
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
