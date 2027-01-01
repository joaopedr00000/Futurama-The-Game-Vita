// Vita implementation of the game's normal MoviePlayer lifecycle. No XMV decode
// on the console. App::Frame owns the only swap, including during cutscenes.
#include "game/app/MoviePlayer.h"
#include "game/app/App.h"
#include "video/xmv/XmvDecoder.h"

#include <vitasdk.h>
#include <vitaGL.h>
#include "platform/vita/RenderEpoch.h"
#include <SDL3/SDL.h>
#include <malloc.h>
#include <algorithm>
#include <cstdio>

namespace fut::game::app {
namespace {
constexpr unsigned kBuffers = 5; // One more than the triple-buffered display needs.
constexpr u32 kMiB = 1024 * 1024;

void* AllocCpu(void*, u32 alignment, u32 bytes) { return memalign(alignment, bytes); }
void FreeCpu(void*, void* ptr) { free(ptr); }
void* AllocFrame(void*, u32 alignment, u32 bytes) {
    if (!bytes || bytes > 32 * kMiB || alignment > kMiB) return nullptr;
    const u32 size = (bytes + kMiB - 1) & ~(kMiB - 1);
    const auto id = sceKernelAllocMemBlock("movie", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, size, nullptr);
    void* addr = nullptr;
    if (id >= 0) {
        if (sceKernelGetMemBlockBase(id, &addr) >= 0 &&
            sceGxmMapMemory(addr, size, SCE_GXM_MEMORY_ATTRIB_RW) >= 0) return addr;
        sceKernelFreeMemBlock(id);
    }
    std::fprintf(stderr, "[RAM-bound][movie PHYCONT allocation/map failed] bytes=%u\n", unsigned(size));
    return nullptr;
}
void FreeFrame(void*, void* addr) {
    if (!addr) return;
    const auto id = sceKernelFindMemBlockByAddr(addr, 0);
    if (id >= 0) {
        sceGxmUnmapMemory(addr);
        sceKernelFreeMemBlock(id);
    }
}
}  // namespace

struct MoviePlayer::VitaPlayback {
    SceAvPlayerHandle handle = -1;
    bool created=false,started=false;
    SDL_AudioStream* sound = nullptr;
    GLuint ids[kBuffers]{};
    SceGxmTexture original[kBuffers]{};
    SceGxmTexture* textures[kBuffers]{};
    int index = -1;
    u64 lastVideo = 0;
    u32 frames=0,packets=0;

    ~VitaPlayback() {
        std::fprintf(stderr,"[movie] closed frames=%u audio_packets=%u\n",frames,packets);
        // The decoder owns the YUV planes. Retire draws and restore vitaGL's
        // small original allocations before either owner releases its memory.
        if (ids[0]) {
            glFinish();
            for (unsigned i = 0; i < kBuffers; ++i)
                if (textures[i]) *textures[i] = original[i];
            glDeleteTextures(kBuffers, ids);
        }
        if (sound) SDL_DestroyAudioStream(sound);
        if (created) {
            if(started)sceAvPlayerStop(handle);
            sceAvPlayerClose(handle);
        }
    }

