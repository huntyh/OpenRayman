# Lighting and fog (Rayman 2 PC)

How a level is lit. Rayman 2 PC stores no precomputed light per vertex: each sector lists the
lights that shine in it, and the engine lights surfaces from those, combined with each material's
own colours. Fog is a light too. Everything here lives in the SNA memory image; offsets are from the
start of each structure.

## Sectors

The data of a sector super object (type 0x04, see [geometry.md](geometry.md)):

| Offset | Field |
| --- | --- |
| 0x00 | actors in the sector: first, last, count |
| 0x0C | static lights: first element, last element, u32 count |
| 0x18 | dynamic lights (empty in the saved levels) |
| 0x24 | sectors drawn with this one (head, tail, count; entry: u16, u8 at +2 where 2 = skipped in the normal draw mode, sector super object at +4, next at +8) |
| 0x30 | neighbours a moving position is tested against first (entry: sector super object, next, u32) |
| 0x3C | sectors whose actors stay active with this one (see [scripts.md](scripts.md)) |
| 0x54 | sounds on entering: first element, last element, u32 count at 0x5C (see [sound.md](sound.md#sector-sounds)) |
| 0x60 | box: 3 floats minimum, 3 floats maximum |
| 0x7C | u8: 1 for a virtual sector |
| 0x7F | i8: priority when several boxes hold a point (0x40 in every Jail_10 sector) |
| 0x80 | sky: a visual material, or null (then +0x84 is 100 as well) |

A light list element is the light, then the next element. Sectors share lights: Learn_10's 20
sectors list 225 distinct lights.

The box holds the sector's geometry: over all 70 levels, 605 of 102,016 static vertices lie more than
a unit outside their sector's box. **Virtual sectors** (Learn_10 has 6) overlap ordinary ones and
carry lights for parts of the scenery only: they have no actors and no lights for actors. So the
sector something stands in is the smallest box that holds it, leaving out virtual sectors; an actor
in the gap between two boxes takes the nearest.

## Lights

0x160 bytes each:

| Offset | Field |
| --- | --- |
| 0x00 | u8 on |
| 0x08 | u32 type, see below |
| 0x0C | f32 far |
| 0x10 | f32 near |
| 0x14 | f32 fog: "infinite" distance (50000 in every fog seen) |
| 0x18 | f32 fog: how much fog covers at `near`, out of 255 |
| 0x24 | transform (0x58 bytes): the light's position, and its direction (Z axis) |
| 0x94 | colour: 4 floats red, green, blue, alpha |
| 0xA4 | u8 send: 0 switches the light off |
| 0xA5 | u8 what it lights: bit 1 the scenery, bit 2 actors |
| 0xA6 | u8 painting: lights surfaces whichever way they face |
| 0xA7 | u8 channels: 0 colour and alpha, 1 alpha only, 2 colour only |
| 0xE8 | f32 fog: how much fog covers at `far`, out of 255 |
| 0xF0 | fog: background colour, 4 floats |
| 0x104 | a second transform, the same as the first in every light seen |

Types, over all 70 levels (only these occur):

| Type | Count | Meaning |
| --- | --- | --- |
| 1 | 189 | parallel: sunlight, shining along the transform's Z axis |
| 2 | 10,214 | spherical: full strength within `near`, fading linearly to nothing at `far` |
| 4 | 198 | ambient: the same everywhere |
| 5 | 11 | a parallel variant, not decoded yet: drawn as parallel |
| 6 | 128 | fog, in 62 levels |

Colours go above 1 (up to 10) and below 0: negative lights darken. Of 10,740 lights, 9,727 light the
scenery only, 736 actors only, 267 both, and 10 nothing.

In Learn_10 the three parallel lights all point downward (the matrix's third row is (0, 0, -1),
(0.22, 0.65, -0.73) and (-0.09, 0.53, -0.84)), which is how their direction was settled. The two fog
lights are teal (0, 0.5, 0.5) and pale cyan (0.5, 1, 1), 30 to 70 and 30 to 100 units, around the
waterfall.

## Lighting a surface

As `Rayman2.exe` does it (see "Where this came from"). For each corner, the lights of its sector that
are on (+0x00 and +0xA4 both set) and shine on its kind (scenery or actors) are summed per channel,
red, green, blue and alpha; the channels byte leaves out the colour (1) or the alpha (2):

| Type | Strength |
| --- | --- |
| ambient | 1, summed separately and folded into the material's ambient colour (below) |
| parallel | max(0, −N·D), D the direction it shines |
| spherical | falloff × max(0, N·L), L towards the light; painting lights leave out the facing |
| 5 (box) | not used for lighting yet |

The falloff runs over the **squared** distance: 1 within `near`, then (far² − d²) / (far² − near²),
nothing beyond `far`. The engine also scales it by a factor from the object's matrix (its scale, 1
for the level's own geometry).

The material then turns the sums into a vertex colour:

```
ambient' = L + material ambient + ambient lights × material diffuse      (alpha: no L)
diffuse' = L + material diffuse                                          (alpha: no L)
colour   = clamp(2 × (ambient' + sum × diffuse'), 0, 1)
pixel    = texture × colour
```

L is the luminosity option minus 0.5; the exe's default is 0.5, so L = 0. The doubling and the
clamp happen together when the engine converts the colour to a byte: it adds 24576.0 to the float,
which leaves the value times 512 in the low bits, and clamps that to 0..255. So a surface is fully
lit at half and never brighter than its texture. (An earlier version of ours doubled after clamping,
which let strong lights such as Learn_10's 8.0 pink and 5.0 teal ones by the river tablet glow white,
where the game shows the plain texture.)

**Alpha**: the same sum over the lights' alpha, through the same conversion. Many Learn_10 lights
carry alpha −1 or −0.22 near the water: they make the stream and the waterfall more see-through close
to them, fading out with distance, which gives the waterfall its soft edges and lets the riverbed
show through the stream. The water's material has ambient alpha 0, so it's only as opaque as its
lights make it. Solid surfaces ignore alpha.

**Which lights reach an actor** (own analysis of Rayman2.exe, 2026-12-20, card 244): while a drawn
sector's actors are drawn (0x44B1B0), the sector's static lights that target actors (+0xA5 bit 2) are
pushed onto one list (0x426B80, 300 at most) and popped afterwards. Per actor, 0x45C450 switches each
listed light on or off with 0x426A80: parallel and ambient lights always count, a spherical one when
the distance to the actor's bounding-sphere centre is under its far distance plus the sphere's
radius. Then it pushes the actor's **own light**: actor +0x1C names a holder (+0 on, +0x2C the light,
0x416DB0); when the holder's +0x38 is set, a saved colour set is used instead, the sector lights go
off and the own light isn't pushed. Only 4 actors carry one: Ski_10 nodes 67 (the dream keeper) and 72,
Vulca_20 nodes 53 and 57, each a grey 0.8 parallel light shining steeply down. Sector 10 of Ski_10
lists no sun or ambient light for actors, so without his own light the keeper was nearly black in
ours, where the game shows him evenly lit. The graphics drivers (GliDX6vf.dll, Ray2Fix's GliFixVf.dll,
decompiled to H:\r2export\re\gli) do no lighting: they get finished vertex colours.

**Which sectors are drawn** (own analysis, 2026-11-06, first traced by GPT-6.1 Terra): 0x44B2E0 draws
the camera's sector and then each sector of its +0x24 list, one level deep (not their lists in
turn). The camera's sector is kept from frame to frame (0x44BF80): while its box holds the camera
it stays, unless a higher-priority +0x30 neighbour holds it too; when the camera leaves it, the
first non-virtual +0x30 neighbour that holds it; otherwise 0x44BE50 picks among all boxes holding
the point, non-virtual ones first, the highest priority, then the nearest box centre. In Jail_10
the intro's cave (sector node 16) lists nodes 81, 18 and 20, not node 24, the virtual sector with
the big cloud planes the camera passes right next to; drawing every sector showed them. OpenRayman
draws the level's own scenery the same way (actors are still drawn everywhere). Drawing the other
sectors too showed far-off parts of Learn_10 through its sky (huntyh, 2026-11-06). Sectors seen
through portals (0x44B740) aren't followed yet; `OPENRAYMAN_ALL_SECTORS=1`
draws all, `OPENRAYMAN_SECTORS=1` logs each change of the camera's sector.

