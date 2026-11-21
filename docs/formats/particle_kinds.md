# Particle kinds: who uses them and what we have

Every kind of `procedure_503` (see [particles.md](particles.md)), with the PC handler, how many of the
70 levels call it, and whether OpenRayman makes it yet. "Fix" = Rayman's or the HUD's always-loaded
scripts, so every level. Counts come from the level actors' scripts only; generated actors (templates
spawned at run time, e.g. Jail_10's title logo for 170/171) are not counted.

**Where this came from:** own reading of Rayman2.exe (0x463390, 0x4648B0 from the Ghidra decompile)
and `ortool brain` over every actor of every level (2026-11-21). Per-node lists: rebuild with the same
scan (`ortool brain <game> <level> <node>` for each node, grep `procedure_503(`).
Kinds 8, 10, 16, 21, 26, 27, 29, 31, 35, 47, 48, 52, 65, 67, 69, 71, 72, 83, 104 and 158 were re-read line by line on 2026-11-21 (local
model drafts, every value checked by hand against the decompile; constants read from Rayman2.exe).

## Missing, most used first

- **8** (70 levels, Fix: Rayman): Slide streaks on surfaces with flag 0x8: two streaks lying flat along the vector (draw 0x30000000: half width 0.2, half length 0.8; they grow 1.3/s and fade 850/s), 0.4 either side of its line, set back 0..0.9 x vector and 0.2 up, moving along it; none if its horizontal length < 0.01
- **26** (70 levels, Fix: Rayman): Up to three rising particles below a height limit (number = max z and size), 0..0.5 s apart (own clock): at the point, then +0.2 y/+0.2 z, then -0.5 y/+0.1 z, each only while below the limit; one shared speed (x, y -1..1, z 1..4 up), values 0.02..0.10; type 7, so 0x4600C0 also sets +0x0C to -0.5..0.5 and +0x14 to 1..2. Rayman macro 0 calls it from channel 4 with the water surface height as the limit: probably his underwater air bubbles
- **69** (70 levels, Fix: Rayman): Three particles, no speed, size 0.1, values 5, at the point moved 0.13 along the vector, 0.3 to its side (x + 0.3 vy, y - 0.3 vx) and 0.2 up; then each one's +0x0C..+0x14 (a per-type field that starts as the position) is set to that point + random -1.5..1.5 per axis, while +0x18 keeps the point. Rayman behaviour 39 calls it from six body channels at once; his macro 55 from channel 2 (a hand) with number var35 x 2
- **71** (70 levels, Fix: Rayman): One particle at the same moved point as 69, no speed, size 0.1, values 0.3 x number, +0x44 set to 500 (Rayman macro 55, from channel 2 next to kind 69)
- **11** (26 levels): Circle emitter: (int)vector.y particles around the point, radius vector.x
- **10** (24 levels): One particle at most every 0.1 s, zero vector
- **47** (13 levels): One particle at the point, no speed, size 0.01, values = number (fade class 0x6000)
- **48** (4 levels): Flat ground particle, two variants either side of number 9
- **27** (3 levels): Like 26 but always three (same steps, own clock), speed z 2..4, number capped at 7 (above 7 becomes 7)
- **52** (2 levels): One particle (pool 2) at point + 4 x vector + 0.3 x a global vector (PC 0x4E0F00) + random -4..4 per axis, speed that global vector + random -0.2..0.2, size 1, values 0.4..0.45
- **67** (2 levels): One particle at most every 0.05 s (one clock for all callers; pool 2, +0x44 = 5) at point + 8 x vector + random (-8..8, -8..8, -10..-8), speed (-0.2..0.2, -0.2..0.2, 2.5..4.5 up), size 0.5, values 0.1..0.15 x number
- **42** (1 level): One drifting particle with a random draw scale (pool +0x38)
- **51** (1 level): One particle at the point; then its +0x0C..+0x14 (a per-type field that starts as the position) is overwritten with the vector, while +0x18 keeps the point
- **68** (1 level): Six drifting particles; the pool also starts this kind itself (0x4607E0) when certain particles end
- **157** (1 level): One flat ground particle, number big
- **158** (1 level): Eight particles at point + 0..0.3 x vector per axis, speed vector x (size + random -1.5..1.5), size 4..6.5, draw scale (+0x38) 0.2..3.0, values = number

