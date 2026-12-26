# OpenRayman

An open source reimplementation of the *Rayman 2: The Great Escape* engine in modern C++,
targeting Windows, Linux and Android. Free for anyone to use, under the GPL/LGPL (see [License](#license)).

This continues [imaginaryPineapple's OpenRayman](https://github.com/imaginaryPineapple/OpenRayman)
(2016), rebuilt on a current toolchain. See [docs/ROADMAP.md](docs/ROADMAP.md) for where it's heading.

> **OpenRayman is an unofficial fan project. It is not affiliated with, endorsed by, or connected to
> Ubisoft in any way.** Rayman and Rayman 2: The Great Escape are trademarks of Ubisoft
> Entertainment. You need your own legally obtained copy of the game (GOG) to use OpenRayman.

## Where it stands

OpenRayman opens every level of the original game and lets you play the first worlds, up to and including the Menhir Hills. Two phases run
at the same time now: making it a game (Phase 3) and building the whole game around it (Phase 4).

| Phase | What it's about | Status |
| --- | --- | --- |
| 0. Foundation | Modern toolchain, texture and music readers, test tools | ✅ Done |
| 1. Level data | Reading the levels: scenery, scene tree, pointers, all 70 levels | ✅ Done |
| 2. Looking like the game | Characters, animation, the game's lighting, fog and sky | ✅ Done |
| 3. Making it a game | Sounds, collision, the game's scripts, Rayman walking around | ⬅ **In progress** |
| 4. The whole game | Saves, menus, cutscenes, every level, widescreen | ⬅ **In progress, alongside Phase 3** |
| 5. Android | Touch controls, phone performance | Planned |
| Later | Modern lighting, achievements | Planned |

What works today:

- All 70 levels load with their scenery, characters, animation, lighting, fog and sky, worked out
  from the original program.
- The game's own scripts run: Rayman walks, runs, jumps, swims, climbs and shoots, with the game's
  camera, sounds and music. The Woods of Light, the Fairy Glade, the Marshes of Awakening, the
  Bayou, the Sanctuary of Water and Ice and the Menhir Hills play through.
- Dialogs, the HUD, the main and pause menus in the game's own look, with mouse, touch and gamepad.
- Saves in the game's own format, in OpenRayman's own folder (up to 999 slots, optional autosave).
- Tools for looking inside the game's files (`ortool`) and for recording the real game to compare
  (`tools/r2record.py`).
- A launcher that finds your game and has all the settings in one place.

Not yet: the levels past the Menhir Hills load, but are mostly untested and may not be finishable,
and many cutscenes are missing.
Details are in [docs/ROADMAP.md](docs/ROADMAP.md); the open work is on the project's task board.

Some media from OpenRayman:

|Murfy Tutorial| Ly Dialogue |
|---|---|
|<img width="2560" height="1440" alt="Base Profile Screenshot 2026 11 05 - 18 22 28 10" src="https://github.com/user-attachments/assets/b5975001-5dfc-46b3-88d7-e03a3a555b43" />|<img width="2560" height="1440" alt="Base Profile Screenshot 2026 11 05 - 18 32 03 84" src="https://github.com/user-attachments/assets/2867cac5-8412-432e-b03b-d68ad7059d01" />|

| Graphics options | Autosaves |
|---|---|
|<img width="2560" height="1440" alt="image" src="https://github.com/user-attachments/assets/d09540ff-6abe-4853-bc1e-db33c7c9748f" />|<img width="2560" height="1440" alt="image" src="https://github.com/user-attachments/assets/eca5971c-dac4-41a1-846b-d3f54a665811" />|

| Proper faraway backdrops and skyboxes in cutscenes |
|---|
| https://github.com/user-attachments/assets/8afabcac-85d2-4193-a91c-23ee43ab1277 |



## Improvements over the original

OpenRayman plays like the game, but fixes and polishes where it can. Most of it can be switched off
with **Options → Graphics → Visual improvements**. A few highlights:

- Widescreen and any resolution, smooth motion at high refresh rates, antialiasing, and a Vulkan
  renderer next to OpenGL.
- Gamepad rumble on hits, freed cages, explosions, landings and key cutscene moments.
- Cutscenes can be skipped (hold Enter), and loading screens fade in and out.
- Soft leaf edges, no shadow limit, far backdrops in cutscenes, flowing water and liquids, glowing
  lanterns, rippling tar lakes.
- Fixes for glitches the original has: stray frames before a cutscene cut, black squares on some
  textures, snapping animation loops.

The full list, with what the game does and what we do instead, is in
[docs/IMPROVEMENTS.md](docs/IMPROVEMENTS.md).

## Playing the preview

Downloads for Windows and Linux are on the
[releases page](https://github.com/huntyh/OpenRayman/releases). Unpack one, start
`openrayman-launcher` and point it at your copy of the game. [docs/PLAYING.md](docs/PLAYING.md) has
the controls, how far it plays, where the saves are and how to report a problem.

## You need the game

OpenRayman ships no game data. It reads the files of your own copy of Rayman 2 (PC), for example the
[GOG version](https://www.gog.com/game/rayman_2_the_great_escape). Nothing is converted or copied:
point OpenRayman at the install folder and it reads it as is.

Desktop builds also include `openrayman-launcher`, an optional menu for finding your game,
configuring the engine, checking for new releases and starting OpenRayman. Its font and
pictures come from your own copy of Rayman 2. See [docs/launcher.md](docs/launcher.md).

## Building

### Windows

Install [Visual Studio 2022](https://visualstudio.microsoft.com/) or the free *Build Tools for
Visual Studio 2022* with the **Desktop development with C++** workload. It includes CMake and Ninja.
Then, in PowerShell from the repository folder:

```powershell
.\build.ps1             # debug build, then runs the tests
.\build.ps1 -Release    # optimized build
.\build.ps1 -Package    # the download package: a zip in build\windows-package
```

Programs end up in `build\windows-debug\bin` (or `windows-release`).

### Linux

You need a C++20 compiler (GCC 13+ or Clang 17+), CMake 3.25+, Ninja, and the development packages
SDL3 needs for windowing and audio (on Debian/Ubuntu: `libx11-dev libxext-dev libwayland-dev
libxkbcommon-dev libegl-dev libpulse-dev libasound2-dev`).

```bash
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
```

Dependencies (SDL3, glm, doctest) are downloaded automatically during the first configure.

## Running

```
openrayman [--game "<Rayman 2 folder>"] [--level <name>]
```

For checking things by eye there are also `--camera x,y,z,yaw,pitch` (as P copies it), `--time <seconds>`,
`--screenshot <file>`, `--actor-state <node>:<state>` and `--behaviour <node>:<index>` (start an actor's
scripts in another behaviour, e.g. `--behaviour 4:1` for The Woods of Light's floating specks),
`--lighting on|off`, `--luminosity <n>`, `--edge-clamp on|off` and
`--collision on` (what the level collides with, coloured by surface type; L, F6/F7, F2 and C in the viewer).

Gameplay (The Woods of Light first):

```
openrayman --game "<Rayman 2 folder>" --level Learn_10 [--start new|portal|intro] [--save <1..999>] [--story-bits 1095,1143]
            [--keys <name:from-to,...>] [--camera x,y,z,yaw,pitch]
```

`--save 1` (up to 999) restores an OpenRayman slot at level load and takes precedence over `--start`.
On Windows, slots live in `%APPDATA%\OpenRayman\OpenRayman\SaveGame`. Place `portable.txt` next to the executable to use its `SaveGame` folder, or set `OPENRAYMAN_SAVE_DIR` to choose a save root. `ortool mksave Learn_10 1` creates a mock slot (set `OPENRAYMAN_GAME_DIR` first). The game installation's saves are never used by default.

Without `--save`, Learn_10 defaults to a first visit, including Rayman's opening scene and the
tutorial cage. Other levels keep their usual startup. Use `--start new` to request a first visit
or `--start portal` to request a revisit. `--story-bits` sets a save's
story bits at load, `--keys` holds keys on schedule as in `ortool run`, and `--camera-log <file>`
writes the camera's position every tick as CSV. Without `--camera` it plays seen through the
game's camera.

More options: `--start intro` also plays the level's opening scene on a new game (`Learn_10`,
diagnostic). `--loading-screens off` cuts straight between levels instead of showing the loading
picture. `--autosave on|off` sets autosave for the `--save` slot (or slot 1). For reproducible
captures, `--place x,y,z,yaw[@seconds]` puts Rayman at a spot at load or at that time,
`--entry <level>,<reason>` passes procedure 343's arrival bytes, and `--window-size <w>x<h>` sets
the window size at start. `--renderer gl|vulkan` picks the renderer, `--antialiasing 0|2|4|8` the
number of samples, and `--texture <n>` opens the texture browser at that texture.

On first start without `--game`, a folder picker asks for your Rayman 2 folder and remembers it.
It opens the main menu, as the game does, or the level given with `--level`. A `--save` without
`--level` restores into The Woods of Light (`Learn_10`).

**Testing keys.** The fly camera, the texture browser and the music player below are for testing. A
build of your own has them; the downloads leave them off, so there Tab does nothing and a level
can't be left by accident. `--dev-tools on` (or `OPENRAYMAN_DEV_TOOLS=1` in the environment, which
also works through the launcher) turns them on, `--dev-tools off` turns them off, and `--camera`
turns them on unless you say otherwise. Esc, O, F8, F9, F10 and F11 work either way.

In a level:

| Key | Action |
| --- | --- |
| W A S D | Move |
| Hold right mouse button | Look around |
| Space or E / Ctrl or Q | Up / down |
| Shift | Move 4× faster |
| Mouse wheel | Change movement speed |
| Page Down / Page Up | Next / previous level |
| Home | First level |
| R | Back to the start position |
| P | Copy the current position (as `--level ... --camera ...`) to the clipboard and save a picture, for bug reports; both are also listed in `screenshots/captures.txt` beside the program |
| F3 | Pause or resume the animations |
| L | Switch between the game's lighting and fog and a plain light |
| F6 / F7 | Darker / brighter, like the game's luminosity setting |
| F5 / F4 | Put the actor you're looking at into its next / previous state (Shift: its whole family), to preview animations the game's scripts would pick |
| G | Turn the level's scripts on and off |
| T | Switch to the texture browser and back |
| Tab | Play: the keyboard goes to the game (arrows, A jump, Space shoot, Shift walk, Q/W camera, Ctrl recentre) until Tab again |

In the texture browser:

| Key | Action |
| --- | --- |
| Left / Right, mouse wheel | Previous / next texture |
| Up / Down, Page Up / Page Down | Jump 25 textures |
| Home / End | First / last texture |

Anywhere: M / N for the next / previous music track, Space to pause it (in the texture browser),
O to choose a different game folder, F11 for fullscreen, Esc to quit. The window title shows where
you are.

F10 starts and stops a debug recording for bug reports ([PLAYING.md](docs/PLAYING.md#found-a-problem)).

Performance: F8 shows where each frame's time goes (scripts, movement, drawing, the GPU, waiting
for the monitor) and how many draw calls and triangles it took, updated every second;
`OPENRAYMAN_PROFILE=<file.csv>` logs the same once a second. F9 cycles vsync: on (waits for the
monitor, but shows a late frame at once instead of a whole refresh later, where the driver
supports it), strict (always waits) and off. `--vsync on|strict|off` and `--fps-limit <n>` set
them at start; with an adaptive-sync (FreeSync, G-Sync) monitor, a cap a few frames under the
refresh rate is the smoothest. Use the release build (`.\build.ps1 -Release`) for judging speed:
the debug build is several times slower.

### ortool

`ortool` is a command line tool for checking the game data:

```
ortool info "<game folder>"                 Summary: levels, archives, music
ortool textures "<game folder>" <out>       Export every texture as PNG
ortool music "<game folder>" <out>          Export every music file as WAV
ortool bank "<game folder>" <bank|all> [out] A BNM sound bank's events, and its samples exported
ortool sound "<game folder>" <id>           Resolve a bank << 16 | event id to what it plays
ortool level "<game folder>" <name|all>     Load a level and check all its pointers
ortool gpt "<game folder>" <level>          The level header: Fix actors, world roots, animation bank
ortool obj "<game folder>" <level> <out>    Export a level's scenery as OBJ with textures
ortool scene "<game folder>" <level>        Print a level's scene tree
ortool actors "<game folder>" <level>       The level's actors and their 3D data
ortool pose "<game folder>" <level>         The main actor's animation channels at frame 0
ortool motion "<game folder>" <level>       Every actor: node, position, animation, how far its parts move
ortool states "<game folder>" <level> <node> A family's states and their animations
ortool anim "<game folder>" <level> <index> <frame> One animation bank entry at one frame
ortool lights "<game folder>" <level>       Sectors and their lights
ortool collide "<game folder>" <level|all> Collision data: collide sets, element types, surface flags
ortool brain "<game folder>" <level> [node|block+offset] The scripts of one actor by scene node or by memory address
ortool run "<game folder>" <level> <ticks> [node] [keys] Runs the level's scripts for that many 60 Hz ticks and lists what changed (keys held as Up:60-200,A:100-110)
ortool camrun "<game folder>" <level> <ticks> <keys> The same run, with the game camera's blocks and view each tick
ortool input "<game folder>" <level>        The input actions and the keys each one tests
ortool floor "<game folder>" <level> <x> <y> Every collision surface over or under a point: height, normal, flags, sector
ortool save <slot>                          Decode one of our save slots (needs OPENRAYMAN_GAME_DIR; or: save "<folder>" <slot>)
ortool mksave <level> <slot> [--story-bits a,b,...] Write a mock save slot (needs OPENRAYMAN_GAME_DIR)
ortool refs "<game folder>" <level> <block> <hexoff> Every pointer that leads to this spot, walked backwards
ortool mesh "<game folder>" <level> <block> <hexoff> What a physical object shows: sprites, elements, material colours
ortool peek "<game folder>" <level> <block> <hexoff> <words> Raw words at a memory spot
ortool dsb <file.dsb>                       Print a DSB script
ortool cnt <file.cnt>                       List a texture archive
```

`ortool run` also reads settings from the environment: `ORTOOL_PLACE=x,y,z,yaw@tick` puts Rayman
somewhere at that tick (several separated by `;`), `ORTOOL_START=new` starts a first visit,
`ORTOOL_COST=1` ranks the actors by how long their scripts take, `ORTOOL_VARS=node:i,j` prints an
actor's variables after the first tick, `ORTOOL_IDS=1` lists every actor's id, flags and type,
`ORTOOL_TEXT=1` logs each dialog event, and `ORTOOL_SHOTS=1`, `ORTOOL_TARGETS=1`,
`ORTOOL_SOUNDS=1`, `ORTOOL_CONTACTS=1`, `ORTOOL_ACTOR_SURFACES=1` and `ORTOOL_NEAR=x,y,r` add
traces and checks.

## Testing

See [docs/TESTING.md](docs/TESTING.md). Setting `OPENRAYMAN_GAME_DIR` to your install folder also
runs the unit tests against your real game files, and checks `ortool`'s output for a few commands
against pinned checksums (only the checksums are in the repository). After a deliberate change, the
failing check saves the new output in `build/<preset>/tests/ortool_output` and prints its checksum to
pin in `tests/CMakeLists.txt`.

The test suite runs in parallel (one `ctest` entry per test file; a release build and test run with
real game data takes about a minute), and CI builds and tests on both Windows and Linux.

## Layout

| Folder | Contents | License |
| --- | --- | --- |
| `libopenrayman/` | Readers for the game's file formats, no dependencies | LGPLv3 |
| `src/` | The engine | GPLv3 |
| `tools/ortool/` | Data inspection tool | GPLv3 |
| `tests/` | Unit tests (doctest) | GPLv3 |
| `lib/` | Vendored glad (OpenGL loader) and stb_image_write | their own, see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) |
| `data/` | Controller prompt glyphs (Kenney Input Prompts 1.5A) | CC0-1.0, see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) |
| `android/` | The 2016 Android launcher, kept for reference until the Android port (Phase 5) | GPLv3 |
| `docs/` | Roadmap, testing guide, [file format notes](docs/FORMATS.md) | GPLv3 |

## How this is made

This continuation of OpenRayman is written by AI. Claude, an AI model by Anthropic working in
Claude Code, leads the code, the reverse engineering of the file formats and the documentation, and
reviews everything that goes in. It hands bounded jobs to a few helpers:

- **GPT** (OpenAI, through Codex): tracing the executable and implementing features from those
  findings (standing on actors, the dialogs and their glyphs, the arrival camera, ...)
- **DeepSeek** (through Reasonix): smaller exact investigations of the executable's handlers
- **Qwen**, running locally: routine pieces such as boilerplate and test scaffolds

Their results are always checked against the game data and the executable before use.
**huntyh** runs the project: deciding what to build, testing every step against the real game and
reporting what looks wrong, and keeping the project's rules.

Every commit made this way says so in its message ("Co-Authored-By: Claude", plus the helper when
one did the work, e.g. "Co-Authored-By: GPT-6.1 Terra"), so the history shows exactly which work
came from where.

## FAQ

### Why?

I wanted to play the game on my phone and emulating it would've been lazy, so we're doing it this way.
And it seemed like a fun project.

### Is this vibe-coded? 

Yes. [How this is made](#how-this-is-made).

### Will this exactly match the original game?

I'm not sure if that's possible, there are a lot of things that need to be figured out, it won't ever be 1:1. E.g. sliding on slopes has a fractional acceleration difference in our build, tiny differences like that.

### When will it be ready?

Hard to say, there are a lot of things to do that will involve me playing through both the original and this game probably several times.
I'll try to aim for a release so people can try it though.

### What's the point?

I wanted to preserve this game as I played it a lot in my childhood, though I mostly played the PS1 version which is... different.
This project will add improvements and do its best to preserve - and boost - the original's art direction.
It already runs at uncapped framerates, does texture clamping better than the original and even fixed a few bugs the original had. The goal is to bring the game on phones, Linux, your fridge, whatever.


## Contributing

Contributions are welcome. Please read [CONTRIBUTING.md](CONTRIBUTING.md) first: it covers how we
keep the project free of Ubisoft assets and copied code.

## License

OpenRayman is free software: anyone may use, study, share and modify it.

- **The engine and tools** (everything outside `libopenrayman/`) are licensed under the
  **GNU General Public License v3**, inherited from the original OpenRayman. See
  [LICENSE_openrayman](LICENSE_openrayman).
- **libopenrayman** (everything in `libopenrayman/`), the library that reads the game's files, is
  licensed under the **GNU Lesser General Public License v3**, so other tools can use it more freely.
  See [LICENSE_libopenrayman](LICENSE_libopenrayman).
- Third party components keep their own licenses. Full texts are in
  [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

These licenses cover OpenRayman's code only. They grant nothing for Rayman 2's game data, which
remains Ubisoft's property.

## Credits

OpenRayman stands on the work of many people in the Rayman community who reverse engineered and
documented this game over two decades. Thank you.

### Original project

- **imaginaryPineapple** (Hannes Mann): created [OpenRayman](https://github.com/imaginaryPineapple/OpenRayman)
  in 2016, including the first open decoders for CNT, GF, APM and DSB files and the original Android
  launcher. This project continues that work under the same licenses.

### This continuation

- **huntyh**: project lead, testing and bug reports (Teensies aren't upside-down anymore)
- **Claude** (Anthropic): code, format research and documentation, see [How this is made](#how-this-is-made).
- **GPT** (OpenAI), **DeepSeek** and **Qwen**: helpers for executable tracing, features and
  routine pieces, see [How this is made](#how-this-is-made).

### Rayman 2 research

- **szymski** (Szymon Jankowski): [Rayman2Lib](https://github.com/szymski/Rayman2Lib), tools for
  Rayman 2 modding and content extraction. The original libopenrayman drew heavily on it, and our
  understanding of the formats builds on it (MIT, see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)).
- **Synthesis**: [Ray2Get](https://github.com/Synthesis/ray2get), the APM music converter first
  released in 2009, whose format description the APM decoder is partly based on.
- **The Raymap team** (byvar and contributors): [Raymap](https://github.com/byvar/raymap), the map
  viewer for OpenSpace games, used as a reference for how the engine's data fits together. No code
  is taken from it.
- **LawlessCowboy**: [ray3](https://github.com/LawlessCowboy/ray3), the decompilation of the Korean
  PS2 *Rayman 3*, whose recovered debug information gives the engine's original names and structure.
  We read it as a reference for the shared OpenSpace engine. No code is taken from it.
- **The UnLockRay community**, for years of Rayman 2 research and knowledge sharing.
- **The RaymanPC community** and everyone who documented OpenSpace on its
  [wiki](https://raymanpc.com/wiki/en/OpenSpace) and forums.

### Libraries and assets

- [SDL 3](https://libsdl.org) by Sam Lantinga and contributors (zlib license)
- [GLM](https://github.com/g-truc/glm) by G-Truc Creation (MIT)
- [glad](https://github.com/Dav1dde/glad) by David Herberth, with Khronos OpenGL definitions
  (WTFPL/CC0 and Apache-2.0)
- [stb_image_write](https://github.com/nothings/stb) by Sean Barrett (MIT or public domain)
- [doctest](https://github.com/doctest/doctest) by Viktor Kirilov (MIT), for the tests
- [Kenney Input Prompts](https://kenney.nl/assets/input-prompts) (1.5A) by [Kenney](https://www.kenney.nl) (CC0, public domain), for gamepad button and keyboard keycap glyphs

The 2016 version also used gl3w, nlohmann json, lodepng, mingw-std-threads and FLAC; thanks to their
authors as well. They're no longer part of the project.

### Tools

- [Vikunja](https://vikunja.io) ([source](https://github.com/go-vikunja/vikunja)) by kolaente and
  contributors (AGPL-3.0): the self-hosted task board, with its built-in MCP server, where we and
  our AI helpers keep track of the open work.

### And

- **Ubisoft Montpellier** and everyone who made Rayman 2, a game worth preserving.
