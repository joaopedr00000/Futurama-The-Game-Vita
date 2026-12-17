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


## PS Vita — experimental native port

**Development build 00.31. Latest measured gameplay on 00.30.** The game boots and reaches active gameplay on real PS Vita hardware, but performance and visual fidelity are not yet ready for a stable release.

The Vita port compiles the reconstructed game logic directly to ARMv7-A / Cortex-A9, using VitaSDK, vitaGL/sceGxm and SDL3. There is no Xbox CPU emulator or virtual machine. The upstream desktop port's frame-perfect validation does **not** apply to the Vita backend.

### Current performance — Road to 30 FPS

| Real-device gameplay metric | 00.21 | 00.22 | 00.23 |
| --- | ---: | ---: | ---: |
| Aggregate FPS | 10.04 | 10.67 | **10.61** |
| Approx. elapsed time per frame | 99.6 ms | 93.7 ms | 94.3 ms |
| Render phase, mean | 50.84 ms | 47.03 ms | 58.65 ms |
| Main-thread audio service, mean | Not separately measured | 28.44 ms | **17.80 ms** |
| Frames in gameplay-only windows | 478 | 724 | 869 |

**Target:** 30 FPS at native 960×544 (33.33 ms per presented frame), with the original 60 Hz fixed simulation step retained.

- Audio service cost decreased by approximately **37.4%** between 00.22 and 00.23, but aggregate FPS did not improve.
- Rendering is the largest measured phase in the latest sample. These are CPU-side wall-clock timings, including possible GPU waits, not GPU utilization counters.
- Results are from gameplay-only windows in the supplied hardware CSVs. Aggregate FPS is total frames divided by elapsed window time; phase means are frame-weighted. Routes and scene complexity were not controlled, so these are not matched A/B benchmarks.
- Build 00.19 also recorded 16.77 FPS over a mixed lab session; a 28.82 FPS final segment could not be confirmed as active gameplay. Neither value establishes sustained gameplay at 30 FPS.
- 00.25 lab hardware sample: 1,765 frames in gameplay-only windows, 10.29 FPS, 60.07 ms render, 17.80 ms audio service and 1.33 ms pilot mean. 00.27 device benchmark: 10,000 gameplay-only frames, **11.90 FPS**, 49.37 ms render, 15.19 ms audio, 12.94 ms update. Compared with 00.25: +15.7% aggregate FPS across unmatched routes. Workers processed 51.75 million draw vertices and 547,048 audio voice jobs/items; average pool join wait 0.30 ms/frame. Internal geometry and skin dispatch thresholds were not reached. 00.28 caches only ordinary draw constants and combines audio service lock acquisitions; hardware result pending.

### Current implementation and known limitations

| Area | Current status |
| --- | --- |
| Graphics | Native 960×544 output, logical 848×480 widescreen canvas, no MSAA; VSync off by default. |
| CPU | Native ARM code, C/NEON vertex packing and skinning, dynamically shared packing work; toolchain-checked LTO. |
| Core scheduling | Runtime fourth-core execution probe and separate audio/packing affinities. Fourth-core access observed; CapUnlocker plugin identity and per-title utilization are not verified. |
| Clocks | 500 MHz CPU / 222 MHz GPU observed in 00.21 boot log, user-controlled. |
| Memory | SFO requests 365 MiB; optional DMR +16 MiB request failed with `0x8080201C` in the supplied boot log. 381 MiB RAM and 112 MiB VMEM are targets, not verified allocations. |
| Audio | 48 kHz output, fewer redundant DirectSound updates and shorter mixer critical sections. Audio fidelity and remaining contention need testing. Xbox DSP/reverb interpretation is omitted on Vita. |
| Visual fidelity | Box/shadow artifacts reported in 00.21. 00.22 restored conservative GL defaults and stencil handling; fix not yet confirmed on hardware. Original shader fidelity remains incomplete. |
| Gameplay | Active gameplay reached; full campaign, all levels and stable 30 FPS are not verified. |
| Lab AI | 00.25 adds A* routing, failed-edge penalties, reactive combat and experimental gap jumps. No complete autonomous playthrough demonstrated. |

### Installation and testing

1. Use your own original Xbox NTSC-U or PAL copy. No game data is bundled.
2. Download the experimental game package from [GitHub Actions](../../actions/workflows/vita.yml), or the separate lab package for automated testing. These are development builds, not stable releases.
3. Install the VPK and the required vitaGL shader compiler module (`libshacccg.suprx` obtained from your own console).
4. Place extracted original game files in `ux0:data/futurama/game/`, including `default.xbe` and the original directory structure. Alternatively use `ux0:data/futurama/game.iso`.
5. Optional converted H.264/AAC movies go in `ux0:data/futurama/video/`. See [Vita documentation](docs/VITA.md) for conversion, dependencies and build commands.

### Diagnostics and automated testing

- Game logs: `ux0:data/futurama/boot_0031.log` and `perf_0031.csv`.
- Lab controls during play (00.31) — R jumps to the next installed level. L grants Fry compatible weapons from the current level and refills their ammo. Both work with the pilot running or stopped. Normal game controls are unchanged.
- Lab logs: `lab_boot_0031.log`, `lab_trace_0031.csv`, `lab_decisions_0031.log`, `lab_pickups_0031.log` and `perf_0031.csv` in the same directory.
- Old recognized diagnostic files are removed automatically at startup. Create an empty `keep_logs` file to retain older versions; copy current-session logs before restarting because same-version files are overwritten.
- The separate lab VPK defaults to campaign mode without forced level skips. The optional `lab_survey` marker enables coverage-oriented testing. Neither mode certifies a completed campaign.
- Report issues with the build version, gameplay location, FPS CSV, boot log and screenshots of visual defects.

### Development priorities

- Reduce render submission and geometry overhead without sacrificing native resolution or visual fidelity.
- Continue profiling audio, lock contention and simulation costs.
- Validate shadows, materials, collisions, saves, audio and all levels on actual hardware.
- Improve autonomous campaign testing and establish repeatable gameplay benchmarks before claiming stable 30 FPS.

### Technical documentation and credits

See [docs/VITA.md](docs/VITA.md) for the historical build-by-build changelog, architecture and technical limitations.

Vita adaptation: [joaopedr00000](https://github.com/joaopedr00000). Original reconstructed game: [hiburn8/Futurama-The-Game-The-Recomp](https://github.com/hiburn8/Futurama-The-Game-The-Recomp) and its contributors. Thanks to [VitaSDK](https://github.com/vitasdk), [vitaGL](https://github.com/Rinnegatamante/vitaGL), SDL3 and the Vita homebrew community. No ownership of the original game assets is claimed.

00.29: exact audio pitch/HRIR and sample address caches, active mix-slot iteration, bounded mixer handoff, two-way exact mesh cache.

00.30 measured 21.12 FPS over 1,584 gameplay frames, including 10.39 FPS in windows with at least 500 draws per frame. The 00.31 hardware benchmark is pending.