## All kinds

| kind | PC handler | flags | levels | Fix users | ours | what it is |
|---|---|---|---|---|---|---|
| 1 | 0x463390 case 1 | 0x10000 | 70 | Rayman | yes | One still particle, number+1 big, lives 2 s (Rayman's slide dust on most floors) |
| 2 | 0x463390 case 2 | 0x10000 | 0 |  | yes | Same as 1 but lives the vector's x seconds |
| 5 | 0x463390 -> 0x461B10 | 0x1103 | 51 |  | yes | Smoke: four puffs (drift, grow 1.3/s, fade 100/s) with fixed offsets and speeds; part of a breaking cage's burst |
| 7 | 0x463390 case 7 | 0x10003300 / 0x10003100 | 70 | Rayman | yes | Water ripple, flat on the ground; at most one per 0.2 s (one shared clock); vector.z = size, vector.x = alpha (>300 becomes 250); remembers its material for kind 60's drops |
| 8 | 0x463390 -> 0x461D80 | 0x30005100 x2 | 70 | Rayman | no | Slide streaks on surfaces with flag 0x8: two streaks lying flat along the vector (draw 0x30000000: half width 0.2, half length 0.8; they grow 1.3/s and fade 850/s), 0.4 either side of its line, set back 0..0.9 x vector and 0.2 up, moving along it; none if its horizontal length < 0.01 |
| 9 | 0x463390 case 9 | 0x4500 + 0x3001 | 57 |  | yes | Burst: one flash (stays, shrinks 0.5/s, fades 350/s) + eight falling sparks; portals opening, cage bursts, Hall of Doors selection |
| 10 | 0x463390 case 10 | 0x1605 | 24 |  | no | One particle at most every 0.1 s, zero vector |
| 11 | 0x463390 case 11 | 0x3303 | 26 |  | no | Circle emitter: (int)vector.y particles around the point, radius vector.x |
| 15 | 0x463390 -> 0x462860 | 0x3009 (type 9) | 4 |  | yes | Trail: eight type-9 sprites along the direction, speed 0.5..2.2 x number, slowing 1.6/s per axis (Bast_20 rolling barrel trail) |
| 16 | 0x463390 -> 0x461F40 | 0x22005300 | 0 |  | no | Turning slide streak: only when vector.xy moved >= 0.02 since the last call (PC 0x4B9AE8/EC) and |vector.xy| >= 0.01; one particle, on the side given by the sign of the turn, at point + up to 1.5 x vector +- 0.8 x L x (vy, -vx), 0.2 up; speed (-0.6 vy, 0.6 vx, -+L^3), size 200, values = the squared turn |
| 19 | 0x463390 case 19 | 0x20002100 | 0 |  | no | Normalises the vector in place, one directed particle |
| 20 | 0x463390 case 20 | 0x20005400 | 0 |  | no | Normalises the vector in place, one directed particle |
| 21 | 0x463390 -> 0x462A90 | 0x6000 | 0 |  | no | Dotted line: ceil(number) particles from the point towards the vector (taken as a second point), spaced (vector - point)/number, the dots sliding along it (phase += 6.12/s, wrapped); size 2, values 0.7, +0x44 = 400 |
| 23 | 0x463390 case 23 (0x4639D7) | 0xE | 51 |  | yes | Gathering twinkle: one spark up to 1 unit away glides into the point (closes 6.5x its gap per second), 0.10..0.15 big |
| 26 | 0x463390 case 26 | 0x40807 x3 | 70 | Rayman | no | Up to three rising particles below a height limit (number = max z and size), 0..0.5 s apart (own clock): at the point, then +0.2 y/+0.2 z, then -0.5 y/+0.1 z, each only while below the limit; one shared speed (x, y -1..1, z 1..4 up), values 0.02..0.10; type 7, so 0x4600C0 also sets +0x0C to -0.5..0.5 and +0x14 to 1..2. Rayman macro 0 calls it from channel 4 with the water surface height as the limit: probably his underwater air bubbles |
| 27 | 0x463390 case 27 | 0x10807 x3 | 3 |  | no | Like 26 but always three (same steps, own clock), speed z 2..4, number capped at 7 (above 7 becomes 7) |
| 28 | 0x463390 -> 0x462C50 |  | 2 |  | yes | Rising specks (plankton) in dark places: one every 0.05 s at most, 8 ahead of the camera, rising 2.5..4.5/s, circling while drawn (Learn_10 node 4 every frame) |
| 29 | 0x463390 case 29 | 0x87007 | 0 |  | no | One particle (pool 2, +0x44 = 5) at point + 8 x vector + random -4..4 per axis, speed random -0.5..0.5 per axis, size 0.5, values 0.12..0.19 |
| 30 | 0x463390 case 30 | 0x4500 + n x 0x3001 | 11 |  | yes | Flash + (int)number sparks (Jail_20 grate hit: three flashes, number 0) |
| 31 | 0x463390 case 31 | 0x1008 | 0 |  | no | One particle at most every 0.5 s (own clock) at the point, speed (-2..2, -2..2, 0..6), size = number, values 0.35..0.65; type 8 (wobbles, 0x4600C0 sets +0x44 = 200) |
| 33 | 0x463390 case 33 | 0x3000 | 0 |  | no | One particle offset sideways (perpendicular to the vector's x/y) by +-number |
| 35 | 0x463390 -> 0x4626B0 | 0x4000000A | 0 |  | no | One particle on a ring around the vector (taken as a point), number from it, in the plane square to the line to the point; its target (+0x24) is the point, so it glides there (type 0xA, 1.5 x the gap a second); size 2, values 0.9, drawn as a ribbon |
| 39 | 0x463390 case 39 (0x464188) | 0x8001100 | 70 | Rayman | yes | Water splash standing on its point, vector.y x 0.5 big; its animated material (bigplouf) plays once and ends it (~0.7 s) |
| 42 | 0x463390 case 42 | 0x103 | 1 |  | no | One drifting particle with a random draw scale (pool +0x38) |
| 45 | 0x463390 case 45 | 0x2501 | 70 | HUD (Learn_10 node 44: health bar) | yes | Golden sparks: fall, shrink 0.5/s, fade 160/s, speed +-2n sideways and -0.2n..6n up, live n s (cage burst, n = 2) |
| 46 | 0x463390 case 46 (0x46440D) | 0x100 x2 | 18 |  | yes | Two growing sprites (1.3/s), the second offset +-2n on x/y; draw scale 0.7 and 1.25 at pool +0x38 |
| 47 | 0x463390 case 47 | 0x6400 | 13 |  | no | One particle at the point, no speed, size 0.01, values = number (fade class 0x6000) |
| 48 | 0x463390 case 48 | 0x10003400 / 0x10002400 | 4 |  | no | Flat ground particle, two variants either side of number 9 |
| 49 | 0x463390 case 49 | 0x5A00 | 29 |  | yes | Squash-and-stretch flash: alpha 300, fades 850/s, width and height grow and shrink in phases (0xA00 -> 0xB00 -> 0xD00) |
| 50 | 0x463390 case 50 | (none) | 70 | HUD (Learn_10 node 43), HUD (Learn_10 node 44: health bar) | yes | Spawns nothing: remembers point, vector, material and number (PC 0x4B9ADC) for later kinds (120's track material, 500) |
| 51 | 0x463390 case 51 | 0x50005000 | 1 |  | no | One particle at the point; then its +0x0C..+0x14 (`slot + 3` in u32 steps; a per-type field that starts as the position) is overwritten with the vector, while +0x18 keeps the point |
| 52 | 0x463390 -> 0x462320 | 0x90003 | 2 |  | no | One particle (pool 2) at point + 4 x vector + 0.3 x a global vector (PC 0x4E0F00) + random -4..4 per axis, speed that global vector + random -0.2..0.2, size 1, values 0.4..0.45 |
| 55 | 0x463390 case 55 (0x46469A) | 0x3003 | 42 |  | yes | Motes: vector.y+1 of them, random speed +-number per axis, vector.x big (portal swirl: (0.2,1,0), number 2, every frame) |
| 60 | 0x463390 -> 0x462460 | 0x21001 | 70 | Rayman | yes | Water drops: ten, thrown +-3 across and 2..6 up; reaching the start height turns each into a small ripple (0x10003100) |
| 62 | 0x463390 -> 0x462580 | 0x10003 | 70 | Rayman | yes | Foam: ten specks drifting flat at +-1/s for 1..3 s |
| 65 | 0x463390 -> 0x462BB0 | 0xC | 0 |  | no | One particle circling the point (type 0xC, axis (0,1,0)): radius 0.707 x size (an exe quirk: 0x4656E0 adds y twice), size 3 x number, values 0.1..0.15, spinning faster as it shrinks |
| 67 | 0x463390 -> 0x462E30 | 0xA700B | 2 |  | no | One particle at most every 0.05 s (one clock for all callers; pool 2, +0x44 = 5) at point + 8 x vector + random (-8..8, -8..8, -10..-8), speed (-0.2..0.2, -0.2..0.2, 2.5..4.5 up), size 0.5, values 0.1..0.15 x number |
| 68 | 0x4648B0 case 0x44 | 0x3005 x6 | 1 |  | no | Six drifting particles; the pool also starts this kind itself (0x4607E0) when certain particles end |
| 69 | 0x4648B0 case 0x45 | 0x50006000 x3 | 70 | Rayman | no | Three particles, no speed, size 0.1, values 5, at the point moved 0.13 along the vector, 0.3 to its side (x + 0.3 vy, y - 0.3 vx) and 0.2 up; then each one's +0x0C..+0x14 (a per-type field that starts as the position) is set to that point + random -1.5..1.5 per axis, while +0x18 keeps the point. Rayman behaviour 39 calls it from six body channels at once; his macro 55 from channel 2 (a hand) with number var35 x 2 |
| 71 | 0x4648B0 case 0x47 | 0x6000 | 70 | Rayman | no | One particle at the same moved point as 69, no speed, size 0.1, values 0.3 x number, +0x44 set to 500 (Rayman macro 55, from channel 2 next to kind 69) |
| 72 | 0x4648B0 -> 0x462230 | 0x5400 x3 | 0 |  | no | Three particles along the line from the point to the vector (taken as a second point), 0.05..0.95 of the way, speed = the vector, size = number, values 0.2..1.0 |
| 83 | 0x4648B0 -> 0x463030 |  | 1 |  | yes | One particle at most every 0.05 s (pool 2, +0x44 = 5) at point + 5 x vector + random (-4..4, -4..4, -4), speed (-0.2..0.2, -0.2..0.2, 2.5..4.5 up), size 0.5, values 0.2..0.25 x number (like 28 and 67) |
| 99 | 0x4648B0 case 99 (0x464B33) | 0x4500 + 0x3001 | 0 |  | yes | Like 9: a flash and (number+1) x 4 sparks |
| 100 | 0x4648B0 cases 100-103 | (none) | 1 |  | no-op | Accepted, does nothing |
| 101 | 0x4648B0 cases 100-103 | (none) | 0 |  | no-op | Accepted, does nothing |
| 102 | 0x4648B0 cases 100-103 | (none) | 0 |  | no-op | Accepted, does nothing |
| 103 | 0x4648B0 cases 100-103 | (none) | 0 |  | no-op | Accepted, does nothing |
| 104 | 0x4648B0 -> 0x463210 | 0x10001 x10 | 0 |  | no | Ten particles at the point, speed (-1..1, -1..1, 0) falling (type 1), size 1..3 (its life with 0x10000), values 0; the vector is unused |
| 105 | 0x4648B0 case 0x69 | 0x3E10 x (n+1) | 0 |  | no | (int)number + 1 particles |
| 110 | 0x4648B0 case 0x6E | 0x11 | 70 | HUD (Learn_10 node 43), Rayman | yes | Black rectangle in viewport percent (point x,y to vector x,y), alpha = number; drawn once then consumed (screen fades, Hall of Doors) |
| 120 | 0x4648B0 -> 0x460530 | (screen slot) | 70 | HUD (Learn_10 node 43), HUD (Learn_10 node 44: health bar) | yes | HUD gauge: 8 slots, slot = number, corners = point/vector x,y in screen %, fill = point.z, opacity = vector.z; the empty part uses kind 50's material (Rayman's health bar) |
| 125 | 0x4648B0 -> 0x4605A0 | (screen slot) | 70 | Fix actor (Learn_10 node 6), HUD (Learn_10 node 43), HUD (Learn_10 node 44: health bar) | yes | Persistent screen image slot in screen coordinates (HUD Lum and cage icons) |
| 132 | 0x4648B0 case 0x84 | 0x20004000 x2 | 0 |  | no | Two particles on a spinning path (three angle clocks at 0x4B9B38..40) |
| 151 | 0x4648B0 case 0x97 | 0x1A003 | 0 |  | no | One drifting particle |
| 155 | 0x4648B0 case 0x9B | 0x5003 x (n+1) | 0 |  | no | (int)number+1 particles with random speed +-number |
| 156 | 0x4648B0 case 0x9C | 0x10000 | 0 |  | no | Like kind 1 |
| 157 | 0x4648B0 case 0x9D | 0x10006000 | 1 |  | no | One flat ground particle, number big |
| 158 | 0x4648B0 -> 0x462980 | 0x2103 x8 | 1 |  | no | Eight particles at point + 0..0.3 x vector per axis, speed vector x (size + random -1.5..1.5), size 4..6.5, draw scale (+0x38) 0.2..3.0, values = number |
| 163 | 0x4648B0 case 0xA3 | 0x60000000 | 1 |  | yes | Hall of Doors light beam between two door positions (persistent ribbon, half-width 0.4; duplicate pairs rejected in either order) |
| 167 | 0x4648B0 case 0xA7 | (none) | 2 |  | yes | Switch: while number > 0.01, kind 60 starts nothing, kind 7 uses 0x10003100, kind 62 lives 0.2..1 s |
| 170 | 0x4648B0 -> 0x465850 | (screen tiles) | 0 |  | yes | Tiled picture: puts the material in tile number (0..17) (Jail_10 title logo) |
| 171 | 0x4648B0 -> 0x465870 | (screen tiles) | 0 |  | yes | Tiled picture corners (point/vector x,y in viewport %) and opacity (number 0..255) |
| 175 | 0x4648B0 case 0xAF | 0x12 x12 | 36 |  | yes | Sparks drawn into a point: 12 particles start number x 0.5 from the vector's point and reach the point in 8 frames (portal pulling at Rayman) |
| 260 | 0x4648B0 cases 0x104/0x105/300 | (none) | 32 |  | no-op | Accepted, does nothing |
| 261 | 0x4648B0 cases 0x104/0x105/300 | (none) | 1 |  | no-op | Accepted, does nothing |
| 300 | 0x4648B0 cases 0x104/0x105/300 | (none) | 0 |  | no-op | Accepted, does nothing |
| 500 | 0x4648B0 case 500 -> 0x466530 |  | 0 |  | no | Uses kind 50's material; draws one or two (number bit 0) screen elements |
