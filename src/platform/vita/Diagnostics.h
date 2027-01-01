#pragma once
// Draw/Pack/Submit have a single owner until EndScene drains the renderer.
// Other scopes are game-thread only. Errors may originate on either thread.
// Inclusive scopes overlap: never sum a parent with its children.
#ifdef FUT_VITA
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#else
#include <chrono>
#endif
#include <initializer_list>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <array>
#include <atomic>
namespace fut::vita_diag {
enum Phase { Frame, Stream, SoundRequests, Services, Update, Render, Movie, Clear, Overlay, Present, Draw, Pack, Texture, Submit, File, Disc, Skin, Pilot, InputService, AudioService, SaveService, AudioVoices, AudioSpatial, AudioPublish, AudioWork, AudioStatus, AudioWorkWait, AudioWorkHeld, ObjectCreate, ObjectLink, TextureDecode, UpdateAnim, UpdateAI, UpdateStages, UpdateCharacters0, UpdateObjects, UpdatePhysics, UpdateDialogue, UpdateCharacters1, UpdateCameraHud, UpdateScript, StageStreaming, RenderObjects, CullScene, PipelineBuild, PipelinePass, GeometryBuffers, DrawAudit, GpuDrainWait, SwapWait, Lights, Count };
inline constexpr const char* names[Count]={"frame","stream","sound_requests","services","update","render","movie","clear","overlay","present","draw","vertex_pack","texture","submit","file","disc","skin","pilot","input_service","audio_service","save_service","audio_voices","audio_spatial","audio_publish","audio_work","audio_status","audio_work_wait","audio_work_held","object_create","object_link","texture_decode","update_anim","update_ai","update_stages","update_characters0","update_objects","update_physics","update_dialogue","update_characters1","update_camera_hud","update_script","stage_streaming","render_objects","cull_scene","pipeline_build","pipeline_pass","geometry_buffers","draw_audit","gpu_drain_wait","swap_wait","lights"};
struct Stat { uint64_t total=0,max=0; unsigned count=0; };
inline Stat stats[Count]{}, frameStats[Count]{};
inline unsigned frame=0, sampledFrames=0, skipped=0, uploads=0, hits=0, files=0, misses=0;
inline std::atomic<unsigned> errors{0};
inline uint64_t ioBytes=0, uploadBytes=0;
inline bool verbose=false;
enum class DrawKind : unsigned { Unknown, Rigid, Character, Effects, UI, Count };
inline DrawKind drawKind=DrawKind::Unknown;
inline bool drawAudit=false;
inline std::array<const void*,512> characterRoots{};
inline unsigned characterRootCount=0;
inline const void* effectRoot=nullptr;
struct KindScope {
    DrawKind old;
    explicit KindScope(DrawKind k):old(drawKind){if(old==DrawKind::Unknown||k==DrawKind::UI)drawKind=k;}
    ~KindScope(){drawKind=old;}
};
inline std::array<unsigned,unsigned(DrawKind::Count)> drawKinds{};
inline std::array<uint64_t,2048> materialTable{};
inline unsigned repeatedMaterials=0,materialOverflow=0;
inline std::array<unsigned,9> meshReasons{}; // hit, cold, conflict, changed, special, small, large, disabled, stencil
inline std::array<unsigned,5> stateWriteKinds{}; // enable, pointer, texture, viewport/depth, light/fog
inline unsigned mergedMeshes=0,mergedBatches=0,mergeFallbacks=0,sortedObjects=0,nonzeroPixelShader=0;
inline unsigned passOrdinal=0,cullVisited=0,cullRejected=0,uiPipelineCreates=0;
inline std::array<unsigned,unsigned(DrawKind::Count)> laterPasses{},adjacentCandidates{};
inline uint64_t previousBatchKey=0;
inline DrawKind previousBatchKind=DrawKind::Unknown;
struct PassScope {unsigned saved;PassScope():saved(passOrdinal){passOrdinal=0;}~PassScope(){passOrdinal=saved;}};
inline void CountDraw(uint64_t hash,uint64_t candidate=0){
    if(!drawAudit)return;
    const auto k=unsigned(drawKind);
    if(passOrdinal>1)++laterPasses[k];
    if(candidate&&candidate==previousBatchKey&&drawKind==previousBatchKind)++adjacentCandidates[k];
    previousBatchKey=candidate;previousBatchKind=drawKind;
    if(!drawAudit)return;
    ++drawKinds[unsigned(drawKind)];
    hash=hash?hash:1;
    for(unsigned i=0;i<materialTable.size();++i){
        auto& cell=materialTable[(unsigned(hash)+i)&2047u];
        if(cell==hash){++repeatedMaterials;return;}
        if(!cell){cell=hash;return;}
    }
    ++materialOverflow;
}
inline uint64_t HashMaterial(uint64_t h,const void* bytes,size_t n){
    const auto* p=static_cast<const unsigned char*>(bytes);
    for(size_t i=0;i<n;++i){h^=p[i];h*=1099511628211ull;}return h;
}
inline uint64_t Now(){
#ifdef __vita__
    return sceKernelGetProcessTimeWide();
#else
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}
struct Scope {
    Phase p; uint64_t start; bool sampled;
    explicit Scope(Phase phase):p(phase),start(0),sampled(verbose||((p!=Draw&&p!=Pack&&p!=Submit&&p!=PipelineBuild&&p!=PipelinePass&&p!=GeometryBuffers&&p!=DrawAudit))||frame%8==0){if(sampled)start=Now();}
    ~Scope(){ if(!sampled)return;const auto us=Now()-start; for(auto* s:{&stats[p],&frameStats[p]}) {s->total+=us;s->max=std::max(s->max,us);++s->count;} }
};
inline void Begin(unsigned n){frame=n;meshReasons.fill(0);stateWriteKinds.fill(0);mergedMeshes=mergedBatches=mergeFallbacks=sortedObjects=nonzeroPixelShader=0;drawKinds.fill(0);laterPasses.fill(0);adjacentCandidates.fill(0);previousBatchKey=0;previousBatchKind=DrawKind::Unknown;repeatedMaterials=materialOverflow=cullVisited=cullRejected=uiPipelineCreates=0;if(drawAudit)materialTable.fill(0);if(verbose||frame%8==0)++sampledFrames;for(auto& s:frameStats)s={};}
inline void Error(const char* kind,const char* name,const char* reason,int code=0){
    ++errors;
    // Avoid a failing draw flooding synchronous storage writes. Full detail opt-in.
    if(errors<=24 || verbose) std::fprintf(stderr,"[diag][error] frame=%u kind=%s resource=%s reason=%s code=0x%08X\n",frame,kind,name,reason,unsigned(code));
}
inline void Slow(uint64_t us){
    if(us<40000)return;
    // One detailed line every 15 frames; report all spikes in aggregate.
    if(!verbose)return;
    std::fprintf(stderr,"[diag][slow] frame=%u wall_us=%llu",frame,(unsigned long long)us);
    for(unsigned i=0;i<Count;++i)if(frameStats[i].count)std::fprintf(stderr," %s_us=%llu",names[i],(unsigned long long)frameStats[i].total);
    std::fputc('\n',stderr);
}
inline void Report(unsigned frames, bool detailed=true){
    if(!frames)return;
    if (detailed)
        for(unsigned i=0;i<Count;++i){const auto& s=stats[i];if(s.count)std::fprintf(stderr,"[diag][phase] %s calls=%u total_us=%llu max_us=%llu sampled_per_frame_ms=%.3f inclusive=1\n",names[i],s.count,(unsigned long long)s.total,(unsigned long long)s.max,double(s.total)/frames/1000);}
    if(detailed||misses||skipped||errors)
        std::fprintf(stderr,"[diag][resources] files=%u failures=%u read_bytes=%llu uploads=%u upload_bytes=%llu texture_cache_hits=%u skipped_draws=%u errors=%u suppressed_errors=%u\n",files,misses,(unsigned long long)ioBytes,uploads,(unsigned long long)uploadBytes,hits,skipped,errors.load(),!verbose&&errors>24?errors-24:0);
    for(auto& s:stats)s={};sampledFrames=0;
    errors=skipped=uploads=hits=files=misses=0;ioBytes=uploadBytes=0;
}
}
#define VD_SCOPE(name) ::fut::vita_diag::Scope vd_scope_##__LINE__(::fut::vita_diag::name)
#else
#define VD_SCOPE(name) ((void)0)
#endif