Static geometry is lit once when the level loads. Actors move between lights, so they're lit every
frame by the strongest 8 lights of the sector they stand in.

Super object `+0x30` bit `0x20000` suppresses submitted lights for its actor/part subtree
(`0x45C450`, `0x45C360`, `0x45CA30`). The helper `0x426BD0` writes each light's `+0xA4`
enable byte; it does **not** switch the Z buffer. Saved vertex colours still initialize the light
sum (`0x42AAE0`, `0x428DA0`, `0x431400`, signed components divided by 256), and the ordinary
material ambient/diffuse conversion still runs (`0x42A410`, `0x42D680`/`0x42D520`). There is
no specular contribution on this element path, even though the material stores specular values.
Fog is installed separately by `0x44B1B0`/`0x44AE80`, so this flag does not suppress fog.
OpenRayman carries the actor's tracked sector into rendering and honours its light-suppression flag.

Where this came from: own analysis of the executable at the addresses above while investigating
the pause swirl (Codex, 2026-11-15). Its generated actor has this flag and a saved grey colour
set; before/after captures and the installed-data regression check accompany card 38. No code copied.

**Fog**: the fog light of the sector being drawn. Before each drawn sector's scenery (0x44AF30) and its
actors (0x44B1B0) the exe sets the first fog light of that sector's own list, or turns fog off when
it has none (0x44AE80). So from the intro's cave, which has no fog, the valley outside is still
fogged by its own sector's fog (it was only fogged once the camera left the cave). OpenRayman
applies the fog of each static batch's sector and of each actor part's sector; screen objects get
none (0x45CC80 clears it). A surface's fog cover goes by its depth along
the view direction (not its straight-line distance): the near blend up to `near`, rising linearly to
the far blend at `far`, staying there up to the "infinite" distance, and full beyond it. Its colour
is mixed towards the fog colour by that much. Glows (additive surfaces) fade instead. Objects past
the infinite distance aren't drawn at all. Additive sprites (element type 3, texture flag 0x20 without
0x08: Rayman's shot, glows) take no fog at all: the Direct3D driver clears their fog factor
(`GliDX6vf.dll` 0x10008F4C, used by its sprite routine at 0x1000181D; traced by GPT-6.1 Terra,
2026-10-31). Fogged, the shot was too dim at a distance to see it shrink when it runs out.

