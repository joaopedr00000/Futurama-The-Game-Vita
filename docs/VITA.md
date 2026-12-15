# PS Vita native experimental port

The Vita target builds the original reconstructed C++ game and uses the original VFS/XBE validation, game App, audio model, and movie decoder. It does not run Xbox machine code or use an emulator. The new vitaGL fixed-function graphics backend is incomplete (single texture stage, approximate material colors, lighting/fog/stencil, no proof of gameplay); this is not a stable release.

## Build

VitaSDK 2026.08 with sdl3, vitaGL and vitaShaRK packages. Configure:
`cmake -S . -B build-vita -DFUT_VITA=ON -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DCMAKE_BUILD_TYPE=Release`
then `cmake --build build-vita --parallel 2`. Actions only uploads a VPK after compilation succeeds.

## Game data

Use your own original Xbox NTSC-U or PAL disc, not PS2. Copy the image to `ux0:data/futurama/game.iso` or extracted files to `ux0:data/futurama/game/`, including default.xbe, sys*.img, Fut*.img, video and xbox data. The executable validates data before starting the original game. Saves and boot.log are under ux0:data/futurama/. The Vita needs the usual vitaGL shader compiler module installed. L/R map to Xbox triggers; Select+L/R map to White/Black. No copyrighted data is included.

## Validation status

No Vita3K or physical Vita execution has been performed. A successful CI compile does not establish gameplay compatibility. The native build avoids DXVK, uses Cortex-A9 and NEON compiler tuning with the SDK's default ABI, native 64-bit ISO seeks, and 16-bit indexed draws. No mandatory CapUnlocker or fast-math.

## Memory budget

The VPK requests ATTRIBUTE2=12 (+109 MiB, 365 MiB USER_RW total). Newlib heap: 224 MiB (previously 160), including the 64 MiB internal game heap (previously 38). The remaining nominal USER_RW budget is reserved for native libraries, GPU allocations, threads and OS overhead. Actual free memory is logged at boot. No extra kernel plugin is required. Reinstall the VPK to apply the new SFO.

## Build 00.02: 30 FPS test

The render loop is capped at 30 FPS using a monotonic clock and thread sleeps. Original fixed-step simulation remains untouched; slow frames are logged rather than hidden. DMR (optional, tested upstream on 3.65) is requested for +16 MiB over the 365 MiB SFO budget, without killing mini apps. If rejected, the 224 MiB heap remains unchanged. CPU/GPU clocks are read and logged, never set by this build. Use 500/222 MHz only if you choose to overclock externally. Sampled heap usage and free RAM/CDRAM are logged every two seconds; actual total budget, peak VRAM, per-core usage, GPU and audio callback times are not yet certified. No plugin installation or new thread affinity changes. Renderer stays at the existing 640x480 canvas, 960x544 output. See https://github.com/GrapheneCt/DMR and https://github.com/GrapheneCt/CapUnlocker.

## Build 00.03 crash investigation

The 00.02 retail log mounted extracted assets and reached the renderer factory, then threw std::system_error. This build uses SDL native Vita mutexes in the audio backend instead of std::mutex, records initialization stages and exception codes, samples callback wall time, and explicitly disables default 4x MSAA. DMR refusal remains nonfatal; 381 MiB is not verified. CI retains ELF/map/symbols for crash analysis. Original pixel shader and camera fidelity remain incomplete; no full-game validation claimed. No release until tested with legally owned original assets.
