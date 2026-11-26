# Particles

Small sprites that live for a moment on their own: the specks floating up in The Woods of Light's
dark places, sparks, dust. Scripts start them with **procedure 503**, the effect spawner. The
engine then moves, fades and draws them without the scripts. (The exe also has a second particle
system, generators attached to an actor part, but no actor in Learn_10 uses it.)

## Procedure 503

`procedure_503(kind, point, vector, game material, number)`, handler 0x463390. The kind picks the
effect: index = kind − 1 (0..0x42) into a byte table at 0x464864, which picks a case from the jump
table at 0x4647CC. What the point, vector and number mean depends on the kind. Some kinds draw on
the screen instead (the scripts' HUD: kind 125 with screen coordinates, 110 a full-screen overlay).

Kind 125 writes a persistent screen-image slot (0x4605A0, drawn by 0x460600). Learn_10's HUD
uses animated material frames for the Lum and a still material for the cage. The Lum texture has
mirror-U tiling: the stored half is reflected to form the full image. Where this came from: own
analysis of node 44's script, Fix material and texture records, and the executable.

Particles go into a pool (0x4E5800, 0x48 bytes each, 150 of them, added by 0x4600C0). At most 35
live slots carry bit 0x80000. The count is incremented on insertion and decremented when
0x460490 compacts the pool. 0x4600C0 writes the position twice, at +0x0C and +0x18; for low bytes 6, 7, 8 and 0xB it then
overwrites +0x0C..+0x14 with random values (7 and 0xB in the main pool: +0x0C -0.5..0.5, +0x14 1..2), so
+0x0C is a per-type field that starts as the position, and kinds 51 and 69 overwrite it too, the speed at +0x24 (when given), its two values at +0x30/+0x34, the start time at +0x08,
the life field at +0x3C, the game material at +0x40 and 255 at +0x44. Every frame 0x4607E0 drops finished ones, then moves each by its type (0x461120, a
switch on the low byte of its flags) and draws it as a camera-facing square with the game
material's texture, faded by its alpha (0..255). Time is in seconds (0x4B9AFC now, 0x4B9B04 the
frame's length).

**Kinds 170 and 171, a tiled picture** (0x4648B0 cases 0xAA/0xAB → 0x465850, 0x465870; drawn by
0x4658B0 from 0x460670, after the kind-125 images, only while its opacity is above 0.01). Kind 170
puts the material in tile `number` (0..17, the array at 0x4E1020). Kind 171 sets the corners
(point and vector x, y, in viewport percent, 0x4E1600) and the opacity (the number, 0..255,
0x4B9B10, given to 0x42A300 as /255). The tiles are six columns of three between the corners,
tile = column × 3 + row, each column top to bottom. The exe rounds the corners and tile sizes
down to whole pixels: width × (x1 − x0) / 600 (0x49CBC8) and height × (y1 − y0) / 300
(0x49CBCC). Jail_10 node 4 spawns actor `04/01 +0x680` with var3 = 0, which loads `logo_00` …
`logo_52` into tiles 0..17 and draws the Rayman 2 title between (15, 20) and (85, 60) as its var9
rises and falls. Ours keeps the picture in the centred 4:3 area at wide sizes (IMPROVEMENTS).
Where this came from: own analysis of the decompile and the disassembly of 0x4658B0.

**Kind 28, rising specks** (0x463DE8 → 0x462C50). Node 4 of Learn_10 calls it every frame with the
camera actor's position and forward axis (−Y), the level's `plancton` material and 0.5:

- One speck every 0.05 s at most, however often scripts call it (one clock for all calls).
- Start: 8 units ahead along the vector, ±4 across, 4 to 5 units below.
- Speed: ±0.2 across, 2.5 to 4.5 units per second up. Size: number × 0.20..0.25.
- Fades in at 350 alpha per second from 5, stays at 255 for 0.5 s, fades out at 260 per second
  (about 2.2 s in all, so about 44 at a time).
- Drawn circling its position: radius ±1.5, 1 to 4 radians per second, offset
  r·(sin a, cos a, sin a + cos a).

**Kind 23, a gathering twinkle** (0x4639D7). One spark up to a unit away from the point on each
axis, 0.10 to 0.15 in size, that glides into the point (each axis closes 6.5 times its gap per
second, snapping within 0.1) and vanishes when it gets there. Node 3 of Learn_10 calls it every 4
frames at a waypoint.

**Kind 120, gauges** (0x4648B0 → 0x460530, eight slots of 0x20 bytes at 0x4E0F20, painted by
0x460670 through 0x429670 before the kind-125 images). Slot = the number; corners = point and
vector x, y in screen percent; fill percent = point.z; opacity = vector.z (an integer, 0 hides).
Wider than tall, the bar material fills from the first corner to x0 + (x1 − x0) × fill / 100;
taller, it fills up from the bottom. Below 100 the rest is painted with the track material, the
one the last **kind 50** named (0x463390 case 0x32 keeps it at 0x4B9ADC, with the point, vector
and number for other effects). Learn_10's node 44 draws Rayman's health bar in slot 0 (macro 2:
kind 50 with 05/01 +0x625E60, then kind 120 from (12, 8.5, percent) to (12 + 0.46 × maximum hit
points, 11.5, opacity) with 05/01 +0x625FD4, `jauge_in_horizont`); the opacity rises to 200 and
blinks while the shown value lags the real one or Rayman has under 5 hit points. Where this came
from: a DeepSeek reading of node 44's scripts and the exe, checked by us against the decompiled
0x460530, 0x460670 and 0x463390 and the constant 0x49CA18 (0.01).

**Rayman's slide dust** (behaviour 38): while sliding faster than 5, var93 adds up
(1 − var27) × speed; past 60 (then 63, 66, … as var47 grows by 3) it resets, plays a sound and
makes one puff at his origin by the ground's surface flags (function_197(1)): flag 0x8 → kind 8 with
05/01 +0x623474 and the vector function_163(); flag 0x1000 → kind 1 with 05/01 +0x6235D0; otherwise
kind 1 with 05/01 +0x62486C (the Jail_20 chute's floor has only 0x1, so this one).

- **Kinds 1 and 2** (0x463390 cases 1, 2): one still particle (0x10000), number + 1 big (0x49C9F8 is
  −1); kind 1 lives 2 s, kind 2 the vector's x seconds. Drawn.
- **Kind 8** (0x461D80): only when the vector's horizontal length is at least 0.01; two particles
  0.2 above the point, either side of the vector (0.4 across it, each also moved by a random −0.9..0.9
  times the vector), flags 0x30005100 (grow 1.3, fade class 0x5000), life 200, 0.2 wide and 0.8 tall,
  moving by the vector. Not drawn yet: it needs separate width and height and fade class 0x5000.

Where this came from: a DeepSeek reading of Rayman's scripts and 0x463390/0x461D80 (2026-11-08),
checked by us against the decompile and the constants 0x49C9F8, 0x49CA24, 0x49CAF4, 0x49CA58 and
0x49CA64 (DeepSeek had the 0.2 lift the wrong way round).

**A breaking cage's burst** (Learn_10 node 67's break rule, the same in every cage of that model):
kinds 5, 9 and three times 45, at the cage's origin minus (0, 0, 1).

- **Kind 5, smoke** (0x461B10): four puffs, flags 0x1103 (drift, grow 1.3, fade 100), 0.6 above
  the point and offset by (0, ±0.5, 0.8 / 1.5 / −0.5 / 0); speeds (1, 0.56, −0.53),
  (−0.5, −0.98, 0.23), (0.5, 0.16, 0.13), (1, −0.29, −0.63); sizes 0.8, 0.5 × 0.6, 0.3, 1.0.
  Each also stores a random 0.7..2.0 at pool +0x38, which the draw copies to a global.
- **Kind 45, golden sparks** (0x463390 case 0x2D): nine sparks, flags 0x2501 (fall, shrink 0.5,
  fade 160), each axis' speed random within ±2n sideways and −0.2n..6n up, size 0.16n..0.8n,
  living n seconds (n = the number, 2 for the cage). The third material is the animated golden
  sparkle, so those end with their animation.

The game's Lum appears 500 ms after the cage sets bit 840 (node 69 waits, then shows node 70), so
the burst covers that wait. Where this came from: a DeepSeek reading of the scripts and the exe,
checked by us against the decompiled 0x461B10 and 0x463390 and the float constants in the exe.

**The water effects** (Rayman's macros 36, 37 and 47). They use a flag word (pool +0): the low
byte is the type (0 stays put, 1 falls at 7 units/s² and moves, 3 moves), bits 0xF00 how fast
it grows (0x100 1.3, 0x200 3.7, 0x300 6.5 units a second), bits 0xF000 how fast it fades (0x1000
100, 0x2000 160, 0x3000 260 alpha a second), 0x10000 dies after +0x3C seconds (0x4607E0), 0x20000
turns into a ripple when it falls to the height at +0x3C, 0x10000000 is drawn flat on the ground
(0x429B20) and 0x8000000 standing on its point. Sizes are half widths (+0x30) and heights (+0x34).

- **Kind 7, a ripple** (0x46348E): flags 0x10003300, starting at the vector's Z in size and its X
  in alpha (over 300 becomes 250), at most one every 0.2 s (one clock, 0x4B9B0C). It also
  remembers its material (0x4B9AD8) for kind 60's drops. Walking in water starts one whenever
  macro 37's counter passes 64, a landing (macro 47) one more.
- **Kind 39, a splash** (0x464188): flags 0x8001100, the vector's Y × 0.5 big.
- **Kind 60, drops** (0x462460): ten, thrown ±3 across and 2 to 6 up, 0.03 to 0.05 big, flags
  0x21001, with the point's height as the floor. A drop reaching it becomes a 0x10003100 ripple
  of size 0.1 and alpha 250 there.
- **Kind 62, foam** (0x462580): ten specks drifting flat out at ±1 a second for 1 to 3 seconds,
  0.01 to 0.10 big, flags 0x10003.
- **Kind 9, a burst** (0x463569): a flash (0x4500: stays, shrinks 0.5 a second, fades 350 a second)
  0.5 to 0.8 big, and eight sparks (0x3001: fall, fade 260) flying ±2 a second sideways and -0.2
  to 6 up, 0.19 to 0.35 big. The Learn_10 portals start three when they open.
- **Kind 55, motes** (0x46469A): vector.y + 1 of them (0x3003: drift, fade 260), each axis's speed
  random within ±number, vector.x big, +0x3C = 1. The spinning portal asks for (0.2, 1, 0) with
  number 2 every frame: two motes a frame, its swirl of sparkles.
- Growth 0x500 shrinks by 0.5 a second; a size reaching 0 is kept at 0.01 and the particle gets
  0x1000000 (0x461120). Falling (type 1, and 4) is 3.5 twice a tick: 7 units/s² (0x461164,
  0x461176; a helper read it as 14, which the constant 0x49C9EC = 3.5 rules out).
- **Animated materials play once.** When a particle's material has an animated texture, the
  draw (0x424C00, with 0x4A7274 and 0x4A7278 set by the particle draws) starts it at the
  particle's birth (pool +4) and kills the particle when the last frame ends. The splash (kind 39,
  the "bigplouf" frames) lasts that long, about 0.7 s, long before its fade would end it. The exe
  scales frame times by a runtime value (0x5036A8) we take as 1, which matches the user's timing.
- **Kind 167** (0x4648B0 case 0xA7) sets a switch (0x4B9AF8) while its number is over 0.01: then
  kind 60 starts nothing, kind 7 uses 0x10003100 and kind 62 lives 0.2 to 1 s.
- **Kind 175, sparks drawn into a point** (0x4648B0 case 0xAF): nothing if the number is 0 or the
  two points coincide. Twelve particles of type 0x12, 0.05 to 0.30 big (rand × 0.25 / 32767 + 0.05),
  each starting number × 0.5 from the vector's point. The direction mixes two axes square to the
  line between the points (0x4656E0 picks a perpendicular and crosses it with the line) with a
  random -8..8 of each per axis, then is normalised. At birth (0x4600C0) the type stores
  (point - start) × 1/9 (0x49CA10) as its step and zeroes +0x3C; every frame (0x461120) it moves one
  step and counts +0x3C up by 1, and at 8 (0x49CA40) it is marked done: eight frames covering 8/9 of
  the gap. The Learn_10 portal (node 77, behaviour 1, while Rayman is within its var2) calls
  `procedure_503(175, field_0, main actor.field_0 + (0, 0, 1), material, 3)` every frame: the sparks
  streaming from Rayman into it. We take which perpendicular 0x4656E0 picks as the largest of the
  three plain ones (only the random disc's orientation depends on it).

## Kind 30

The Jail_20 grate's hit reflex calls this three times with material 05/02 +0x52910 and number 0,
making three flashes without sparks. Each call
starts a flash and, for a nonnegative number, that number truncated to an integer of sparks. All
start at the point and use the supplied material; the vector does not affect this effect. Sizes
are equal half-width and half-height, independently random for each particle:

- Flash: flags 0x4500, stationary, size 0.5 to 0.8, shrinking 0.5 and fading 350 alpha per second.
- Sparks: flags 0x3001, size 0.10 to 0.15, velocity independently -2 to 2 on world X and Y and
  -0.2 to 3 on world Z; they fall under gravity and fade 260 alpha per second.

The number is stored in each particle's life field, but these flags do not enable the timed-life
test; fading and animated material completion determine when they disappear. They start at alpha
255. The executable's integer loop assumes a nonnegative number; negative values cause its counter
to wrap rather than representing a meaningful spark count.

**Where this came from:** own analysis of Rayman2.exe, Ghidra case 0x1E at 0x463ECE and the
disassembly through 0x463FD4, pool initialization at 0x4600C0, update at 0x461120 and expiry at
0x4607E0. Constants at 0x49CB50, 0x49CA14, 0x49CB0C, 0x49CB2C, 0x49CB94, 0x49CB18,
0x49CB58 and 0x49CB5C give those ranges. `ortool brain` identifies the grate's calls.

## The pool slot, the mover and the draw (0x4600C0, 0x461120, 0x460A10)

Read line by line from the decompile on 2026-11-21 (drafts by a local model, every value checked
here; constants read from Rayman2.exe). `u` = a fresh random 0..1, dt = the frame's length.

**Slot (0x48 bytes at 0x4E5800, 150 slots; pool 2 = flag 0x80000, at most 35):** +0x00 flags,
+0x04 texture frame (ftol), +0x08 birth time, +0x0C..+0x14 a per-type vector (starts as the
position), +0x18..+0x20 the position, +0x24..+0x2C the speed (or target), +0x30/+0x34 the two values
(half width and half height), +0x38 draw value, +0x3C a life or floor height for some flags,
+0x40 game material, +0x44 alpha (255; 5 for fade class 0x7000). Flag 0x1000000 = remove.
At insert, low byte 6 sets +0x0C..+0x14 to random spins, 7/0xB (main pool) +0x0C = u - 0.5 and
+0x14 = u + 1 (pool 2: 3u - 1.5 and 3u + 1), 8 sets +0x0C 0..0.005, +0x10 -0.05..0.05, +0x14 5..6 and
alpha 200, 0xC puts the particle on a circle round the point (centre +0x0C, angle 7u at +0x38, spin
0.5u + 0.5 at +0x04).

**Movement per frame (low byte):**

| type | what it does |
|---|---|
| 0 | stays |
| 1, 4 | falls (speed.z -= 7 dt) and moves (position += speed dt) |
| 3 | moves |
| 5 | falls at 3.5, moves |
| 0x10 | falls at 46.24, moves |
| 6 | position SET each frame to +0x24 + size x a 3-axis wobble of the clock times the +0x0C spins (weights 0.707, -0.5); size -= 4.5 dt; removed at 0.01 |
| 7, 0xB | moves; when drawn it circles its position (radius +0x0C, rate +0x14 since birth) |
| 8 | no move; per frame (not per second) scales +0x0C/+0x10 towards 0.5; when drawn it circles on an ellipse (+0x0C, +0x10, phase +0x2C) |
| 9 | speed -= 1.6 dt on all three axes, moves |
| 0xA, 0xE | glides to +0x24 (the target): each axis += gap x dt x 1.5 (0xA) or 6.5 (0xE), the old position kept in +0x0C; removed as soon as ANY axis is within 0.1 or would overshoot |
| 0xC | circles +0x0C round the axis +0x24 with radius = size: angle (+0x38) += 6.5 x spin (+0x04) dt, spin += 0.2 dt, size -= dt, removed at 0.01 |
| 0x11 | a screen rectangle, drawn once |
| 0x12 | position += +0x0C each frame; size counts frames, removed at 8 |

In our engine: types 6, 8, 0xA and 0xC have no mover, and nothing we spawn uses them (no
producer for kinds 31, 35 or 36 exists yet), so nothing on screen is missing. Type 0xE (kind 23's
twinkle) runs outside `step()` and now ends on the first axis to arrive, like the exe (until
2026-11-22 it waited for all three). Type 0x12 counts 60 Hz frames from dt, the same as the exe's per-frame
count at 60 Hz. All gravities and every size and fade class constant were checked against the exe
(DeepSeek's report H:\r2export\research\mover_gaps\REPORT.md, spot-checked against 0x461120,
2026-11-22).

A falling drop with 0x20000 that reaches its floor (+0x3C) becomes a ripple (0x10003100, values 0.1,
alpha 250, kind 7's material).

**Size classes (flags & 0xF00), on both values per second:** 0x100 +1.3, 0x200 +3.7, 0x300 +6.5,
0x400 +9.5, 0x500 -0.5, 0x600 -0.2, 0x700 -3.5, 0x800 +0.05, 0x900 +5.3 / +20.5,
0xA00 +60 / -16.5 then 0xB00 at value30 >= 5, 0xB00 -60 then (value30 <= 1: value30 = 2) 0xD00,
0xD00 -16.5 / +61.5, removed at value34 >= 10; 0xE00 both = u each frame, 0xF00 both = 0.4u + 0.2.
Either value <= 0: removed.

**Fade classes (flags & 0xF000), alpha per second:** 0x1000 -100, 0x2000 -160, 0x3000 -260,
0x4000 -350, 0x5000 -850, 0x6000 -2500, 0x7000 +350 until 255, then 0x8000 holds (birth time reset)
for size seconds, then 0x3000; 0x9000 alpha = 100 + 155u each frame; 0xA000 +100. Alpha < 0: removed
(except 0x7000).

**Drawing (flags & 0xF0000000):** 0 a camera-facing square (0x429890; with 0x8000000 lifted by
value34 for the draw, standing on its point); 0x1 a square lying flat on the ground (0x429B20,
x +- value30, y +- value34); 0x2 a square along the speed (0x4656E0's axes; 0x2000000 swaps them);
0x3 flat along the horizontal speed (removed if it is under 0.01); 0x4 a ribbon from +0x0C to the
position, 0.1 wide (+0x30 becomes half its length); 0x5 the same 0.3 wide, as a crossed pair; 0x6
0.4 wide, flattened, hidden while 0x4B9BC8 is set (the beams). Alpha is clamped to 255 for drawing,
+0x38 goes to the draw global 0x4E1068 (1.0 for type 0xC), and a sprite whose texture animation has ended is
removed. Quirk: with no material the draw returns before taking back the type 7/8 circling offset.

## Where this came from

- Own analysis of `Rayman2.exe` with capstone: the spawner, the kind table, the pool, the per-frame
  update and draw, kinds 23 and 28, and the water kinds 7, 39, 60, 62 and 167, the portal's 9, 55 and 175 (0x463390, 0x4648B0, 0x4656E0,
  0x4600C0, 0x461120, 0x460A10, 0x4607E0, 0x462460, 0x462580, read from the Ghidra decompile). Parts were first traced by helper models (DeepSeek and Qwen through Reasonix, kind 175
  by GPT 6.1 Terra through Codex) and then checked against the exe in this project: every address and constant
  above was re-read.
- Which scripts call it, and with what, from `ortool brain` (Learn_10 nodes 3 and 4).

## Kind 46

At 0x46440D the effect adds two stationary, growing sprites using the supplied material. Both have flags 0x100, life field 0.01 and initial equal half-sizes 0.5 times the number. The first is at the point; the second is independently offset on world X and Y by -2 to 2 times the number, with unchanged Z. The vector is unused. The pool stores 0.7 for the first and 1.25 for the second at +0x38. They grow by 1.3 units per second and have no timed-life or fade flag; animated-material completion can end them.

**Where this came from:** own analysis of Rayman2.exe case 46 in 0x463390, pool initializer 0x4600C0, update 0x461120 and draw 0x460A10, with constants 0x49C9FC, 0x49CB20 and 0x49CBA4.

## Kind 49

Case 49 adds one stationary sprite at the point, flags 0x5A00, supplied material, equal initial half-sizes 0.7 times the number and life field 255. It sets alpha to 300, clamped to 255 for drawing; fade class 0x5000 subtracts 850 per second. Growth class 0xA00 adds 60 per second to width and subtracts 16.5 from height; at width 5 it changes to 0xB00, subtracting 60 from width. At width 1 it sets width to 2 and changes to 0xD00, subtracting 16.5 from width and adding 61.5 to height until height reaches 10. Expiry or the animated material can end it earlier. The vector is unused.

**Where this came from:** own analysis of Rayman2.exe case 49 in 0x463390, 0x4600C0, 0x461120 and 0x460A10; constants 0x49CB48, 0x49CA88 through 0x49CA9C and 0x49CAB0.

## Kind 99

At 0x464B33 one flash and trunc((number + 1) * 4) sparks start at the point, all with the supplied material. The flash is stationary, flags 0x4500, size 0.5 to 0.8, shrinking 0.5 and fading 350 per second. Sparks have flags 0x3001, size 0.19 to 0.35 and world velocity -2 to 2 on X and Y, -0.2 to 6 on Z; they fall and fade at 260 per second. The vector is unused; the number is stored as life but timed expiry is not enabled. This matches kind 9's flash and spark ranges, with four sparks for number 0 versus kind 9's eight. Nonnegative counts are assumed by the executable.

**Where this came from:** own analysis of Rayman2.exe 0x4648B0, especially the instructions at 0x464B77 through 0x464B8D (the decompiler omits the count expression), 0x4600C0 and 0x461120. Constants at 0x49CB50, 0x49CA14, 0x49CB0C, 0x49CB2C, 0x49CB78, 0x49CB18, 0x49CAE4 and 0x49CB7C establish the ranges.

## Hall of Doors links

Mapmonde door scripts call procedure 503 with kind 163, two door positions, and the faisceaumm game material. Executable 0x4648B0 case 0xA3 creates a persistent particle with flags 0x60000000 and rejects duplicate endpoint pairs in either order (exact comparisons at 0x4632F0). The 0.1 argument is its life field, not its ribbon width. Drawing at 0x460A10 flattens the endpoint difference vertically and calls 0x429CF0 with half-width 0.4. The pool's pause transition behavior is at 0x4607E0. Findings come from the Mapmonde door scripts and executable decompilation.

The selection actor's kind 9 uses the Fix texture lums_corps_ad_mxy.tga, whose tiling mirrors both axes. Its UV extent spans two copies per axis; clamping particle UVs to one copy produces a square edge. This comes from the Mapmonde selection script and its material and texture records.


## Bast_20 barrel trail (2026-11-15)

Node 40 behaviour 11 sets generated template `04/01+0x1F04` variable 1. Its
behaviour 1 calls procedure 503 kind 15 every four frames with material
`05/02+0x7A494`, direction function 163 and number 4. Executable dispatch
0x463390 calls 0x462860: eight type-9 sprites, random offset -0.5..0.8 along
the direction, speed 0.5..2.2 times number, and size 0.8..1.5; flags 0x3009
fade them. At 0x461120 type 9 adds -1.6 per second to each velocity component
and moves. Constants were read from the installed Rayman2.exe; script data was
read with ortool. Visual appearance still requires a real-game comparison.
## Hall of Doors No cover (card 123, 2026-11-16)

Mapmonde node 89's No branch submits kind 110 at alpha 254 **before**
procedure 306(0); the successful-save branch resumes first. Procedure 306
(0x467970, case 0x132) restores the pre-pause game clock through 0x409F00.
Consequently the No rectangle can have a birth timestamp seconds ahead of
that frame's resumed clock. Expiring it only when `born < now` incorrectly
keeps this opaque rectangle until the clock catches up. The player's time
spent answering the question determines the extra black pause.

Kind 110 goes through 0x4648B0 into pool type 0x11. Draw 0x460A10 calls
0x429820 (black viewport-percent rectangle) and sets flag 0x1000000 on the
pool entry: it is consumed by one draw, independently of its birth clock.
OpenRayman retires the previous tick's rectangles before scripts run, so
this tick's submissions survive through rendering even when the clock
rewinds. Headless ticks follow the same lifecycle.

The script's intended hold remains: behaviour 3 computes integer
function_62() * 20, or * 50 for selected doors 25/26; behaviour 5 waits
with condition 48, then behaviour 4 subtracts function_62() from var10
(initially 254) each tick. Function 62 (0x478580) returns the unsigned
millisecond timestep at 0x500434 as a float. It is normalized by 0x409CD0;
at our fixed 60 Hz its reference interval rounds to 16 ms. The game clock
(0x5003EC) remains elapsed milliseconds (0x409DD0). Condition 48 (0x48A840)
compares the unsigned absolute clock difference against its integer duration.
The existing 16/17 ms fixed-step approximation does not explain a pause
proportional to question time and is unchanged. A 20-frame hold plus the
254-alpha fade is bounded by 40 ticks at 60 Hz in the regression fixture.

**Where this came from:** own reading of the installed Rayman2.exe handler
tables/disassembly using `H:\r2export\re\handler.py function 62` and
`condition 48`, and exported decompilations 00409cd0.c, 00409dd0.c,
00409f00.c, 00460a10.c, 00429820.c, 004648b0.c and 00467970.c. Script
ordering is from `ortool brain "F:\Games\Rayman 2" Mapmonde 89`.
No executable code or assets were incorporated. Live original-game visual
and frame-timing comparison remains unverified.

The draw consumes the rectangle specifically at 0x460B9E (OR 0x1000000,
stored at 0x460BA3), after the draw call at 0x460B94. In the headless
reproduction with No at tick 120, the old cover remained opaque until
clock catch-up at tick 239. With tick-based expiry, the scripted fade
reaches alpha 4 at tick 155 and no full-screen cover remains at tick 156
(600 ms after No). Reproduction: a local Slot1 directory, ORTOOL_ENTRY=0,0,
ORTOOL_COVERS=1, and `ortool run <game> Mapmonde 330 89
Right:80-100,Enter:120-122`.

## Generated shots, secondary particles and screen-image depth

The [kind inventory](particle_kinds.md) includes the scripts of generated
actors. In the Fix shot template, kind 21 at 0x462A90 spaces
`ceil(number)` camera-facing dots at `(second - first) / number`.
It shifts their starting position by a shared phase in units of that spacing.
After each call the phase advances by the last pool timestep times 6.123456
and wraps at 1. The dots have half-size 0.7 and initial alpha 400. The mover
subtracts 2500 alpha per second. Drawing clamps the remaining alpha to 255.
Ly_10 and Ly_20 both have access to this template. Their local procedure
503 calls use kinds 5, 9, 23, 55, 110, 125 and 175.

Kind 20 projects the quad on the plane given by the supplied normal. Case
20 normalizes the vector when its squared length exceeds 0.001. The axis
helper at 0x4656E0 selects among three perpendiculars. Its two scores that
include Z use twice X or Y where a squared component would normally
appear. The scaling and cross product use the selected score as in the
executable. Kind 51 uses the crossed ribbon draw with its second point
from the script vector.

Kind 52 uses the **point** most recently supplied to kind 50 (0x4E0F00).
Kind 67 sets both 0x80000 (secondary slot) and 0x20000. That combination in
0x4607E0 can spawn six kind-68 sparks on expiry (random draw > 6 out of
0..7). For the ordinary water drop with 0x20000 alone, the mover instead
changes it to a ripple at the stored height. OpenRayman retains its larger
main pool and applies the 35-slot limit to particles using the flag-word
pool path.

The particle draw value at pool +0x38 is stored by 0x4601C8 and restored to
0x4E1068 by 0x460B43 (type 0xC writes 1). Cross-references in the installed
PC executable show the initializer reading that global. The draw routines
at 0x429890, 0x429B20 and 0x429CF0 get their geometry from the half-sizes
at +0x30/+0x34. They do not read the global or pass the value to the driver.
We retain the values from kinds 5, 11, 15, 42, 46, 156 and 158 without
applying them to the sprite.

At 0x460785, 0x460670 sets 0x4A07D4 to 0.998 for kind-125 images. The
only reads of that address are the two sprite submissions at 0x4297D6 and
0x4297F9. GliDX6vf's callback `GLI_DRV_vSendSpriteToClip` copies that
argument into vertex Z and reciprocal W (0x10001724–0x100017DE). GliVd1vf
likewise copies it into the depth fields at 0x1000252B–0x10002556 and reads
vertex colour separately at 0x1000255C. The gauge rectangles use depth 1.
The 0.999 assignment before the title call is bypassed by the tile helper
at 0x42965F, which passes 1 directly. OpenRayman's overlay draws the gauges
and title before the kind-125 images so the nearer images cover them,
keeping the scripts' opacity and the existing screen layout.

**Where this came from:** own analysis of the installed `Rayman2.exe`,
`GliDX6vf.dll` and `GliVd1vf.dll`, plus the installed script nodes read
with the level reader and `ortool brain`. The kind dispatchers are
0x463390 and 0x4648B0, the shared pool initializer, expiry and draw are
0x4600C0, 0x4607E0 and 0x460A10, and screen sprites are submitted
through 0x460670, 0x460600, 0x4658B0 and 0x429670.
