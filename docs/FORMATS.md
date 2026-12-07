# File formats

What OpenRayman knows about each Rayman 2 (PC, GOG release) file format, and where that knowledge
came from. Update this whenever a format is added or corrected.

**Sources** used below:

- **Own analysis**: our own experiments on the game files (hex dumps, statistics, trial decoding),
  or our own study of how `Rayman2.exe` reads a file. In both cases we write the implementation
  ourselves from that understanding; no code is copied.
- **Old OpenRayman**: the 2016 code by imaginaryPineapple.
- **Rayman2Lib**: [szymski/Rayman2Lib](https://github.com/szymski/Rayman2Lib) (MIT).
- **Ray2Get**: [Synthesis/ray2get](https://github.com/Synthesis/ray2get) and its APM description.
- **Raymap**: [byvar/raymap](https://github.com/byvar/raymap), used as a reference only (it has no
  license, so no code may be taken from it).
- **ray3**: [LawlessCowboy/ray3](https://github.com/LawlessCowboy/ray3), the Rayman 3 (PS2, Korean)
  decompilation. It is used as a reference only, for the original names its debug information
  recovers. It has no license, so no code may be taken from it. Rayman 3 runs on a later engine,
  so every name is checked against `Rayman2.exe`.

**Paths in these notes.** Paths under `H:\r2export` (live recordings of the real game, exe
decompilations, exports, working notes) point to the maintainer's own working folder. They are not
published because they contain game data or are derived from `Rayman2.exe`. They show where a finding
came from. To check a finding yourself, use the tools the note names (`ortool`, `tools/r2live.py`,
`tools/r2record.py`) or a decompiler on your own copy of the game. Paths under `build/helpers/` are
the maintainer's local helper outputs as well; `build/` is not in the repository.

## Summary

| Format | Files | Status | Implementation |
| --- | --- | --- | --- |
| CNT archive | `Textures.cnt`, `Vignette.cnt` | Complete | `cnt_archive.cc` |
| GF texture | inside CNT | Complete for the formats in use (888, 8888) | `gf_texture.cc` |
| APM music | `World/Sound/*.apm` | Complete, see open question | `apm_audio.cc` |
| DSB script | `Game.dsb`, `<Level>.dsb` | All sections in the game parsed; some meanings unknown | `dsb_script.cc` |
| SNA memory blocks | `Fix.sna`, `<Level>.sna` | Block layout complete; contents interpreted by the other format notes | `sna_file.cc`, `memory_image.cc` |
| Relocation tables | `Fix.rtb/.rtp/.rtt/.rts` | Complete | `relocation.cc` |
| LEVELS0.DAT | `World/Levels/LEVELS0.DAT` | Complete | `relocation.cc` |
| GPT | `Fix.gpt`, `<Level>.gpt` | Level header (Fix actors, world roots) and the animation bank; some header fields unknown | `pointer_stream.cc`, `level_header.cc` |
| Super objects | inside SNA | Tree links complete | `scene.cc` |
| Actors, animations | inside SNA, GPT | Object lists, animation bank, posing and blending frames, events, morphs | `actor.cc`, `animation.cc` |
| Static geometry | inside SNA | Meshes, triangles, UVs, materials, sprites (type 3) | `geometry.cc` |
| Collision | inside SNA | The level's collision triangles and surface flags, actors' zones and their per-state groups; some flag meanings not yet | `collision.cc` |
| Input | inside `Fix.gpt`, SNA | Input actions and their key expressions; joystick kinds partly, 17..32 not yet | `input.cc` |
| PTX | `Fix.ptx`, `<Level>.ptx` | Texture slots and names; trailing values unknown | `texture_table.cc` |
| Scripts (AI) | inside SNA | Brains, models, behaviours, reflexes, macros, variables, script nodes, dialogs and the story bit table; keywords, operators and most handlers named | `brain.cc`, `script_text.cc` |
| BNM sound banks | `World/Sound/*.bnm` | Reader complete for effects and themes; effects and music themes play (`src/audio/sound_player`) | `bnm_bank.cc` |
| SND | `<Level>.snd`, `Fix.snd` | Pair list understood; see [formats/sound.md](formats/sound.md) | |

## The docs, one line each

| Doc | What it covers |
| --- | --- |
| [formats/sna.md](formats/sna.md) | SNA files: masked memory dumps in blocks, per-file memory maps, the relocation tables |
| [formats/levels0-dat.md](formats/levels0-dat.md) | LEVELS0.DAT: the encrypted per-level relocation tables hidden in 150 MB of filler |
| [formats/gpt.md](formats/gpt.md) | GPT/PTX streams, the level header, Fix actor placements, the scene tree, texture lists |
| [formats/geometry.md](formats/geometry.md) | Static geometry: sectors, meshes, triangles, UVs, materials, sprites |
| [formats/lighting.md](formats/lighting.md) | Sector lights (ambient, parallel, spherical, fog), boxes, how lights combine with materials |
| [formats/collision.md](formats/collision.md) | The level's collision triangles, surface flags, actors' zones and their per-state groups |
| [formats/input.md](formats/input.md) | Fix's 138 input actions: key expressions and the counters scripts test |
| [formats/animation.md](formats/animation.md) | Actor object lists, the shared animation bank, posing, blending, events, morphs |
| [formats/scripts.md](formats/scripts.md) | AI brains, models, behaviours, reflexes, macros, the 41 node types, dialogs, the story bit table and [animated part handlers](formats/scripts.md#animated-part-handlers-in-the-pc-scripts) |
| [formats/particles.md](formats/particles.md) | Particle effects: how scripts start them, how the engine moves, fades and draws them |
| [formats/particle_kinds.md](formats/particle_kinds.md) | Every particle kind: PC handler, how many levels use it, whether we have it |
| [formats/dynamics.md](formats/dynamics.md) | The dynamics base, per-state mechanics, gravity, one tick of movement |
| [formats/generated.md](formats/generated.md) | Generated actors (function 66): Rayman's shot, what the copy gets, how it goes away |
| [formats/sound.md](formats/sound.md) | BNM banks, events and resources, the `.snd` slot fix-up, music themes, where sounds come from |
| [formats/menu.md](formats/menu.md) | The main menu level and its screen-space text layer |
| [formats/camera.md](formats/camera.md) | The camera actor, its parameter blocks, the solve and mechanics, Q/W turning |
| [formats/text.md](formats/text.md) | Text rendering: the shared font data and the game's two drawing paths |
| [formats/jail20-handover.md](formats/jail20-handover.md) | The Jail_20 hand-over: Globox, the dialogue and settling |
| [formats/saves.md](formats/saves.md) | General and level saves: registered variables, the type-5 out-of-world bits, the HUD counters, our revisit snapshot |

## CNT texture archives

u32 directory count, u32 file count, u8 "names XORed" flag, u8 checksum flag, u8 name XOR key; then
length-prefixed directory names, a checksum byte, and per file: directory index, name, a 4 byte
content XOR key, checksum, offset and size. File contents are XORed with the 4 byte key, except the
last `size % 4` bytes, which are stored as is.

- Sources: old OpenRayman (header and names); the unencoded tail: Raymap; confirmed by own analysis
  (all 1,671 textures decode).

## GF textures

u32 format (888 = BGR, 8888 = BGRA, the values are decimal), u32 width, u32 height, u8 channels,
u8 run-length marker byte; then each channel as a separate run-length encoded plane (B, G, R, A),
rows stored bottom to top. A marker byte is followed by (value, count).

- Sources: old OpenRayman; confirmed by own analysis (decoded loading screens checked by eye).

## APM music

A WAVEFORMATEX header (format tag `0x2000`), `vs12` at `0x14`, the right channel's initial predictor
and step index at `0x2C`, the left channel's at `0x38`, `DATA` at `0x60`, nibbles from `0x64`.
Standard IMA ADPCM, 4 bits per sample. Stereo data is byte pairs of (left, right), high nibble
first; mono files (only `outro1.apm`) are one nibble per sample.

- Sources: Ray2Get and old OpenRayman (header fields, IMA ADPCM).
- Own analysis: nibble order (high first, by measuring smoothness), and the channel pairing. The old
  decoder paired the first byte with the `0x2C` state, which made 54 tracks clip on one side; the
  correct pairing removes all of it.
- Open question: Ray2Get's README says the game's own decoder DLL clears the 3 lowest bits of `step`
  for every sample, which builds up a DC offset. We decode standard IMA ADPCM, which may sound slightly
  different from the game. To compare by ear later.
- Music is adaptive: most files are 2–3 second pieces the game sequences at runtime. The sequence
  lists are in the BNM banks, as resource type 11 (see below): [formats/sound.md](formats/sound.md)
  has the layout.

## BNM sound banks and SND files

See [formats/sound.md](formats/sound.md). Bank layout, events and resources, the `.snd` slot
fix-up, the music themes and their state in memory, and where each sound comes from (channel,
falloff, footstep variants).

- Sources: own analysis of all 405 banks and of `FUN_00453990`, `FUN_00453BF0`,
  `FUN_00453F50`/`FUN_00453F90` (id lookups), `FUN_00452D50`/`FUN_00457E60` (play dispatch) and
  `FUN_0044D2F0` (`.snd` fix-up).

## DSB scripts

The whole file after the first 4 bytes is XOR masked; the first 4 bytes are the initial mask (see
the mask under [LEVELS0.DAT](formats/levels0-dat.md#table-data)). Decoded, it's a list of sections:
u32 section id, entries (u32 id + arguments), u32 `0xFFFF`. Strings are u16 length + characters.
Known sections: memory pools (`0x00`), level list (`0x1E`), data directories (`0x28`), texture archives
(`0x40`), loading screens (`0x46`), options (`0x64`), sound banks (`0x5C`), and `0x20`, `0x5A`, `0x6E`
whose meaning is unknown.

The loading screen's picture entry (`0x47`/`0x48`) is either a plain name (the Hall of Doors:
`Rayman.bmp`) or `Random<name,first,last,...>` triplets: `Random<VigLoadLearn,1,1,VigLoadMisc,1,6>`
names `VigLoadLearn01` and `VigLoadMisc01`..`06`, two-digit numbers, exactly the names in
`Vignette.cnt` (`dsb_vignette::pictures`).

- Sources: old OpenRayman (mask algorithm, section structure, several sections); own analysis
  (loading screen colours are floats, the option entry has three strings, sections `0x5A`/`0x5C` in
  level DSBs; the picture numbering, matched against the `Vignette.cnt` listing, 2026-11-16).

## SNA memory blocks, relocation tables

See [formats/sna.md](formats/sna.md). Memory dumps cut into blocks, each with its original address;
relocation tables list every pointer slot.

- Sources: Raymap (general model of blocks and relocation tables); own analysis (exact Rayman 2 PC
  layout, runtime-only regions, and that each file's pointers use the addresses that file announced,
  which differ by 8 bytes for some Fix blocks).

## LEVELS0.DAT

See [formats/levels0-dat.md](formats/levels0-dat.md). The per-level relocation tables, encrypted and
hidden at computed positions in 150 MB of random filler.

- Sources: own analysis, from studying how `Rayman2.exe` locates and decodes the tables. Verified on
  all 70 levels.

## GPT, PTX and super objects

See [formats/gpt.md](formats/gpt.md). Streams whose relocation tables list pointer values in file
order; the level header with the world roots and how Fix's actors join a level; the scene tree;
texture lists.

- Sources: own analysis (stream model, header, Fix actor placements, PTX, texture descriptions);
  super object layout and world root names from Raymap (reference only), every field confirmed by own
  analysis across all 70 levels.

## Static geometry

See [formats/geometry.md](formats/geometry.md). The chain from sectors down to triangles, UVs and
materials.

- Sources: structure chain from Raymap (reference only); Rayman 2 PC offsets and sizes from own
  analysis, verified over all 70 levels and by eye on Learn_10.

## Lighting and fog

See [formats/lighting.md](formats/lighting.md). Each sector's static lights (ambient, parallel,
spherical, fog), its box and virtual flag, and how lights combine with material colours.

- Sources: own analysis (offsets, list layout, box, virtual flag, counts over all 70 levels); field
  names and the way lights combine with materials from Raymap (reference only); the overall
  brightness by eye against the real game.

## Scripts

See [formats/scripts.md](formats/scripts.md). Each actor's brain leads to an AI model shared by
its kind: behaviours (rules every frame, plus a schedule that resumes where it stopped), reflexes,
macros and designer variables. Script nodes are 8 bytes (parameter, cache, indent, type), run by
the exe's tree-walking interpreter through 41 node types.

- Sources: own analysis of `Rayman2.exe` and the data of all 70 levels; Raymap for orientation only.

## Particles

See [formats/particles.md](formats/particles.md). Scripts start effects with procedure 503 (kind,
point, vector, game material, number). The [kind inventory](formats/particle_kinds.md) covers
all 70 levels, including generated actor scripts. The executable's pool slots include a
draw value at +0x38. The screen image pass uses a separate per-layer depth.

- Sources: own analysis of `Rayman2.exe`, the installed sprite drivers and the script nodes.
  Earlier helper model traces were re-checked against the executable.

## Dynamics

See [formats/dynamics.md](formats/dynamics.md): the dynamics base at `[[actor+8]]`, the mechanics a
state installs, gravity and one tick of movement.

- Sources: own analysis of `Rayman2.exe`; a helper model's notes checked where marked.

## Generated actors

See [formats/generated.md](formats/generated.md): the pool function 66 copies template actors into
(Rayman's shot), what each part of the copy gets, and how they go away again.

- Sources: own analysis of `Rayman2.exe`, a helper model's traces checked against the Learn_10 template's memory.

## Collision

See [formats/collision.md](formats/collision.md). Physical object +4 points to a collide set whose
last slot (+0xC) is the mesh the level collides with, often the visible one. Triangles carry
surface flags through game material +0xC → collide material +2.
The [camera trigger point test](formats/collision.md#camera-trigger-point-tests) uses an in-world
actor's origin and the controller's active kind-0 zone. [Dynamics](formats/dynamics.md#jail_20s-chute-entrance-card-106)
describes body-sphere support at the chute lip.

- Sources: own analysis of the data of all 70 levels and of `Rayman2.exe`; a helper model's traces
  re-checked against both.

## Input

See [formats/input.md](formats/input.md). Fix.gpt names 138 input actions; each is a small prefix
expression over keys (DirectInput scan codes), joystick buttons and other actions, and a counter
scripts test (frames held, or negative frames since release).

- Sources: own analysis of `Rayman2.exe` and the Fix data, checked against the game's controls.

## Menu

See [formats/menu.md](formats/menu.md). The main menu is an ordinary OpenSpace level with scenery,
actors and AI scripts, plus a screen-space text layer the engine draws on top.

- Sources: own analysis of the retail GOG install (Rayman2.exe and the game files); nothing taken
  from Raymap, Rayman2Lib or any other project.
- Save-name editor (#210) uses our analysis of the Menu script and text slots, plus the
  card's research report on the name handlers, original save list and menu font.
  [Menu format notes](formats/menu.md#name-selection-drawing-105) and
  [save format notes](formats/saves.md#save-names-up-to-12-characters-210).

## Actors and animations

See [formats/animation.md](formats/animation.md). Actors' object lists, and the animation bank shared
by Fix and the level, which turned out to be the large pointer-free part of each level GPT.

- Sources: own analysis (where the bank lives, the Fix/level split, alignment, actor offsets);
  animation structures and posing from Raymap (reference only), checked across all 70 levels and by
  eye on Learn_10.

## The game camera

See [formats/camera.md](formats/camera.md): the camera actor's camera object and its four parameter
blocks, the script procedures that fill them, the solve that picks a wanted position, and the
mechanics that moves the camera there.

- Sources: own analysis of `Rayman2.exe` with capstone, checked against Learn_10's data (the camera
  actor, its default block, the camera controllers' zones).