The game hands the fog light's values (blends clamped to 0..255, near/far ordered) to its 3dfx
driver, `GliVd1vf.dll`, which builds a Glide fog table: 64 entries indexed by W, Glide's depth, filled
as above (0x10007BA0). Using straight-line distance instead gave slightly too much fog away from the
middle of the screen.

## Script fog override

Own analysis of Rayman2.exe: procedure table 0x4A43E0 entries 42..47 all call
0x468B90. Their arguments are evaluated immediately, and write global override values:

| Procedure | Arguments and effect |
| --- | --- |
| 42 | One value: enable when nonzero (a float is truncated first; other values use the low byte). |
| 43 | One packed colour: its four bytes are percentages, clamped to 100 and divided by 100 (0x482F80). Function 76 packs three percentage channels. |
| 44 | Near, far, and infinite distances, in that order. |
| 45 | Near and far coverage, in units of 0..255. |
| 46 | Restore the saved override values and enabled flag, if a snapshot exists, then discard it. |
| 47 | Save the override values and flag only if there is no saved snapshot already. |

When enabled, 0x44B740 installs the globals through 0x424010; 0x44AE80 then enables
that same fog for every sector instead of selecting a sector light. Near/far are ordered and the
coverage values clamped when installed. Scripts can change the values each frame, but the engine
itself does not interpolate them. Sector changes do not clear the override; screen objects temporarily
disable it (0x45CC80). The screen-clear colour still comes from the camera sector's fog light
(0x40AD00), not the override colour. Level initialization clears the enable and saved flags
(0x403730). With a fog on, 0x42AF70 (reached from 0x45CDD0 for every drawn physical object)
skips an object whose bounding-sphere centre (physical object +8: centre xyz, radius) lies at or past
the fog's infinite distance from the camera, by straight-line distance. Sector fogs use 50000, so only
the override matters: Jail_10's white flash at the start of the intro's pan (node 4, message 30,
~6.1 s: near 0, far 50, infinite 300) leaves out the far sky shells and clouds, so the screen clear's
dark blue shows behind white rocks, as in the real game (user screenshot, 2026-11-07). OpenRayman
carries each object's centre per vertex and discards culled objects in the shader; the sky dome drawn
from a sector's sky material counts as infinitely far.

