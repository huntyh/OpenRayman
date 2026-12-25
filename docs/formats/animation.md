# Actors and animations (Rayman 2 PC)

Actors ("persos" in the engine: Rayman, enemies, Lums, platforms, props) are super objects of type
2 in the dynamic world (see [gpt.md](gpt.md)). What they look like comes from an object list, and
where each part goes from an animation.

## From an actor to its parts

```
actor super object → actor (perso)
  +0x00 → 3D data
           +0x00 initial state
           +0x04 current state → +0x04 animation reference
           +0x0C object list
           +0x10 initial object list
           +0x14 family
```

**Family**: what all actors of one kind share. +0x10 first state, +0x14 last state, +0x18 u32
number of states; +0x1C onwards, the object lists its actors use. **State**: +0x00 next state,
+0x04 animation reference. Several states can share an animation reference.

The saved state is only where an actor starts: the game's scripts usually pick another one as the
level begins. The breakable cages in The Woods of Light are an example: their family (14 states,
animations 427–437) has hanging poses that show the cage under three chain links (427, 436, 437),
but every cage is saved in the standing pose (433, one channel, the cage alone), so until scripts
run they're drawn without their chains. `ortool anim` prints what an animation shows.

**Object list**: +0x04 entries, +0x0C u16 number of entries. Each entry is 0x14 bytes: +0x00
optional scale (3 floats), +0x04 physical object (the same structure static geometry uses, see
[geometry.md](geometry.md)), then three small values.

Procedure 94 selects an object list by writing 3D data +0x10 (exe 0x468730, case
0x5E). Placed actors must follow this selection as generated actors already do.
In Jail_20, node 9's startup rule (`0d/01 +0xEF60`) selects `04/01 +0x3EE0`, replacing
the saved Fix list `04/00 +0x1578C`. Its first physical object (`05/02 +0x4D1B8`)
shows mesh `05/01 +0x62D5D4`: crossed beam strips using `faisc2_txy_adnzw.tga`
and `faisc_centre_txy_ad.tga`, both additive (texture flag 0x20). The saved list uses
the red turret-beam textures; the selected list uses blue beams. These are animated
actor meshes, not particle effects, and no blue vertex tint or texture animation is
needed. The cell is in Jail_20; Jail_10 is the preceding exterior intro scene.
OpenRayman preloads the placed actors' saved lists and script type-31 references,
then updates their mesh/scale selection when +0x10 changes.
Where this came from: own analysis of the exe, the node 9 script, pointer walks with
`ortool peek` / `mesh`, and before/after screenshots (outside the repository), Codex,
2026-11-07. No executable code copied.

**Animation reference** (0x20 bytes): u16 frames, u8 speed, u8 channels, events pointer, 3 floats,
morph data pointer, +0x18 u16 **animation index**, u8 number of events, u8 transition, u32 unknown.
The frame and channel counts repeat the animation's own, which makes a good consistency check; the
speed byte probably repeats the animation's own speed too (not checked), but the game plays at the
state's rate (see "Playing an animation").

Actors without an animation reference (or without an object list) are usually invisible helpers:
triggers, waypoints.

## The animation bank

All animations of Fix and a level live in 12 shared arrays. Fix's elements come first and the
level's are appended; every index anywhere is into the combined arrays.

Each array is described by 16 bytes: u32 (usually count − 1), u32 count, u32 capacity, u32 how
many are Fix's. In **Fix.gpt** the 12 descriptions are at 0xCC0, followed by 12 pointers to the
arrays in Fix's memory (block `05/01`). In a **level GPT** they are at 0xF6C (all 70 levels), and
each array's new elements follow inline, every array starting 4-byte aligned, in this order:

| # | Array | Element size |
| --- | --- | --- |
| 0 | animations | 0x38 |
| 1 | vectors: 3 floats | 12 |
| 2 | quaternions: 4 × i16 / 32767 (x, y, z, w) | 8 |
| 3 | hierarchy links: i16 child channel id, i16 parent channel id | 4 |
| 4 | object choices ("NTTO"): u16 flags (0x2 = hidden), u16 object list index, u8 opacity (255 = the actor's; used when the actor's draw flags have 0x8, 0x41A400 -> 0x40E0D0 into the part's +0x38), 1 byte | 6 |
| 5 | frames: u16 rotation, u16 vector, u16 hierarchy link count, u16 first hierarchy link, u16 object choice | 10 |
| 6 | channels: u16, i16 id, u16 vector, u16 first object choice, u32 first frame key, u32 first keyframe | 16 |
| 7 | object choice indices (u16) | 2 |
| 8 | frame keys: per channel and frame, a keyframe index (u32) | 4 |
| 9 | keyframes: 3 floats pivot position, float position multiplier, u16 frame, flags (0x80 = last), rotation, scale axes (a second rotation), scale vector, position vector, 4 × u16 | 36 |
| 10 | events (contain pointers, so they're not part of the pointer-free stretch) | 12 |
| 11 | morphs: u8 target object choice, u8 amount (percent), u16 channel, u16 frame, u16 unknown | 8 |

This accounts for the whole level GPT after its header: the "1.8 MB without pointers" in Learn_10
is arrays 0–9, the run of pointers after it is the events, and the last stretch is the morph data.

**Animation** (0x38 bytes): u16 speed, then u16 counts of vectors, quaternions, hierarchy links,
object choices, object choices per channel, channels, frames, keyframes, an unknown, events; 8 more
u16 (unknowns, a second speed, second start indices, morph count); then u16 start indices of its
vectors, quaternions, hierarchy links, object choices, frames, channels, events and morph data.

**Morphs.** On a frame and channel that has a morph record (the animation's morph count at +0x24,
its records from its morph start), the shown object is not the plain object choice: with an
amount of 100 or more the record's target is shown instead; below 100 the game builds a blended
object between the frame's own choice and the target (0x443990, only if their geometries match).
The target byte indexes the actor's object list directly, rather than the animation's choice table.
OpenRayman reads the records and applies the match for the whole frame; below 100 it blends
positions and normals of compatible triangle meshes, retaining the source material and topology.
Unsupported or incompatible meshes fall back to the source. The Globox child's flag (Menu, node 29,
animation 316, channel 12) morphs object 11 towards 16 at 42 on frames 48 and 49. This is not the
Teensy's hat: the real Teensies are nodes 27/28, with the hat on channel 3 in animation 304.
Identification: own analysis via the Codex helper, re-checked with `ortool pose`, `mesh` and `anim`.

## Posing a frame

For animation `a` at frame `f`, with `F = frames[a.start_frames + f]`, for each channel `c` of `a`:

- keyframe `k = keyframes[frame_keys[c.first_frame_key + f]]`
- local transform: translate by `vectors[k.position] × k.position_multiplier`, rotate by
  `quaternions[k.rotation]`, scale by `vectors[k.scale]` along the axes of `quaternions[k.scale_axes]`
  (see "Rotation and scale" below)
- shown object: `objects[choices[c.first_object_choice + F.object_choice]]`; hidden if its flag says
  so, else that entry of the actor's object list
- parent: the frame's hierarchy links (`F.hierarchy_start`, `F.hierarchy_count`) link channels by id

A part's world transform is the actor's own world transform × its parents' channel transforms ×
its own.

## Playing an animation

The animation's own speed (u16 at +0x00) is in frames per second: 30 for most, 25 or 60 for some, a
handful between 15 and 55. The frame stepper does not play by it: what the game shows runs at the
rate of the **state** it is in (see below). Between keyframes the pose is blended: each frame names
the keyframe at or before it, and unless that is the channel's last keyframe (flag 0x80), the next
keyframe in the array is the next one in time. A survey of every channel and frame of all 70 levels
confirmed both (the named keyframe is never after the frame, the next one always after it).
Pivot positions and scales are blended linearly, rotations along the shorter way between the two
quaternions. Every channel's first keyframe is at frame 0. After the last keyframe,
a channel holds still until the animation loops. Which objects are shown and how channels link come
from the whole frame, without blending.

Between position keys, the game interpolates the keyframes' first three floats as the position of
the channel's pivot, then subtracts the channel vector transformed by the part's rotation and scale
to find the part origin. Flag 0x8 holds the previous position instead. At a keyframe itself it uses
the stored position vector and multiplier. Easing is enabled by the current keyframe's +0x22 value;
the next keyframe's +0x22 supplies the easing amount.

### Rotation and scale

A part's 3×3 matrix is `R × (A^T × S × A)`: `R` from the keyframe's rotation, `S` the diagonal of its
scale vector, and `A` from the keyframe's second quaternion (+0x16), which turns the axes the scale
stretches along. So it changes a part's shape (a squash along a slanted axis), not where it points.
Keyframe flags decide how much of that is used:

- 0x44 together: no scale at all, just `R`.
- 0x20: the scale has no axes of its own: `R × S`.
- otherwise `A` is used; flag 0x2 keeps the earlier key's `A` instead of blending it towards the next
  key's. With an even scale `A` changes nothing (the exe then skips it).

The pivot correction above uses the same matrix. Until card 98 we read the second quaternion and
dropped it; on Jail_20's pirates it turns the helmet a little but moves no part's origin.
Not followed yet: at a keyframe itself (no blend) the exe also drops the scale when flag 0x40 is set.

### The playback rate

How fast a state's animation runs is **the state's own rate**, state +0x29 (i8, frames per second;
the sign is the direction the events are walked in). Every time a state starts the engine copies it
into the 3D data's playback rate byte, **3D data +0xE0** (u8): 0x419980 reads state +0x29 and
0x418790 stores it, called from the state-change path of the animation update (0x40EC23, then
0x40ECB9 / 0x40ECD9 in 0x40E9E0), and from 0x40FD30 / 0x40FE70 when the engine sets a start frame or
the first state (0x40FDDC, 0x40FEED). The 3D data constructor leaves +0xE0 at 0 (0x418213), and 0
means **frozen**: the stepper returns before touching the frame or the marker bits (0x40E82A).

The frame number is `(now - 3D data +0xBC) * rate / 1000` in whole numbers (0x40E8E3), where `now`
is the game clock 0x5003EC and +0xBC is the clock's phase for this animation. The frame count it is
compared with is the animation reference's u16 at +0x00. At the frame count the pass ends: the rest
of the events are flushed and 3D data +0x8F is set ("reached the end"); if the state's repeat count
(state +0x28, 3D data +0x76) is spent, the next state is state +0x20 - the same state again for a
loop. Past the frame count the stepper keeps the milliseconds overshot in 3D data +0xC0 and wraps
the frame.

Scripts change the rate with **procedure 89** (handler 0x4675A0, helper 0x4187E0), as a percentage
of the state's rate: `new = state +0x29 * number / 100`. A result of 1 or less changes nothing; above
1 it becomes +0xE0, and the phase +0xBC is moved by `old rate / new rate` so the current frame does
not jump. The next state change takes the new state's own rate again.

In Learn_10, Rayman's idle states 0x1A2510 and 0x1A5F7C have +0x29 = 23 while their animation
reference says 30 frames per second; his shot state 04/00+0x96F4 says 30 in both. Across the 312
states of his family, 81 have a rate that differs from their reference's byte (40, 45, 60, 38, 25
and 23 against 30, and 60 against 22 for three states).

