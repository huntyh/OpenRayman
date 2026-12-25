# GPT and PTX files, super objects (Rayman 2 PC)

SNA files are memory dumps, but a level also needs entry points into that memory: where the scene
tree starts, which textures to load. Those come from two small companion files per level (and one
pair for Fix): `.gpt` and `.ptx`.

## Streams with a pointer list

GPT and PTX files are not masked and not memory dumps. They are streams the game reads field by
field. Their relocation tables (`Fix.rtp`/`Fix.rtt`, and the level tables in LEVELS0.DAT, types 1 and
3) have the [usual layout](sna.md#relocation-tables), with a single list filed under block `0a/00`.
Unlike SNA tables, each entry's "address" is the **pointer value** itself, listed in the order the
pointers appear in the file:

- Fix.gpt: 67 entries, Fix.rtp: 67 entries, all matching in order.
- Null pointers have no entry.
- A pointer's target block is the entry's target, and its value is an address as the *writing file*
  announced it (Fix for Fix's files, the level for the level's files; see [sna.md](sna.md)).

`pointer_stream` reads these files, and checks every pointer against the next table entry, so a
reader that gets out of step with the real layout fails immediately instead of reading garbage.

## Level GPT header

| Field | Notes |
| --- | --- |
| u32 count | Actors stored in Fix: 10 in every level |
| actors | `count` times: a pointer to the actor, optionally followed by a placement (below) |
| pointer | actual world: the root super object |
| pointer | dynamic world: parent of the level's actors |
| pointer | inactive dynamic world |
| pointer | father sector: root of the level geometry, a tree of sectors |
| pointer | first of the level's entrances (below), or none |
| ... | not decoded yet (more pointers, then the 70 level names, 0x1E bytes each) |

An **entrance** is a place inside the level that a script can name: `rodeo_40$02` is number 2, part 0.
Each is u32 (number << 16 | part), a pointer to a transform and a pointer to the next one. Only Rodeo_40
(2), Plum_00 (4), Plum_10 (7) and Morb_10 (5) have any. How they are used is in
[scripts.md](scripts.md#level-names-with-an-entrance). Own analysis: the loader 0x403730 keeps the
list at 0x4FF760, 0x412BA0 searches it; checked on all 70 levels (2026-12-26).

A **placement** follows an actor if the next pointer is a super object whose data pointer leads back
to that actor. It holds: the super object, a transform (0x58 bytes: u32 type, 3 floats position, two
3×3 float matrices, see [geometry.md](geometry.md#structures)), u32 draw flags, f32 transparency, then the next, previous and parent pointers.
Fix's own super objects are saved without links, because Fix doesn't know the level it will join;
these records supply them. In every level the same 5 of the 10 actors are placed this way; the other
5 have no super object in the level. The first two look like Rayman and the game camera: in
Learn_10 the second sits about 11 units above and slightly behind the first, and the engine starts
its view from there. Not confirmed beyond that.

The player super object is read separately at +0xCA0 relative to the GPT's world-root header
(0x403730, destination 0x500578). Mapmonde selects its own actor rather than Fix Rayman;
the first Fix placement must not be used as an implicit player selector. Checked against all
70 installed GPTs; see [the Hall notes](scripts.md#hall-of-doors-selected-player-and-entry-context-card-39-2026-11-14).

The level's **always-wake super-object list** (`0x50056C`, returned by `0x419BC0` and walked by
`0x40B620` on every sector change) sits at +0x258 relative to the world-root header (+0x1EC inside
the 0xC30-byte global block read into `0x500380..0x500FB0` from `world_header + 0x6C`). Each node
holds a super-object pointer at +0 and the next link at +4. Because `Fix.sna` is shared across all
70 levels, Fix actors that must stay active throughout a specific level (for example Rayman
`0x021515A0` and Global `0x02175A64` in `Ski_10`, and Rayman in `Chase_10`/`Chase_22`) do not
carry bit `0x40` in `standard_game + 0x29`; instead, the level GPT lists them here. Own analysis of
the GOG executable (`0x403730`, `0x40B620`, `0x419BC0`) and all 70 installed GPTs, 2026-12-13.

The world roots sit at the same offsets in every level (block `05/02`, +0x108, +0x1B0, +0x258,
+0x300), and the actual world's 3 children are the other three.

After more header fields (including the 70 level names) comes the animation bank: about 1.8 MB
without pointers in Learn_10, then its events (a few hundred pointers into `04/01`) and morph data.
See [animation.md](animation.md).

The final two u32 words are the startup sound enable flag (its low byte is used) and event ID.
Menu's are 1 and 0x01160000. Own analysis of the GOG executable, 0x403730, and the level GPTs,
2026-11-04; playback and the real-game recording are described in [sound.md](sound.md#level-startup-music-2026-11-04).

## Super objects

The nodes of the scene tree. Each one carries an engine object (an actor, a sector, geometry, ...)
and its position relative to its parent.

| Offset | Field |
| --- | --- |
| 0x00 | u32 type: `1` for the world roots, `2` for actors, other values not identified yet |
| 0x04 | pointer to the engine object |
| 0x08, 0x0C | first and last child |
| 0x10 | u32 number of children |
| 0x14, 0x18 | next and previous sibling |
| 0x1C | parent |
| 0x20 | pointer to the transform |
| 0x30 | u32 draw flags |
| 0x38 | f32 transparency (255 = opaque) |

`scene` rebuilds the tree and cross-checks every link (count, first and last child, siblings in
both directions, parent). This holds for all 70 levels: from 14 super objects in Raycap to 475.

## PTX texture lists

| Field | Notes |
| --- | --- |
| u32 | 1024: the number of texture slots the engine has |
| u32 count | slots used by this file (Fix: 257, Learn_10: 767) |
| pointers | `count` slots, null for unused ones, pointing to texture descriptions |
| ... | one small value per slot (1 for Fix's textures, 2 for the level's), not decoded yet |

Texture description, as far as known:

| Offset | Field |
| --- | --- |
| 0x14 | u32 flags: 0x2 colour key ("_nz", the key colour at 0x2C is transparent), 0x8 alpha ("_aaa"), 0x20 additive ("_ad") |
| 0x18 | u16 height, u16 width: often half of the size at 0x1C; meaning unknown |
| 0x1C | u16 height, u16 width |
| 0x2C | u32 key colour, 0x00BBGGRR, used with flag 0x2: mostly black; Jail_10's mountains `mount1..4_nz` key out their sky grey 0x00DAD9D0 (208, 217, 218). The drivers compare on the 16-bit RGB565 value (`GliVd1vf.dll` 0x10008019 sets `grChromakeyValue`, `GliDX6vf.dll` 0x1000A437), but the exe nudges non-key colours that would round to the key (0x42C370), so in effect only exact key pixels are transparent. Leaf textures with their own alpha (flag 0x800 set too, e.g. `foret_bordtri_nz`, key 0x00315D44) key out their background green; OpenRayman decides how such a texture blends from its own alpha before keying (keying the soft fringe away had made the leaves count as solid). Found by GPT-6.1 Sol (Codex), 2026-11-06; ours keyed only black, so the mountains showed their sky as flat shapes |
| 0x45 | u8 tiling: bits 1 and 2 repeat, 4 and 8 mirror ("_txy" is 3, "_mxy" is 15); which axis each bit is, is not settled (below) |
| 0x46 | file name, NUL terminated, Latin-1, e.g. `textures_foret\foret_bordtri_nz.tga` |

The file named is in Textures.cnt with a `.gf` extension instead of `.tga`. Every one of the 7,570
texture references in the 70 levels exists there. The size at 0x1C matches the GF file for 97% of
them; the rest are off by exactly a factor of two, presumably textures replaced at another
resolution after the levels were built. The GF file's own size is what counts.

Which axis each tiling bit belongs to isn't clear. Across every level, textures with bit 2 (named
"_ty") use UVs beyond 0..1 along the first UV coordinate, which suggests bit 2 repeats that axis and
bit 1 the second, against what the names suggest. But dozens of textures with neither bit also
use UVs outside 0..1 (rocks, planks, lamps), so the bits can't be used to decide clamping. The
renderer instead looks at each triangle: when its UVs stay within one copy of the texture, lookups
are kept half a texel inside that copy, so filtering doesn't bring in the opposite edge as a thin
line (in the sky above the painted jungle walls, or as a crack between strips); triangles that
tile across copies are left alone.

One exception does use the bits: cut-out textures (with transparent pixels) whose tiling byte is 0
are clamped at their edges instead of repeating. The cliff-edge foliage of The Woods of Light,
`foret_bordtri_nz`, has UVs running 6% past both edges along u; repeated, its opaque opposite edge
showed as dark slivers in the sky, clamped it ends at its transparent border as in the game.

## Where this came from

- Own analysis: the stream model and what the GPT/PTX tables contain, the level header and the Fix
  actor placements, the PTX layout, the texture description fields, the LEVELS0.DAT type numbers
  (1 = GPT, 2 = SND, 3 = PTX, confirmed by matching each table to its file).
- The super object field layout and the names of the world roots follow the usual OpenSpace
  terminology, as documented by Raymap (reference only). Each field was confirmed by own analysis:
  the links agree across every super object of every level.