    bool Start(const char* path) {
        static const int module = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        if (module < 0 && sceSysmoduleIsLoaded(SCE_SYSMODULE_AVPLAYER)!=0) {
            std::fprintf(stderr,"[movie] module error=%08x\n",unsigned(module));
            return false;
        }
        SceAvPlayerInitData init{};
        init.memoryReplacement.allocate = AllocCpu;
        init.memoryReplacement.deallocate = FreeCpu;
        init.memoryReplacement.allocateTexture = AllocFrame;
        init.memoryReplacement.deallocateTexture = FreeFrame;
        init.basePriority = 0xa0;
        init.numOutputVideoFrameBuffers = kBuffers;
        init.autoStart = 1;
        handle = sceAvPlayerInit(&init);
        // A Vita user address can have bit 31 set. Only reject null,
        // the failure sentinel and SCE error codes, not valid 0x8xxx pointers.
        const u32 value=u32(handle);
        created=value && value!=0xffffffffu && (value&0xff000000u)!=0x80000000u;
        if(!created){
            std::fprintf(stderr,"[movie] init failed=%08x\n",value);
            return false;
        }
        const int result=sceAvPlayerAddSource(handle,path);
        if(result<0){
            std::fprintf(stderr,"[movie] source error=%08x handle=%08x\n",unsigned(result),value);
            return false;
        }
        started=true;

        glActiveTexture(GL_TEXTURE0);
        glGenTextures(kBuffers, ids);
        for (unsigned i = 0; i < kBuffers; ++i) {
            if (!ids[i]) {std::fprintf(stderr,"[movie] texture allocation failed %u\n",i);return false;}
            glBindTexture(GL_TEXTURE_2D, ids[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            textures[i] = vglGetGxmTexture(GL_TEXTURE_2D);
            if (!textures[i]) {std::fprintf(stderr,"[movie] surface missing %u\n",i);return false;}
            original[i] = *textures[i];
        }
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 48000};
        sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (sound && !SDL_ResumeAudioStreamDevice(sound)) {
            SDL_DestroyAudioStream(sound);
            sound = nullptr;
        }
        if (!sound)
            std::fprintf(stderr, "[CPU-bound][movie audio unavailable] %s\n", SDL_GetError());
        lastVideo = sceKernelGetProcessTimeWide();
        return true;
    }

    void Audio() {
        // 1024 stereo frames per AAC packet. Bound both queue depth and work
        // per tick. Still consume packets when no sound device is available.
        for (int i = 0; i < 4; ++i) {
            if (sound && SDL_GetAudioStreamQueued(sound) >= 12288) break;
            SceAvPlayerFrameInfo frame{};
            if (!sceAvPlayerGetAudioData(handle, &frame)) break;
            const auto& a = frame.details.audio;
            if (sound && frame.pData && a.channelCount == 2 && a.sampleRate == 48000 &&
                SDL_PutAudioStreamData(sound, frame.pData, a.size))++packets;
        }
    }
};

MoviePlayer::MoviePlayer(App& app, MovieService& service) : app_(app), service_(service) {}
MoviePlayer::~MoviePlayer() { Close(); }
bool MoviePlayer::AcquireDevice() {
    device = service_.Device(app_.services.renderer);
    return device != nullptr;
}

bool MoviePlayer::Open(const char* name) {
    vita_render::ExternalGL();
    Close();
    const std::string path = std::string("ux0:data/futurama/video/") + name + ".mp4";
    SceIoStat stat{};
    if(sceIoGetstat("ux0:data/futurama/no_movies",&stat)>=0)return false;
    if (sceIoGetstat(path.c_str(), &stat) < 0 || !stat.st_size) {
        std::fprintf(stderr, "[bandwidth-bound][optional MP4 missing, skipping] %s\n", path.c_str());
        return false;
    }
    auto player = std::make_unique<VitaPlayback>();
    if (!player->Start(path.c_str())) {
        std::fprintf(stderr, "[CPU-bound][SceAvPlayer setup failed, skipping] %s\n", path.c_str());
        return false;
    }
    playback_ = std::move(player);
    std::fprintf(stderr,"[movie] opened %s\n",path.c_str());
    finished = false;
    return true;
}

void MoviePlayer::Pump() {
    vita_render::ExternalGL();
    if (finished || !playback_) return;
    auto& p = *playback_;
    if (sceAvPlayerIsActive(p.handle)) {
        p.Audio();
        SceAvPlayerFrameInfo frame{};
        if (sceAvPlayerGetVideoData(p.handle, &frame)) {
            width = frame.details.video.width;
            height = frame.details.video.height;
            p.index = (p.index + 1) % kBuffers;
            auto* t = p.textures[p.index];
            if (!frame.pData || !width || !height || width > 960 || height > 544 ||
                sceGxmTextureInitLinear(t, frame.pData, SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1, width, height, 0) < 0) {
                std::fprintf(stderr, "[GPU-bound][invalid decoded surface, skipping movie]\n");
                finished = true;
                return;
            }
            sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
            sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
            p.lastVideo = sceKernelGetProcessTimeWide();
            ++p.frames;
        }
    } else if (p.index >= 0) {
        finished = true;
        return;
    }
    if (sceKernelGetProcessTimeWide() - p.lastVideo > 6000000) {
        std::fprintf(stderr, "[CPU-bound][no decoded video for 6 seconds, skipping movie]\n");
        finished = true;
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 960, 544);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (p.index < 0) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, p.ids[p.index]);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    const float x=1.f,y=1.f; // intentional full-display stretch
    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(0, 0); glVertex3f(-x,  y, 0);
    glTexCoord2f(1, 0); glVertex3f( x,  y, 0);
    glTexCoord2f(0, 1); glVertex3f(-x, -y, 0);
    glTexCoord2f(1, 1); glVertex3f( x, -y, 0);
    glEnd();
}

void MoviePlayer::Close() {
    vita_render::ExternalGL();
    finished = true;
    playback_.reset();
}
}  // namespace fut::game::app