## States the scripts choose

An actor's saved state is often a still or a placeholder: the game's scripts switch it to its real
state when the level begins. `ortool states <game> <level> <node>` lists a family's states. In
Learn_10:

- The mushroom clusters' saved state plays animation 312, which shows 3 mushrooms (a stem and a cap
  each). Every other state of the family shows 5 (10 channels), as the real game does.
- One family in Fix covers every kind of Lum, and they're saved in a placeholder (animation 276, 2
  frames that swap a glow and an eye 30 times a second). Its 15 states, checked by eye: 1 and 12 a
  purple ring Lum, 2 red, 3 blue, 4 the yellow Lum with wings, 5–10 a blue bubble effect, 11 a
  star, 13 another yellow Lum, 14 green.
- The cages are saved standing, without their chains (see above).

These need the script interpreter (Phase 3). Until then the viewer can show any state: F5 / F4 put
the actor in the middle of the view into its family's next / previous state (with Shift, every
actor of that family), and `--actor-state <node>:<state>` does it from the command line.
`ortool motion <game> <level>` lists each actor's animation and how far its parts move over a loop.

### Changing state: transitions that keep the place, quiet starts

Procedures 72..75 change the state through 0x40FAA0. A state's transition list (state +0x08;
entries: next, target state +4, state to play on the way +8) has a **u8 at +0x0C**: when it is 1
(0x415210) the state on the way does not start at frame 0 but where the old animation was, in
proportion: frame = old frame × new frame count / old frame count (at most the last frame), and
the time into the animation is scaled the same way (0x40FB5A). Starting further in, the events
before that frame are passed over (0x41A930 puts the cursor at the first event at or after it).

