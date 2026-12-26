# Collision

What the level and the actors collide with. The same geometric objects as the visible meshes
([geometry.md](geometry.md)), reached through a second pointer of the physical object.

## Where it is

**Physical object** +0x04 → **collide set**: four geometric object pointers (+0x00, +0x04, +0x08,
+0x0C), then a u32 (0x0F, 0x0D seen: not decoded).

- Static level geometry (IPOs) uses only the last slot, +0x0C: the mesh the level collides with.
  In all 70 levels 3663 IPOs have one: 2808 reuse the visible mesh, 855 have their own (invisible
  walls, simpler floors). 1147 IPOs have no collide set and collide with nothing.
- Actors' physical objects mostly have an empty collide set (in Learn_10 465 of 474 objects). The
  few filled slots hold spheres and similar shapes (element types 7 and 9) in slots 1 and 2, and
  triangles in slot 3. Actor zone lists and their state-selected groups are described below.

The IPO's super object also has a world box for quick rejection: super object +0x34 points to two
corners (min, max: 6 floats) when flag 0x10 of +0x30 is set (Learn_10's IPOs have flags 0x14).

## Elements

The exe's collision tests (0x48E820 cast a segment through a geometric object, 0x48EE70 overlap
test) switch on the element type: 1 triangles, 7 and 8 other shapes; other types are skipped. Static
level collision is triangles only (8856 elements in all levels; type 3, sprites, only occurs in
meshes shared with the visible geometry and is skipped).

Type 1 triangles are read like visible ones: +0x00 game material, +0x04 u16 count, +0x08 three u16
vertex indices each, +0x10 a face normal each. Geometric object +0x18 points to an octree the exe
uses to find candidate triangles quickly (not read: OpenRayman can build its own).

## Surface types

