# Dynamics: how actors move each tick

Every actor with dynamics has a base block at `[[actor+8]]` (0x419B90). Its state picks a
*mechanics* (state +0x24), and the base copies it when the state changes. Each tick, the scripts'
speeds and gravity give a target position. The floor stops it, and what happened is left for the
scripts to read on the next tick.

## The base block

| Offset | What |
|---|---|
| +4 | current mechanics |
| +8 | flags: 0x4 gravity, 0x200 per-axis speed limit, 0x10 / 0x20 / 0x40 the three floor resolvers; for each script speed one bit per axis it sets and a world-axes bit: imposed 0x20000/0x40000/0x80000 and 0x4000, proposed 0x100000.. and 0x8000, third 0x800000.. and 0x10000 (0x46CCB7, 0x46CCE1, 0x46CD0B) |
| +0xC | more flags: 0x8000 no gravity |
| +0x10 | gravity, units/s² downwards (procedure 263; 9.81 by default, Rayman's scripts use 25, 4, 30) |
| +0x14, +0x18 | slope limit (tangent) and its cosine |
| +0x24, +0x30, +0x190 | script speeds (procedures 176/182 and 177..181 per axis, 188/194 and 190 the forward walking speed alone, 201/207), units/s |
| +0x3C | the actor's speed from the last tick; fields 2/3 read it |
| +0x150 | contact block: +0 this tick's contact word, +4 the word conditions 27..32 test (1 on the ground, 0 nothing) |
| +0x178 | per-axis speed limit (procedure 274) |
| +0x1B4 | last carry displacement, left out of inertia unless end flag 0x10 |
| +0x284 | supporting actor's super object, or 0 (0x43D950 / 0x43DA00) |

## The mechanics

A mechanics has a u32 kind at +0, flags at +4, gravity at +8 and the slope at +0x14. Installing one
(0x435DF0) sets base +4. For kind 1 it also copies the mechanics into the base (0x435B80):

- bits 0x1..0x40 keep their place in base +8;
- bits 0x200..0x8000 move to 0x80..0x2000 of +8;
- bits 0x80, 0x100 and 0x20000 move to 0x100, 0x200 and 0x100000 of +0xC.

When base +0xC has 0x2 or 0x4, more values are copied as well.

The state procedures (72..75, 0x472345) install the new state's mechanics after a change, and the
per-actor entry (0x412150) installs the current state's every tick.

## One tick (0x431AD0)

0. The animation's own motion, if flag 0x1 (the state mechanics' bit 0x1, 0x435B80): target +=
   the actor's rotation × base +0x54 × dt (0x437A40, the vector turned at 0x444AC0). The animation
   update fills +0x54 (0x412060 via 0x40FF90): each frame record (10 bytes, the animation's frames
   from its +0x2E) names a vector at u16 +2 in the bank's vector array (0xFFFF none); the frames
   played this tick (after 3D data +0xC8 up to the current +0x74) are averaged and multiplied by
   the playback rate (3D data +0xE0), giving units per second in the actor's axes. Rayman's ledge
   climb (state @04/00 +0x1FA4) rises about 1.8 units and steps onto the ledge this way.