Procedure 75's second number is not "skip the transitions" (that is 0x40FAA0's fifth argument,
which the script procedures always pass as 0): it is handed to 0x40E9E0 as its third argument, a
**quiet start**. The event countdowns are loaded as usual, then every sound event (type 0) at or
before the start frame gets a countdown of its own start gate, at least 1 (0x40EC2E), and the
events are not played on that call, so those sounds stay silent for this pass. Markers are not
touched: they still arm.

Rayman uses both when he starts to move in the middle of a throw: his standing throw (state
04/00 +0x8500, animation 171, 10 frames) lists the running throw (+0xBB68) with the state on the
way +0xC090 (animation 192, 6 frames) and +0x0C = 1, and the scripts ask for it with
`procedure_75(var111, var20)`, var20 being 1 while a throw is under way. So the running throw
picks up at frame × 6 / 10 without its voice (event 60, frame 0) a second time. Before
2026-11-13 OpenRayman read the number as "skip the transitions" and started +0xBB68 from frame 0
with its sounds: the throw and its voice played twice with one fist made (card #87).

## Events

An animation reference's +4 points to its events (12 bytes each, sorted by frame) and +0x1A holds
their count. An event: +0 a descriptor, +6 u16 the frame it fires at, +8 u16 a part (index into the
actor's part list, 3D data +0x90, 0x14-byte entries whose +0 is the part's super object); +4 and +0xA
are never read. Descriptors are shared between animations: +0 u32 id, +4 u8 type, +6 u8 start gate,
+7 u8 rearm gate.

As the frames pass, every event whose frame the animation has reached fires once per pass, in order
(a cursor at 3D data +0x77; the rest of the pass is flushed when the animation runs out). The gates
count passes: fire after skipping that many, 0xFF in the start gate means never from the frames, only
when the state changes to one without the same event. Only two types do something:

- type 0: play a sound (the id points to the sound),
- type 3 with id 6..13: arm marker bit id - 6 of 3D data +0xFD with the part's world position (3D
  data +0xF0). The markers are cleared at the start of every animation update, so they last one
  frame; script conditions 42 and 43 test them. Rayman's shot is one: his shoot animation (171,
  state 04/00 +0x8500) arms marker 0 at frame 4 from part 11, and his script creates the fist there.
  The part is the channel with that id (here a channel showing nothing, 1.49 ahead and 0.84 up);
  with the shot's own 0.8 lift that is the 1.64 above his feet the real game shows (tools/r2live.py).