**Game material** +0x0C → **collide material** (null for most triangles: 78080 of 102755 in all collision meshes, actors included, over all
levels). **Collide material** +0x02 = u16 surface flags. Scripts test them with condition 67 ("the
surface touched has all these bits"); the engine also has a global mask (0x4B9C44) that makes
segment casts only hit surfaces with some of the given bits.

Bits in use, by triangle count over all levels: 0x0004 (10213), 0x0001 (5857), 0x0800 (2321),
0x0100 (1115), 0x0040 (1037), 0x4000 (524), 0x8000 (281), 0x0002, 0x0008, 0x0020, 0x0200, 0x0400,
0x1000, and some combinations (0x0408, 0x1001, 0x4400, 0x8200, ...).

Confirmed in the game (Learn_10, by comparing the collision overlay with what Rayman does):

| Bit | Meaning |
| --- | --- |
| 0x0004 | grabbable: Rayman hangs from the edge of such a surface (the ledge by the Globox children, the tops of the columns near the end); he doesn't grab plain edges. Whole floors carry it, and also some ceilings, where it does nothing |
| 0x4000 | water |
| 0x0008 | on an actor's own zone: a ledge probe. Rayman's are four spheres (radius 1) 2 units ahead, behind and to each side at 1.9 up; only the front one is in use in the observed state |

Learn_30's overhead vines (scenery node 114) use `0x0020` on their downward-facing triangles.
Rayman's macro 52 tests this bit on the ceiling contact, then casts to the same material to start
hanging. See [dynamics.md](dynamics.md) for the contact report and the mushroom replay. Own
analysis of the installed GOG level's collision and scripts via `ortool collide` and `ortool brain`.

## Actor zones and ledges

The 0x43B360 resolver gathers contacts in multiple searches and passes them through
further selection and correction routines, including 0x436610 and 0x43FA40. Its
contact selection is therefore not equivalent to choosing the highest of several
vertical point casts. This observation alone does not establish the complete slide
response. Provenance: own inspection of the installed Rayman2.exe, including capstone
at 0x43B360, 2026-11-08; no executable code was copied.

An actor's kind-1 zone list (collide set +8) holds spheres (element kind 7; 12-byte entry: radius,
game material, u16 vertex index and an undecoded u16 at +0xA). Selection uses the state's zone group and script
overrides, not a trailing activation word. Card 127: read-only inspection of 0x499A80 establishes
the stride; 0x40DBD0, 0x417BC0 and 0x417C10 establish selection. The previously observed word at
entry +0xC (5 versus 2) is adjacent data; the legacy Rayman probe still uses that heuristic,
pending a separate motion-preserving update. The new basic-actor sweep reads the selected
group and overrides; see [dynamics.md](dynamics.md#swept-basic-actor-collision-card-127-2026-11-16).
Their materials' collide
flags say what each is: Rayman's body 0x4001 (radius 0.8, centred 0.8 up), water sensor 0x4000,
ledge probes 0x8. The dynamics contact report's slots hold, besides the touched surface's game
material (+0x20), the actor's own zone that touched (+0x1C); conditions 34..37 test its collide
flags (0x48A4F0: 34 slot 1 with word bit 0x1, 35 slot 2 with 0x4, 37 slot 5 with 0x10, 36 none of
them has the flags). In the real game (tools/r2live.py) a ledge grab starts on the frame the front
probe touches the **top** of a grabbable (0x4) floor: word 0x1, slots 0 and 1 with the probe as
+0x1C, the ledge as +0x20, its up normal and the touch point 1.0 from the probe's centre. Rayman's
macro 3 then finds the edge with segment casts (functions 198, 199) in a script loop (procedures
76..78) and puts him at the hanging point (procedure 157); behaviour 37 checks he got there and
hands over to 32 (hanging). OpenRayman tests the probes in use against grabbable triangles only, in
the air while descending. This falling check is an approximation based on the desired gameplay;
the original game's mechanism for preventing grabs on the way up has not yet been established.
Done: the grab and the climb. The climb is animation-driven (procedure 297 sets flags 0x182
and a target height at +0x1EC; flag 0x1 adds base +0x54 each tick, 0x437A40); procedure 298
clears only 0x400000. Procedure 218 (0x46AB20) is the hang state machine, called every frame
while hanging (`procedure_218(var42, type18 0x2, 0)`) — it steps Rayman's script and decides
bail-back-to-idle, keep hanging, or go up for the climb.

## State-selected zone groups

An actor's collision set (actor +0x14) has four internal zone kinds. In kind order 0, 1, 2, 3,
the zone-list pointers are at +0x00, +0x08, +0x04, +0x0C; the per-state collection pointers at
+0x10, +0x18, +0x14, +0x1C; the selected group pointers at +0x20, +0x2C, +0x24, +0x28; and the
2-bit zone-state words at +0x30, +0x38, +0x34, +0x3C. A group contains a linked list of zone
indices (u16 at each node's +4). State 1 enables a zone, state 0 enables it only if the selected
group contains its index, and states 2 and 3 disable it (0x40C700).

On installing a state, 0x40C9F0 counts its position in the family's linked state list and takes
the entry at that position from each kind's collection. Each entry has a next pointer and a group
pointer at +4. All four selected pointers are updated; an absent collection selects null
(0x417B60). Own analysis of Rayman2.exe with GPT-6.1 Terra.

### Camera trigger point tests

Condition 10 (0x489D60 → 0x40D7A0) selects an enabled kind-0 zone by
one-based index through 0x40D290 and 0x40C700. 0x40C960 checks the target's
in-world flag (standard game +0x29 bit 2) and tests its world origin
(super object +0x24, transform +4) in the zone's local coordinates. Rayman's
own collision zones play no role. 0x444D60 and 0x444B80 invert the frame
according to its type. 0x48F3B0 dispatches to the element test, including
the inclusive sphere test at 0x4915E0 and box test at 0x490510.

Jail_20 node 23 is translation-only. Its zone 1 is a single kind-7
sphere (`05/02 +0x532AC`) with local centre (−9.6335, −4.33842, −2.18735)
and radius 1.01289. Its curved boundary allows nearby approaches at different
heights and lateral positions to enter on different ticks.

**Where this came from:** own reading of the installed GOG level via
`ortool peek` and the executable routines above.

## Actor surfaces

The movement contact gatherer (0x494290 -> 0x494610) searches both scenery and actors in the
current sector and its **collision neighbours** (sector +0x30, count +0x38; each link: sector,
next). A collision set's +0x42 bit 0x20 restricts it to its own sector. The saved sector actor
list is at sector +0x00. The mover's sector is the one stored for it (actor +0x20), and the actors tested
are the members of that sector and its neighbours (0x494610, decompiled exe), so where a position lies
doesn't matter: Vulca_10's lava has a thin sector of its own (node 167), and a skull sinking out of it
still belongs to the hall (node 125), as Rayman does. OpenRayman uses the stored sectors for every mover
but cameras, whose stored sector it doesn't keep up to date; those go by live positions.

For each other actor, 0x494420 gathers two independent sources:

- Active **kind-3 zones** (actor +0x14, list +0x0C), selected by the state group and overrides
  described above, placed with the actor's global transform.
- Its physical parts (3D data +0x98 in the exe): 0x4943C0 resolves each part's physical object
  and uses the fourth collide-set slot (+0x0C), with that part's current global transform.
  Part super-object flag 0x2 excludes a part. OpenRayman reconstructs the parts from the current
  state's animation frame, channel parents, chosen object and object-list scale. Hidden animation
  channels supply no geometry; visible geometry and collision can be different meshes.

Actor super-object flag 0x1 excludes the whole actor. The receiving actor's collision priority
(byte +0x41 of its collision set; absent set = 0) must not exceed the mover's. The pair is also
filtered in both directions by collision-set +0x42: bit 0x2 excludes actors with custom mask 0x8,
0x8 excludes Rayman, and 0x4 excludes other actors unless their standard-game +0x29 has bit 0x10.
Standard-game +0x29 bit 0x4 normally marks world membership; our loader does not set it, so the
runtime's removal list supplies that check. Self-collision is excluded.

These actor contacts enter the same floor/wall classification as scenery (0x43EEC0, 0x43F510).
OpenRayman now includes actor **triangles** in its floor, wall, ceiling and water queries, using
floor probes and the ordinary wall body sphere described in [dynamics.md](dynamics.md). The ground
contact slots keep the owning actor's super object at entry +0x24 as well as its material and world
normal. Receiving spheres are approximated
by triangles (see the Fairy Glade example below); boxes and capsules are not yet actor surfaces.
Ledge probes still use scenery only.

### Learn_10's tutorial trapdoor

The trapdoor is **node 66** (recording actor 64), origin (-23.5028, 291.3538, -10.8240). It has no
actor collision set; its animation 430 selects a physical part with **four collision triangles**,
all at Z -10.8240 when closed. Rayman stands at Z -10.824 in `live/run4/rayman.txt` (L4, clocks
44577 through 44961), matching the new floor result. Exact values are pinned in tests.

The opening is a **sideways translation**, not a rotating animation or a zone being turned off.
Node 66 watches its linked Lum's custom bit 28, then its own behaviour 3 sends local X speed 2
until it has moved 10 units. The tutorial first releases its frozen brain by clearing custom bit
17 (recording actor 64, clock 44225); at 44241 its X moves from -23.503 to -23.469. The collision
moves with the actor, leaving a hole under Rayman. On a revisit, story bit 1133 causes the startup
scripts to put the trapdoor away; it contributes no triangles to the movement search.

Sources: our own reading of Rayman2.exe's functions named above (Ghidra output, with the candidate
gates and support fields checked in capstone), the installed Learn_10 data, `ortool brain/run`,
and the project's run4 recording. No reference implementation was copied.

## Water

Water triangles (0x4000) take no part in the floor and wall resolve: the movement solvers skip them
(0x43EEC0, 0x43F510), so actors sink through. Instead a water entry whose **both** elements carry
0x4000 becomes a contact of its own: bit **0x40** of the dynamics contact report (`base +0x150`,
+4; +0 is the tick's own), with the entry in **slot 4** (`report + 0x08 + 4*0x28`, its normal at +4,
the surface point at +0x10, the game material at +0x20; 0x43F940). Rayman's scripts test it with
condition 32 (bit 0x40) and condition 65(`function_197(4)`, 0x4000), and read the surface with
`function_192(4).z` (the water height) and `function_190(4)` (its normal, which they push splash
particles along). OpenRayman does the body side of this (`game/src/mechanics.cc`:
`world_collision::water_at`, slot 4 in `move_actor`). Segment casts skip both 0x4000 and 0x8000
(0x43441C); the body goes through 0x8000 too, see below.

Deep or shallow is the scripts' own call. When Rayman comes down into water, his macro 36 casts
from just under the surface straight down for 1.1 times his body's height (zones 5 and 6 of his
kind-1 zone list: `function_166(n)` is a zone's first vertex or box corner, `function_175(n)` its
radius or box extent; 0x4754D0, 0x474D40) with `function_198` (0x479720, the segment cast 0x474780:
first point met, 199 its normal). Ground within that reach means he stands in the water; none means
he swims (macro 64, behaviour 9 with var8 = 8, then behaviour 5). Our cast only meets the level's
solid triangles (water and 0x8000 let it through): the cast also tries actors, but only those with
standard game +0x29 bit 4, which our engine never sets.

