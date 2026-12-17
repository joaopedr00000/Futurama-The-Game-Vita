# PS Vita native experimental port

The Vita target builds the original reconstructed C++ game and uses the original VFS/XBE validation, game App and voice processor. Since 00.05 the Vita uses SceAvPlayer for optional MP4 movies. It does not run Xbox machine code or use an emulator. The new vitaGL fixed-function graphics backend is incomplete (partial two-stage texturing and approximate lighting, fog and stencil); this is not a stable release.

## Build

For a fresh VitaSDK 2026.08 installation, run `vdpm install sdl3 vitaGL vitaShaRK libjpeg-turbo freetype libpng zlib`. Configure with
`cmake -S . -B build-vita -DFUT_VITA=ON -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release`
then `cmake --build build-vita --parallel 2`. Actions only uploads a VPK after compilation succeeds.

## Game data

Use your own original Xbox NTSC-U or PAL disc, not PS2. Copy the image to `ux0:data/futurama/game.iso` or extracted files to `ux0:data/futurama/game/`, including default.xbe, sys*.img, Fut*.img, video and xbox data. The executable validates data before starting the original game. Saves and boot.log are under ux0:data/futurama/. The Vita needs the decrypted libshacccg.suprx shader compiler module from your console. L/R map to Xbox triggers; Select+L/R map to White/Black. No copyrighted data is included.

## Validation status

Retail boot logs are available through 00.04. The 00.06 retail log confirms entry into Level1-1. The native build avoids DXVK, uses Cortex-A9 and NEON compiler tuning with the SDK's default ABI, native 64-bit ISO seeks, and 16-bit indexed draws. No mandatory CapUnlocker or fast-math.

## Memory budget

The VPK requests ATTRIBUTE2=12 (+109 MiB, 365 MiB USER_RW total). Newlib heap: 224 MiB (previously 160), including the 64 MiB internal game heap (previously 38). The remaining nominal USER_RW budget is reserved for native libraries, GPU allocations, threads and OS overhead. Actual free memory is logged at boot. No extra kernel plugin is required. Reinstall the VPK to apply the new SFO.

## Build 00.02: 30 FPS test

The render loop is capped at 30 FPS using a monotonic clock and thread sleeps. Original fixed-step simulation remains untouched; slow frames are logged rather than hidden. DMR (optional, tested upstream on 3.65) is requested for +16 MiB over the 365 MiB SFO budget, without killing mini apps. If rejected, the 224 MiB heap remains unchanged. CPU/GPU clocks are read and logged, never set by this build. Use 500/222 MHz only if you choose to overclock externally. Sampled heap usage and free RAM/CDRAM are logged every two seconds; actual total budget, peak VRAM, per-core usage, GPU and audio callback times are not yet certified. No plugin installation or new thread affinity changes. Renderer stays at the existing 640x480 canvas, 960x544 output. See https://github.com/GrapheneCt/DMR and https://github.com/GrapheneCt/CapUnlocker.

## Build 00.03 crash investigation

The 00.02 retail log mounted extracted assets and reached the renderer factory, then threw std::system_error. This build uses SDL native Vita mutexes in the audio backend instead of std::mutex, records initialization stages and exception codes, samples callback wall time, and explicitly disables default 4x MSAA. DMR refusal remains nonfatal; 381 MiB is not verified. CI retains ELF/map/symbols for crash analysis. Original pixel shader and camera fidelity remain incomplete; no full-game validation claimed. No release until tested with legally owned original assets.

## Build 00.04 font initialization and first level test