Learn_10: 197 animations with events, 448 events, only types 0 (401) and 3 (47), markers 0 to 2.
The gates (0x41A930, 0x41ACB0, 0x41AE80): each event of the current state's animation has a
countdown (the exe's array at 3D data +0x78), loaded from the descriptor's +6 when the state starts
and kept across loops. When the cursor reaches the event, 0 fires it and reloads +7, 1..254 skip it
and count down, 0xFF never fires it from the frames (only on a state change, 0x41AA20, not done
here). So start gate S fires first on pass S + 1, then every R + 1 passes. Rayman's run (state
04/00 +0x504, animation 2) has footsteps at frames 4 and 16 (gates 0, 0) and his panting at frame 12
(gates 4, 5: from the 5th pass, every 6th). OpenRayman counts the gates, arms markers at the part's
world position (posing the animation at the event's frame) and queues the sounds. The 0xFF
transition path is left out. Traced with GPT-6.1 Terra, 2026-10-31.

The countdowns are also loaded anew when an actor is switched off (procedure 85, 0x4061B0), removed
(0x406220) or put to sleep by its region (0x40B410): these call 0x40F840, which sets 3D data +0xE1,
and 0x40E9E0 then reloads them through 0x41A930. It matters for looping sounds with gates 0 / 0xFF,
"once per start": the Hall of Doors bombs' propeller (animation 345, event 0x00010002 BOMVOL1.WAV)
played once and stayed silent when a bomb was switched on again (user, 2026-12-25). Ours:
`rearm_animation_events`. Own analysis of Rayman2.exe; `ortool anim <level> <index> events` lists an
animation's events and gates.

## Checks

- All 70 levels: Fix's and the level's descriptions agree, the level's data ends where the event
  pointers begin, every actor's animation reference matches its animation's frame and channel
  counts, and every index used to pose frame 0 is in range.
- Learn_10: 450 animations (289 from Fix), 176 meshes and 3,838 triangles at frame 0. Rendered and
  checked by eye: Rayman and the other characters stand upright with their parts in place.
- All 70 levels: every actor poses at every frame of its animation, and halfway between frames,
  with all indices in range. Learn_10's actors use 113 distinct meshes.
- Blending: a unit test with a hand-made two-keyframe animation (halfway positions, the shorter
  rotation, holding after the last keyframe, wrapping around).

## Shadows

An actor's 3D data holds its shadow: +0xCC a game material (null for no shadow), +0xD4 and +0xD8
two floats, its size along the actor's X and Y. In all 70 levels 152 of 5,107 actors have one, and
every one uses the same Fix material with the texture `effets_speciaux\shadow1_mxy_aaa`: a 32×32
quarter of a black blob (up to 49% opaque), its centre in a corner, mirrored into a whole one. Fix's
Rayman has 0.8 by 0.8; in Learn_10 the three Globox kids (one actor) have 3 by 1.

Whether it's drawn (0x44C570 in `Rayman2.exe`): the 3D data's u16 at +0xDC must be nonzero, bit
0x04 of the byte at +0x29 of the actor's standard game record (actor +0x04) set, the super object's
draw flag 0x20 clear, and fewer than 10 shadows drawn so far. No actor in the game has the standard
game bit set as saved: scripts switch shadows on (Rayman's), and leave others off, such as the
Globox kids' (byte 0x0A), which indeed have no shadow in the game. OpenRayman draws every actor's
shadow anyway, a deliberate improvement.

The game projects the blob onto the ground below the actor. Without collision yet, OpenRayman finds
the ground with a ray straight down onto the level's solid triangles, then projects the blob
straight down onto every solid, not too steep triangle around that height, turned with the actor,
the size being half its extent. So it follows creases and steps instead of sinking into them. Actors with nothing visible (scripts give
them a look later) get no shadow yet.

## Where this came from

- Actor reset and scripted parts (2026-11-24): the executable's 0x418340 mode 4 resets
  the 3D data and restarts its initial state. Bast_20 node 66's startup restarts its
  one-frame animation, then its scripts move channels 1 and 2 in 34 and 68 steps of
  -0.2. OpenRayman's saved channel moves and scales must therefore be discarded when
  that actor resets. This follows our own reading of 0x418340 and the level's scripts;
  no executable code was copied. The exe's 0x41A610 skips pose writes for channels
  whose table byte +0x10 is set; 0x419530 changes that byte and reset mode 4 clears
  it. Bast_20's laser node 8 sets it with procedure 97. The table-less pose keeps
  the part's local transform while this byte is set and continues reading the
  current frame's object choice and hierarchy. Node 66 has 58 actor collision
  triangles; the posed physical parts must follow the same channel adjustments as the
  visible parts. This count and movement were checked with the installed level data.

- Pivot positions and easing gate: own analysis of Rayman2.exe 0x41A610 and 0x419BD0. Rotation and
  scale axes: own analysis of 0x419BD0 with 0x418F70 (quaternion to matrix), 0x418C40, 0x418E50
  (`A^T S A`, symmetric, its last entry from the trace) and 0x418D20 (product), card 98, 2026-11-14;
  the second quaternion was first spotted by a DeepSeek helper. The original
  game's live Learn_10 trace confirms that strafing shots use the same state sequence as OpenRayman.

- Morphs: own analysis of Rayman2.exe (the morph lookup 0x40DFB0, the object choice 0x41A400 and
  0x40E0D0, the blend 0x443990), from a helper model's reading (Codex, 2026-11-04) re-checked at
  0x40DFB0's record compare (channel +2, frame +4, count at animation +0x24). The direct target
  index was checked in 0x40E0D0 and 0x443990 against the actor's object-list entries.

- Events: own analysis of Rayman2.exe (0x40E800, 0x40E9E0, 0x41A930..0x41B100), from a helper
  model's reading re-checked at the frame field, the part list and the marker clear.

- Transitions that keep the place and procedure 75's quiet start (2026-11-13): own analysis of
  Rayman2.exe (0x472290, 0x40FAA0, 0x415210, 0x40E9E0, 0x41A930), checked against Learn_10's data
  with `ortool peek` (state 04/00 +0x8500's eleven transitions: six with +0x0C = 1, among them the
  one to +0xBB68 by way of +0xC090) and with `ortool run` (Up from tick 300, Space from 290..296:
  the voice, event 60, was queued twice before and once after). Not yet compared with a live
  recording of the real game.

- Playback rate: own analysis of Rayman2.exe (the stepper 0x40E800 and the state-change path of
  0x40E9E0, 0x419980, 0x418790, procedure 89 0x4675A0 → 0x4187E0, the 3D data constructor 0x418170),
  checked against the states of Learn_10 with `ortool peek` (dump in `H:\r2export\tmp_prt_dump\04_00.txt`).

- Own analysis: the shadow fields of the 3D data, followed back from the shadow texture through
  its visual and game material; checked across all 70 levels by the tests.

- Own analysis: the speed as frames per second and the keyframe order (surveyed on all levels), the
  states the scripts choose, and that the level GPT's tail is the animation bank, the 4-byte alignment of every
  array (found by checking every level), the Fix/level split, and the field offsets in actors,
  3D data, object lists and states.
- The animation structures, element layouts and how a frame is posed follow Raymap's description
  (reference only), each checked against the data as described above. In the level files the arrays
  keep the same layout as in memory.

## Self-looping states do not imply an anticipatory pose blend (card #97, 2026-11-13)

A state's `after` pointer naming itself describes playback after the end; it does not
instruct the renderer to blend the last four frames into the opening pose. A script may
replace that state before the loop restarts. `pose_actor` now uses only the authored
keyframe loop flag 0x200; the explicit `pose(..., seam)` preview option remains opt-in.

In Jail_20, node 13 is actor 11 in the user's real run4 recording. It changes directly
from state 39 (`04/01 +0x71A4`, animation 413) to state 38 (`+0x7154`, animation 412),
then state 5 (`+0x66D0`, animation 383). States 39 and 38 have no transitions at +8.
Animation 412's ending keys lack 0x200. Its ending is settled; its opening is a stepping
landing pose. Our former automatic seam brought that opening back while the actor was
still in state 38, particularly at frames 29-30 (shortcut ticks 6253-6254), just before
state 5 began at tick 6255. This matches the user's standing/stepping screenshots. No
via state, quiet start, visibility change or actor overlap occurs on these bad frames.

Where this came from: own comparison of the installed level/keyframe data (`ortool
peek` and `anim ... keys`), per-drawn-frame state/animation/frame logs and personally
inspected 60 Hz screenshots. Checked against the user's `run4/actors.txt` (213.094 s:
+71A4; 214.328 s: +7154; 215.391 s: +66D0), and our own reading of the original
program's transition lookup 0x4199B0, state change 0x40FAA0/0x40FB5A and pose evaluation
0x41A610. The latter holds a final key unless its 0x200 bit requests interpolation;
there is no automatic four-frame seam. Removing our synthetic seam also restores the
original small discontinuity of unflagged cage loops; it changes no actor visibility.

**Our loop smoothing now (2026-11-13, after the fix above).** We still smooth loops whose ends don't
match (the swinging cages), but only *after* a real restart: when the drawn frame jumps back while the
state stays the same, the first frames of the new pass (up to 4, at most a quarter of the loop) fade
out of the pose the last pass ended on (`actor_set::entry::blend`, set in src/main.cc
`update_actors`, applied in `pose_actor`). If a script switches the state before the restart, nothing
blends from the loop's end.

**Across state changes (2026-11-13, card 100).** The same fade also runs after a state change when the
new animation's pose starts within 0.25 units of the last pose drawn (largest distance of any shared
channel, by id, in the actor's own space: `pose_gap`). The blend is done in actor space, so two
animations whose part hierarchies differ still line up. Example: the Jail_20 cell wake-up, node 7
(Globox and Rayman as one actor) going from animation 310 (state 04/01 +0x19A0, last frame 192, its
channels without parents) to 311 (+0x1A40, a hierarchy, a still pose until frame 73). The parts of
the two poses are up to about 0.1-0.14 units apart, which showed as both snapping sideways. Bigger gaps
are taken as intended cuts and snap. An actor that was hidden starts with no earlier pose.

Where this came from: our own measurement (`ORTOOL_WORLD=1 ortool anim <level> <index> <frame>`) and
an F10 recording. The exe was checked for a blend between animations and has none: its animation
start (0x40E9E0) only shifts the actor by the difference of the two references' 3-float vectors
(+8..+0x10, zero for 310 and 311) and marks the pose for recomputing (3D data +0xCA, cleared in
0x40EDF0); keyframe interpolation (0x41A610) stays within one animation. So the real game has the
same mismatch in its data; the crossfade is our own improvement (docs/IMPROVEMENTS.md).

**Lesson for later bugs:** a wrong pose for a frame or two right before a state change has
twice been our own smoothing (the old anticipatory seam). Check `blend` and the render-frame
code first (try `OPENRAYMAN_DRAW_TRACE=<file>`, one block per drawn frame) before suspecting the
scripts, transitions or the update order.

## Authored scale/translation mismatch: Learn_30 bellows (2026-12-07)

In Learn_30, the two bellows next to the chimney — **node 39** (`05/02 +0x88CD8`, actor `04/01 +0xAE3C`,
scale 1.0) and **node 83** (`05/02 +0x8FE88`, actor `04/01 +0x12E88`, uniform scale 0.55) — belong to
family `04/01 +0xB044` and play state 1 (`04/01 +0xB0D0`, **animation 361**, 64 frames at 30 fps, 0 morphs,
0 hierarchy links; state 0 plays the 1-frame compressed pose **animation 360**):

- **Channel 0** (object 2, top plate, `05/02 +0x87D14`, 8 vertices, 12 outward CCW triangles) translates
  purely along Z (`-3.2116` compressed at frames 0/63 to `+2.9723` expanded at frame 40, `scale = (1,1,1)`).
  Its bottom face is slanted from `z_local = -0.0539` (v5) down to `-0.4308` (v7); its top is at `+0.6296`.
- **Channel 2** (object 1, pleats, `05/02 +0x88510`, 20 vertices, 32 outward CCW triangles, open top and
  bottom) stays at `(2.050, -0.363, -6.971)` with identity rotation, `flags & 0x20` (axis-aligned scale),
  and strictly positive determinant (`+0.758 .. +1.585`): `(1.1016, 1.1016, 0.625)` compressed to
  `(0.9063, 0.9063, 1.9297)` expanded. Its open top rim sits at `z_local = 5.0650 .. 5.1377`.

Because channel 0 translates at `Δz / Δsz ≈ 4.74` while the pleats are `5.065 .. 5.138` units tall, the
pleats' top rim (`-3.805 .. -3.760`) drops **0.12 to 0.54 units below** the top plate's underside
(`-3.642 .. -3.265`) at compressed frames (and already `0.431` below v5 at rest frame 49, `sz = 1.0`).
Both materials (`05/02 +0x88AF0`, `05/02 +0x87FCC`) carry flags `0x4DDC07FF` (one-sided backface culling
`0x400`, positive projected area `0x80000`) with opaque textures (`0x80000000`, alpha bit `0x08` clear),
and part super objects get `draw_flags = 0xFFFFFFFF`. Looking down through the compressed gap into the
uncapped pleats hits the culled interior far wall, exposing the background through the bellow.

OpenRayman's `Visual improvements` mode applies a drawing-only Z-scale floor (`improved_channel_scales`
in `game/src/pose_improvements.cc`) on Learn_30 animations 360 and 361 so channel 2's top rim stays
tucked `+0.05` above channel 0's origin (`+0.104` above v5, well below the top surface `+0.630`) while
leaving scripts, live memory and collision untouched ([IMPROVEMENTS.md](../IMPROVEMENTS.md)).

Where this came from: own analysis of Learn_30's SNA/GPT data (`ortool pose`, `anim`, `mesh`, `peek`)
and direct disassembly of `Rayman2.exe` (`0x41A610`, `0x419BD0`, `0x418CB0`, `0x4190A0`, `0x446540`,
`0x446590`, `0x445130`, `0x4448EE`, `0x40F19E`, `0x424A00`, `0x42A410`) and both PC drivers
(`GliDX6vf.dll 0x1000237B`, `GliVd1vf.dll 0x1000311B`), confirming the original engine produces the
exact same transforms and backface culling. No executable code copied.
