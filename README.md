![Fry at his PC, launching Futurama: The Game Recomp](docs/header.png)

# Futurama: The Game — PS Vita Beta 00.56

**Experimental beta — playable from beginning to end, as reported by the
maintainer. Further optimizations are coming soon.** This is not a stable
release or a guarantee that every scene is free of bugs.

Most of the game runs at **20–30 FPS**, with **drops below 20 FPS during
intense fights and scenes with many NPCs**. I am already investigating these
bottlenecks and plan to address them in upcoming updates. These are current
maintainer-reported expectations, not a controlled benchmark of every level.
The target remains 30 FPS at 960×544, with 60 Hz simulation and adaptive VSync.

**[Download Beta 00.56 — Normal VPK](../../releases/tag/v00.56-beta)**
Only the Normal build is distributed in this beta release; LAB builds are
development tools and are not included.

**00.56 fixes:** updated bubble and LiveArea artwork; native LiveArea text
credit “Port By Joaopedr00000”; X after Game Over continues from the last
checkpoint instead of returning to the main menu.

**[Installation and DATA layout](#installation-and-game-data)** ·
**[Vita controls](#vita-controls)** · **[Technical notes](docs/VITA.md)**

The sections below describing Windows/Linux and frame-perfect desktop
validation belong to the original reconstructed game. Those validation claims
do **not** apply to this experimental Vita backend.

---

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


## PS Vita — experimental beta

Native ARMv7-A / Cortex-A9 code built with VitaSDK, vitaGL/sceGxm and SDL3.
No Xbox CPU emulator or virtual machine is used. Beta 00.55 includes CPU,
animation, lighting and draw-submission optimizations, plus changes addressing
Game Over input, save-dialog materials and flickering grates. Visual fixes and
performance improvements still need confirmation across physical devices.
Dynamic character shadows remain disabled.

### Installation and game data

**The VPK does not include the original game, DATA, movies or music.
You must own the original Xbox game and supply your own dump. PS2 files
are not supported.** NTSC-U is recommended for this beta; the loader also
supports PAL, but do not mix regional archives or executables.

1. On a homebrew-enabled PS Vita, install
   `Futurama-Vita-00.56-Normal.vpk` through VitaShell. Application ID:
   `FUTU00001`.
2. Ensure `ur0:data/libshacccg.suprx` is installed. Obtain the shader compiler
   from your own console using the standard
   [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D) procedure.
3. Prepare the files from your own Xbox dump as described below. Copy the
   **contents of the disc root**, including `default.xbe`, to
   `ux0:data/futurama/game/`. Keep all filenames and subdirectories intact.
4. If you prepared converted cutscenes, put their MP4 files directly in
   `ux0:data/futurama/video/`, not inside `game/video/`.
5. Launch Futurama. Updating the VPK does not require deleting DATA or saves.
   Back up `ux0:data/futurama/saves/` before changing the installation.

#### Extracting your own Xbox dump

If you already have a complete extracted disc, copy that directory's contents;
do not extract the game's internal `.img` archives.

For an Xbox XISO/XDVDFS `.iso`, use an Xbox-aware extractor such as
[xdvdfs](https://github.com/antangelo/xdvdfs/releases). A generic ZIP extractor
may not understand Xbox disc images. With `xdvdfs` on your computer:

```sh
xdvdfs unpack "Futurama.iso" "Futurama-extracted"
```

Check that `Futurama-extracted/default.xbe` exists, together with
`sysNTSC.img` and **all** `FutNTSC*.img` files from your NTSC dump
(or `sysPAL.img` and all `FutPAL*.img` for PAL). Copy everything in
`Futurama-extracted/` into `ux0:data/futurama/game/`.
Do not copy only the first archives: later levels require the remaining files.
Do not rename a ZIP, a PS2 image or an internal `.img` to `game.iso`.

Expected NTSC layout (archive numbers shown are examples, not a complete list):

```text
ux0:data/futurama/
├── game/
│   ├── default.xbe
│   ├── sysNTSC.img
│   ├── FutNTSC00.img
│   ├── FutNTSC01.img
│   ├── FutNTSC02.img
│   ├── ...                 # every remaining archive from your dump
│   ├── Video/              # original XMV files, if present in the dump
│   └── ...                 # all other original files and subdirectories
├── video/
│   ├── 1-1-01-NTSC.mp4
│   └── ...                 # converted cutscenes, if installed
└── saves/                  # created/managed by the game; keep when updating
```

Avoid an extra wrapper such as `game/Futurama-extracted/default.xbe` or
`futurama/futurama/game/`. The required path is
**`ux0:data/futurama/game/default.xbe`**.
If importing a legally obtained DATA archive, inspect its top-level folders
before extracting: a `data/futurama/` tree belongs under `ux0:`, while a
`futurama/` tree belongs under `ux0:data/`. The final layout must match above.
No external DATA download URL is included in this repository.

**Alternative:** the loader can read a supported Xbox XDVDFS image at
`ux0:data/futurama/game.iso` without extracting it. Use either this or the
extracted layout, not both: `game.iso` takes priority and an old image can hide
updated extracted files.

#### Cutscenes from your own dump

Vita playback uses converted H.264/AAC MP4 files, not the original XMV files.
On your computer, install Python 3 and FFmpeg/ffprobe with `libx264`, then run
the included converter on your own extracted `Video` directory:

```sh
python tools/convert_vita_movies.py "Futurama-extracted/Video" "vita-video" --track 0
```

Copy the resulting `.mp4` files from `vita-video/` to
`ux0:data/futurama/video/`, preserving their names. Track 0 is English;
other PAL language tracks are described by `--help`. NTSC and PAL filenames
must match the source region. If your FFmpeg build cannot decode the original
XMV files, conversion will fail; check the error instead of renaming XMV to MP4.
To explicitly disable cutscenes, create an empty file named
`ux0:data/futurama/no_movies`. Remove it to enable playback again.

### Vita controls

| Input | Action |
| --- | --- |
| Left stick | Move; walker aiming uses its own control scheme |
| Right stick | Camera / manual aim |
| X | Confirm in menus; skip cutscenes |
| L | Original left trigger |
| R (hold) | Fry's lock-on in third person with a firearm |
| Release R, press again quickly | Cycle available targets |
| D-Pad Up | First-person aim |
| D-Pad Left / Right | Previous / next weapon |
| START | Pause |

Face buttons otherwise follow the original Xbox mapping: A → X, B → Circle,
X → Square, Y → Triangle. Lock-on is disabled with the hammer; the walker does
not use Fry's on-foot lock-on. If R was held during a level load, release and
press it again after loading. The invert-Y option affects third-person camera
orbit, not first-person aim.

### Known limitations, diagnostics and next steps

- Experimental, but the campaign is playable from start to finish according
  to the maintainer's testing. Bugs may remain.
- Most gameplay is around 20–30 FPS. NPC-heavy scenes and intense fights can
  fall below 20 FPS. Stable 30 FPS is **not** promised.
- I am investigating CPU/render bottlenecks and working on further
  optimizations for upcoming updates.
- Keep saves and existing valid DATA when updating. The Normal beta does
  not include LAB shortcuts or an automated player.
- For bug reports, include the location, reproduction steps, screenshot if
  relevant, and `ux0:data/futurama/boot_0056.log` plus `perf_0056.csv`.
  Copy logs before relaunching; files for the same build are overwritten.
- Build checks passed: eight host regression suites, additional sanitizer
  checks, ARM/NEON + LTO compilation, and VPK metadata/CRC validation.
  These checks do not certify visual correctness or FPS on every Vita.

### Technical documentation and credits

See [docs/VITA.md](docs/VITA.md) for the historical changelog and diagnostics.
Vita adaptation: [joaopedr00000](https://github.com/joaopedr00000).
Original reconstructed game:
[hiburn8/Futurama-The-Game-The-Recomp](https://github.com/hiburn8/Futurama-The-Game-The-Recomp)
and its contributors. Thanks to VitaSDK, vitaGL, SDL3 and the Vita homebrew
community. No ownership of the original game assets is claimed.
