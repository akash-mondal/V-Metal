<p align="center">
  <img src="docs/art/banner.png" alt="V Metal" width="760">
</p>

<p align="center">
  <b>Grand Theft Auto V for Xbox 360, recompiled to run natively on Apple silicon Macs and iPhones,<br>
  drawn by a renderer built on Metal.</b>
</p>

<p align="center">
  <img alt="macOS 15+" src="https://img.shields.io/badge/macOS-15%2B-0a0c0b?style=flat-square&logo=apple&logoColor=white">
  <img alt="iOS 17+" src="https://img.shields.io/badge/iOS-17%2B-0a0c0b?style=flat-square&logo=apple&logoColor=white">
  <img alt="Apple silicon" src="https://img.shields.io/badge/Apple%20silicon-arm64-5f9a4e?style=flat-square">
  <img alt="Metal" src="https://img.shields.io/badge/renderer-Metal-5f9a4e?style=flat-square">
  <img alt="License GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-9aa1a8?style=flat-square">
</p>

V Metal takes the Xbox 360 version of GTA V (Title Update 27), statically recompiles the
console's PowerPC executable into native ARM64 code, and replays every frame the game draws through
a native **Metal** renderer, with MetalFX, Snapdragon Game Super Resolution and experimental
hardware ray tracing on top. It is a Mac and iPhone focused fork of
[andrewnakas/gtav-recomp](https://github.com/andrewnakas/gtav-recomp), built with
[ReXGlue](https://github.com/rexglue/rexglue-sdk).

> [!IMPORTANT]
> **No game is included, ever.** Not in this repository and not in any build. You bring your own
> Xbox 360 discs and title update; the recompiled code, the game files and the translated shaders
> are all made on your own Mac and stay there. See [Keep it clean](#keep-it-clean).

<p align="center">
  <img src="docs/art/badges.png" alt="Metal native renderer · GSR 1 Snapdragon upscaling · Ray tracing (experimental)" width="820">
</p>

---

**Contents** ·
[How it works](#how-it-works) ·
[The Mac](#the-mac) ·
[The iPhone](#the-iphone) ·
[Online, by yourself](#online-by-yourself) ·
[Experimental ray tracing](#experimental-ray-tracing) ·
[Smooth frames](#smooth-frames) ·
[Settings](#settings) ·
[Build it](#build-it) ·
[Keep it clean](#keep-it-clean) ·
[Credits](#credits) ·
[License](#license-and-legal)

---

## How it works

<p align="center">
  <img src="docs/art/steps.png" alt="Your discs, recompiled, drawn in Metal, on Mac and iPhone" width="860">
</p>

1. **Your discs.** The launcher reads your own Disc 1, Disc 2 and Title Update 27, copies the game
   files into its game folder and checks every file against known-good SHA-256 hashes.
2. **Recompiled on your Mac.** ReXGlue turns the game's PowerPC code into C++, and clang compiles
   it into a native ARM64 game library (`gtav_game.dylib`). An Xbox 360 runtime (kernel, file
   system, audio) runs it.
3. **Drawn in Metal.** The game still issues Xbox 360 GPU commands. The native renderer replays
   them on Metal: render targets, resolves, the deferred lighting, every draw. Game shaders are
   translated from the Xbox's microcode to SPIR-V and on to Metal, then cached.
4. **Mac and iPhone.** The same renderer runs on both. Phones can't run a compiler or a shader
   translator, so your Mac builds the phone's game library and its precompiled Metal shaders from
   your installed game.

<p align="center"><img src="docs/art/headers/the-mac.png" alt="The Mac" width="520"></p>

## The Mac

<p align="center">
  <img src="docs/art/features-mac.png" alt="MetalFX temporal, MetalFX spatial, frame generation, Snapdragon GSR 1, CMAA2, Auto HDR, Xbox 360 TV look, widescreen" width="860">
</p>

**Native Metal renderer.** The default on Apple devices (`--gtav_native_api=metal`). It records the
game's frames on its own thread, keeps two frames in flight, and paces presentation on the
display's refresh grid.

**Upscaling and anti-aliasing.** Laid out the way PC games usually do it: pick an **Upscaling**
method, then an **Upscaling quality**. Both run on the scene before the game's own post-processing,
so the HUD and menus stay crisp.

| Upscaling | What it does |
|---|---|
| Off | The Xbox picture with the game's FXAA, no extra pass |
| Snapdragon GSR 2 | Qualcomm's temporal upscaler (the 2-pass fragment variant, ported to Metal), lean enough to cost almost nothing |
| MetalFX Temporal | Apple's temporal anti-aliasing and upscaling |
| MetalFX Spatial | Apple's spatial upscaling, edges smoothed by CMAA2 first |

| Upscaling quality | Scene resolution |
|---|---|
| Native AA | 100%: anti-aliasing only, no upscaling |
| Quality / Balanced / Performance | 81% / 63% / 50% |
| Xbox 1280x720 | The Xbox's own 720p, upscaled to your resolution |

**Snapdragon GSR 2** works out camera motion from the depth buffer instead of drawing a separate
motion pass, so it adds no extra geometry work, only two short full-screen passes.
MetalFX frame generation needs MetalFX Temporal.

The finished frame is enlarged to the screen by **Snapdragon Game Super Resolution 1**
(Qualcomm's single-pass, edge-directed upscaler, ported into the present pass) or, with MetalFX
upscaling, by **MetalFX Spatial**.

**Resolution.** The render scale goes from below the Xbox's 720p up to 3x, or **Screen**, which
matches your display.

**The picture.**
- **Fullscreen** that covers the whole display, MacBook notch area included.
- **Widescreen**: the game's view and HUD laid out for your screen's shape. Turn it off for the
  original 16:9 picture and HUD.
- **Xbox 360 TV look**: the deeper blacks, richer colour and slight warmth the game was graded for
  on a TV.
- **Auto HDR** on screens with extended dynamic range: highlights such as the sun, headlights and
  neon go past SDR white, while the HUD stays at SDR white.
- **MetalFX frame generation** (optional): an interpolated frame between each pair of game frames.

**Draw distance.** A level-of-detail scale and the reach of the sun's sharp shadow cascades,
both settable, applied through the game's own script commands every frame.

**Controls.** GTA V PC's keyboard and mouse layout, switching with what you are doing (on foot,
driving, flying, swimming, the pause menu), plus any SDL controller.

<p align="center"><img src="docs/art/headers/the-iphone.png" alt="The iPhone" width="560"></p>

## The iPhone

<p align="center">
  <img src="docs/art/features-iphone.png" alt="Native Metal, GSR 1 upscaling, 16:9 with blurred side bars, touch controls" width="860">
</p>

The same Metal renderer, tuned to stay cool in your hand.

- **Native Metal on the phone**, with precompiled Metal shader libraries built on your Mac, so the
  first launch doesn't spend minutes compiling.
- **Snapdragon GSR 2 anti-aliasing by default**: temporal anti-aliasing at the Xbox's 720p at almost no
  cost, then **Snapdragon GSR 1** enlarges the frame to the screen at about the cost of a
  plain stretch, sharper on edges. MetalFX is there too.
- **16:9 with blurred side bars**: the original 16:9 picture centred, the bars filled with a soft,
  darkened copy of the frame instead of black. Widescreen is available as well.
- **Cool by default**: the scene at the Xbox's own 720p and a 30 fps lock, with the lean GSR 2 pass
  as the only extra. Everything else (MetalFX, a higher render scale, widescreen) is in the
  settings menu.
- **A crosshair you can see**: the Simple dot at twice its size and the Complex crosshair's lines
  thicker, both pure white and opaque (Bigger crosshair in the menu, on by default on the phone).
- **Situational touch controls**: the buttons change with what you are doing (on foot, aiming, each
  kind of vehicle, the phone), the camera follows a swipe on the right half of the screen, and they
  fade out in cutscenes (tap for Skip) and as soon as a controller connects.
- **On-phone setup**: the app finds your disc images in its folder (or on a USB drive), copies and
  checks the game files, and starts.

<p align="center"><img src="docs/art/headers/online-by-yourself.png" alt="Online, by yourself" width="640"></p>

## Online, by yourself

The online mode, played on your Mac or iPhone alone. Nothing connects to the internet: the app answers the
game's online services itself, on 127.0.0.1, and keeps your character, stats and money in your game
folder. It is separate from your story save, and you get there the way the Xbox version does it: from
the loading screen, the character wheel, or the pause menu.

- **Computer players take the empty places.** Races, deathmatches, team modes, captures, survivals,
  parachuting, gang attacks, golf, tennis, darts and arm wrestling fill up with random people:
  their own names, faces, ranks, cars and weapons, new ones every lobby.
- **Co-op jobs and heists with a crew of them.** They drive, fly, fight, hack and carry things
  towards whatever the job asks of their team. You take any role you like, and your crew takes no cut.
- **Change places with your crew.** In a co-op job, hold the character button and pick one of the
  four. The one you leave carries on by themselves.
- **Contact missions made for one** start with you alone.
- **Free roam with a full lobby.** 15 computer players, new ones every time, do what they please all
  over the map: races, hunting, fishing, flying, stunts, a round of drinks, feuds, tanks and about 190
  other things, something new every five minutes. They cruise alone and team up for what takes more than
  one, and they drive like players: through the lights and past everybody. Low ranks have a pistol and
  an old car, high ranks the big guns and a hangar.
- **They leave you alone until you attack them.** Then they come back for you until they have got you once or you are a
  kilometre away, and the game's own kill counter keeps score.
- **Bodyguards.** Walk up to one and they greet you. Press right on the D-pad (or the button that
  appears on the touch screen) and they come along, three at most. They ride in your car, find their own when it is
  full, follow you by helicopter, fight for you and come back when they die. The same button lets them go.

`gtav_online_bots` sets how many computer players join a job (-1 fills every place), `gtav_online_life`
how many are in free roam (15), `gtav_online_life_minutes` after how long they move on to something else
(5), and `gtav_online_bot_skill` how good they are (1 easy to 4 brutal, 3 by default).

> [!NOTE]
> **It needs files this project can't give you.** The lists of jobs, the jobs themselves and the
> online tuning files were downloads from Rockstar's servers, so they are neither here nor linked. The app
> looks for them in `data/user/online` in your game folder, and `gtav/src/online_server.cpp` describes
> that folder. The online add-on packs go where your console kept them, in `data/user`. Without the
> files the mode stays off and nothing else changes.

On the iPhone the same files go into the app's folder, and the touch controls have buttons for the
drill, the dials, darts and the rest. It is new there and little tested: the jobs have been played through on
the Mac only.

The crew still gets a hand from the code in tight spots: someone who is stuck out of sight may be set
down a few metres on, a shootout far away from you may be decided for them, and slow teams may get
extra time.

<p align="center"><img src="docs/art/headers/experimental-ray-tracing.png" alt="Experimental ray tracing" width="760"></p>

## Experimental ray tracing

Metal hardware ray tracing on top of the game's own lighting. **It is off by default and it is
experimental**: expect artefacts, and expect it to cost frame rate. Turn it on in the settings
menu (`gtav_rt_shadows`, the master switch).

- **Sun and moon shadows**: soft shadows traced against the world's geometry, captured from the
  game's own draws (buildings, foliage with alpha testing, vehicles, skinned characters), in place
  of the shadow cascades. They sharpen towards the contact point.
- **Headlight shadows**: cars' headlights cast traced shadows again, which the Xbox version
  dropped, for up to four vehicles at a time.
- **Local light shadows**: streetlights and other lamps, within a per-frame budget.
- **Ambient occlusion, global illumination and reflections** (individually switchable, heavier
  still).

Needs a Mac with Metal ray tracing (hardware-accelerated on M3 and newer). It is not tuned for the
iPhone, where heat is the limit.

<p align="center"><img src="docs/art/headers/smooth-frames.png" alt="Smooth frames" width="600"></p>

## Smooth frames

A lot of the work here went into frames that arrive on time, every time, and a game that runs at
the right speed.

- **Frame-rate lock on the refresh grid.** A lock (`gtav_fps_limit`) holds every frame on screen
  for the same number of display refreshes. Pick a rate your display divides evenly, for example
  72 on a 144 Hz screen or 60 on a 120 Hz one.
- **No driving speed-up.** GTA V's vehicle handling runs about 50% fast when frames come at around
  60 fps. In vehicles the frame rate is kept away from that band: a steady rate while the game
  holds it, and a lower steady rate (not the 60 fps band) when it can't. A built-in drive test
  launches the same car from the same spot and measures the distance covered.
- **Catch-up after a long frame.** After a slow game frame, the limiter lets the next frame start
  early to get back on schedule, so Metal's queued frame keeps covering the next hiccup
  (`gtav_fps_catchup`; 0 turns it off).
- **Fewer hitches.** The worst frames were hunted one by one:
  - **Light passes:** night scenes no longer break the light pass into hundreds of render passes.
  - **Cache trims:** cached textures and buffers are trimmed in small steps, without forgetting the
    whole lookup cache.
  - **Freeing GPU memory:** released GPU memory is committed to the residency set once per frame
    instead of once per object.
  - **Texture hashing:** it never waits on stale work.
  - **Shader compiles:** a new shader no longer stalls the frame for long; the last complete frame
    is shown again while it compiles.
- **Tools to prove it.** A frame log with real on-screen times, a hitch catcher that samples the
  game thread's stack during long frames, and an A/B switch that flips a setting every 60 frames.

<p align="center"><img src="docs/art/headers/settings.png" alt="Settings" width="460"></p>

## Settings

Everything is in the in-game settings menu (F1, or Esc / RB+Back on a controller) and saved to
`gtav_settings.ini`. The most useful ones:

| Setting | Default | What it does |
|---|---|---|
| `gtav_native_metalfx_aa` | 0 (iPhone 10) | Upscaling preset, set by the Upscaling menu: 0 off, 1-4 MetalFX Temporal, 5-8 MetalFX Spatial, 10-14 Snapdragon GSR 2 |
| `gtav_native_upscaler` | 1 (iPhone 2) | Frame to screen: 0 bilinear, 1 MetalFX Spatial, 2 Snapdragon GSR 1 (set by the Upscaling menu) |
| `gtav_native_render_scale` | 1.0 | Render scale (0 = match the screen) |
| `gtav_native_cmaa2` | on | CMAA2 edge anti-aliasing before spatial upscaling |
| `gtav_widescreen` | on | Your screen's shape instead of the original 16:9 |
| `gtav_fullscreen` | off | Fullscreen |
| `gtav_native_tv_look` | on | Xbox 360 TV look |
| `gtav_native_hdr` | off | Auto HDR |
| `gtav_native_metalfx_framegen` | off | MetalFX frame generation |
| `gtav_fps_limit` | 0 | Frame-rate lock (0 = uncapped) |
| `gtav_native_hud` | off | Performance HUD: 1 compact, 2 full (fps and hitches, CPU, GPU, heat, battery, memory, caches, streaming) |
| `gtav_vehicle_30fps` | on | Keep vehicles out of the handling speed-up band |
| `gtav_lod_scale` | 1.0 | Level-of-detail distance |
| `gtav_shadow_cascade_scale` | 1.0 | Reach of the sun's sharp shadow cascades |
| `gtav_rt_shadows` | off | Experimental ray tracing (master switch) |
| `gtav_native_ambient_bars` | on | iPhone: blurred side bars instead of black |
| `gtav_big_reticle` | iPhone on | Bigger, whiter weapon crosshair |
| `gtav_touch_controls` | iPhone on | Situational touch controls (hidden anyway with a controller) |
| `gtav_touch_camera_stick` | off | Camera on a virtual stick instead of a swipe on the right half |
| `gtav_touch_look_speed` / `gtav_touch_aim_speed` | 3 / 3 | Swipe camera speed, and its speed while aiming |
| `gtav_touch_size` / `gtav_touch_opacity` | 1.0 / 0.8 | Touch button size and opacity |
| `gtav_touch_gyro` | off | Gyro aim: 1 while aiming, 2 always |

<p align="center"><img src="docs/art/headers/build-it.png" alt="Build it" width="640"></p>

## Build it

There is no prebuilt download yet; build from source on an Apple silicon Mac.

**You need**
- **Your own GTA V for Xbox 360**: Disc 1 (Install), Disc 2 (Play) and **Title Update 27**
  (`tu00000009_00000000`). Other title updates won't work.
- An Apple silicon Mac on **macOS 15** or newer, Xcode (the iPhone build and the Metal shader tools
  need it), CMake 3.25+, Ninja and Python 3. Around 25 GB free.
- For the phone: an **iPhone** on **iOS 17+**, an Apple ID to sign with, and Developer Mode.

**1. Get the sources.** This repo plus three upstream trees (and the SDK's FFmpeg) at the exact commits it was built
with, each with our patch applied. They go inside the repo folder (git ignores them):

| Tree | Commit | Patch in this repo |
|---|---|---|
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) | `f5337cd` (v0.10.0) | `rexglue-sdk-gtav.patch` |
| FFmpeg (the SDK's submodule) | as the SDK pins it | `ffmpeg-gtav.patch` |
| [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) | `990d03b` | `xenosrecomp-gtav.patch` |
| [plume](https://github.com/renderbag/plume) | `230c502` | `plume-gtav.patch` |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | fetched by CMake | none |

```sh
git clone https://github.com/akash-mondal/V-Metal.git && cd V-Metal
get() {  # get URL DIR COMMIT PATCH
  git clone "$1" "$2" && git -C "$2" checkout -q "$3" &&
  git -C "$2" submodule update --init --recursive && git -C "$2" apply "$PWD/$4"
}
get https://github.com/rexglue/rexglue-sdk.git   rexglue-sdk            f5337cd rexglue-sdk-gtav.patch
git -C rexglue-sdk/thirdparty/FFmpeg apply "$PWD/ffmpeg-gtav.patch"  # audio decoder tables computed once
get https://github.com/hedge-dev/XenosRecomp.git thirdparty/XenosRecomp 990d03b xenosrecomp-gtav.patch
get https://github.com/renderbag/plume.git       thirdparty/plume       230c502 plume-gtav.patch
```

**2. Build.** About half an hour the first time, most of it the SDK.

```sh
SDK=$PWD/rexglue-sdk/out/install/mac-rel
MAC="-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0"
# the ReXGlue SDK: runtime, codegen tool, SDL3, FFmpeg
(cd rexglue-sdk && cmake --preset mac-arm64 -B out/build/mac-rel -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
   -DCMAKE_INSTALL_PREFIX=$SDK -DREXGLUE_BUILD_TESTS=OFF -DSYSCONFDIR=/etc &&
 cmake --build out/build/mac-rel --config Release && cmake --install out/build/mac-rel --config Release)
# XenosRecomp: translates the game's shaders on your Mac while you play
cmake -S thirdparty/XenosRecomp -B build/xenosrecomp $MAC -DBUILD_SHARED_LIBS=OFF
cmake --build build/xenosrecomp --target XenosRecomp
# gtav_fast: the runtime, the renderer and the hooks (no game code)
cmake -S gtav -B build/gtav $MAC -DGTAV_GAME_DLL=ON -DCMAKE_PREFIX_PATH=$SDK \
  -Drexglue_DIR=$SDK/lib/cmake/rexglue -DSDL3_DIR=$SDK/lib/cmake/SDL3 \
  -DGTAV_XR_BIN=$PWD/build/xenosrecomp/XenosRecomp/XenosRecomp
cmake --build build/gtav
# VMetal.app: the setup window, the game library build, the launcher
cmake -S loader -B build/launcher $MAC
cmake --build build/launcher
```

**3. Package and install.** `tools/release/build_release_macos.sh OUT_DIR LLVM_DIR LICENSES_DIR`
runs the same builds into a complete `VMetal.app`, bundling the official
[LLVM 19.1.7 macOS ARM64](https://github.com/llvm/llvm-project/releases/tag/llvmorg-19.1.7) release
(the app compiles your game library with it; `LICENSES_DIR` holds its `LLVM.txt` and DXC's
`DirectXShaderCompiler.txt`). Open `VMetal.app`, choose your discs and the title update, and press
**Install**: it copies and checks the game, recompiles `gtav_game.dylib` from your executable, and
**Play** starts it.

**Working on the code.** After one Install, `./play_mac.sh` runs the `gtav_fast` you just built
on the installed game, so you can rebuild `build/gtav` and test without packaging.

**The iPhone build**

Hold **Option** while opening `VMetal.app` and press **Build for iPhone**. It builds the phone's game
library and Metal shaders from your installed game into an unsigned `iphone/VMetal.ipa`. Sign and
install it with your own Apple ID, put your disc images in the app's folder, and open it. For a
developer setup (Xcode signing, `devicectl`, the shell build), see [`docs/IOS_PORT.md`](docs/IOS_PORT.md)
and the scripts in `tools/ios/` and `tools/metal/`.

**Repository layout**
- `gtav/`: the game project: hooks and fixes (`src/`), the native renderer (`src/native/`), the
  iPhone setup screen, the iPhone touch controls (`src/ios_touch/`, Swift), and the freestanding headers the game library is built with (`fs/`).
- `loader/`: the macOS launcher and installer, including Build for iPhone.
- `tools/`: the game library build (`game_dll/`), iPhone (`ios/`), Metal shader libraries
  (`metal/`), shader rewrites (`shaders/`), renderer analysis tools (`native/`), packaging and the
  taint scan (`release/`).
- `scripts/`: manifest derivation and XEX, STFS and ISO extraction.
- `docs/`: the iPhone port notes, the clean-room process, the D3D map, and the artwork (`art/`,
  drawn in code: open any `.html` there to regenerate a picture; the app icons are
  `banner.html?icon=mac` and `?icon=ios`).

<p align="center"><img src="docs/art/headers/keep-it-clean.png" alt="Keep it clean" width="600"></p>

## Keep it clean

This project only works because it **never distributes Rockstar Games' or Microsoft's work**. If you
fork it, mirror it or share builds, the same rules apply to you.

**Never share any of these:**
- disc images, extracted disc folders, `default.xex` / `default.xexp`, `.rpf` archives;
- the title update (`tu00000009_00000000`, `update.rpf`), or links to it;
- extracted assets: models, textures, audio, maps, scripts, text;
- **the generated C++** and **any compiled game library** (`gtav_game.dylib`, or an app with the game
  linked in);
- **game shaders in any form**: SPIR-V, Metal libraries, pipeline caches, a phone's `shader_cache`;
- **a `VMetal.ipa` made by Build for iPhone**: it contains your compiled game and shaders;
- **the online mode's files**: job lists, jobs and their pictures, tuning files, add-on packs;
- your game folder, saves, memory dumps, GPU captures, traces, and logs with game memory in them.

**Working on the code:**
- **Never use the leaked Rockstar source code**, not even for names.
- **Don't commit anything game-derived**, even temporarily: git history is permanent.
- **What is fine:** function addresses, sizes and hook names (the manifest, the codegen partition,
  `expected.txt`), because they are our own analysis.

**Before publishing anything:** run the taint scan (`tools/release/scan_release_macos.sh`), which
checks a package byte for byte against the generated code, the decrypted executable and the
game's shaders. [`docs/RELEASE_CLEANROOM.md`](docs/RELEASE_CLEANROOM.md) has the whole process.

The GPL covers this project's own code. It gives no rights to Rockstar's or Microsoft's work.

**Contributing.** Issues and pull requests are welcome.
- **Bugs:** open the settings menu (F1, or RB + Back on a controller), press **Create bug report**,
  and attach the zip to an [issue](https://github.com/akash-mondal/V-Metal/issues). It holds
  the log, crash details and your settings, nothing from the game.
- **Pull requests:** keep them to the Mac and the iPhone, say what you tested on (Mac or iPhone
  model, settings), and follow the rules above: nothing game-derived in a commit, ever. Changes to
  the upstream trees go into the matching `*-gtav.patch` (regenerate it with `git diff` in that
  tree), so a fresh checkout still builds.

<p align="center"><img src="docs/art/headers/credits.png" alt="Credits" width="480"></p>

## Credits

- **[andrewnakas/gtav-recomp](https://github.com/andrewnakas/gtav-recomp)** and its contributors:
  the recompilation project this fork is built on (the runtime integration, the game fixes, the
  native renderer it extends, the launcher and the original iPhone port).
- **[ReXGlue](https://github.com/rexglue/rexglue-sdk)**: the static recompiler and Xbox 360 runtime.
- **[XenosRecomp](https://github.com/hedge-dev/XenosRecomp)**: Xbox 360 shader translation.
- **[plume](https://github.com/renderbag/plume)**: the rendering abstraction behind the Metal backend.
- **[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)**: SPIR-V to Metal Shading Language.
- **[Snapdragon Game Super Resolution](https://github.com/SnapdragonGameStudios/snapdragon-gsr)**
  (BSD-3-Clause, Qualcomm Innovation Center): the GSR 1 upscaler and the GSR 2 temporal upscaler.
- **CMAA2** (Apache-2.0, Intel): conservative morphological anti-aliasing.
- **[gta5-ios-port](https://git.qilk.de/mirror/gta5-ios-port)** (MIT): the situational touch
  controls and their icons (`gtav/src/ios_touch/`).
- **Apple MetalFX**, **SDL3** and **FFmpeg**.

## License and legal

This project is free software under the **GNU GPL, version 3 or later** (`LICENSE`). Third-party
components keep their own licenses.

No Rockstar Games or Microsoft code, data, shaders or title-update files are in this repository,
and the project never used leaked source code. What you make from your own discs is for you alone.

Grand Theft Auto and Grand Theft Auto V are trademarks of Take-Two Interactive Software. This project is
not affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Microsoft, Apple or
Qualcomm. The artwork in `docs/art` is original and drawn in code.

---

<sub>Developed and tested on a base Apple M5 Mac with a 1080p 144 Hz display, and an iPhone 17.</sub>