## Sky

Behind everything the game clears the screen with the background colour of the first fog light in
the camera's sector (0x40AD00 packs it and hands it to the screen clear; Learn_10's is teal). A
sector without a fog light leaves the colour as it was, so the intro's cave keeps the valley's dark
blue (ours showed its default light blue there). Level start clears it to black (0x403730 and
0x4032A0 call 0x421620 with 0; the colour lives at 0x4A721C), so Jail_20's cell and cage sectors,
which have no fog light, show black through the gaps at the top of the pirate ship's cages. Our
light-blue default looked like light bleeding through them (#34). On top
of that each sector can name a **sky material** (+0x80): in Learn_10 the 10 sectors with a textured sky all
point to the same one, `foret_sky_txy`, white swirling clouds on cyan that scroll slowly (0.002 per
frame). How the game maps it onto the sky wasn't found yet; OpenRayman draws it on a dome around the
camera (from a little below the horizon to the top, repeating 4 times around), unlit and unfogged,
which looks like the game's from the one spot compared so far. In the game the sky also jumps when
the camera moves up and down (a parallax glitch, visible when Rayman jumps); OpenRayman leaves that
out on purpose. See the [PC sky survey](geometry.md#pc-sky-and-backdrop-survey-card-174)
for the other levels and the optional spherical mapping.

## Where this came from

- Own analysis: the sector light list (offsets 0x0C/0x14, element layout), the light's size, the
  offsets of type, near/far, transform and colour, the box at 0x60 (checked against the geometry of
  all 70 levels), the virtual flag at 0x7C (set on exactly the sectors that have no actors or actor
  lights), the type counts, the direction of parallel lights.
- Confirmed from Raymap (reference only): the names and meanings of the fields (on, far/near, the fog
  blends, the four flag bytes after the colour, the background colour) and the type names.
- Own study of `Rayman2.exe` (disassembled with capstone, read, not copied): the per-type dispatch
  (0x428CB0: types 4, 2, 1, 5, 3), the point light with and without painting (0x427400, 0x427720:
  squared falloff, Lambert facing), the parallel light (0x4284C0), the channels byte, the material
  setup with the luminosity offset (0x42A580: default 0.5 at 0x4A0488), and the float to byte
  conversion that doubles and clamps (0x42D520 and its variants, constant −24576.0). Fog: the setup
  that picks the first fog light (0x44AE80, getters at 0x4270E0..0x427110), the fog record
  (0x424010), object culling past the infinite distance (0x42AF80), and the Glide fog table in
  `GliVd1vf.dll` (0x10007BA0; its exported GLI_DRV_vComputeFogEffect is an empty stub). Sky: the
  background colour reader (0x40AD00) and the screen clear (0x4204B0).
- Own analysis: the sector's sky material at +0x80 (followed back from the `foret_sky_txy`
  texture, which no geometry uses, to the open-air sectors).
- By eye against the real game (Learn_10): the river tablet, the stone doors, the mushroom cave and
  the stream, which is how the earlier guesses were found wrong.

### Additive fullbright material (card 119)

Own analysis of Rayman2.exe 0x42A410 and Mapmonde node 7, Codex, 2026-11-15: when a texture has flag 0x20 and effective material draw flags contain 0x04000000 and 0x8, the executable replaces ambient RGBA with 1 and diffuse RGBA with 0 before lighting. The constant at 0x49C63C is 1.0. The completed door's object 1 uses this path: its saved material is green but its red texture is drawn without that green tint. Other opacity cases of the same branch remain unverified. No executable code copied.

