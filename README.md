![Fry at his PC, launching Futurama: The Game Recomp](docs/header.png)

# Futurama: The Game: The Recomp

**Good news, everyone!** The 2003 Futurama game for the original Xbox now runs natively on Windows and Linux!

I rebuilt the whole game in C++, one function at a time, straight from the original Xbox code.
Graphics go through Direct3D 11 (translated to Vulkan on Linux). Window management, audio and input are handled via
SDL3, so you can bring your keyboard or Xbox / DualShock / Switch controller.

The aim was 1:1 with the original. Same levels, same physics, same scripts, same timing, even the same random
numbers, frame for frame. It's not a remake or a remaster. It's the same game, it just runs outside of the PS2/Xbox now.
Automated full playthroughs, replayed on this port and on the original via emulator, confirm it is frame-perfect
start to finish: all 752,000 frames of a complete playthrough match.

It's not an automatic translation of the disc (a static recomp). All of the game's code is decompiled right here in
this repo, written out in C++, and it's what gets compiled into the exe. Nothing from the disc's executable gets
translated or run as game code.

### You'll need your own copy

There's no game data in here. You need your own Xbox copy of Futurama, either the North American (NTSC-U) or the
European (PAL) one, as a disc image (`.iso`) or the extracted files. All the models, textures, sounds, movies and
scripts get loaded from that when you play.

## Playing

Grab the build for your system from the [Releases](../../releases) page.

**Windows.** Unzip it anywhere and double-click `FuturamaRecomp.exe`. The first time, it asks for your disc image
(your `.iso`, or the `default.xbe` of an extracted disc) and remembers it from then on. Windows 10 or 11, 64-bit,
nothing else to install.

**Linux.** Unpack the tarball and run `./FuturamaRecomp <your futurama.iso>`. A Vulkan driver is all it needs.

It starts full screen at your screen's resolution, 4:3 with black bars; Alt+Enter toggles windowed mode. Options:

| Option | Effect |
| --- | --- |
| `--windowed` | start in a window (1280x960) |
| `--size 1920x1080` | the window size |
| `--render-scale 1` | the original 640x480 picture scaled up (`2` = 1280x960, default `auto` = your screen) |
| `--filter nearest` | crisp unfiltered pixels instead of smooth scaling |
| `--aspect 16:9` | widescreen, up to super-ultrawide (`16:10`, `21:9`, `32:9`, any `w:h`, or `auto` = your screen's shape): more world at the sides, the HUD at the edges, movies and splashes centred (default `4:3`; see below) |
| `--saves <folder>` | where saves go (default `%APPDATA%\FuturamaRecomp\saves`, or `~/.local/share/FuturamaRecomp/saves` on Linux) |

An Xbox controller just works, and so do most other pads (DualShock, DualSense, Switch Pro and the like), plugged in
before or during play. No controller? The keyboard does it too (the physical keys, on any layout):

| Keys | Xbox pad |
| --- | --- |
| W A S D | left stick |
| I J K L | right stick |
| arrow keys | d-pad |
| Space / E / Left Ctrl / R | A / B / X / Y |
| Q / F | White / Black |
| Z / Shift | left / right trigger |
| Enter / Esc | Start / Back |

## Building

**Windows.** You need Visual Studio 2022 with the "Desktop development with C++" workload and CMake 3.25 or newer.

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

**Linux.** You need GCC 13 or Clang 17, CMake 3.25, SDL3's build dependencies (the list in SDL's
README-linux) and [DXVK-native](https://github.com/doitsujin/dxvk/releases) 3.1.1
(`dxvk-native-3.1.1-steamrt-sniper.tar.gz`), extracted somewhere; point `FUT_DXVK_ROOT` at its `usr` folder. SDL3 is
fetched and built by CMake on both platforms.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFUT_DXVK_ROOT=/path/to/dxvk/usr
cmake --build build -j
cmake --install build --prefix dist
```

`dist/FuturamaRecomp` runs with SDL3 and DXVK's two libraries beside it; you need a Vulkan 1.3 driver.

Have fun!

## Quality-of-life improvements

- **🖥️ Render scaling.** The game's backend renderer faithfully upscales the scene quality dynamically based on the
  resolution of your monitor. This results in a significantly sharper image with fewer artifacts. This default is
  equivalent to `--render-scale auto`; `--render-scale 1` forces the original resolution.
- **📺 Widescreen, ultrawide and super-ultrawide.** `--aspect 16:9` renders a wider picture: the same vertical
  view with more world at the sides, the HUD anchored to the edges instead of stretched, movies and the 4:3 artwork
  centred with black beside them. Any shape from 4:3 to 32:9 works: `16:10` (Steam Deck), `21:9` ultrawide, `32:9`
  super-ultrawide, or any `w:h`; `auto` takes your screen's exact shape, which is the right choice for an ultrawide
  (their real ratio is rarely the nominal 21:9). It's opt-in and stays off by default (4:3): the levels were
  built for a 4:3 view, so you may see their edges, backdrops ending, or characters waiting off-stage. The 4:3
  picture is untouched by it, byte for byte.
- **⚡ 60 Hz for both discs.** The PAL version originally ran at 50 Hz. Regardless of which iso you supply (NTSC or PAL),
  you'll get the improved 60 Hz experience.
- **🌐 Revived the Language Menu from the PAL PS2 disc.** The European Xbox release takes its language from the console's settings. The
  PS2 version has a language menu at start-up, and its graphics are still on the Xbox discs, so I ported it. Pick
  English, French, German, Italian or Spanish and you get that language's text, speech and movies. The NTSC disc
  only has English speech, so it stays English.
- **🐛 A few of the original's bugs fixed.** The aim is 1:1, so any bug that changes what you see or how the game plays
  stays in. The only ones I fixed are where the original's result comes down to luck (memory it never sets up) or
  would crash the Xbox.

<details>
<summary>The original's bugs and what I did with them</summary>

| Bug | Status |
|---|---|
| Dead enemies always fade away one second after dying, so longer death animations get cut off (most weasels) | Left original |
| Spawning one kind of toxic warrior can hand the other kinds its shotgun | Left original |
| Shots at some breakable objects ignore the object's rotation and can't hit one of its six sides | Left original |
| The rat ride's steering is never reset, so riding it a second time starts with the old steering | Left original |
| A script that turns a path point saves the wrong number as its angle | Left original |
| A respawned enemy can skip planning its path and walk straight at you for a moment | Fixed |
| A grenade trooper killed before it ever attacks throws its dying grenade in an unpredictable direction | Fixed |
| A respawned weasel can copy the death animation of the weasel it replaced | Fixed |
| A few enemies (the 2-5 tank, the 5-1 Destructor) start falling one frame late | Fixed |
| Resetting the player can shift the player's model out of place | Fixed |
| The lock-on marker's see-through level is random instead of half | Fixed |
| The high priest (3-6) starts with a random summon timer and warp spot | Fixed |
| A few enemies and the 4-1 rat ride can act on a sound that was never started | Fixed |
| Settings missing from a config file get random values (the game's own files never miss any) | Fixed |
| Objects start with a random count of how many frames since they were last drawn | Fixed |
| Crashes only bad data could cause (missing objects, dividing by zero, broken files, running out of memory) | Fixed |

</details>

## Contributors

- [igno2k](https://github.com/igno2k)


## PS Vita experimental port

**Status: 00.07 — experimental. Level1-1 gameplay reached on 00.06.** The desktop port's frame-perfect validation does not apply to the Vita backend. The game logic is compiled directly to ARMv7-A/Cortex-A9; there is no Xbox CPU emulator or virtual machine.

See [Vita build and game data instructions](docs/VITA.md) for technical details, build commands and test procedures.

### Installation and testing

- Use your own original Xbox NTSC-U or PAL copy. No game data is bundled.
- Recommended: extracted game files in `ux0:data/futurama/game/`, with `default.xbe` and the original directory structure. ISO alternative: `ux0:data/futurama/game.iso`.
- Install the required vitaGL shader compiler module (`libshacccg.suprx` obtained from your own console).
- Optional converted H.264/AAC movies go in `ux0:data/futurama/video/`. Missing MP4 movies are skipped in 00.05; the Vita build has no software XMV fallback. See the [conversion instructions](docs/VITA.md#build-0005--test-through-the-menu).
- Logs: `ux0:data/futurama/boot.log`. Save the log before restarting, since it is overwritten at boot.
- [Experimental CI builds](../../actions/workflows/vita.yml). A successful build is not a gameplay certification.

### 00.05 changes

| Area | Implementation |
| --- | --- |
| Graphics | Direct 960×544 output via vitaGL/sceGxm, logical 848×480 widescreen canvas, no intermediate full-screen blit, no MSAA |
| Geometry | Pack only the required vertex attributes and avoid unnecessary index copies |
| Textures | Lazy CPU allocation, direct original pixel uploads where supported, balanced surface/texture reference counts |
| Audio | Simplified stereo voice mixer retaining pitch, playback positions, HRTF and stream notifications; Xbox DSP interpretation and room reverberation omitted on Vita |
| Video | SceAvPlayer H.264 + AAC, GXM YUV surfaces; optional MP4 conversion on PC |
| Timing | 30 FPS presentation cap; original 60 Hz fixed simulation step retained |
| Diagnostics | Frame times, draw submissions, audio callback and mutex waits, sampled vitaGL memory peaks, system-wide per-core utilization |

The 960×544 output contains 522,240 pixels versus 307,200 at 640×480 (+70%). Removing the intermediate full-screen copy may offset this cost; actual GPU time and sustained FPS still need measurement.

### Hardware targets and unresolved work

These are engineering targets, **not verified achievements**.

| Requirement | Target / current status |
| --- | --- |
| CPU/GPU clocks | 500/222 MHz, manually configured by the user; observed in 00.04 retail log. Overclocking increases heat and may shorten hardware life. |
| RAM | 381 MiB via optional [DMR](https://github.com/GrapheneCt/DMR); SFO requests 365 MiB and DMR requests +16 MiB. The 00.04 request failed with `0x8080201C`. 381 MiB not confirmed. |
| VMEM | 112 MiB budget; sampled pool use is logged, full peak and allocation limits not certified. |
| CPU cores | Four-core scheduling via [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker) remains unimplemented. Current system-wide core counters do not prove title-specific utilization or fourth-core access. |
| ARM NEON/VFP | Compiler tuning enabled; targeted SIMD optimization and before/after benchmarks still needed. |
| Shaders | Original pixel shader and default camera fidelity remain incomplete. Two texture stages are supported for common material combinations. |
| Audio | Below 1 ms of audio work per rendered frame; new mixer not yet measured on hardware. |
| Frame rate | Locked 30 FPS target (33.33 ms/frame); sustained gameplay performance unverified. |
| Hardware testing | Menu, level loading, player control, camera, physics, interactions, saves, pause/resume, audio and full playthrough must be verified. |

### Known issue and validation baseline

Retail build 00.04 mounted the extracted assets, completed `App::Init` and continued running in the Intro context after the visible picture went black. The supplied log recorded up to 29.99 FPS but often approximately 14–20 FPS; audio callbacks took around 40–42 ms including mutex waits. The exact graphics failure and individual CPU/GPU costs were not isolated. Build 00.05 addresses suspected video, audio and graphics overhead, but its black-screen fix is not yet confirmed.

Keep diagnostic results and known limitations documented here and in [docs/VITA.md](docs/VITA.md). Use [VitaSDK](https://github.com/vitasdk), [vitaGL](https://github.com/Rinnegatamante/vitaGL), [psp2-tooling](https://github.com/Grarak/psp2-tooling) and [vita-agent-use](https://github.com/shoui520/vita-agent-use) for applicable build and device validation. The hardware bridge is not currently connected. [vkvita](https://github.com/DrDecki/vkvita) is not used: the source is a D3D8-style renderer, not Vulkan or SDL3 GPU. No stable Vita release should be claimed until real gameplay is validated.

[00.06](docs/VITA.md#build-0006--level1-1-texture-upload) addresses a 00.05 retail crash during compressed texture allocation after the first Level1-1 movie was skipped. It also vectorizes the positional audio filter and fixes CPU mask reporting. Retail verification remains pending.


[00.07](docs/VITA.md#build-0007) addresses stretched triangles and missing or dark surfaces reported during Level1-1. The 00.06 retail log reached 38.40 seconds of active play. Visual comparison and sustained performance on 00.07 remain unverified.

## Build 00.08 — visual corruption and full campaign audit

Retail video (16.7 s) demonstrates Fry moving in a loaded level with a visible HUD; surfaces have repeated colored block patterns and overlapping/incorrect materials. It does not demonstrate all stages or prove the source of corruption. The separate 00.07 boot log stops at save storage construction, so the boot scan now uses native sceIo directory enumeration. No saves are deleted or reset by this change.

- Compressed BC1/2/3 textures are uploaded using explicit Y-first Morton block addressing into vitaGL's padded allocation, avoiding the asynchronous GXM transfer path. Bounds checks and rectangular/NPOT host tests cover the layout; retail comparison remains mandatory.
- D3D8 color and alpha arguments, complement/alpha replication, texture factor, select/modulate/add/subtract/interpolation and scale are translated into the vitaGL combiner in the existing two-stage path. Unsupported register combiners, specular/temp arguments and additional stages remain approximations. No new full-screen pass.
- In active gameplay, D-pad Left/Right map to Xbox White/Black (L2/R2 equivalent), Up/Down to R3/L3. The left analog remains movement and menus retain D-pad navigation. L/R remain the Xbox triggers; Select+L/R remains an alternative for White/Black. Physical click bits are sent even if a particular character does not use them.
- The VFS audits all numbered regional Fut archives, including after a numbering gap, and reports every mounted archive and level-load error. All existing level code remains included; original game data must remain external and no all-level playthrough is claimed.
- Inspired by Halo CE Vita's separate GPU/campaign validation and THUG/THUG2's native render/input paths. See https://github.com/BirchWoodGod/halo-ce-vita/blob/main/port/vita/README.md and https://github.com/iwannagooutside/thug2-vita. vitaGL's Y-first layout is documented by its texture_swizzler.cpp. This is an experimental correction, not a completed release.


## 00.09 — profiling and CPU capability profiles

Retail 00.08 feedback: image renders correctly, with drops to 8 FPS (~125 ms/frame). No new log was provided, so the cause is not established. The original reconstructed game and its level progression remain in place; full-game completion is unverified. 00.09 adds inclusive timing scopes (simulation, streaming, audio requests, render, vertex packing, texture upload, submission, presentation and file I/O), error/resource counters, slow-frame snapshots, and optional full file/texture traces by creating an empty `ux0:data/futurama/trace_all` file. Normal logs rate-limit repeated errors and report suppressed counts. Verbose I/O logging can distort performance; use it for short reproduction only. Phase timings overlap, GPU submission/presentation are wall time, not hardware GPU counters. Existing debug symbols are retained.

A short native thread probe attempts affinity `0x80000` and checks execution on CPU3. This detects the capability provided by CapUnlocker, not the plugin identity. With confirmed fourth-core access, the game thread targets cores 0–2 and the SDL audio callback core 3. Otherwise game thread targets cores 0–1 and audio core 2. Affinity results are logged; library-owned workers are not forcibly moved. This is an experimental scheduling profile, not automatic parallelization of the game. Successful folder path lookups are cached (bounded to 1024) to avoid repeated directory traversal. No FPS improvement claimed before testing. GPU counters still require external profiling tools; memory samples are not every allocation. No stable release until gameplay validation.

Additional 00.09 diagnostics: native game allocator used/free/peak, per-resource live and released CPU buffer capacities, renderer staging capacity, raw main-thread run-clock deltas, ISO read failures and byte counts. Positive archive lookup cache (4096 entries, cleared on mount) preserves first-match semantics. Released handle records remain for compatibility; diagnostics expose retained buffer capacity rather than claiming all RAM is accounted for. No per-allocation stack tracing, GPU counters or deadlock watchdog in this build.


## 00.10 — CPU and storage overhead

Retail 00.09 confirmed fourth-core capability, but the supplied log ends in save scanning before frame profiling. Native ARM packaging succeeded; host-smoke failed due to an unused Vita-only include, now removed. 00.10 uses native save reads with file-level error logs (existing files retained), caches identical texture combiner states within each frame, precomputes channel expansion LUTs for texture decode and retains up to 12 read-only disc descriptors with positioned reads. No changes to original level scripts, graphics resolution or 30 FPS target. Runtime speedup and save loading still require testing. PlayStation glyph replacement is tracked separately: Kenney Input Prompts (CC0), https://kenney.nl/assets/input-prompts; original font atlas mapping must be validated before replacing glyphs. No claim of completed glyph integration.