## Surfaces that only report being touched

A 0x8000 triangle lets the body through, but if it also carries one of 0x1F88 the touch is reported
like water's: bit 0x40 and contact slot 4 (0x43EEC0, then 0x43F510). With 0x40 or 0x20 the actor's own
flags decide instead. The levels put 0x8200 planes under their pits: Rayman's scripts see the 0x0200
and start his death (behaviour 23) there. Without the report he fell on until the scripts' own limit,
about five seconds later (Water_20's slides; user, 2026-12-25). Ours: `surface::marks`,
`world_collision::mark_touched`.

Where this came from: own analysis of Rayman2.exe; the depth checked against a recording of the real
game (`bayou_full`: he dies 1.4 to 1.7 units past Chase_22's plane).

### Bast_20 piranhas: falling through the pond, capture and return

Bast_20 has **no** static collision triangles with water bit 0x4000 or hazard bit 0x0400; the
physical-object triangle survey (including actor objects) has neither flag either. Its piranhas
are placed actor **24**, model `0d/01 +0x19CDC`, initially at `(117.8558,65.6949,-56.2498)`.
States 0/1/2 use animations 384/385/386; state 1 is the capture animation. Their startup saves
their initial Z minus 0.5, **-56.7498**, as the trigger height. Behaviour 1 compares only Rayman's
position Z with that height. There is no XY box, collision report, water depth cast or story-bit
test in this rule. On a match it moves the fish to Rayman's XY, starts state 1, places Rayman at
Z **-57.8498**, sets his var8 to 9 and switches his normal behaviour to **9** and reflex to **1**.
Behaviour 2 subsequently sends damage event 50 (priority 10, amount 2) about every three seconds.
The Rayman macro-36/64 route through water contact and behaviour 14 is separate from this capture.

The missing horizontal restriction comes from the actor frame's **sector wake gate**, not from
collision geometry. Node 24 belongs to sector node **163** (sector index 13, the pond at roughly
`(109,55,-61)..(152,80,9)`). The reported camera `(8.2,72.9,-57.7)` is in sector node **199**
(index 25), whose wake region does not include the fish. The executable wakes only the actor
lists of Rayman's current sector and its +0x3C list (0x40B7B0 -> 0x40B620 -> 0x40B4C0);
the ordinary frame passes require standard-game +0x29 mask **4** (0x40AA10, 0x40A7C0).
Running an enabled brain while it is spatially asleep makes this Z-only hazard catch Rayman
anywhere below the pond's height, including while falling in the distant entrance chamber.

The general activation rule is already implemented in commit `fa7e7c3`. A real-data regression
checks a fall at `(13,67,-57)` (no capture, landing near Z -61.529), a capture at `(118,67,-57)`
in the actual pond, and a negative control which directly runs the sleeping fish script at the
entrance and reproduces the remote capture. All three have **no water-contact bit**. Existing
`ORTOOL_PLACE=x,y,z,yaw@tick`, `ORTOOL_CONTACTS=1` and `ORTOOL_WAKE=1` allow the same locations
and activation/contact traces to be checked with `ortool run`.

Provenance: our own inspection of every placed Bast_20 actor brain, the installed level's triangle
materials and sector lists, the local GOG executable at the addresses above, and headless runs
plus the regression in `tests/level_tests.cc`. No executable code or game assets were copied.


The visual pond plane is **IPO node 196**, under **sector node 195** (index 23).
Its two unflagged collision triangles lie at **Z -55.8561**. The sector's box has
zero height; its presence in a drawn-with list does not make it collision scenery
for the surrounding pond. The movement gatherer `0x494610` visits the mover's
current sector and its **+0x30 collision-neighbour list**, excluding virtual
sectors (`0x44C2C0`). `0x4948A0` also skips branches with super-object flag 1.
Searching all static triangles together incorrectly made this decorative plane
solid: Rayman stopped above the fish's trigger. Static triangles now retain their
owning sector, and movement queries use a shared-geometry view restricted to the
current sector and its collision neighbours. No water flag or special Bast_20
height override is needed: Rayman falls through the visual surface to the trigger.

The capture's behaviour switch is normal **9**, reflex **1**, confirmed against
`0x469580` and `0x469640`. Rayman runs the var8=9 arm of behaviour 9, installs the
held state and enters behaviour **10**. The fish's first event **50** then takes
him through reflex macro 16 to behaviour **14**. That behaviour reads the event
and damage, subtracts **2 health** (12 -> 10 at the default start), and, with health
remaining, selects mode **52**, requested state **Fix 04/00 +0x7338**, and behaviour
**21**. This is the death/return sequence, not an indefinitely swimming mode.
When its animation completes, macro 7 calls **procedure 79** if no return actor
is supplied. The missing procedure left this sequence and the fish running forever.
Procedure 79 now requests the between-frame return/reset (see scripts.md).

The fish's startup `procedure_11(1)` enables transparency; `procedure_12(0)` hides
it. It does **not** start state 1. Capture makes it opaque and selects state 1,
animation **385**: seven animated fish roots with seven child channels. All three
states' +0x20 after pointers really are self-links. Neither capture nor damage
behaviour requests state 2/animation 386. The actor origin stays at the victim's
XY and Z -57.2498 during capture; movement within the shoal is in the animation.
The return restores its home and initial state. The renderer also honours the
player's held last frame on self-loops (`0x40E800`); extrapolating beyond that frame
used to wrap the displayed pose before the next animation pass.

The regression next to the wake-region test exercises below-trigger placement,
a fall from `(132.8,60,-51.7)`, and walking off the reported rim
`(132.8,47.8,-51.7)` through ordinary game input. After a 120-tick startup, these
capture at relative ticks **0 / 44 / 43** and request return at **99 / 144 / 144**.
All enter the held and death routes, and the following frame restores the fish.
The playing cases use Rayman's normal var8=0 hand-over before the fall, isolating
this hazard from the separate level-arrival script.

**Where this came from (Bast_20 piranhas):**

Own reading of the installed Bast_20 scene, sector lists, brains, state/transition
links and animation poses; the local GOG executable's procedure table at
`0x4A43E0`, `0x467770`, `0x406490`, `0x404BF0`, `0x403150`, `0x406600`,
`0x406620`, `0x469580`, `0x469640`, `0x494610`, `0x4948A0` and `0x44C2C0`.
Checked with headless before/after traces and real-data game-step regressions.
The earlier helper report was independently checked: its procedure 79 address,
67/68 labels, startup-state interpretation and missing-after-link inference were
incorrect. No decompiled code or game assets copied. Codex, 2026-11-07.

The table above is the confirmed set; the other bits are still unknown.

## Ceilings

Surfaces facing down (normal Z at most -0.5) are solid from below: the Learn_10 bridge by the
waterfall is a slab 0.6 thick whose underside (z -6.8, normal straight down) stops a jump from
under it. OpenRayman stops a move up where the top of Rayman's ears (2.2 above the feet) would pass the
lowest such surface (`world_collision::ceiling_at`). This is a stand-in for the exe's sphere
contacts, which meet a ceiling like any other face. `ORTOOL_NEAR=x,y,r ortool collide <game>
<level>` lists the collision triangles around a point.

## Where this came from

- Bit meanings: compared in the game by the project lead, with the viewer's collision overlay
  (`--collision on`) next to the real game.
- Own analysis of the level data: the collide set and its slots, element types and counts, and the
  collide material flags, surveyed over all 70 levels with `ortool collide`.
- Own analysis of `Rayman2.exe` with capstone: the element type switch (0x48E86D), the game
  material → collide material → flags chain. A helper model (DeepSeek, through Reasonix) traced
  these first; the switch and the chain were re-read and checked against the data. Its claim that
  super object +0x34 holds the box in place was wrong: it is a pointer to it.

Rayman's swimming behaviour 5 also calls function 201 (0x479910) every eight frames with mask 0x4000, casting upward from his body to refresh his saved surface height. An ordinary segment cast ignores water, but this explicitly filtered query must include it. If it misses, the script substitutes 32767 and loses the surface. In installed Learn_30 data, node 119 supplies a paired water plane at z=-8.339 near (-110,200). Sources: the level's collision triangles and Rayman's scripts, inspected with ortool floor/brain/run; executable addresses from our prior reading of Rayman2.exe.

## Scripted impact casts: Bast_20 follow-up (card 127)

Provenance: own read-only inspection of the installed executable via
`H:/r2export/re/handler.py function 198` and decompilations **0x479720**,
**0x474780**, **0x45D740**, **0x45D350/0x45D390**, **0x497160**,
**0x48E820**, **0x491250**; actor scripts read using `ortool brain`.
Recording positions were read from
`rec_20261115_132731/frames.txt` under the main worktree's Release recordings.
No executable code or proprietary geometry was copied into the implementation.

Function **198** takes a world point and a world **displacement**, not a second
endpoint or a local direction. **0x497160** forms endpoint = start + displacement.
Normalizing and multiplying by 100 belongs to the projectile's script, giving a
100-unit segment; the handler neither normalizes nor scales it again. Argument 3
selects scenery (0), eligible actors (1), or both (2), **0x474780**. The nearest
intersection wins; no hit returns vector zero, including for the normal query
(function 199). Function 201 adds a material flag mask, **0x48E820**.

These queries differ from the camera casts: **0x48E820** does not remove water
`0x4000` or `0x8000` materials for function 198. **0x491250** accepts only a
front face approached from its positive side, with a hit strictly inside the
segment. **0x45D390** skips disabled scenery branches and branches matching the
object ignore mask (normally `0x40`, not a material flag); procedure 82 clears
the mask for one call, after which **0x479720** restores it. Actor candidates
must carry custom flag `0x10` and standard-game byte `+0x29` bit `0x4`, excluding
the caster (**0x474780**). They use receiving kind-3 zones and physical geometry
in **0x45D390**. Our triangle gathering reuses the existing posed surface cache,
with script eligibility instead of mechanics collision priority/exclusion flags.

Previously function 198 used the camera-style two-sided query and solid-material
filter, omitted actors, and ignored the object ignore mask. This could return
zero or the wrong side of a wall as the projectile's saved impact point. It now
uses a separate script-query policy; camera queries and actor motion retain their
existing policies. Scenery branch flags are stored alongside loaded triangles;
`triangle.node` remains a scene index for scenery, not a live memory address.

A concrete bottom-right check starts at recording tick 2895's position
`(54.58, 33.50, -38.57)` and aims toward an arena floor point `(40, 62, -57)`
(the aim point is a regression input, not recovered from that recording).
The old two-sided query predicts `(52.76225, 37.05321, -40.86774)`: a launch-wall
back face with normal `(-0.144, 0.988, 0.051)` pointing along the movement.
The script policy instead predicts the front-facing floor at
`(39.59478, 62.79209, -57.51222)`, normal `(-0.135, 0.076, 0.988)`.
Both materials have flags zero, so this particular difference is front-face
selection, independently of the water/0x8000 filtering bug. A regression runs
the actual fast projectile's scripts and verifies the floor prediction and its
explosion within one unit of that point. Other regressions cover thin 0x8000
floors/walls and water, no hit, segment length, actor mode/eligibility, and the
one-call object ignore-mask override.

The recorded `node=0 anim=297` actors are **not** template `04/01+0x8B0`:
all their states are `07E522AC`, mapping to `04/01+0x228C`, the gravity barrel
`04/01+0x1F04` (model `0d/01+0x5144`). Its script uses function 238 and gravity
30, and explodes on condition 27. Actual scripts initialized at sampled positions
from both throwing spots land on Bast_20 geometry and consume the ground report
with the previously merged sphere sweep. The script does not use a straight
look-ahead point for that curved trajectory.

The separate fast projectile `04/01+0x8B0`, model `0d/01+0xA90`, uses flags
`0x300` (end flag `0x200`, collision off). **0x431AD0** omits gravity entirely
in that path; it flies straight even if its gravity field contains 30. Behavior
0 saves the function-198 hit; behaviors 1/2 do not re-cast. Function 10 at
**0x47B480** measures bounding-sphere-centre distance to its target actor;
it is a second near-Rayman explosion check, not scenery collision. No extra
barrel-specific sweep or curved-flight proximity workaround was added.

Limits: full visual replay of the pirate fight has not been verified. The
recording alone does not identify which visually reported projectile crossed a
surface; the geometry and script regressions establish the query differences
and the tested explosion behavior. Receiving actor spheres/boxes/capsules and
exact sector-activity traversal for script casts remain incomplete. The runtime
collision world checks the live scenery branch flags. The collision overlay
shows the saved collision.

### Bast_20 lower spider web

The bottom web is scenery node 190 (05/02 +0x4E28), with collide flag
`0x40`. It loads with super-object flag 1 set, so it is initially excluded
from collision. Controller node 113 clears that flag through procedure 311
with its scenery reference in variable 9. OpenRayman now retains those
triangles in the runtime grid and checks `+0x30` on the live scenery branch.
The previously active upper web (node 194) connects at about Z = −56.8.

Where this came from: the GOG level memory and script via `ortool scene`,
`ortool refs` and `ortool brain`, and independent analysis of Rayman2.exe
at `0x46D8A0` (procedure 311) and `0x4948A0` (collision branch traversal).
A headless climb from the bottom web reaches the platform above node 194.

### Fairy Glade mushroom (card 128)

Learn_30 node 4 has a selected kind-3 zone with a type-7 sphere (radius 1.2,
centre approximately 0.0254, 0.0008, 0.8354 in actor coordinates). The
movement gatherer includes this zone; inspection of Rayman2.exe 0x48EE70
shows type 7 using 12-byte entries and the indexed centre and radius in its
sphere test at 0x491A50. OpenRayman approximates receiving spheres with a
48-triangle surface for its existing contact queries, so contact points and
normals are approximate. The sphere's material is retained. Zone selection,
priority, world membership, and bilateral collision options apply to spheres
as they do to actor triangles; a sphere in an inactive zone is not solid.
Static actor zones are cached independently of animation frames unless a
physical part has collision geometry.

The mushroom script tests whether Rayman is supported by it (condition 104,
0x48B6E0, dynamics +0x284), moves him two units above its origin (procedure
200, 0x46BF20), writes his var11 to (0,0,6), sets var8 to 7, and switches
his normal behaviour to 9 and reflex to 13. Rayman behaviour 9 tests var8 == 7,
copies var11 to var26..28 and switches to behaviour 24 / reflex 15. These
script details and sphere values come from `ortool brain`, `peek`, and `run`
on installed Learn_30 data; the executable addresses come from read-only
inspection of Rayman2.exe. The static floor below has flag 0x0004 (grabbable),
not a trampoline flag. The approximation has not been compared with a real
game recording.

Review of the executable's movement path: 0x499070 and 0x49A690 dispatch
selected moving and receiving sphere elements when the relevant collision mask
includes 0x80000; 0x49A0E0 and 0x499CF0 test their combined radii. Contact
insertion at 0x48FCA0 only accepts a moving probe with material bit 0x8
against a receiver with bit 0x4. The overlap helper 0x48EE70 excludes
0xC000 materials before 0x491A50, while movement classification separately
examines 0x4000 and 0x8000 at 0x43EEC0 and 0x43F510. These are distinct
paths; the overlap helper's filter is not a general actor eligibility rule.
This is own read-only inspection of Rayman2.exe; zone inventory comes from
the installed level data.

## Bast_20 barrel entering the cave (card 127 follow-up)

In the OpenRayman recording `rec_20261116_213014`, the generated gravity barrel
(state `04/01+0x228C`, animation 297) reaches `(80.56,71.22,-42.13)` at tick
1205 and `(81.58,72.97,-47.60)` at tick 1215, then hits Rayman near tick 1223.
The first rendered barrel position is `(71.34,55.37,-30.73)` at tick 1114; it
is already moving, so it is not established as its launch position. The path
approaches the back of the inward-facing cave shell. Its triangles have material
flags zero. The shell is node 205 under sector 204; a generated actor at the
recorded tick-1205 position selects sector 215, whose collision list excludes
sector 204. A radius-0.6 sweep of the recorded segment finds no front-facing
scenery contact even without sector filtering; with reversed normals it meets
an unfiltered surface near `(80.758,72.104,-43.641)`, but not through the
actor's sector filter. Sector selection and triangle orientation both affect
this example. This is the gravity barrel, not the collision-disabled fast shot.

The executable's `0x494290 -> 0x494610` uses the actor's sector and its collision
neighbours; `0x499A80 -> 0x499440 -> 0x4914D0/0x491380` performs its sphere and
triangle contact tests. This evidence does not establish how the original game
handles this specific throw, or justify broadening the sector search or treating
all back faces as solid. In particular, an all-sector search would bring back the
separate Bast_20 decorative pond collision described above. No engine fix for
the cave crossing is claimed yet.

**Where this came from:** own read-only analysis of the named OpenRayman
recording, Bast_20 collision data and generated actor scripts, plus the
Rayman2.exe decompilations at the addresses above. A real-data regression checks
the recorded point's sector relationship and the unflagged inward-facing roof.
No executable code or game geometry was copied.

Condition 54's scene ray (0x48ABF0 -> 0x45D8F0 -> 0x48EE70) traverses the two actors' sectors and the first sector's drawn-with list, skips actor children, ignores collide flags 0xC000, and tests one-sided triangles as well as sphere and box elements. OpenRayman's equivalent is limited to its sector-tagged static triangles. Own reading of the executable at those addresses and 0x4914D0.

### Generated actor initial sector (card 127 follow-up)

Own read-only analysis of Rayman2.exe `0x40BCC0` shows that a generated actor initially inherits its creator's stored sector if the spawn point lies in that sector's box; otherwise the executable searches the world (`0x44BE50`). The runtime previously selected a sector independently. The handler now initializes membership using the creator first. The Bast_20 pirate (node 40) can retain sector 208 at the recorded throw position, while a fresh search selects overlapping sector 215. A real-data test checks this initialization and the subsequent activation update. No executable code was copied.

### Moving basic-dynamics actors

`0x40A5C0` updates the actor's sector after mechanics. Super-object mask `0x20` suppresses the
update. For basic dynamics with resolver bit `2`, a nonzero byte at dynamics base `+0x1D8`
also suppresses it. `0x4128D0` queries the final placement's position plus `0.2` times
the unscaled local Z axis (rotation column at placement `+0x28`). `0x44BF80` keeps a
containing real sector unless a higher-priority listed neighbour contains the query point.
On exit it first tries the previous sector's real neighbours in list order. The fallback at
`0x44BE50` picks the highest-priority containing real sector, then tries virtual sectors,
breaking ties by distance to the box centre. With no eligible box it uses the final sector
in the world list.

`0x43EEC0 → 0x494290 → 0x494610` uses the sector stored when the sweep starts. It gathers
the current and `+0x30` neighbour sectors, with collide-set byte `+0x42` mask `0x20`
restricting it to the current one. Mask `1` or a virtual current sector suppresses scenery.
Virtual neighbours also contribute no scenery. Actor candidates come from the same stored
sector list, with active-world membership checked by `0x494420`.

OpenRayman's previous movement schedule followed the origin before actor updates, and retained
its old sector outside all boxes. Its receiving-actor search independently classified both
actors by their positions. Ordinary non-player basic dynamics now follow their sector at the
end of the actor's update, and their next sweep uses the stored membership for both searches.

In Bast_20, sector 208 links only to sector 201 and omits sector 215's upper rock (node 216).
Giving a test barrel sector 208 at the recorded hand position allows cave-directed throws to
pass the rock and reach Rayman. The recording places the pirate's body at
`(69.098,55.505,-36.121)`, lower than the hand. Starting it in saved sector 201 means the
hand is outside the creator's box, so function 66 places those test barrels in sector 215.
They contact node 216 soon after launch. The upward slope under node 209 belongs to sector 208
and is a separate surface from that early contact.

For a boundary regression, a barrel starts in 208 at `(70.8,54.9,-30.721)` with imposed
velocity `(5.4,10.4,18)`. On the way down it passes from 215 into a gap between sector
boxes. The old follow retained 215. The new follow uses fallback sector 229, then the
Z-axis offset puts the query into sector 204 at the end of tick 101. This makes 204
available to the next sweep, which reports ground at the edge of node 205 at about
`(79.98,72.58,-43.05)`. With the origin-only query, the sweep still used 215 at tick 102
and passed below that surface,
eventually entering the barrel script's damage radius. The real-data test also varies
the eastward velocity to `5.7` and `6.0`.

Correction (card #208, 2026-12-02, Gemini helper, verified on the x86 with capstone): the
"ground at the edge of node 205" was an artefact. Our sweep used the radial (centre - point)
vector as an edge contact's normal; `0x49AA20` stores the triangle's face normal on all three
edge branches, and node 205's shell faces into the cave, so `0x437520` discards these contacts
(`dot(dn, n)` about 0.75 > 0.707). In the exe this constructed arc reaches the cave floor. Real
throws never get there: from the pirate's own position they start in sector 215 and hit the upper
rock (node 216), which the test "cave-directed barrels hit the upper rock" still checks. The
constructed test now checks only the 215 -> 229 -> 204 handoff above the shell and a landing.
Other diagnostics that force the creator into sector 208 still pass the upper rock.
Follow-up (Gemini review, 2026-12-03): that change also skipped every triangle the sphere moves
parallel to (`dot(move, face normal) == 0`), edges and corners included, so a sideways move into a
floor's edge or a fall onto a wall's top passed through. Now only triangles the sphere moves away
from are skipped; the face-plane hit still needs a move into the face. `0x437520`'s 45-degree cut-off
alone let the #208 barrel snag on the wall's inner edge again, so the rest of that test is not ported.
The original recording lacks the pirate and barrel's live sector values, so the precise
sector history of that throw and matching its deflection and landing remain open.

**Where this came from**

Own read-only inspection of GOG Rayman2.exe at `0x40A5C0`,
`0x4128D0`, `0x445F20`, `0x44BF80`, `0x44BE50`, `0x43EEC0`, `0x494290`,
`0x494610` and `0x494420`. The constant `0x49C328` is a `0.2f` in the executable's
`.rdata`. Sector membership and contacts were checked headlessly with the installed Bast_20
data and the launch and actor positions in `barrels127` and `rec_20261116_213014`.

## Actors without a collision set

An actor whose +0x14 is 0 touches nothing, whatever its mechanics' collision flag (0x2) says: every
resolver gathers its contacts through 0x43EEC0 -> 0x494290, which returns none without a set, or with
an empty list of kind-1 zones (0x417870). Chase_22's freed Teensie (node 76) hops up the tree this
way, straight through the trunk (`game/src/mechanics.cc`). The set's byte +0x42 narrows it further in
0x494610: bit 0x1 skips the level's scenery, 0x2, 0x4 and 0x8 together the other actors, 0x20 the
neighbouring sectors; many actors have these set in the level files, and ours doesn't read them yet.
*Where this came from: own reading of the decompiled exe, 2026-12-24, checked with `ortool run`.*