The [00.03 build](https://github.com/joaopedr00000/Futurama-The-Game-Vita/actions/runs/49482440593) reached `app font` on retail hardware. Its static executable has an unresolved weak `pthread_cancel` symbol. The [GCC thread check](https://github.com/gcc-mirror/gcc/blob/releases/gcc-15.2.0/libgcc/gthr-posix.h#L743-L749) consequently returns -1 from `__gthread_once`. The first NIF class lookup then throws `std::system_error`. The Vita build now registers the loaders on first use with a C++ local static. Desktop builds keep `std::call_once`.

Start normally, select New Game from the menu and check `ux0:data/futurama/boot.log` before relaunching. The file is overwritten at startup. Look for `context=Frontend`, then `context=Ingame level=Level1-1`. The latter starts the load. Check subsequent samples for `ready=1 player=1` and increasing `play_s`. A path in `missing` identifies a missing session request. Verify the picture, movement, camera, pause and resume on the device as well.

## Build 00.05 — test through the menu

Install the VPK over the previous version. Keep the game data and saves in place. Start normally and select New Game. Skipping videos requires no conversion or additional files. The normal legal screen and menu remain. START or Cross can now skip the first two level movies even during the first viewing.

To keep the videos, run the converter on your own extracted Video directory using Python 3.9+ and FFmpeg with ffprobe, XMV input support and libx264.

    python3 tools/convert_vita_movies.py /path/to/Video ./converted

Copy the resulting MP4 files directly into `ux0:data/futurama/video/` with the original -NTSC or -PAL suffix. The default audio track is English. Use --track 1 for German, 2 for French, 3 for Spanish or 4 for Italian if available. A missing track uses the first one. The converter replaces matching output files only after successful conversion. It leaves the original files untouched.

The [vitaGL SceAvPlayer sample](https://github.com/Rinnegatamante/vitaGL/blob/master/samples/video_playback/main.c) shows the five-buffer GXM path. The decoder gets the physically contiguous pool, previously shared with graphics. At 640×480 the five YUV420 pictures need about 2.2 MiB before alignment, decoder workspace and reference pictures. They retain their 4:3 aspect on the 960×544 screen. The player uses H.264 Main and stereo AAC at 48 kHz. The SDL queue is bounded and the player exits if no video arrives for six seconds. Missing files skip immediately. There is no software XMV fallback on Vita.

### What changed and why

The 00.04 log had 69 samples with Level1-1 loaded, a player present and play_s still zero. Their unweighted mean was 16.1 FPS. The reported audio callbacks averaged 42.4 ms including waits. Those readings do not establish interactive frame rate or isolate the GPU. The display budget is 33.33 ms at 30 FPS. The game still uses elapsed time to advance in 1/60 s simulation steps.

* The Xbox D3D8 fixed-function backend goes through [vitaGL](https://github.com/Rinnegatamante/vitaGL) and [GXM](https://docs.vitasdk.org/group__SceGxmUser.html) on the [tile-based GPU](https://wiki.henkaku.xyz/vita/GPU). The code has no Vulkan or SDL GPU backend. [vkvita coverage](https://github.com/DrDecki/vkvita/blob/main/docs/COVERAGE.md) and [shader requirements](https://github.com/DrDecki/vkvita/blob/main/docs/SHADERS.md) would require another translation path. No new shader or extra filter pass was added.
* The 3D scene renders straight to 960×544 with no MSAA. A logical 848×480 layout preserves the HUD and widens the camera horizontally. Each frame covers 522,240 pixels, up 70% from 640×480. Dropping the intermediate full-screen copy avoids another display-sized draw. A 32-bit display buffer is about 1.99 MiB. Offscreen targets keep their own dimensions.
* The renderer packs only the vertex attributes it uses. Static textures can upload from the original pixels. BC1 takes 8 bytes per 4×4 block and BC2/3 take 16. A 512×512 base level uses 128 or 256 KiB respectively, compared with 1 MiB for RGBA8. The CPU-side Xbox layout is allocated on demand for writes.
* The Vita retains voice pitch, playback positions, HRTF and stream notifications. Stereo output replaces the Xbox effects processor and omits room reverberation. A 32-sample stereo block occupies 256 bytes in the signed 32-bit output buffer. The room send is excluded. Test speech, music and loud effects together for level changes.

[THUG](https://github.com/iwannagooutside/thug-vita-port) and [THUG2](https://github.com/iwannagooutside/thug2-vita) informed the native display and geometry work. [Halo CE](https://github.com/ChupathingyCE/halo-ce-vita#performance) separates CPU and graphics costs. [Skate 3](https://github.com/irolup/skate-3-vita) uses reduced textures and baked lighting. This build keeps the existing textures and lighting because the log has no evidence that either dominates. [Destroy All Humans 2](https://github.com/arielxflores/DestroyAllHumans2-Vita) reports a fourth-core benefit specific to its workload. No performance figures from those projects are assumed here.

### Validation

Run the standalone host checks from the repository root with GCC.

    g++ -std=c++20 -O2 -DFUT_VITA=1 -Isrc -ffunction-sections -fdata-sections \
        tests/vita_smoke.cpp src/render/xd3d/XD3DDevice.cpp src/render/xd3d/XD3DTypes.cpp \
        src/core/XbeImage.cpp src/engine/ni/ScreenCanvas.cpp -Wl,--gc-sections -o vita-smoke
    ./vita-smoke

On the console, check that play_s advances after the opening scenes, move, rotate the camera, interact, pause and resume. Check both HUD edges. Save boot.log before relaunching. Look for movie, cutscene, pause, card and missing fields if the timer stops. Compare audio_per_frame with 1 ms, lock waits, frame overruns and draws/frame. Kernel idle deltas are system-wide, with -1 for unavailable cores. A 60 percentage point gap is flagged for inspection. Pool peaks are samples and exclude OS and decoder allocations. DMR failed in the 00.04 log at 500/222 MHz. This build does not change clocks, install plugins or require a fourth core. GPU time, audio budget, full memory peaks and playability still require retail measurements.

## Build 00.06 — Level1-1 texture upload

Both 00.05 logs end after skipping 1-1-01-NTSC.mp4. Both dumps report main-thread data aborts in SceLibKernel. Only the complete dump has the relevant stack. Its stack scan includes gpu_alloc_compressed_texture, glCompressedTexImage2D and NiXBoxRenderer::DrawGeometry. The invalid write occurred during allocation. The scan cannot establish where memory first became corrupted.

The [vitaGL upload implementation](https://github.com/Rinnegatamante/vitaGL/blob/master/source/utils/gpu_utils.c) can reallocate compressed storage as additional mip levels arrive. Vita now decodes and uploads only the base level used by GL_LINEAR, validates sizes, and waits for the GXM transfer before releasing the temporary source. Single rows or columns of compressed blocks with a dimension below four pixels use a direct copy. Synchronization can increase initial upload time. Check first entry and re-entry into the level with the original menu flow.

The last 00.05 samples showed about 18 ms per 512 audio frames at 48 kHz, exceeding their 10.67 ms playback interval. The 31-tap positional filter now uses integer NEON multiply-accumulates with mirrored sample history. Isolated ARM comparisons matched 2,048 scalar results. Actual callback time and stability need a console run. CPU activity sampling now checks mask bits 16 through 19 as observed on firmware 3.60.

## Build 00.07

The 00.06 retail log reached ready=1 and player=1 with play_s advancing to 38.40. The photo shows dark areas on the floor. The log does not identify which individual draws caused the reported stretching or missing walls.

* Build a separate triangle list per mesh at upload. Restart winding at each strip, retain parity across degenerate triangles, check local vertex bounds and apply the shared buffer offset once. The first eight invalid uploads report mesh index validation in boot.log. Separate meshes and passes retain their original order.
* Use the Xbox screen-space offset and 0.53125 physical pixel bias for both transformed and projected vertices. Apply depth bias for coplanar surfaces when requested. Use the computed vertex range for indexed draws.
* Honor vertex emission, ambient and diffuse source selection, normal normalization, light attenuation and up to eight lights. Calculate ambient plus emission directly for meshes without active lights or normals. Use camera-space position or normal projection for first-stage COUNT2 effects. The second sampler handles ordinary mesh coordinates for detail, dark, glow and decal maps. Generated secondary coordinates and arbitrary Xbox pixel shaders remain outside this approximation.
* With the [vitaGL vertex pool](https://github.com/Rinnegatamante/vitaGL/blob/master/source/vgl.c) set to 36 MiB, only 64 KiB of each frame's pool is reserved for immediate mode. The additional 4 MiB comes from the existing vitaGL RAM budget. Enabling a second sampler adds texture reads and can affect frame time.

For a retail comparison, enter Level1-1 from the menu and rotate the camera near the yellow railings. Check the floor, both sides of doorways, character outlines and HUD, then pause and resume. Compare the same viewpoint with the previous build and save boot.log before restarting.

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

### PlayStation button glyphs (00.10)
The CC0 Kenney PNGs are packaged. The optional `dump_buttons` flag exports the local font atlas and glyph rectangles. A verified `button_map.txt` enables replacement; no default mapping is guessed. See [prompt asset notes](../assets/vita/prompts/README.md). Integration is not retail-validated.

## 00.11 — Context-aware Vita button prompts
The renderer uses the same gameplay predicate as the physical input adapter. On a verified glyph map, White/Black display left/right in gameplay and SELECT+L/R in menus. R3/L3 display up/down in gameplay, and retain original symbols otherwise (no menu mapping). LT/RT display L/R. No control changes. The four directions and Vita-specific text/combo assets are original PNGs. See [prompt notes](../assets/vita/prompts/README.md). The default atlas remains unchanged until the original glyph codes are confirmed.

## 00.12 — Offline campaign AI lab
Two VPKs share the same ARM executable. The lab has title ID FUTL00001, a packaged marker and a separate in-memory save backend; it does not touch normal saves. Starts directly at the first recognized campaign level. The lightweight pilot observes player position, health, actual stage waypoints, trigger names and AI networks, uses bounded Dijkstra route planning, camera-relative movement, jump recovery and limited interaction/locked-target combat. It uses the original pad and physics/script loop. It does not know the whole campaign strategy, solve arbitrary puzzles or guarantee completion. A load timeout (90 seconds), no movement or a per-level wall-time limit (180 seconds) can trigger a separate audit transition to a not-yet-visited level, never counted as completion. Natural EndLevel events are explicitly logged. A crash or blocked UI may still stop the run. START+SELECT stops the pilot and restores manual input. Logs append to ux0:data/futurama/lab_boot.log and lab_trace.csv. Use the original extracted assets. Do not treat a level visit as a playthrough. The first launch also attempts automatic local font atlas export if absent; exact glyph mapping is still required (font_atlas.png, font_glyphs.tsv). No release or full-device validation is claimed.

### 00.12 packaging correction
CI compiled and linked the ARM executable successfully but the second SDK VPK macro invocation failed on a duplicate prompts/cross.png entry. The lab now uses a separate explicit pack command and SFO, a fresh temporary output, and a dependency on the normal VPK target. CI checks CRCs, unique paths, title IDs, RAM attribute, shared SELF and lab marker. Hardware execution remains unverified.

## 00.13 — continuous laboratory run and objective-aware pilot
Lab only: a sleeping native worker resets all automatic inactivity timers using sceKernelPowerTick(DEFAULT) once per second, starting before archive/font loading. Failed worker creation uses frame ticks as fallback. Normal package does not change power settings; explicit power button, critical battery and thermal safety are not overridden. The previous CSV showed repeated HangarShut and StartCam navigation; camera/spawn markers are excluded, goal-distance progress replaces simple motion as the stall detector, attempts are bounded and penalized, and nearby interactive objects receive Y interaction plus X/A attack trials rather than being counted as solved. Required-item names (hammer, tools, keys) receive higher priority. Based on the original walkthrough https://www.gamerstemple.com/vg/games5/000769/000769g207.asp (Planet Express); names are heuristics, not verified puzzle routes. Per-level audit ceiling raised to ten minutes. Font export is again opt-in using dump_buttons, to isolate optional atlas processing from normal startup. The agent is not a proven full-campaign solver. No forced phase transition counts as completion.

## 00.14 — script-driven lab and graphics overhead
Lab observes actual ScriptTriggers::RunTest calls and prioritizes currently polled, unsatisfied pickup, position-volume, destructable and health conditions. It never calls Test or changes script state. Goal selection remains bounded and heuristic; group/button combinations and boss logic are not fully solved. Ground probes and goal-distance recovery reduce blind falls. Game Over retries and a lab-only 12-second death-presentation watchdog address the long Death context stall. Frame rendering caches identical raster states, avoids redundant framebuffer binds within safe boundaries, and packs non-transformed XYZ positions as three floats instead of four; RHW remains four floats. Raster cache invalidated on clear/swap; FBO cache invalidated on texture uploads and swap. Cache counters are logged. Resolution and lighting unchanged. CPU/GPU speedup and full campaign completion are unverified on hardware.

## 00.15 — deliberate movement and full-screen Vita artwork
The lab now recognizes polled AND groups containing a player position volume and a button condition, travels to the volume, and uses the exact action binding from the original script. It never writes trigger state. Camera-relative steering inverts the projected basis used by Player::Steer, slows near waypoints, tracks segment progress and abandons blocked segments after five seconds. No generic repeated jumps: a raised waypoint can request one jump per segment with a cooldown. Ground probes remain enabled. This is not a complete campaign solver: moving platforms, chase sequences, bosses and multi-step puzzle dependencies still require real playthrough validation and dedicated strategies. Reference for campaign structure: https://www.supercheats.com/playstation2/walkthroughs/futurama-walkthrough01.txt (Deadmeat X); Xbox guide: https://www.gamerstemple.com/guides/xbox/769/2/futurama-the-game-walkthrough-2. Vita loading tiles and splash backgrounds now stretch horizontally from the original 640x480 band to the 848x480 logical canvas (960x544 physical), without expanding their UVs. Spinner follows the same scale; movies fill the screen. HUD and 3D frustum remain unchanged. Intentional aspect distortion for full-screen pictures, as requested.

00.15 regression tests cover skew-camera inverse mapping, degenerate camera axes, exact Xbox input translation, one-jump policy and screen stretch endpoints. Script button approach waits for proximity or a real satisfied spatial child; pickup/volume approach is tighter. First-person recovery uses the same binding expression as PlayerControl.cpp. These tests are mathematical and do not certify a full campaign run.

## 00.16 — collection-aware laboratory
Latest uploaded boot/CSV files were identical to previous uploads; they contain 00.12/00.13 startup and older traces, not 00.15 telemetry. Real Stage::Update collection requires strict vertical -1 < deltaY < 10, horizontal squared distance < 25, the original collision ray, and type eligibility. Lab targets the actual pickup object, prioritizes script-required items and named campaign tools, skips full-health/charge pickups, approaches ground positions within the pickup radius, waits for actual collection by Stage::Update and tries up to four alternative approaches. Disappearance without an observed collection is not success. Lab-only diagnostics record native rejection reasons and actual accepted collection path without altering original rules. New files: lab_boot_0016.log, lab_trace_0016.csv, lab_pickups_0016.log (overwritten each launch; copy before restarting). Old logs are retained. No full campaign completion or performance gain claimed. Host test covers exact strict geometric thresholds.

## 00.17 — floor-aware goal selection and route recovery
00.16 device evidence: 579 pickup log entries (487 height, 43 distance, 49 accepted collections; none of those 49 was the selected target). In the first level, drill and pogo remained roughly 25–27 world units above Fry, bucket up to 29.2. The CSV includes 217 samples, 209 ready, with many identical successive positions. These files differ in covered duration; no final completion established. The boot stream stops at App::Init even though the separate CSV proves gameplay continued. New decision log is independent of stderr. Item goals use shared stage/label identity across script and fallback, a time-limited failure cooldown, finite priority bonuses and a large elevation penalty. Stage transitions no longer discard a live target. Graph endpoints must match the floor and graph search must reach the goal. When no graph route reaches an elevated pickup, defer it instead of approaching through the ceiling. Bounded same-floor ray-checked detours recover blocked routes; re-enable single planned step jumps for pickup navigation. Elevator, lift, shutter, fridge and grate are included as interaction candidates; the actual script action remains preferred. First-level guide confirms elevator access and elevated ventilation route: https://www.gamerstemple.com/vg/games5/000769/000769g207.asp. This is not a verified elevator/ventilation puzzle solver; no invented floor transitions or teleports. Log files are lab_boot_0017.log, lab_trace_0017.csv, lab_pickups_0017.log and lab_decisions_0017.log. Host ranking regression verifies that a reachable lower-floor tool outranks a nearby but elevated script item. Hardware verification required.

## 00.18 — aggressive 25 FPS performance profile
Default framebuffer 720x408 (43.75% fewer pixels than 960x544), logical UI unchanged. Create empty ux0:data/futurama/native_resolution to restore native resolution; display scaling and visual output need retail validation. Vblank waiting disabled by default; create vsync to restore, possible tearing. 30 FPS cap retained, goal 25 FPS / 40ms; physics unchanged. A persistent semaphore-based CPU worker processes half of vertex packing for draws >=1024 vertices, only CPU arrays, no GL on worker. Three-core profile main core 0, pack core 1, audio core 2; four-core main 0–1, pack core 2, audio core 3. serial_pack disables worker for comparison. Material/light cache uses exact state and view matrix, invalidated on swap; texture wrap cache per texture. Precomputed Xbox texture channel expansion tables. Hot draw/pack/submit timers sampled every eighth frame unless trace_all is present; sampled_per_frame_ms is divided by all frames and is NOT an estimate of full cost. Independent perf_0018.csv records windowed FPS, wall time, frames exceeding 40ms, draws and simulation steps. No measured speedup or 25 FPS claim until device test.

## 00.19 — CPU first, native 960x544
User reported 8 FPS with 720x408, so restore native framebuffer unconditionally. Based on NerfArena B56 (c0c2af7601fcbc15be303e5c4c8d5dffdf97e414: docs/B56-AGGRESSIVE.md, docs/NATIVE-RUNTIME-STUDY.md, tools/render_perf.h, tools/worker_pool.patch): preserve engine/VM order; avoid redundant mesh processing; bounded cache and join numerical work before touching shared state. Futurama uses 64 direct-mapped packed mesh slots (max 768 vertices, source stride <=64), with exact byte comparison to protect against mutable resource contents and state key for UV/normal selection. Only standard XYZ paths, no projected/video/RHW or ambient-only lighting. No cache for state-dependent geometry. C kernel for standard vertex packing; original generic path for special effects. C/NEON render-only skinning replaces double-precision intermediate math by float; original algorithm available via empty precise_skin flag. Visual rounding differences possible; physics and scripts unchanged. Existing pack worker now claims 256-vertex chunks dynamically with main thread; no GL off main. no_mesh_cache and serial_pack disable respective features for A/B. Host scalar C regression tests; ARM NEON and visual parity require hardware validation. 30 FPS cap, 25 FPS goal. perf_0019.csv. No guaranteed FPS increase. The Nerf engine is different; no UnrealScript, collision global state or coarse bot tick code transplanted.

00.19 follow-up: skinning dispatch moved from per influence to per bone, hoisting the NEON matrix columns outside the influence loop; original ordered bone accumulation and normal normalization retained. C host test includes a two-vertex bone batch. Single precision is a rendering-only approximation; use precise_skin for comparison.

## 00.20 — CPU draw-state overhead and 30 FPS diagnosis
User 00.19 lab CSV: 458 windows, 15666 frames over 934.4s, 16.77 FPS aggregate. 100–149 draws/frame 26.95 FPS; >=150 draws/frame 11.12 FPS; >=400 draws/frame 8.95 FPS; final 60.4s 28.82 FPS, no context label in old CSV, not proof of gameplay. Strong association, not CPU/GPU isolation. vitaGL ffp.c explicitly dirties shader/attribute state on every client-array enable/disable and pointer call. 00.20 caches client enable state, pointers, texture-unit state, exact projection/view/world keys, viewport/depth range and fog; keeps the original draw order and material/light state. Client arrays reset on swap; raw movie Open/Pump/Close increments render-thread epoch, invalidating cache before backend draws. legacy_gl_state marker disables new state caching for comparison. Raster mask includes blend equation and color write bits; clear invalidates it. No dropped geometry, no changed gameplay step. Native 960x544 remains. Frame pacer sleeps then uses a bounded final 1.5 ms precise wait; may increase CPU consumption in light scenes, never spin if already late. New perf_0020.csv adds 33ms miss count and separate update/services/render/present/skin/pilot plus sampled draw/pack/submit means (sampled frame count; nested phases, do not sum). No claim of measured 30 FPS in heavy gameplay. GPU VBO conversion and global collision/VM parallelism not included because they require separate lifetime/thread-safety tests.

00.20 profiling follow-up: performance CSV now reports gameplay frame count (ready active gameplay, no overlays) and per-window state/matrix/mesh cache hit and write/miss counters independent of stderr. FBO transitions invalidate viewport/depth cache. The 28.82 FPS segment in 00.19 cannot be classified as gameplay without the new column.

## 00.21 — Xbox-port research integration
Research: Xita docs/performance-next-steps-20260914.md and docs/index-coverage-neon-20260915.md document savings from indexed vertex validation; its matrix SIMD experiment did not establish a gain. DestroyAllHumans2-Vita dah2_drawq.inc documents asynchronous draw queue improvement from 23.2 to 27.1 FPS, but requires owned queue snapshots, synchronization and buffer renaming. Its dah2_math.c and CMakeLists.txt demonstrate native math and LTO/PGO. Futurama already uses reconstructed native code, so no guest memory translation replacement is needed. This build adds exact NEON index bounds, bounded 128-slot index cache with byte validation and reused rebased indices, retained static VBOs for unchanged standard meshes after repeated cache hits, 3 MiB retained cap with memory guard, explicit invalidation and deletion through vitaGL, and toolchain-checked LTO. No changed geometry, draw order, scripts or physics. Flags no_vbo and no_index_cache restore previous paths. Native 960x544. CPU C tests include 8184 offset/count index-bound cases. VBO hardware behavior and FPS remain unverified. Whole-frame async rendering and PGO are not included: the former requires snapshots of all renderer inputs and GL ownership migration, the latter requires actual representative training profiles. Not safe to claim them implemented without validation. perf_0021.csv. No official release.

## 00.22 — visual regression isolation
00.21 user reports broken box shadows and no speed gain. Pure gameplay windows: 478 frames, 10.04 FPS aggregate, render 50.84 ms, services 29.69 ms, update 14.91 ms weighted means. Default to client arrays and disable experimental state and index caches; opt-in marker files experimental_gl_state, experimental_vbo, experimental_index_cache permit isolated comparisons. Force raster updates for stencil draws; exclude stencil geometry from the mesh cache. Hoist screen-space scale and normalization state without changing formula. Profile input, audio, save, stream and sound request phases independently in perf_0022.csv. Avoid synchronous slow-frame verbose writes unless trace_all is present. Keep native resolution and simulation cadence. Visual fix and performance require hardware confirmation.

## 00.23 — audio CPU hot path
00.22 pure gameplay: 724 frames, 10.67 FPS aggregate; render 47.03 ms, audio service 28.44 ms (99.66% of engine services), update 14.31 ms. Avoid exact repeated deferred listener and source writes (first listener writes preserved); skip empty VP parameter lock/write sequences while preserving HRIR updates. Vita audio callback lock chunks are reduced from four to two 32-sample blocks. Keep 48 kHz, original simulation timing, native resolution and 00.22 visual compatibility defaults. CSV splits voice iteration, spatial calculations, parameter publishing, DoWork and status queries (nested within voices; not additive). No claim of hardware speedup or audio fidelity verification yet. User boot log is 00.21, not 00.22.

## 00.24 — automatic diagnostic cleanup
At startup, after successfully opening the new versioned boot log, scan only the root ux0:data/futurama directory for the port's obsolete diagnostic names (boot, lab_boot, lab_decisions, lab_pickups, lab_trace and perf). Remove regular files only, with exact known names and versions below 0024, plus legacy unversioned names. Preserve current and newer versions, directories, unrelated files, saves and game data. No recursion. The keep_logs marker disables deletion of old files (current session logs still overwrite their own names). Normal boot log is now boot_0024.log rather than boot.log, making stale-log confusion easier to detect. Deletion failures are logged and do not prevent gameplay. Host smoke compiles the filename policy static assertions. 00.23 CSV: 869 pure gameplay frames, 10.61 FPS; audio 17.80 ms versus 28.44 ms in 00.22, render 58.65 ms versus 47.03 ms; routes not controlled. No performance changes in this build.

## 00.25 — autonomous campaign pilot
Default lab mode now stops on audit timeout or game over instead of forcing level transitions/lives, and counts completion only at the original breakdown screen with a valid record. Optional lab_survey marker restores old coverage mode. A* uses authored directed links, independent nearest-node search per net, admissible Euclidean heuristic, capped expansions and bounded failed-edge penalties. Segment progress refreshes objective watchdog; failed objective counters decay when no objective is available. Reactive combat only targets hostile NPC agents currently targeting the player, verifies candidate walkability, uses native action bindings and stops after six seconds without damage progress. Ground-probed short gap jumps are experimental and use real inputs. No script writes, teleport, or completion edits added to campaign mode. Pure helper checks in host smoke. Not full GOAP, no learning across process restarts, no demonstrated complete campaign yet. Retail game path remains unchanged except version/log names.

## 00.26 — PlayStation prompts
00.25 hardware logs confirm cleanup removed 19 files with zero failures, 1,765 gameplay-only frames at 10.29 FPS, render 60.07 ms, audio service 17.80 ms, pilot 1.33 ms. Trace ends in Level1-1 Stage2 near nBenderMoney3 without demonstrated completion. Prompt path previously required external button_map.txt and silently returned when absent. Automatically attempt recognition of all four unique colored face glyphs in the real font; reject overlapping/ambiguous candidates. Export font_atlas.png and font_glyphs.tsv by default when no external mapping exists; manual map overrides, original_buttons disables. Log image load/decode failures and replacement count. No guessed character codes. Other button glyphs still require verified map. Host synthetic tests cover colors/transparent/white art; actual atlas and visible prompts still require Vita validation. No FPS optimization in 00.26.

## 00.27 — shared multicore engine lanes
One persistent game-thread-owned pool with up to two worker threads: main core 0, engine workers cores 1/2, SDL audio core 3 when available; three-core fallback main 0, worker 1, audio 2. Dynamic atomic range claiming with semaphore join, per-lane actual item and time counters. Direct engine geometry packing fuses writes per vertex, skin deformation partitions independent vertices (each lane preserves bone/weight order), C/NEON filtered ranges, and spatial audio commits independent voices against read-only listener/tables; FIFO publication stays on the game thread. Lower draw packing thresholds for expensive projected/RHW paths, no parallel GL, collision or script VM. Serial marker serial_pack disables pool startup for comparison. Precise skin path unchanged. Native resolution and original fixed simulation step retained. perf_0027.csv adds per-window actual worker items and wait time for each category. Host C regression compares split and serial skin accumulation. No measured improvement or guarantee of 30 FPS until real-device benchmark.

## 00.28 — reduce serial renderer and audio overhead
00.27 hardware CSV: 412 gameplay-only windows / 10,000 frames, aggregate 11.90 FPS (range 7.35–19.15 window averages), render 49.37ms, update 12.94ms, audio 15.19ms, AudioWork 11.12ms. 72,358 parallel draw jobs / 51,752,460 worker items; 46,539 audio jobs / 547,048 worker items; zero geometry/skin dispatches; pool wait 0.30ms/frame. Routes differ from 00.25, no causal attribution. Enable conservative exact viewport/depth/projection/model/fog/lighting caching only for ordinary on-screen non-stencil, nonprojected XYZ draws. Keep client pointers, client state, VBOs and index-cache defaults unchanged; force invalidation across special draws and existing external/swap/target boundaries. legacy_matrices or legacy_gl_state disables new constant cache. Rebase validated indices using 16-bit subtraction. Merge two game-thread audio service lock acquisitions into one on Vita, preserving stream service before FIFO publication; add wait and held timing. No changed physical resolution, simulation cadence, AI or texture quality. Hardware FPS and visual fidelity pending.

00.28 packaging correction: run 52 compiled/linked ARM successfully, but vita-elf-create needed 4556 more bytes for SCE metadata and collided with segment 1. Add a 16 KiB linker location-counter gap after .eh_frame before data alignment, based on the SDK issue #150 and the insert-after approach used by LBA2 Vita. Keep LTO and performance code unchanged. CI records ELF program headers even if conversion fails. No new game version for packaging-only change.

## 00.29 — native mixer and mesh hot loops
Retain 00.28 linker gap, native resolution, 30 cap, 60Hz simulation and multicore profile. The mixer now caches exact pitch steps, exact HRIR words/taps, and the current physical memory range with invalidation on every map/unmap. Active nonzero slots are prepared once per voice/frame instead of tested per sample. Preserve ADPCM, PCM, original filters, resampler, 48kHz and stream notifications. A bounded 50us scheduler delay before a mixer chunk only when the game is waiting for its mutex gives it an opportunity to acquire the lock; no samples are dropped. Render cache remains 64 entries and exact source comparisons, now two-way associative with age-based eviction. No new GPU passes, no extra retained VBOs. Host memory-map regression covers overlapping ranges, invalidation and partial reads. Hardware gain, core occupancy and peak memory still unmeasured; no automatic console connection. DMR request was refused in 00.27; actual fourth-core execution was observed. References: https://docs.vitasdk.org/group__SceThreadMgrUser.html ; https://github.com/Rinnegatamante/vitaGL ; https://www.psdevwiki.com/vita/Hardware .

## 00.30 — CPU work per draw and audio block

The 00.29 capture contained 639 frames in 27 gameplay-only windows at 11.63 FPS aggregate.
Render averaged 61.7 ms including CPU preparation and waits. The 33.3 ms target requires
a new hardware measurement. Resolution, graphics settings, simulation and cap are unchanged.

The CPU mesh cache has 256 slots for up to 64 vertices, 64 for up to 256 and 32 for up
to 768. Exact source comparisons remain mandatory. Ambient-only colors also key on
material, global light and vertex source flags. C kernels handle fixed-size UV copies,
ambient color and index rebasing. The Vita callback releases the lock every 32 samples
and converts only the 10 bins read by MixVita. Level diagnostics still convert all 32.
Compare perf_0030.csv with the same route using pack_sample_ms, mesh_hits/misses,
audio_work_wait_ms, render_ms and frame time. Check sound continuity on hardware.

## 00.31 — projected textures, CPU state changes and button glyphs

The 00.30 capture averaged 21.12 FPS across 1,584 gameplay frames at 247
draws/frame. The 00.29 capture averaged 504 draws/frame. In windows with
at least 500 draws/frame, aggregate FPS was 9.55 in 00.29 and 10.39 in 00.30.
Use comparable draw counts and the same camera path when testing 00.31.

The Vita backend now generates camera-space position UVs for either sampler,
including meshes without UVs in the first projected stage. Rendered targets
use inverted V. Additional ordinary shadow stages use a multiplicative pass
when the two samplers are occupied. Projection runs in C with NEON on ARM.
Test the direction and edges of the character shadow as the camera turns.

Adjacent single-texture screen draws can keep client enable flags. The default
path still reissues pointers and binds textures. Clear, swap, external drawing
and transitions to special passes reset the client state. The existing
`legacy_gl_state` flag disables this reuse for comparison. Resolution stays
960×544. See [the prompt mapping](../assets/vita/prompts/README.md) for the
Latin1 glyph checks and menu/gameplay diagnostics.

**Lab only** — Press R during active play to request the next available level
in archive order. Release before pressing again. This works with the pilot
running or stopped. It ignores input during loading, overlays, a pending
transition or the final level. A manual jump starts with five lives and no
carry data in the isolated Lab session. It writes a manual_R decision without
awarding a campaign completion. The normal VPK retains its original R binding.

Press L in the Lab while Fry is on foot to add the missing weapon types that
have models and compatible draw animations in this level. The inventory uses
the ordinary pickup path, including HUD and pickup events. Each tap refills
the owned guns to their normal limits. It does not create weapons for other
characters or the walker. A simultaneous R takes priority. See manual_L
entries in lab_decisions_0031.log for the count added and per-type ownership.

## 00.32 — controlled benchmark protocol
Lab only: create ux0:data/futurama/benchmark.txt with `Level1-3 baseline record` (or Level3-5 / Level5-2); 120 input polls neutral warmup then 900 polls of physical input recorded, game exits and saves route_Level*.bin. Repeat using `Level1-3 baseline replay`, `retained_vbo replay`, `index_cache replay`, `state_cache replay`, `pack256 replay`, one flag per boot; `idle` is a neutral-input baseline without route file. Same route is input-poll replay, not a deterministic world snapshot: check stage and end-state; do not compare divergent runs. SELECT+START abort. Remove benchmark.txt to restore ordinary lab. All variants retain 00.31 conservative defaults except tested flag; draw-pack threshold 512 vs 256. Exact fractional absolute 30 Hz pacing, no catchup render burst; CSV per frame start interval, work, wait, render/update, actual draws, sampled pack/submit, draw groups for Level3-5 and repeated material/state fingerprints (not proof of batchability), file/disc, NIF object creation/link, texture decode/total. File includes loading frames; filter tick_start>=120 and tick_end<=1020 with increasing ticks for matched gameplay. No automatic merge/cull changes yet; existing NiCamera culling remains, identify safe static candidates after measurement. No actual GPU timing, no separate generic decompressor exists in this NIF path; decode is texture preparation, not necessarily decompression. No device test or full campaign claimed. Keep 960x544, original fixed simulation, prior linker gap, prompt changes. Benchmark outputs and routes retained by log cleaner.