1. target = position; then the second script speed sets the axes it names (× dt) of the move.
   Inertia, if flag 0x400 (0x43DF70 -> 0x43DDA0): per axis in the actor's own axes (formula below),
   last = speed (+0x3C) × dt (minus +0x1B4 unless end flag 0x10), f = 1 − (1 − k)⁴ from k at +0x154.., the share of last tick's move kept: move = wanted + (last − wanted) × f (the state
   mechanics' +0x18.., 0x4370A0; a pow correction applies when dt ≠ 1/60). Flag 0x20 with end flag 0x20000 does
   the same with f(+0x168..) × f(+0x174), each factor corrected the same way: 0x4370A0 always
   applies 1 − (1 − k)⁴, its second argument only adds the frame-time pow (procedure 292 writes
   +0x168..+0x170). Rayman sliding (Jail_20 chute): 0.65, 1, 1 and 0.98 keep 98.5% of the sideways
   speed a tick, which is why the script's large sideways push (procedure 189) only bends the slide
   slowly (r2live, 2026-11-07; Ghidra's decompile hides the 1 − (1 − k)⁴ step, read with capstone).
   Rayman: k = 0.4, 0.4, 1.
2. Gravity, if on (0x43DF40): target.z = z + dt·(last speed z − g·dt). This uses the stored
   vertical speed at +0x44. The subtraction of +0x1B4..+0x1BC belongs to the inertia pass at
   0x43DDA0.
3. The first and third script speeds replace the axes they name (0x43E350, 0x43E42A; a jump is procedure 179 on z, overriding gravity while it is sent) (0x43E4E0), then the per-axis
   limit is applied (0x43EAC0) in the actor's own axes: the move is turned into them (0x444AC0 with the inverse matrix, 0x444D60), each component clipped to limit × dt, and turned back.
4. speed = (target − position) / dt (0x436A30). Landing drops it.
5. Flags are masked with 0x5C003FFF, and the script speeds +0x24..+0x38 are cleared (0x4327D9).
6. The contact word +0 is copied to +4 (0x412201 and others).

The time step is the frame length rounded to the mechanics step 0x50043C (n steps per tick).
**The fast mechanics.** With end flag 0x200 (base +0xC; the mechanics' bit 0x100, 0x435B80) the
tick takes 0x431AD0's first branch instead: move = speed (+0x3C, world axes) × dt, added by
0x437A40; the imposed speed, if sent, replaces the axes it names (0x43E350), a queued move (base +8
bit 0x20000000) is applied (0x43E870), and collision runs only with flag 0x2. No gravity, inertia
or floor. A nonzero speed also keeps the idle test (0x437BB0) from skipping the tick. Rayman's shot
(mechanics 05/01 +0x62A454: kind 1, flags 0x300) flies this way: procedure 182 sends (25, 0, 0)
once and the stored speed carries it on (see [generated.md](generated.md)). Base flag 0x80 (the
mechanics' bit 0x200) only makes contacts use the actor's own coefficients at +0x1C/+0x20 instead
of the touched material's (0x4360B0, 0x436130). Ours moves such an actor by its speed alone.

Procedure 160 (0x46AB20 case 0xA0) moves the actor by a vector (world axes when its second argument
is set, else its own) as a queued move (0x432D30), which clears the speed unless base +0xC has 0x80.

## What we do differently (for now)

The resolver's initial search direction is not simply the current floor triangle's normal:
when end flag 0x4000 supplies a nonzero contact normal and end flag 0x10 is clear,
0x43B63C uses that normal; otherwise it uses world up. At 0x43B6B7 it removes the
component of the proposed displacement along that direction for the search. This is only
one stage of the resolver, not a complete movement rule. Own inspection of the installed
Rayman2.exe with capstone, 2026-11-08.

At 0x436A30 speed is the difference of the target position at +0xD4 and the reference
position at +0x7C, divided by the step time. The contact response at 0x437E60 can
modify that reference position before this calculation, so the final displacement from
the actor's original position is not always the speed-producing displacement. Own
inspection of the installed executable and capstone at 0x436A30, 2026-11-08.

- The flag 0x20 resolver (0x431A10 -> 0x43B360) projects the proposed displacement onto a
  previously reported contact plane while searching for contacts, then resolves the actual
  contacts and recomputes speed (0x436A30). Ours approximates a sloped floor contact with gravity
  and end flag 0x20000 by removing the into-plane component, `d - min(d·n, 0)n`, and keeping the
  projected speed including its vertical component. Contact search, corrections and substeps are
  not yet implemented here. Material response coefficients come from 0x4360B0/0x436130:
  flags 0x1/0x2 select the respective default coefficient 1 instead of 0, explicit material
  data can override them, and base flag 0x80 selects the actor's coefficients instead. In the
  Ly_10 live trace, behaviour 38 copies the last speed to var87, and Rayman accelerates downhill;
  the flag 0x20 resolver is also used in ordinary movement. Ours uses material flag 0x1 or the actor
  override for the contact inertia coefficient, but not explicit material response data. Procedures
  291/292 write the per-axis factors (`dynamics_triple` in `handlers.cc`). Source: own analysis of Rayman2.exe
  and the live log.

  In the recorded Ly_10 slide the ground has collide flag 1 and Rayman's base has flag 0x80,
  so the actor's coefficient overrides the material default. In a teleported reproduction our
  actor's coefficient is 0.98. The executable sets end flag 0x20000 from the ground coefficient
  independently of updating +0x174: 0x432828 updates +0x174 from the first contact only when end
  flag 0x2 is set, whereas our approximation assigns it from the ground. Explicit response data
  is selected when the game material's +4 pointer is nonzero (0x42DE30); its values in the
  executable's contact record are at +0x58 and +0x5C (0x4360B0/0x436130). These differences and
  the contact geometry still need to be resolved.

- Procedure 297 (climbing over a ledge, 0x46C710 case 0x129) sets end flag 0x400000, flags 0x182,
  +0x1C = 1, +0x20 = 0 and the height +0x1EC; 298 (0x46CE00 case 0x12A) clears 0x400000 only. With
  0x400000 the exe's collision (0x43EEC0 → 0x4377F0) leaves out floor contacts and contacts below
  the height; flag 0x80 uses +0x1C/+0x20 as the contact response, 0x100 keeps a move's vertical part
  against suitable walls (0x437E60). Ours: while 0x400000 is set, the floor isn't searched and
  walls only push from the height up, so the ledge's face doesn't hold Rayman back (without it he
  ended on the very edge, user report); flag 0x100's wall-slide vertical preservation is now
  implemented (see card 223 below), 0x80 is only used for ground contact inertia. State procedures install
  the requested state's mechanics immediately, before subsequent script calls (0x472345).

The floor search starts below the actor's origin and accepts upward triangles up to 60 degrees
from flat. Grounded actors can follow the floor down by up to 0.3 units. Beyond a scenery floor's
face, a grounded actor's selected solid body sphere can find support on the edge. Rim probes
remain the fallback for previously actor-supported movement and other movement paths.

Ordinary wall movement resolves a sphere against scenery and actor triangles with
`|normal.z| < 0.5`. The first kind-1 zone supplies its centre and radius. For Rayman this
is his body, 0.8 units above his feet with a radius of 0.8. Actors without a usable body zone
get a radius-0.5 sphere centred 0.5 above the origin. Using one body sphere keeps Rayman's
forward ledge probe and water sensors on their existing report paths. Substeps of at most
half the radius cover the intended motion, and the nearest overlaps are resolved
horizontally before the floor search. A face counts from the front. Outside its face region,
the closest point on an edge or vertex can touch from either side, with a horizontal
correction away from that point. Contacts below step height are excluded. During a ledge
pull-up the height at base `+0x1EC` also applies and only face contacts count.

A second query at the resolved position uses radius + 0.05 for contact bit 0x4
(condition 28) and slot 2. It reports the point, triangle normal, material and owning actor.
On an approach to a climbable face, Rayman can also get a slot-2 report from the grip sphere
at the wall-hold resolver's minimum reach of radius + 0.45. This report does not displace him.
The requested horizontal speed loses the part directed into the wall. Rayman's reflex macro
40 reads the wall normal to end his hop against the Learn_10 portal tablet. Actors placed
by a script skip wall resolution for that tick, as before (teleport resets both matrices
at 0x432DA0). Floor, ceiling and water queries continue to determine vertical response.

### Ly_10's first slippery face (card #1)

The 2026-11-02 roadmap entry refers to the slide just ahead of the Ly_10 spawn, entered at
about `(-4781.64, -8545.22, -8245.92)` in `slope_ly10_2026-10-31.txt` in the live recordings.
Behaviour 38 starts at clock 6337. The early 6513–7153 segment reproduces the old retail
figure, about 10.38 units/s² on the recorded clock. The notes accompanying the old OpenRayman
figure of 10.7 describe a teleport with a different heading and posture. The retail clock
advances by 16 ms per frame, while displacement divided by logged speed on the steady stretch
gives about 1/60 s per mechanics step. The comparison below uses 60 steps/s for both runs.

Fit a line to stored speed projected downhill using the first slippery face's normal
`(0.147, -0.455, 0.878)`. Match the OpenRayman endpoints by the positions projected onto the same
fall line. The headless run starts from the normal Ly_10 spawn with
`ortool run "<game folder>" Ly_10 510 118 Up:336-385` and `ORTOOL_DYNAMICS=1` and
`ORTOOL_CONTACTS=1`. Its approach runs about 1.6 units to the side of the recorded path.

| Retail clock range | Retail (units/s²) | OpenRayman before | OpenRayman after |
| --- | ---: | ---: | ---: |
| 6513–7153, early descent | 9.97 | 12.16 | 10.69 |
| 7217–8177, later on the same face | 12.53 | 12.01 | 11.99 |

Own analysis of the retail executable at 0x43DF40 and 0x43DDA0, checked against
`slope_ly10_2026-10-31.txt` and the headless replay. OpenRayman had subtracted the previous
pivot displacement's Z contribution a second time when building the gravity move. As Rayman
leans into the slide, his feet move up around the pivot, so the extra subtraction increased
the downhill acceleration. Using the stored Z speed in the gravity step brings the early
descent closer. The difference later on the face remains, with the full 0x43B360 contact
resolver and the recorded approach still approximated.

### Jail_20's chute entrance (card 106)

One side triangle belongs to scenery node 38, sector `0x07A70730`, material `0x07A79B7C`.
Its normal is approximately `(-0.19, 0.96, -0.21)`. At the recorded position
`(710.38, 144.98, 455.38)`, the nearest point on its entrance edge is about 0.94 units from
the body sphere's centre. The 0.8-radius sphere clears it. The previous cylinder used its
full radius throughout the body height and stopped Rayman at the entrance.

The floor under the origin ends before the old rim probes stop finding its
plane. Extrapolating that plane to the origin kept Rayman nearly level over the
lip. When a scenery-supported actor with a selected solid body sphere loses the
floor under its origin, OpenRayman now sweeps that sphere downward at the
resolved horizontal position. On a flat edge the centre stays
√(radius² − horizontal distance²) above the edge. The contact report keeps the
point on the edge, its separating normal and the descended height's vertical
speed. Once the sphere runs out of support, the accumulated descent carries on
into the chute. The regular face query still handles slopes and steps, and
the wall-hold resolver has its own clearance rules.

When the sphere rests on an edge or vertex tilted more than 10 degrees from
vertical (`normal.z < 0.9848`, float at `0x49C828`), `0x43FF20` sets dynamics
end flag `0x40` and writes the normalized horizontal outward vector
`(normal.x, normal.y, 0)` to base `+0x1FC..+0x204` (zeroing it when both
components are under `0.001`, `0x49C7FC`), clearing `0x40` otherwise. Rayman's
`reflex 3` tests this bit via `condition_101(var38)` and, when not blocked by an
opposing wall, imposes outward plus saved pre-edge speed (`procedure_182`) or
starts falling (`macro 4`) once `(position.z - contact.z) * 4 < -1.2`. Without
this flag, an angled approach to the chute cuts the camera while Rayman is still
on the lip, `behaviour 36` zeroes his forward speed when the new camera angle
exceeds 100 degrees, and holding Up turns him into the corner wall and back out
into the cell. OpenRayman now records whether `sweep_sphere` hit an edge/vertex
and publishes `end_flags & 0x40` and `+0x1FC..+0x204` from `lip_contact`.

The swept path decides this flag too (own analysis, 2026-12-21): `0x439660` gathers the contacts
(`0x43EEC0`) and, when there are any, calls `0x43FF20` before resolving the move. That clears 0x40
first and sets it again only if the first contact facing up past the floor threshold is an edge or
vertex (types 7/8) tilted that far. The flag never outlives a tick (2026-12-22): `0x431AD0` clears
0x20 and 0x40 (`& 0xFFFFFF9F`) at the start of every tick that is neither fast (0x200) nor idle, so
in the air it is gone at once. The real game's recordings agree: it lasts 16-96 ms, and is clear
one or two ticks after a jump off an edge. We kept it until the next contact, so the scripts' slip push
(condition 101, macro 39) steered the whole next jump: sideways off an edge, or backwards from a
ledge grabbed right after clipping one. In
Jail_20 Rayman gets 0x40 slipping off the chute's lip and lands on a face; until our swept path
cleared it there, macro 28 never let the fall land and the slide never started.

**Where this came from:** own inspection of the installed GOG Rayman2.exe, the local
Ghidra decompilation, OpenRayman's collision geometry and the user's recording.
`0x499A80` transforms the selected kind-1 sphere centres at both ends of the move and
iterates triangles. `0x499440` uses `0x4914D0` and `0x490CD0` for directed face tests.
`0x49AA20` calls `0x491A50` for finite edges, including their endpoints, and calls
`0x491D50` for swept entry. The edge overlap test itself takes no face normal. Movement
filters candidates afterward (`0x43EEC0`, including pull-up filtering at `0x4377F0`), and
`0x43F510` classifies contacts for reporting by the contact normal's Z and
the dynamics slope limit at +0x18. `0x43A260` selects among contacts for the
wall-hold path. `0x43B360` separates lateral travel from travel along world Z
or the current support normal. Its support search sweeps between placements offset
along that axis, with the ordinary offsets extended to at least 0.45 units in
each direction. `0x436610` selects a support from those contacts, and
`0x437E60` and `0x43FA40` compute response from the contact data. OpenRayman
uses a shorter vertical support sweep for the edge, with its existing
follow-down distance and floor angle cutoff. The original game's exact
contact sequence through this lip still needs a frame-by-frame capture.

## Standing on actors and moving supports

Actor triangles join the scenery queries in `move_actor`; the highest acceptable floor across
both wins. The live state, part animation and actor transform are read for each movement step,
so moving or hiding an object changes its collision immediately. See
[collision.md](collision.md#actor-surfaces) for the sources and the Learn_10 trapdoor evidence.

The exe handles carrying through the scene hierarchy. At the end of full dynamics (end flag
0x4), 0x43D820 checks the selected actor contact and its supporting normal. A support is eligible
only when its standard-game byte +0x28 is 1 (0x413730); the rider must not itself have that value.
0x43D950 records the support at base +0x284 and reparents the rider under it. 0x43DA00 clears it
and returns the rider to the dynamic world. Base flag 0x40000000 forbids changing the parent.
When a support moves, 0x43D7B0 visits its riders and 0x43DA80 updates their transforms using the
support's change of frame. A rider stays upright unless base flag 0x1000 allows tilting.

OpenRayman's actors already store world transforms, so it keeps a support placement alongside
each rider instead of changing the scene links. Its own affine transform calculation applies the
support's translation and turn since the rider's previous movement step to the rider's position
and orientation, then resolves the move against scenery and actor surfaces. Landing on an
eligible actor records the relationship; leaving the surface, disabling its geometry, removing
it or teleporting the rider releases it. Static actors such as Learn_10 node 66 (byte +0x28 = 0)
can still be floors, without carrying the rider sideways as they move out from under it.

Carry displacement is kept at base +0x1B4, and the reported speed includes it. Inertia subtracts
that displacement before retaining last tick's motion (0x43DDA0). OpenRayman's world-space support
approximation also leaves it out of gravity while +0x284 records a support, so the rider does not
continue a stopped platform's vertical movement. The installation flag
0x10, which temporarily bypasses that subtraction, clears after one tick (0x4327D9's mask at
0x4327EB). Synthetic regression coverage includes an off-centre rider, horizontal and vertical
translation, a 90-degree turn, inertia without drift, and loss of support.

Remaining differences: the full dynamics path uses floor probes and body-sphere wall substeps.
The executable sweeps the selected zones continuously. Carrying is applied when the rider next steps, whereas
the exe updates children when the support steps; actor order can therefore produce one tick of
lag. Receiving spheres/boxes/capsules, scenery-only segment casts and ledge probes, explicit part
super-object collision overrides, and real playthroughs on later levels' moving platforms remain
to be checked. The full transform-delta carry is our implementation of the observed hierarchy
behavior, not a reproduction of the exe's dynamics matrices.

Where this came from: own analysis of Rayman2.exe at the addresses above; the support pointer,
eligibility byte, transform updates and tick mask were checked with capstone. Learn_10 geometry,
scripts and the run4 recording independently confirm the closed height and sideways opening.

## Holding on between pillars, and walls that can be held

- **The Learn_10 pillars** (seen live with tools/r2live.py): an invisible trigger, node 34, sets
  Rayman's var61 = 1 while he is inside its zone (condition_10), var62 = its own forward made
  horizontal and unit, var64 = its position; leaving the zone sets var61 = 0. Jumping there (macro
  48 from macro 33) starts behaviour 11 with reflex 9: reflex 9 turns him onto the line's nearer
  direction (function 186 folded into ±90°, procedure 136 when over 1°, then procedure 81) and puts
  him on the line through var64 along var62 (procedure 157) every frame. He drops (state +0x1210,
  macro 4) when var61 goes 0. The pillar walls carry no collide flags (0x0); the hold mechanics
  has flags 0x3 (animation motion, collision; no gravity, no inertia).
- **Procedure 136** (0x4697D0): turns the actor about the vertical by degrees (× 0x49CBF0 =
  π/180, 0x432EE0 on the dynamics' next matrix), not while end flag 0x80 is set. **Procedure 81**
  (0x467770 case 0x51): the running intelligence starts its script over; flow 0xB.
- **End flag 0x80** means the transform was set from outside: 0x431AD0 takes the actor's transform
  as it is, zeroes the speed and clears the flag. The level data starts Rayman with it, so a turn
  before his first mechanics step would be refused.
- **Procedure 157 is a move, not a teleport**: 0x432D30 queues it (flag 0x80000000, +0x6C) and the
  dynamics still collides it, so walls stop the hold at the wall joining the pillars. (The
  teleport 0x432DA0, procedure 200, resets both matrices and isn't collided.)

  Where this came from: own analysis of the GOG executable at 0x432DA0 and the
  Learn_10 director script (level offset 0d/01 +0x1443C), which uses procedure
  200 when returning the stand-in's position to Rayman.
- **Procedure 172's turn about a point is a move too**: 0x469CB0 (case 0xAC) turns the actor and
  shifts it so the given point keeps its place, then 0x469C70 hands that to the dynamics through
  0x4329B0 (unless end flag 0x80): base flag 0x20000000, the new axes at +0x128..+0x148, and the
  shift (new position − target +0xD4) at +0x6C, which the next step collides. Unlike 0x432D30 it
  keeps the speed. Rayman's slide turns this way every tick (about a point 0.9 above his feet).
  Ours had written only the transform, so our mechanics took every slide tick for a teleport and
  skipped the walls; Rayman then went through the overhanging lips at the top of the Jail_20
  chute's sides and fell out. Live (r2live, 2026-11-08, no steering): the real slide is caught by
  those lips (normals about (−0.1, 0.95, −0.3)) and loses its sideways speed in one tick (end flag
  0x2000000 for that tick, 0x43B360's "a contact was resolved" bit), then slides back down; speed
  caps at 40 (the limit), and it reaches the end trigger about 14 s after the slide starts.
  *Where this came from: own analysis of the decompiled 0x469CB0/0x469C70/0x4329B0/0x43B360, checked
  against the live slide; after the fix our no-input slide stays within about 8 units of the real
  path and stops at the end trigger.*
- **Walls that can be held** (base flag 0x40 without 0x10: resolver 0x43A260; mechanics such as
  @05/01 +0x601944 with flags 0x43, Rayman's behaviour 27, entered by macros 29/45 when a wall has
  collide flag 0x40 and function 201 finds another 0x40 surface opposite): the move loses its part
  along the held normal (+0x1CC); the nearest steep 0x40 surface within H (0.75 with end flag 0x10,
  else |move| × tan 60°, at least 0.45; 0x49C7B8, 0x49C7B0, 0x49C7A0) whose normal · Y ≥ −0.707
  (0x49C760) is held; 0x4394A0 turns him to it (Y = n, X = n × up, Z = X × n, position + 0.9 × (old
  Z − new Z), 0x49C79C); none left sets end flag 0x10000, which condition 80 (0x48B380) reads and
  clears. Ours looks with a sphere at body height instead of sweeping his zones; Learn_10 has no
  0x40 surfaces, so this is untested in play.
- **Function 201** (0x479910): function 198 with a material mask: only surfaces sharing a collide
  flag with it count (0x4B9C44, tested at 0x48E820); returns the hit point or zero.

## Where this came from

- The pillar hold: node 34's and Rayman's scripts (`ortool brain`), a live log of the real game,
  procedures 136/81 and the wall resolver traced by GPT 6.1 Terra through Codex and checked here.

- The animation motion (flag 0x1, +0x54, 0x412060, 0x40FF90, 0x41A830) and procedures 297/298
  were traced by GPT 6.1 Terra through Codex and checked against the exe and the Learn_10 climb.

Own analysis of `Rayman2.exe` with capstone. Two studies by a helper model (DeepSeek) found the
functions. The gravity formula, the mechanics copy (0x435B80, read in full), the install after a
state change and procedure 263's float conversion (0x4825B0) were checked by hand against the
disassembly. The rest, marked by address above, follows the helper's notes and has not been
checked again.

## Initial floor settling (2026-11-07)

The Jail_20 recording settles Rayman before the scene freezes mechanics. Our
point cast previously stopped short of the nearby floor on that first step,
leaving a second descent at hand-over. An external placement (end mask 0x80)
now permits nearby support within the existing follow-down distance when
descending. Rim probes select a support triangle; its plane is evaluated at
the actor origin, preventing the rim height from lifting him on a slope.
This improves our disc approximation rather than implementing the original
sphere solver. See [jail20-handover.md](jail20-handover.md) for measurements,
original procedure 159 behavior, and provenance.

**Where this came from (2026-11-08):** read-only Ghidra analysis of Rayman2.exe function
238 at 0x47A660 confirms that its vector result uses the current actor's dynamics gravity,
the supplied endpoints, and an apex at destination height plus the requested height; if that is below the start, it uses start height plus the requested height. Negative height or absent/zero
gravity returns zero. Learn_10's node 40 uses it for the opening jump, but the jump's live
inputs and the mechanics after procedure 182 were then investigated as described below.

**Where this came from (2026-11-08, intro 23c):** the procedure table at 0x4A43E0 has eight-byte entries; entry 182 at 0x4A4990 points to 0x46CBD0. The state procedure installs mechanics during the script call (0x472345, 0x435DF0 and 0x435B80), before a following function 238 reads gravity. In Learn_10, delaying that install until movement made the ballistic function see zero gravity and return a zero vector. The resulting trace first diverged at tick 1013; installing the state mechanics immediately produces an airborne arc. The disc floor remains an approximation.

**Where this came from (intro 23c review):** read-only Ghidra inspection of 0x472290, 0x435DF0, 0x435B80 and 0x412150 shows the pointer comparison is by mechanics address, not kind. A kind-1 install copies the specified flags and parameters; it does not directly overwrite speed, second-inertia factors at +0x168 or the contact coefficient at +0x174. Reproducing Jail_20 with immediate installs reveals a regression whose first divergence is earlier than the slide: after a state transition at 86000 ms, a subsequent script sets gravity to 40; the deferred implementation instead installs the playing state later and leaves gravity 25. This changes the approach trajectory. The subsequent intro 23d investigation found that the altered trajectory exposed the rim-probe floor-selection problem described below; the full executable resolver is still not implemented.

**Where this came from (intro 23d):** the Jail_20 headless reproduction with immediate state mechanics and the recorded gravity 40 reached a side of the chute where a rim probe selected a steep surface while the actor's origin was still over the floor. Its extrapolated plane gave an upward velocity and led to loss of contact. Preferring the origin's support, with rim probes as fallback, keeps the sampled slide grounded through ticks 5300–6099 and reaches the end sequence. This is a correction to our disc approximation, not a claim that the executable uses point probes; its swept sphere resolver remains to be implemented. The headless path and the real live recording were compared, but the chute still needs a visual check.


## Bast_20 thrown barrels (2026-11-15)

Node 40 behaviour 11 creates template `04/01+0x1F04` (model `0d/01+0x5144`),
not the different projectile from behaviour 9. Its state `04/01+0x228C` selects
mechanics `05/02+0x77440`, flags `0x1A06`: gravity and collision, without fast
mechanics. The script sets gravity to 30 and calls function 238 with height equal
to the positive launch-to-target drop plus 4. At 0x47A731 the executable first
sets apex = target.z + height; only if that is below start.z does it replace the
apex with start.z + height. Adding height to the higher endpoint unconditionally
double-counts a downward drop. This was verified against the installed executable
and the actor scripts with ortool. The basic dynamics resolver now sweeps this
barrel's selected sphere, as described below.

The other projectile, template `04/01+0x8B0`, uses state `04/00+0x1551C` and
mechanics `05/01+0x62A454`, flags `0x300`, gravity zero, with fast mechanics and
no scenery collision bit. Procedure 182 sets world-axis components once;
0x43E350 replaces those components and 0x431AD0 carries the resulting speed.

## Swept basic actor collision (card 127, 2026-11-16)

Sources: own read-only inspection of the installed GOG executable's decompilation
in `H:/r2export/re/decomp`, functions listed below; `handler.py condition 6`
and `handler.py function 184`; local installation data inspected with `ortool
peek` for Bast_20. No executable implementation or game assets are included here.

Dispatch at **0x431AD0** is significant. End flag `0x200` selects fast movement,
which only calls **0x431960** when base flag `0x2` enables collision. Ordinary
movement prefers base flag `0x10` (**0x439730**), `0x40` (**0x43A260**), `0x20`
(**0x431A10**), end flag `0x100` (**0x43D440**), then flag `0x2`
(**0x431960**). Thus neither speed nor actor identity enables collision by itself.

**0x431960 -> 0x439660 -> 0x43EEC0 -> 0x494290** passes previous/target
matrices to collision. **0x494610** expands the broad-phase bounds by the move,
visits the current sector and its collision neighbours, and gathers scenery and
actor surfaces. **0x494420** includes selected receiving kind-3 geometry and
physical parts; both feed **0x4990F0 -> 0x499070 -> 0x49A690**. The mover's kind-1
zones are selected by **0x40DBD0** from the current state group, with 2-bit script
overrides (kind 1: group at collide set `+0x2C`, overrides at `+0x38`, confirmed
by **0x417BC0/0x417C10**). These are list-node/selection properties, not an
extra word in each sphere: **0x499A80** iterates **12-byte** sphere entries
(radius, game material, vertex index), transforms each vertex with both
matrices, and forms its displacement. **0x49AA20** tests triangle features;
**0x491D50** supplies swept edge intersections. This is continuous zone travel,
not an overlap check at the destination. Radius-zero casts are supported by our
query, but original radius-zero behavior has not been established separately.

**0x43EEC0** filters report-only probes/water and special material contacts;
**0x437520/0x437780** remove invalid/away-facing contacts. **0x43FF20** handles
coincident edge normals. **0x437E60** selects the first valid contact, computes
correction (**0x43FA40**) and the response over the remaining travel fraction.
It adjusts the reference position before **0x436A30** recomputes speed. Default
tangent/rebound coefficients come from material bits `0x1/0x2`, otherwise zero;
explicit response data can override them, then base flag `0x80` selects actor
coefficients `+0x1C/+0x20` (**0x4360B0/0x436130**).

**0x43F510** classifies the selected contact by normal.z and base `+0x18`:
ground bit `0x1`/slot 1, wall `0x4`/slot 2, ceiling `0x10`/slot 5. **0x43F940**
publishes first-contact slot 0 and category slots to the script report. Entries
carry normal, surface point, own/hit materials and receiving actor. No contact
clears the simple resolver's end flag `0x10000` (**0x439660**); base end flag
`0x4000` gates report publication. The `0x2000000` resolved bit belongs to the
specialized slope path; it is not fabricated for this simple sweep. End flag
`0x20000` reflects nonzero ground tangent response at the end of `0x431AD0`.

OpenRayman's initial rollout selects **basic dynamics** (end flag `0x2`, without
full dynamics `0x4`) with base collision bit `0x2`, no specialized resolver
bits `0x10/0x20/0x40`, and no end flag `0x100`. It gathers every sphere in the
selected kind-1 zones, keeps the earliest sphere/triangle hit across scenery and
actor surfaces, stops the actor at that travel fraction, and publishes the
contact and response speed. Candidates reuse the existing 4-unit cell grid over
the swept bounds; each triangle is tried once per sphere, with analytic face,
edge and vertex roots, no speed-dependent substeps. Actor surface reach also
covers the destination so a surface more than 10 units from the start can stop
a long move. Disabled zones are honored. Full dynamics, including Rayman's
walking and slide, uses the body-sphere substeps above with separate floor and ceiling queries.

Bast_20's gravity barrel `04/01+0x1F04`, state `04/01+0x228C`, uses mechanics
flags `0x1A06` and basic dynamics (initial end flags `0x4083`): it is in this
rollout. Its selected sphere has radius 0.6, centered at the local origin (confirmed
by the generated-barrel regression test against the installation data). The cited
`04/01+0x8B0`, state `04/00+0x1551C`, has fast mechanics flags `0x300`, without
collision bit `0x2`: it still flies without mechanics scenery collision, as
shown by the executable dispatch. Function **184** at **0x47C350**, case `0xB8`,
is vector length; its condition-6 distance check does not enable collision.
`ortool brain` for this template confirms behavior 0 computes var3 with function
198 from its position along normalized var2 times 100, then imposes speed once.
Behavior 2 tests distance to that precomputed point (<1), the separate distance
to its target actor, and a 4500 ms lifetime; it does not test scenery contact
report bits. Its intended live pre-cast/proximity behavior still needs checking.
Rayman's non-colliding fast shots likewise retain their path.

Remaining differences: first-contact stopping is implemented; a nonzero response
retains the response velocity for the following tick rather than recursively
consuming the remaining tick against more surfaces. Explicit material response
records, initial deep penetration correction, relative motion of receiving actors,
rotation/scale changes between the two transforms, receiving spheres/boxes/capsules,
and the full/specialized resolvers are not implemented by this change. Water keeps
its previous query path rather than gaining continuous sensor reporting. Visual
verification of the bottom-right pirate throw remains outstanding.

## Swimming ceiling and pivot motion (card 118b)

Sources: own analysis of the installed PC Rayman2.exe, read-only decompiles
`H:/r2export/re/decomp/00435b80.c`, `00437e60.c`, `0043eec0.c`,
`004329b0.c`, `0043e900.c`, `0046ab20.c`; float constants checked with
pefile against the original PE on 2026-11-16. No original code or assets included.
Learn_30 node 90's behaviour 5 and swim states were inspected through `ortool brain`
and live state/mechanics pointers. The user's OpenRayman recording
`rec_20261116_001354/rayman.txt` supplied the failing trajectory, not original-game evidence.

Mechanics bit `0x20000` installs dynamics end flag `0x100000` (0x435B80).
The swim states use this bit. In 0x43EEC0 a water contact records the surface Z
in global 0x4B72D4. At 0x438DB1 within 0x437E60, this flag rejects a candidate
Z greater than water Z minus **1.2** (float at 0x49C78C): it restores the previous
Z and removes the vertical response. This is a mechanics constraint; behaviour 5
continues swimming at the surface. It does not require a behaviour exit when contact
bit 0x40 disappears. Water remains a separate report category (0x43F510/0x43F940,
slot 4, bit 0x40), not a solid floor for other mechanics. OpenRayman's query includes
the swept body's vertical interval so an upward step cannot skip the water plane.

Script pivot shifts must also pass through collision. 0x4329B0 stores the new
rotation and a translation at dynamics +0x6C, setting base flag `0x20000000`;
0x43E900 adds that translation after the script speeds, before speed limiting
and collision. Applying the translation directly as the mechanics' starting
position lets a swimmer tilt his body upward through the ceiling. OpenRayman
keeps the script-visible transform, removes the pending pivot translation when
starting mechanics, and includes it in the colliding move. Procedures 172 and
167 use this path; it preserves the turn's pivot without treating it as a teleport.

Learn_30's swim behaviour calls procedure 346 in **mode 1**, computes var48
from movement fields 15/16, then explicitly turns with procedure **167**
(0x46AB20 case 0xA7). Like 166, it rotates about a local axis; its third
argument is a local pivot whose world position is preserved. The missing handler
was why the swim script could not steer. Mode 2's disabled automatic turning
in 0x46E450 is intentional and belongs to other movement, including behaviour 27.

Regression: real Learn_30 data drops Rayman into the recorded river region,
uses Z/Up then A to exercise submerged ascent, checks that he remains near
z=-9.54 with surface z=-8.339, and that Right changes his heading. The drop
also checks there is no water report or swim entry while his feet are above
the water plane. Exact visible entry timing against original Rayman 2 remains
unverified; physical/report zones and rendered body position need a real-game comparison.

## Learn_31 climbing script survey

Rayman's Learn_31 node 75 has a separate macro 52 (0d/00 +0x16504) for a
contact whose slot 5 material has collide flag 0x20: condition 64 (0x48B000)
checks the contact, and function 201 (0x479910) probes for the same flag from
1.85 units above Rayman along minus 0.95 times contact normal 5. The script
then selects behaviour 30 or 31 and reflex 5; behaviour 31 calls procedure
190 with a speed scaled by -2.4. This describes the script, but its relation
to the tree ladder at camera (-210.7, 371.8, 30.9) is not yet verified: the
level's eight static 0x20 triangles are far from that camera. Nearby scenery
contains steep 0x40 triangles, which may use the separately documented behaviour
27 instead. Sources: `ortool brain` for Learn_31 node 75, `ortool collide`
and `ORTOOL_NEAR`, and handler addresses checked using the Rayman2.exe handler
mapping.

The camera at (-210.7, 371.8, 30.9), yaw 22.3 and pitch -7, first meets
Learn_31 scenery node 84 at distance approximately 8.39. Its game material
(0x07a81fc8 after relocation) points to a collide material with flag 0x40.
Rayman's macro 29 (0d/00 +0x14470) and macro 45 (0d/00 +0x15E00) test that
flag in wall contact slot 2 with condition 62 (0x48B000), then cast five units
opposite contact normal 2 using function 201 (0x479910), mode 2 and mask 0x40.
Macro 21 selects behaviour 27 and reflex 8. Our full-dynamics approximation had
not copied the wall's game material into slot 2, so that test could not pass.
The wall resolver reports the selected triangle's material, point,
normal and owning actor; its contact selection is still an approximation to the
executable's zone sweeps. The hold probe uses the actor's tilted local Z for
its centre, consistent with keeping the 0x4394A0 pivot in place. With a
partway-up placement, Up enters behaviour 27 and increases height in our
real-data replay; several floor-level approaches still stop at an unflagged
surface and need investigation. Sources: the Learn_31 scene, collision and
Rayman scripts via `ortool`, contact replay and own analysis of the executable
at 0x48B000, 0x479910 and 0x4394A0. This is not a live-game verification.

## Fairy Glade overhead vines (card #134)

Learn_30 scenery node 114 forms the vine canopy over the mushroom. Its `0x20` triangles face
down, so the grab goes through macro 52, condition 64 and function 201. Behaviours 30 and 31
handle hanging and traversal, and macro 59 releases the grip on A or loss of that material.

The full-dynamics approximation already stopped upward movement at ceilings. It now publishes
the ceiling's normal, hit point and materials in contact slot 5 and sets report bit `0x10`. Once
the next state selects resolver bit `0x10` with gravity disabled, the approximation follows the
height of `0x20` surfaces under the moving Rayman from tick to tick. The height probe follows the
existing head clearance and allows up to half a unit of height change per tick. It clears the
contact on departure from the canopy. This reuses the existing point-cast collision model.

Own analysis of GOG collision data and Rayman's scripts with `ortool collide` and `ortool brain`,
and a headless `ortool run` replay starting above mushroom node 4. The real-data test launches
onto the vines, holds Up to cross the river, and presses A to land on the opposite bank.

Behaviour 31 requests a forward speed of `2.4 × clamp(input magnitude × 0.02, 0.5, 1.2)`
and scales the animation by the same factor. The full-input headless replay covers about 2.40
horizontal units in 50 ticks on an unobstructed part of the canopy, matching the 2.88 units/s cap.

## Swimming pivot inertia and leaving the river floor (card 118, follow-up)

The queued translation must collide, but it must **not become lasting inertia**.
In `0x431AD0`, end flag `2` calls `0x437AF0` after speed is computed and before
collision. That helper records `+0x1B4..+0x1BC` as the contribution from
`0x437A80` **plus the queued translation at +0x6C..+0x74**. The next tick's
`0x43DDA0` subtracts this vector from `speed * dt` unless end flag `0x10` is
set. OpenRayman already subtracted it, but recorded only platform carry. After
0f552b5 made pivot shifts into colliding moves, leveling the body after a dive
therefore repeatedly fed those shifts into swim velocity. Record the pivot
contribution alongside carry; keep the reported speed and colliding move intact.

The executable also snapshots the previous rotation (`+0x78` matrix) for local
script speeds and inertia before `0x43E870` installs the queued rotation. Our
script-visible transforms change immediately, so the first pivot call retains
that prior rotation; subsequent pivot calls accumulate translation without
replacing the snapshot. Mechanics uses it for movement calculations.

A separate approximation prevented recovery after touching the river floor:
walking floor-follow accepted a floor below a gradual upward target unless the
speed increased by over 4 units/s (jump detection). Swim mechanics (end flag
`0x100000`) now leaves support for any upward target. Solid floor collision and
the existing water ceiling rejection remain active. This is a correction to our
walking approximation, not a newly inferred native jump threshold.

Regression coverage pins a two-turn pivot displacement `(0.6, 0, 0.2)`, its
reported first-tick velocity `(36, 0, 12)` at 60 Hz, its exclusion from inertia
on subsequent ticks, and a floor ascent of `0.0256 / 60` units from a proposed
1 unit/s with inertia 0.6. The Learn_30 integration uses Up during ascent as
well as A: A tilts the swimmer upward; forward input supplies propulsion. The
previous test's A-only quick return benefited from the erroneous pivot momentum.

**Where this came from (swimming pivot inertia):**

Own read-only analysis of local GOG Rayman2.exe Ghidra exports `0x431AD0`,
`0x4329B0`, `0x437AF0`, `0x437A80`, `0x43DDA0`, `0x43E870`, `0x43E900`,
`0x436A30`, `0x437E60`, `0x43EEC0`, `0x469CB0`, and `0x46AB20`.
The user's `rec_20261116_201824/rayman.txt` is OpenRayman evidence: it starts
already swimming, first descends at clock 10783 (tick 647, speed Z=-0.015), peaks at
speed Z=-14.219 at 11916 (tick 715), and contacts floor Z=-15.256 at
11933 (tick 716); A first appears at 13383 (tick 803). Behaviour 5 persists and active movement
state is 0x1A5234. Its script calls 172 (tilt), 167 (yaw), then 188 (proposed
local speed). Headless reproduction with a long dive followed by A+Up now
leaves the bottom and settles below the water surface. These are engine tests,
not live original-game visual verification. No decompiled code copied.

Wall alignment scale: `0x4394A0` builds the new orientation, then `0x436E40` passes the
separate dynamics scale at `+0x48` to `0x445F90` to rebuild the combined matrix. The
orientation's cross-product axes can be shorter than one for a tilted wall; their length
is not the stored scale. OpenRayman recovers scale from the ratio of combined-axis length
to orientation-axis length before rebuilding, so repeated wall alignment does not multiply
in the tilt repeatedly.

Where this came from: independent reading of Rayman2.exe at `0x4394A0`, `0x436E40` and
`0x445F90`, compared with the Learn_31 recording, 2026-11-16.

The Learn_31 overhang recording `rec_20261119_203945` exposed two further failures.
After a grab, the upright collision cylinder pushed the body centre 1.414 units from
the sloping face, beyond the grip search's 1.35 units. The wall hold now keeps its
body sphere a radius from the contact plane. The wall-hold clearance query checks other faces.
Rayman also lost X and Z scale when a script rebuilt his axes upright after letting
go. The transform setter now recovers the scale in the saved rotation basis before
normalizing the new axes.

Where this came from: the OpenRayman recording and a replay from the same face,
compared with independent analysis of Rayman2.exe at `0x43A260`, `0x4394A0` and
`0x436E40`.

The follow-up recording `rec_20261119_205528` showed the same handling was needed
at a bend. The sphere was holding a face with normal (0.486, 0.817, −0.310)
while the upright cylinder collided with an adjacent climbable face with normal
(0.523, 0.818, −0.239). The cylinder pushed the body centre another half unit
sideways just before the first repeated drops. While a grip is active, the sphere
now resolves overlap with the neighboring climbable faces too. The wall-hold
resolver retains its height-band clearance for other walls and actor geometry.
In the decreasing-X replay, that clearance finds the unflagged sloping triangle
with material `0x07A91984` above the body sphere and guides Rayman upward around
the bend.

Where this came from: the follow-up recording and a replay across both sides
of the bend. The grip sphere and separate clearance query are OpenRayman's
approximation of the original wall-hold collision sweep at `0x43A260`. The
approach report uses the same 0.9-unit centre and 0.45-unit minimum extra reach
as the grip search. The Learn_31 replay confirmed the approach report is needed
before Rayman's scripts select wall-hold mechanics.

## Card 118: paired water faces and jump re-entry

The failure in `rec_20261116_211454` occurs after the third jump out: clock
16883 enters behaviour 35 (surface jump), 17000 (simulation tick 1020) crosses
above the waterline at Z=-8.183 and clears contact; 17033 is airborne behaviour 26,
17783 falls to (-68.957,223.870,-8.445) and reports slot 4 at water Z=-8.339
with normal (0,0,-1). At 17800 the script starts behaviour 5 at Z=-6.691,
speed Z=+29.020. The reported height is correct; the selected face is wrong.
Macro 36 (Learn_30 Rayman, 0d/00 +0x14D2C) uses that normal for both the depth
cast and the swim-entry placement `var62`. An underside reverses both, moving
him into the air. Once above the plane he cannot find the swim ceiling.

The executable's 0x43EEC0 filters water contacts using normal dot movement
before submitting one to 0x43F510; 0x43F940 publishes the chosen contact in
slot 4. Our vertical body-interval approximation previously accepted either
face of the coincident paired water triangles and selected only by height.
`water_at` now requires the upward face for immersion from above, consistent
with the interval it represents. Explicit function-201 water casts still see
both sides; water still does not block floors, walls or ceilings. This is a
correction to the existing vertical approximation, not a complete swept water
sensor implementation.

Where this came from: own read-only analysis of Rayman2.exe decompiles at
0x43EEC0, 0x43F510, 0x43F940, 0x499A80 and 0x499440; installed Learn_30
scripts via `ortool brain`; the user's engine recording above. Regression
checks pin the failed point's surface Z and upward normal, paired-triangle
order, submerged ascent in both river regions, and the complete jump/re-entry.
Exact original-game sensor timing remains a visual comparison.


Script carrier latch: 0x43DA30 calls 0x43D950 then sets dynamics +0x08 bit
0x40000000. On the first attach, 0x43D950 records the carrier super object at
+0x284; 0x43DA60 clears the latch and 0x43DA00 clears that pointer. The
relationship is distinct from a contact-selected support. OpenRayman keeps a
separate explicit attachment map and uses the carrier placement delta for
carried motion. Own read of the local executable decompilation, 2026-11-18.

## Edge contact normals and Bast_20 respawned chute barrel (card #208)

In `Bast_20`, chute node 12 (`04/01 +0x5804` at `(146.56, -37.64, 6.00)`) respawns barrel node 13
at `(148.06, -37.64, 6.00)`, 1.5 units behind the vertical wall of scenery node 136 (`x = 146.7`,
normal `(-1, 0, 0)`). After a 120 ms pause, node 13's behaviour 6 enters state 4 (`04/01 +0x225C`,
mechanics `05/02 +0x77400`, basic dynamics `end_flags = 0x4083`, gravity 25) with imposed local Y
speed `-6` (world `-X`) and switches to behaviour 4, which stops the barrel on any ground contact
(`condition_27`, bit `0x1`).

Previously, `world_collision::sweep_sphere` stored the radial vector `normalize(centre - point)` as
the contact normal on edge and vertex hits and tested `vdot(d, radial) < 0`. Once the barrel's
sphere centre (radius `0.6`) crossed in front of `x = 146.7` while still leaving the wall and
falling, it grazed the internal diagonal edge `(146.7, -54.4, 10.5) -- (146.7, -33.4, 3.0)` shared
by node 136's coplanar wall triangles. The radial vector `(-0.26, +0.32, +0.91)` exceeded the
barrel's slope cosine (`0.7071`), so `sweep_basic_actor` reported a ground contact (`word = 0x1`)
and behaviour 4 froze the barrel at `(146.54, -37.64, 5.14)`, ~2.1 units above the `z = 3.02` floor.

Own read-only analysis of the local GOG `Rayman2.exe` (`0x49AA20`, `0x437520`, `0x43F510`,
`0x43FF20`, checked with capstone on `0x49AE03..0x49AED3`, 2026-12-01) shows that all three
branches of `0x49AA20` (double overlap `0x49AC50..0x49AD27`, swept edge `0x49AE03..0x49AED3`, and
end overlap `0x49AEE2..0x49B060`) pass the **triangle's world-space face normal (`param_2`)** as
the contact normal to `0x48FCA0` (Ghidra's decompilation of the swept branch omits the matrix
multiply at `0x49AE03..0x49AE55` and displays an unused local `(hit_centre - hit_point) / radius`).
`0x43F510` classifies contacts strictly by that face normal (preferring face contacts over type
7/8 edge contacts at the same fraction), while `0x43FF20` separately computes
`normalize((end_centre + correction) - contact_point)` for its 10-degree edge-slip test (`0x49C828`).

`world_collision::sweep_sphere` now rejects triangles when moving parallel to or away from the
front face (`vdot(d, t.normal) >= -1e-7f`), stores `t.normal` in `sweep_hit::normal`, stores the
normalized radial vector separately in `sweep_hit::outward` for the `0x43FF20` edge-slip check,
and prefers a face hit over an edge hit at the same fraction. The respawned barrel now clears the
wall and settles on the chute floor at `(145.50, -37.64, 3.62)`, matching the initial barrel's
resting height (`3.62`). No executable code or game assets were copied.

## Mechanic streams (card 222, 2026-12-05)

An outside push a script lays on an actor: dynamics flag 0x800 (+8, procedure 260), priority +0x160
(procedure 275), factor +0x164 (277, 1.0 by default, 0x435AC0) and a world speed +0x184 (276 sets, 278
adds). In each sub-step of 0x431AD0, priority 0.0 adds speed × factor × dt × +0x174 to the target
position (+0xD4) before inertia; priority 1.0 adds speed × factor × dt after the pivot step (0x43E870 /
0x43E900), before the speed limit (0x43E810 -> 0x437A80; constants 0x49C6F4 = 0, 0x49C6EC = 1). The
speed the scripts read back (0x436A30: (+0xD4 - +0x7C) / dt) includes it. At the end of the tick a
medium or complex block (end flag 2) clears +0x184..+0x18C, and +0x190..+0x198 too, so a stream lasts
only while a script renews it every tick; the flag stays on. A state's mechanics rewrite the flag
(0x435B80 copies mechanics bit 0x2000 to 0x800).

The pirate laser doors (Bast_20 node 8, Bast_22 node 41) use one: while Rayman's var78 says he is being
hit and he is within 2 of the door's plane, they renew priority 1, factor 1, speed = the door's -Y axis ×
-20 × his side. The real game (r2live `H:2export\live\laser_door.txt`): hit 0.86 from the door, then
4 ticks at 20 units/s, stopped at 2.2 with flag 0x800 still set, then the hit state's 1 unit/s slide
back towards the door (0.03). Ours: stopped at 2.08. Our mechanics keep +0x190 between ticks for now.

Where this came from: own reading of 0x431AD0, 0x43E810, 0x437A80, 0x46C710 and 0x46CA40 in the exe,
confirmed by the r2live log above.

## Actors that tick while still (card 215, 2026-12-05)

0x431AD0 skips an idle actor's tick (0x437BB0: no speed, no gravity, script or animation motion,
no inertia or stream in a medium block, no support), except after an outside placement (end 0x80),
with end 0x1000, or when 0x417A80 says so: bit 0x10 of the byte at +0x42 of the actor's collision set
(actor +0x14). Rayman has it, so his tick always runs and writes the report the camera's tracked
points come from (+0x114 speed, +0x14C position). Bast_20's stairs cutscene moves him with script
procedures that zero his speed; when we skipped his tick there, the camera's tracked point froze
where the run began and the camera ended up looking 75 degrees down at the floor. The real game
(r2record `H:2export\liveast20_run`) keeps aiming at him, 29..37 degrees down; ours now
matches it to a degree.

Where this came from: own reading of 0x431AD0 (the test before its sub-step loop), 0x437BB0 and
0x417A80; confirmed against the r2record camera log.

## Overhanging-wall slide and flag 0x100 (card 223, 2026-12-05)

In the collision response `0x437E60` (`0x438980..0x438C50`, used by the flag `0x2` resolver
`0x431960 -> 0x439660` when flag `0x20` is clear, including Rayman's hit state `0x786`), a move
directed into a wall (`d · n < 0`) is slid in 3D onto the contact plane:
`s = slide * (d - (d · n) * n) + bounce * (d - 2 * (d · n) * n)` (for climbable vines `slide = 1`,
`bounce = 0`). When base flag `0x100` is set, the wall is steep (`|n.z| <= base + 0x18`), and
`s.z != 0`, `0x438A03..0x438C50` preserves the requested vertical displacement `d.z`:

- Let `ratio = d.z / s.z`. If `ratio <= -1.0` (`0x49C778`), nothing changes.
- If `-1.0 < ratio <= 1.0` (`0x49C780`), `s` is scaled by `ratio`.
- If `ratio > 1.0` (e.g. rising into an overhanging face with `n.z < 0`, where the 3D slide loses
  part of `d.z`), the exe builds the unnormalized tangent basis `t_h = (0, 0, 1) × n = (-n.y, n.x, 0)`
  and `t_u = n × t_h = (-n.x*n.z, -n.y*n.z, n.x² + n.y²)` (`0x438AB6..0x438B3B`) and replaces `s`
  with `(t_h · s) * t_h + (d.z / t_u.z) * t_u + (n · s) * n`. This keeps `s` tangent to the wall
  while restoring full `d.z`, turning upward velocity into extra outward horizontal speed along an
  overhang.

In `Learn_31`, the vine wall overhangs with `n ≈ (0.497, 0.833, -0.244)`. When a piranha bites
Rayman while climbing, `var87 = (1.784, 2.989, 0)` and `vz = 3.589` produce `n · v = -0.442 < 0`
into the overhang on tick 1 (`speed = (0.461, 0.775, 3.589)` in `r2live`), and after `macro 40`
reflects `var87` to `(-1.525, -2.555, 1.595)` on tick 2, inertia plus `vz = 3.089` still gives
`n · v = -0.367 < 0`, so `0x437E60` again slides outward (`speed = (0.393, 0.668, 3.089)`). On tick
3, `macro 40` zeroes `var87`, gravity slows `vz` to `2.589`, and `n · v` flips positive (`+0.022`),
so the swept body sphere (`0x499440`, filtered by `0x437520`) separates cleanly and reports no wall
contact at the 80 ms re-grab check (`macro 29`, `condition_62(0x40)`).

Separately, the real game's `t 102536` tick-2 displacement jump (`(+0.187, +0.283, +0.047)` in
`wall_hit_still.txt`; `(+0.112, +0.181, -0.055)` in `wall_hit.txt`) comes from `procedure_171`
(`0x46AB20 -> 0x4329B0`) deferring the upright axes to the end matrix (`0x43E870`) on tick 1:
`0x499440` sees start-outside / end-inside on tick 1 (no push-out), then both-inside on tick 2 and
pushes out along the 3D contact normal (off the upper vine face `n ≈ (0.546, 0.827, 0.134)` at
`z ≈ 27.4`, or off the lower overhanging face at `z ≈ 25.2`).

OpenRayman previously projected wall velocity only in 2D XY (ignoring `n.z` and flag `0x100`), and
its extra-radius contact probes (`+0.05` `wall_touch` and `+0.45` airborne `grip_reach`) reported
slot-2 wall contacts and applied wall-slide even when the body sphere did not penetrate and Rayman
was moving horizontally away from the wall. `move_actor` now applies `0x437E60`'s 3D slide with
flag `0x100` on real wall contacts, ignores non-penetrating wall probes when moving away from the
face, and does not slide velocity off an airborne approach grip.

Where this came from: own reading of the local Ghidra decompilation and capstone disassembly of
`Rayman2.exe` (`0x437E60`, `0x438980..0x438C50`, `0x437520`, `0x499440`, `0x469600`, `0x480BD0`,
`0x480E00`), checked against `H:\r2export\live\wall_hit_still.txt` and `wall_hit.txt`.

## Complex-block swept-sphere dispatch and `0x437E60` slide step (card #242, 2026-12-14)

In `0x431AD0` (`00431ad0.c:468–485`), the dispatch into `0x431960 -> 0x439660 -> 0x437E60` does
not exclude complex-dynamics blocks (`end_flags & 4`): every actor with `(flags & 2)` and none of
`0x10`, `0x20`, `0x40`, `end_flags & 0x100` (outside ledge climb `0x400000`) uses the swept-sphere
resolver. OpenRayman's earlier rollout checked `(end_flags & 0x106) == 2`, which routed complex
actors without `flags & 0x20`—notably the water-ski rider in `Ski_10` (node 24) and `Ski_60` (node
23), whose `end_flags` is `0x1006007` and whose ramp/airborne states use `flags = 0x686`—through
the legacy vertical-raycast floor/wall path instead.

On a `45°` ramp that fallback failed in three ways:
1. Vertical floor raycasts placed the rider's origin on the ramp plane (`0.60–0.93` units lower than
   its Zone 0 collision sphere, radius `1.2`, local centre `(-0.05, -0.4, 1.1)`), blocking
   `condition_54` line-of-sight to Ssssam and triggering Ssssam's `macro 0` rope-snag spin
   (`procedure_165(-30 * sign)` each tick, spinning the rider up to `154°` backwards).
2. Because `flags & 0x20` was clear, `end_flags & 0x20000` was not set and the legacy floor path
   zeroed `speed.z` instead of projecting velocity up the ramp (`+4.35..+14.04` units/s in the real
   game).
3. `follow_down` kept `condition_27()` true past the ramp lip instead of launching into behaviour 1
   after 4–7 ticks, causing death on `Ski_10` Ramp 2.

`sweep_basic_actor` now runs for `(end_flags & 0x102) == 2 && !(end_flags & 0x400000)` and
implements `0x437E60`'s single-pass resolution:
- Start penetration push-out (`0x43FA40`, Z zeroed under `end_flags & 0x400000`).
- `0x4360B0` / `0x436130` tangent and bounce coefficients, full reflection term
  `tangent * (d - into * n) + bounce * (d - 2 * into * n)` (`0x437E60`), `flags & 0x100` steep-wall
  vertical speed preservation (`0x438AB6..0x438B3B`), and radial outward slide normal on edge/vertex
  contacts (`0x438500..0x438700`) while `0x43F510` still classifies slots by triangle face normal.
- Remaining travel step `contact_pos + (1 - fraction) * slide` (`0x437E60` lines 516–572) and
  `speed = slide / dt` (`0x436A30`), plus swim water ceiling clamp (`end_flags & 0x100000`,
  `0x438DB1`).
- Full 6-slot `0x43F510`/`0x43F940` publication including `base +0x174`, `+0x1C0`, `+0x1CC`,
  `end_flags & 0x20000`, and actor slot 3 (`0x10000`) for any surface of another actor's physical
  parts, moving or not (2026-12-21, card 242; earlier gated on the touched actor having dynamics,
  a misreading): the gatherer `0x494610` sweeps actors through `0x494420` and scenery through
  `0x4948A0`, which give `0x4990F0` source 1 and 0; `0x494290` makes that record type 2 or 1 (|4
  for its bit 1), and `0x43F510` takes type 2 (or type & 9 == 9) as an actor contact. `0x43F470`
  then mirrors the contact into the touched actor's own report (word 0x80) only when its dynamics
  +0xC has 0x4000; we don't do that mirror yet. Own reading of the decompilation, lead from an
  office-Qwen helper (H:\r2export\pi\ski60_ramps\NOTES.md).

Where this came from: own read-only reading of the local Ghidra decompilation of `Rayman2.exe`
(`0x431AD0`, `0x431960`, `0x439660`, `0x437E60`, `0x4360B0`, `0x436130`, `0x43FA40`, `0x43F510`,
`0x43F470`, `0x43F940`), checked against `H:\r2export\live\ski10_ride_full\rayman_frames.txt` and
`H:\r2export\live\ski10_ride\rayman_frames.txt`. No executable code was copied.
