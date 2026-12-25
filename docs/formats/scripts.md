# Scripts: the actors' brains (Rayman 2 PC)

Handler census findings (own analysis of `Rayman2.exe`): function 210 (0x478AA0) returns
the global position of the selected 20-byte entry in 3D data +0x90; absent entries fall back
to the target, and channel 255 yields a zero vector. Procedure 66 (0x472F90) is an empty handler;
procedure 237 (0x4675A0) writes its argument's low byte to the target's brain +0x08, and
procedure 438 (0x471FB0) writes its argument's low byte to standard game +0x33.

Almost all gameplay lives in the levels as compiled scripts: what Rayman does when you press a
button, how a Lum flies, when a cage breaks. `Rayman2.exe` runs them with a small tree-walking
interpreter. The PC game keeps no handler names in the exe or the data. The descriptions below come
from reading the PC exe. The [alias tables](#original-script-handler-names) give original
identifiers recovered from a later OpenSpace release where the behaviour matches. Everything lives in the SNA memory
image; offsets are from the start of each structure.

Where this came from: own reading of the executable, guided by helper notes:

- Procedure 239 (0x469960, case 0xEF): inserts a byte into an existing string; an invalid index skips its character argument.
- Procedure 441 (0x4720E0, case 0x1B9): snapshots the wave globals.
- Procedure 442 (0x4720E0, case 0x1BA): restores the wave snapshot.
- Procedure 221 (0x46AB20, layout 10, operation 14): rotates a part around its local X axis.
- Procedure 222 (0x46AB20, layout 10, operation 14): rotates a part around its local Y axis.
- Procedure 223 (0x46AB20, layout 10, operation 14): rotates a part around its local Z axis.
- Procedure 83 (0x467970, case 0x53): queues a new main actor for the next actor frame.
- Procedure 168 (0x46AB20, layout 7, operation 8): rotates around local X while keeping a local pivot fixed.
- Procedure 169 (0x46AB20, layout 7, operation 8): rotates around local Y while keeping a local pivot fixed.
- Procedure 170 (0x46AB20, layout 7, operation 8): rotates around local Z while keeping a local pivot fixed.
- Procedure 415 (0x471570, case 0x19F): turns toward a world point by a bounded angle.
- Procedure 416 (0x471570, case 0x1A0): turns toward a world point at a bounded rate.
- Procedure 387 (0x4709D0, case 0x183): switches an actor light and its sector-list membership.
- Procedure 138 (0x472100, case 0x8A): turns the dynamics orientation toward another actor.
- Procedure 18 (0x468180, case 0x12): fills a list with active actors inside a kind-0 region.
- Procedure 217 (0x46AB20, layout 9, operation 10): aims an animation part's negative Y axis along a direction.
- Procedure 468 (0x47E2E0): sets the camera's second target and blend word.
- Procedure 388 (0x470B20, case 0x184): writes the second argument's low byte as a dword at the first argument's address.
- Function 258 (0x47ABF0 -> 0x404E20): tests whether a save slot has a nonblank name.
- Function 92 (0x47D830, case 0x5C): deletes a save slot and clears the current slot when selected.
- Condition 22 (0x489EE0, case 0x16 -> 0x40D570): tests active actor collision shapes for overlap.
- Condition 24 (0x489EE0, case 0x18 -> 0x40D570): tests overlap with a material mask on the second actor.
- Condition 55 (0x48AE10): tests whether the target actor is activable (`standard game +0x29` bit `0x2`). The purple Lum swing (card #217) needs it: the grapple shot's behaviour 2 checks its Lum with it every tick and lets go when it fails. Rayman's behaviour 7 calls procedure 91 (0x45C1A0) each tick so he runs again after the shot that tick; the exe's animation step (0x40E800) reads the frame clock, so the rerun doesn't advance his animation twice, and ours advances each actor at most once per tick. Found by a Gemini helper job and checked against the exe.

Procedure 18 checks actors in the current and neighbouring sectors using live sector positions; its candidate order and triangle boundary handling can differ from the executable's sector lists. Conditions 22 and 24 test the sphere and box elements handled by 0x48F610. Procedure 468 blends the aim and offset points, but the camera solver does not yet reproduce its second-target direction mode. Light state and linked lists are updated; the renderer's reconstructed light collection may not reflect every change. Save slots use three numbered directories and compact by moving the last occupied slot into the deleted slot.

- Procedure 14 (0x472450, case 0xE): sets an animation part transparency flag.
- Procedure 16 (0x472450, case 0x10): sets an animation part transparency level.
- Procedure 355 (0x472F90): empty handler.
- Procedure 407 (0x471780, case 0x197): freezes the target animation.
- Procedure 59 (0x472A00, case 0x3B): sets three wave speeds.
- Procedure 60 (0x472B00, case 0x3C): stores three line-wave scale words.
- Procedure 61 (0x472B00, case 0x3D): stores three line-wave offset words.
- Procedure 424 (0x471D10, case 0x1A8): sets the default channel 0 sound factor.
- Function 275 (0x47B170, case 0x113): bitwise XOR.
- Function 277 (0x47B170, case 0x115): bitwise OR.
- Meta-action 3 (0x481120 / 0x48CDA0): waits for the current animation pass to end.

Line-wave settings and the channel 0 factor are retained but not yet applied to rendering or audio. Functions 275 and 277 do not advance the executable's weather random seed.

- Procedure 140 (0x467850, case 0x8C): removes the actor held by a typed variable, signals 3 if it is the running actor, and clears the variable after removal.
- Procedure 365 (0x46FF90, case 0x16D): captures channel 1's current sound descriptor in replay slot 0 after evaluating its argument. OpenRayman tracks script, level-start and sector requests as event IDs and exposes replay, but the executable's mode-7 replay trigger is not yet wired.

- Procedure 56 (0x472A00): sets two wave phase speeds and clears the third.
- Procedure 57 (0x472A80): sets wave amplitudes from a vector scaled by 0.1.
- Procedure 58 (0x472BA0): sets the wave mode or toggles two wave flags.
- Procedure 2 (0x467D90, case 2): restores an actor's saved health byte.
- Procedure 64 (0x469520, case 0x40): disables an input action and resets its counter.
- Procedure 65 (0x469520, case 0x41): enables an input action and resets its counter.
- Procedure 350 (0x46F830, case 0x15E): sets packed analog centres and windows.
- Procedure 436 (0x46FB30): samples analog centres and widens their windows.
- Procedure 366 (0x46FF90, case 0x16E): evaluates its argument without another effect.
- Procedure 422 (0x471D10, case 0x1A6): sets a per-target channel 0 sound factor.
- Procedure 423 (0x471D10, case 0x1A7): sets the default channel 1 sound factor.
- Function 256 (0x47ABA0, case 0x100): reads the channel 1 group volume.
- Function 68 (0x47CC30, case 0x44): reads level-request byte 2.
- Function 208 (0x479680, case 0xD0): reads the actor in contact report slot 3.
- Function 303 (0x4886A0, case 0x12F): reads camera parameter +0x5C from the selected block.

The wave values are retained in the interpreter; the renderer does not yet use them. Sound factors are stored but not yet applied to playback; analog calibration is stored but not yet applied to movement.

## From an actor to its scripts

```
actor (perso)
  +0x0C → brain
           +0x00 → mind
                    +0x00 → AI model           shared by every actor of one kind
                    +0x04 → intelligence        the normal behaviour being run
                    +0x08 → reflex intelligence the reflex being run, if the model has reflexes
                    +0x0C → variable memory
```

**AI model**

| Offset | Field |
| --- | --- |
| 0x00 | normal behaviours: a list |
| 0x04 | reflexes: a list (the same kind of behaviours, checked before the normal one) |
| 0x08 | variable declaration |
| 0x0C | macros: a list |

A **list** is the array, then a u8 count.

**Behaviour** (0x0C bytes, "comport" in the engine): +0x00 the rules (an array of scripts), +0x04
the schedule (a script, or null), +0x08 u8 number of rules. Each frame the interpreter runs every
rule (0x480E00), then the schedule (0x480ED0). The schedule can stop partway, and the
intelligence remembers where (+0x04), so it resumes there next frame: that's how an actor waits.

**Intelligence**: +0x00 the model, +0x04 where the schedule stopped, +0x08 the current behaviour,
+0x10 an evaluation stack.

**Script**: one word, the address of its nodes.

**Macro** (8 bytes): the script as saved, then the copy the game runs (they start out the same; the
interpreter copies the first over the second before each run, 0x480220). Subroutine nodes point at
the macro. One macro in the whole game is empty (Astro_10, both pointers null).

**Variables** ("designer variables", DsgVars): the declaration is +0x00 the default buffer, +0x04
an array of descriptions, +0x08 u32 buffer size, +0x0C u8 count. A description is 16 bytes: u32
offset in the buffer, u32 type, then two words not decoded yet. The variable memory is +0x00 a
pointer to the model's declaration pointer, +0x04 the initial buffer, +0x08 the current buffer (the
actor's own values). Reading variable n: description n's offset into the current buffer, read by
its type (0x4815F0).

### Shared and per-actor initial values (card 202)

The level startup at 0x403730 loads and relocates the saved blocks through 0x44D4F0,
then runs the startup checks through 0x4045F0 and initializes the world and always-list
actors through 0x4062F0. The brain callback at 0x417F40 can reach 0x466A60, which
restores entries with a nonzero reset level. Like the later reset at 0x466950, it uses
variable memory +4 when present and the model declaration's +0 otherwise. Neither
restore routine writes the +4 pointer. No load-time allocation of a per-actor initial
buffer from saved current values was found on this path.

The generated-actor path (0x40BCC0, brain copy callback 0x4180D0) passes the actor
from the matching always-list entry to 0x466ED0. There, 0x466D90 allocates the variable
record and its current buffer, leaving +4 null. The branch at 0x466FA8 allocates and
copies a private initial buffer only if the source already has one. The copy into the
new actor's current buffer then uses that private buffer or falls back to the shared
buffer at 0x467020.

In the GOG Learn_10 data, node 81 spawns always-list actor ID 0xF at
`04/01+0x29B8`. Its saved variable record at `0d/01+0x5520` has a null +4. The
record and model resolve to the same declaration. The shared buffer at
`0d/01+0x4CD8` contains the initial inputs for an integrity-check script. The
large integers in var2 are used as addresses relative to the memory window read by
script function 283 (0x47B170, read at 0x47B2A9), after the script aligns them
to four bytes. The saved current buffer has different inputs, including a smaller
var1, the count that controls the script's choice of check. The startup pass at
0x404550 also selects this actor by custom bit 25. Its 0x467210 routine can write
through the model's shared pointer, so the on-disk shared bytes alone do not establish
the byte sequence observed by the first live spawn.

**Confirmed live (2026-11-28, `H:\r2export\live\vars202.txt`, a Learn_10 revisit):** the
template's +4 is null in the real game too, and its first generated instance starts with
exactly the shared buffer: var0 0, var1 25, and the same SHA-256 of bytes 8..0x278 as the
shared buffer in the level data on disk (so 0x467210 doesn't change those bytes). The
instance appears every 16.384 s (clock 12321, 28705, 45089) and is gone again soon after.
OpenRayman now does the same: a generated actor starts from the template's initial buffer,
else the model's shared one; `reset_variables` restores from the shared buffer when +4 is null.

**The anti-tamper check.** This actor is a checksum check. With var1 entries it picks one at
random, sums the squares of the words var2[i]..var3[i] (each read with function 283), and
when the sum differs from var4[i] it bumps a counter on var5 and sets the pirate flag
(`actor 6.var63 := 1`); a second branch checks the three tables against their last
entries. Function 283 (0x47B170 case 0x11B) returns the u32 at 0x517000 + its argument:
the exe's read-only section `.extra` (file offset 0xA6C00, 0x9C000 bytes in the GOG
Rayman2.exe, the size of `.text`). Ours (`install_exe_reads`) loads that section from the
installed exe at run time and answers from it; nothing of it is stored. Without it every
check failed once the shared-buffer start was in place (the November cutscene-skip
difference was this actor, not stale values). With it the pirate flag stays clear over a
4000-tick Learn_10 run. The same routine's other cases (0x113..0x11A) are the XOR/AND/OR/
divide/multiply/add/subtract operators.

Where this came from. Own analysis of the GOG Rayman2.exe disassembly (0x466ED0, 0x466950,
0x47B170, the PE section table) and of the installed Learn_10 data and scripts with
`ortool peek` and `ortool brain`, plus the live read above.

## Saved variables

A variable declaration's +0x08 holds save flags: 0x466BD0 registers the flagged ones for the
general (0x80) or level save. In Learn_10 only Fix actor 6 has any (variable 42 is the story-bit
array). The whole picture is in [saves.md](saves.md).

## Script nodes

8 bytes each: u32 parameter, u16 cache (the interpreter stores how many nodes to skip there the
first time it skips a block), u8 indent, u8 type. A script is a tree written out in order: a node's
arguments follow it one indent deeper. The first node has indent 1; the script ends with an end node
(type 8) at indent 0.

Evaluating a node (0x480B90) jumps through a table of 41 handlers (0x4A4180) by type. Each handler
returns the next node and leaves a value and a value type (a u32 after 12 bytes of value).

| Type | Node | Parameter |
| --- | --- | --- |
| 0 | keyword | index into 20 keywords (0x4A5E80) |
| 1 | condition | index into 149 conditions (0x4A5EE0, 8-byte entries) |
| 2 | operator | index into 28 operators (0x4A6398) |
| 3 | function | index into 314 functions (0x4A5460, 8-byte entries) |
| 4 | procedure | index into 514 procedures (0x4A43E0, 8-byte entries) |
| 5 | meta-action, takes several frames | index into 12 meta-actions (0x4A6418, 20-byte entries) |
| 6, 7 | no-ops (value "nothing") | not used by the data |
| 8 | end | |
| 9 | an actor field | 0..17 |
| 10, 11 | a variable of the running actor | its index (10 is not used by the data) |
| 12 | integer | the value |
| 13 | real | the float's bits |
| 14 | input action | pointer into block 06/00 |
| 15 | constant vector | pointer to 3 floats (not used by the data) |
| 16 | vector | none: built from its 3 arguments |
| 17 | bit mask | up to 0x4000 |
| 18 | small number, not identified yet | 0..48 |
| 20 | text | pointer to a zero-terminated string (level names) |
| 22 | family | pointer |
| 23 | actor | pointer |
| 24 | family state | pointer |
| 25 | super object | pointer |
| 26 | waypoint | pointer: position and radius |
| 27 | not identified yet | mostly 0x5000..0x5100 |
| 28 | behaviour or reflex | pointer, of any model |
| 30 | sound event | an id the sound engine looks up (procedure 115 plays it; 3d) |
| 31, 36, 38 | pointers not identified yet | |
| 32 | game material | pointer; +0 points to its visual material (procedure 503 draws particles with it) |
| 35 | AI model | pointer |
| 37 | flags, not identified yet | |
| 39 | subroutine: runs a macro in place | pointer to the macro |
| 40 | ignored | |
| 19, 21, 29, 33, 34 | not used by the data | |

Over all 70 levels every node fits: table indices stay below their table's size, and every pointer
type always holds a pointer, every other type never does.

### Keywords

| # | Keyword |
| --- | --- |
| 0 | if *condition* |
| 1 | if not *condition* |
| 2–5 | if *condition*, checked only every 2, 4, 8 or 16 frames (a frame counter at 0x4A7070; on the other frames the block is skipped) |
| 6, 7 | the statements one indent deeper run unless a global switch is set (0x4A66BC, 0x4B9C34; meaning not known yet) |
| 8 | then: the statements one indent deeper |
| 9 | else |
| 10 | jump: moves by a computed number of nodes |
| 11 | me (the running actor) |
| 12 | the main actor (Rayman) |
| 13–19 | empty values: no actor, no super object, no waypoint, three others, no state |

The every-N-frames ifs spread work over frames to save time on 1999 computers. Learn_10's scripts
use them about a hundred times. OpenRayman may check them every frame where that doesn't change
gameplay (decided when the interpreter runs, milestone 3b).

### Operators

| # | Operator |
| --- | --- |
| 0–3 | + − × ÷ (integers or floats) |
| 4 | negation |
| 5–10 | += −= ×= ÷= ++ −− (from the shared assignment handler; to be confirmed one by one) |
| 11 | := |
| 12 | another actor's variable: *actor*.*variable* |
| 13–15 | a vector's x, y, z |
| 16–20 | the same as 0–4, for vectors |
| 21–23 | assign a vector's x, y, z |
| 24 | evaluate the next expression as another actor |
| 25 | treat an actor as having a given AI model (to read its variables) |
| 26 | array element |
| 27 | assign an array element |

Every operator in the game's data has exactly the number of arguments its form needs.

**Operator 24's target is one-shot, and each call decides whether it takes it.** The operator
stores the named actor in the global 0x4B9C28; 0x4825B0 (flag, self, &out) hands it to a handler
and clears it only when the flag is nonzero, otherwise the handler runs on itself and the target
stays pending for a later call. The flag is the byte at +4 of the call's 8-byte table entry
(+0 is the handler): procedures 0x4A43E0 (299 of 514 take a target), functions 0x4A5460 (155 of
314), conditions 0x4A5EE0 (85 of 149). Procedure 94, 117–119 and function 273 take none; 232–234,
function 53 and condition 54 do. Handlers that take one read it **before** evaluating their
arguments (0x469B30 and the rest), and that order matters: an argument that is itself a call with
a target (`var0: procedure_233(100, 0, function_53(...))`) would otherwise use up the one meant
for the outer call. That was the Learn_30 piranha killing itself with its own bite (card 165).
The 2026-11-22 sweep fixed the order in 16 handlers and stopped 3 (functions 198/199/201's cast,
procedures 22 and 94) from taking a target their table entry refuses. A second round, checking
every handler against the flag tables, fixed 10 more: conditions 57, 109, 146 and functions
192, 197, 205–207, 284–287, 292, 303 now take their target first (205–207 read the *target's*
collision set, not the caller's); procedure 116 takes and drops one; procedure 74 and
conditions 61–64 take none. Procedures 405/406 take the actor from the target and have one
argument (the frame) or none: the Hall of Doors calls `procedure_405(1)` on itself, and the
old two-argument reading took the frame number for an actor and never seeked. Where this came from: own
reading of the exe at those addresses; the flag tables were extracted from Rayman2.exe by
DeepSeek (Reasonix) with sanity checks against known handlers, and the per-handler verdicts by
DeepSeek and Qwen were spot-checked against the decompilation.

`ortool brain <game> <level> <node>` prints conditions, functions, procedures and meta-actions
by their PC index.

## Original script handler names

Names come from the Korean PS2 release of Rayman 3's debug info, as recovered in
[LawlessCowboy/ray3](https://github.com/LawlessCowboy/ray3/tree/9afe3cb4b7b199944caa7f4c5ade5f827df47933),
used as a read-only reference. The exact enum spelling comes from `include/r3/ENG.h`.
The `Conv*.c` files expose the dispatch entries. The implementations in `AIGame`
supply the behaviour used to align them with Rayman 2.

**Confirmed** means behaviour confirmed against `Rayman2.exe` by comparing the
relevant inputs, output or side effect. **Likely** means the order agrees between
behavioural anchors and the candidate agrees with the available evidence.
The PC index selects the handler in Rayman 2. The Rayman 3 ID records the reference
entry. Several PC slots share a dispatch address, so matches are recorded per slot.

The card #211 follow-up used OpenRayman's handler implementations and the local
Ghidra decompilation of the retail PC executable. The reviewed addresses were
checked against the procedure table at `0x4A43E0` and the function table at
`0x4A5460`. The comparison used the reconstructed Rayman 3 bodies in `AIGame`,
including `Procedur.c`, `Procedu1.cxx`, `ProcRay2.cxx`, `procMorf.c`,
`CAM_Proc.c`, `Function.c`, `Functio1.cxx`, `FuncRay2.cxx` and `CAM_Fnct.c`.
Each alias was compared at its own opcode branch, following helper calls where
needed. The local research reports
(`research_out/NAMES.md` and `NAMES.csv`) record the evidence and the previous
candidate for each correction.

### Procedure aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eProc_SetHitPoints` | Confirmed |
| 1 | 1 | `eProc_SetHitPointsInit` | Confirmed |
| 2 | 2 | `eProc_SetHitPointsToInitValue` | Confirmed |
| 3 | 3 | `eProc_SetHitPointsToMaxValue` | Confirmed |
| 4 | 4 | `eProc_AddHitPoints` | Confirmed |
| 5 | 5 | `eProc_SubHitPoints` | Confirmed |
| 6 | 6 | `eProc_SetHitPointsMax` | Confirmed |
| 7 | 7 | `eProc_SetHitPointsMaxToInitValue` | Confirmed |
| 8 | 8 | `eProc_SetHitPointsMaxToMaxValue` | Confirmed |
| 9 | 9 | `eProc_AddHitPointsMax` | Confirmed |
| 10 | 10 | `eProc_SubHitPointsMax` | Confirmed |
| 11 | 11 | `eProc_TransparentDisplay` | Confirmed |
| 12 | 12 | `eProc_SetTransparency` | Confirmed |
| 13 | 13 | `eProc_ACT_SetDrawFlag` | Confirmed |
| 14 | 16 | `eProc_ModuleTransparentDisplay` | Confirmed |
| 15 | 17 | `eProc_ModuleTransparentDisplay2` | Likely |
| 16 | 18 | `eProc_SetModuleTransparency` | Confirmed |
| 17 | 19 | `eProc_SetModuleTransparency2` | Likely |
| 18 | 20 | `eProc_ListAffectPersoZDD` | Confirmed |
| 19 | 21 | `eProc_ListAffectModuleZDD` | Confirmed |
| 20 | 22 | `eProc_ListAffectPersoZDE` | Confirmed |
| 21 | 23 | `eProc_ListAffectModuleZDE` | Confirmed |
| 22 | 24 | `eProc_ListAffectPersoTypeZDE` | Confirmed |
| 23 | 25 | `eProc_ListAffectModuleTypeZDE` | Confirmed |
| 24 | 26 | `eProc_ListAffectTypeZDEWithTypeZDE` | Confirmed |
| 25 | 27 | `eProc_AddPersoInList` | Confirmed |
| 26 | 28 | `eProc_AddPersoInListAt` | Confirmed |
| 27 | 29 | `eProc_DeletePersoAtInList` | Confirmed |
| 28 | 30 | `eProc_FindPersoAndDeleteInList` | Confirmed |
| 29 | 31 | `eProc_ListSelect` | Confirmed |
| 30 | 32 | `eProc_ListUnSelect` | Confirmed |
| 31 | 33 | `eProc_ListSort` | Confirmed |
| 32 | 34 | `eProc_ListSortByFamily` | Confirmed |
| 33 | 35 | `eProc_ListSortByModel` | Confirmed |
| 34 | 36 | `eProc_FillListWithAllPersoOfAFamily` | Confirmed |
| 35 | 37 | `eProc_FillListWithAllPersoOfAModel` | Confirmed |
| 36 | 38 | `eProc_DeleteFamilyInList` | Confirmed |
| 37 | 39 | `eProc_DeleteModelInList` | Confirmed |
| 38 | 40 | `eProc_ListUnion` | Confirmed |
| 39 | 41 | `eProc_ListInter` | Confirmed |
| 40 | 42 | `eProc_ListDiff` | Confirmed |
| 41 | 43 | `eProc_ListAdd` | Confirmed |
| 42 | 44 | `eProc_FogActivate` | Confirmed |
| 43 | 45 | `eProc_SetFogColor` | Confirmed |
| 44 | 46 | `eProc_SetFogNearFarInf` | Confirmed |
| 45 | 47 | `eProc_SetFogBlend` | Confirmed |
| 46 | 48 | `eProc_RestoreFog` | Confirmed |
| 47 | 49 | `eProc_SaveFog` | Confirmed |
| 48 | 50 | `eProc_Magnet_ActiveMagnet` | Likely |
| 49 | 51 | `eProc_Magnet_DeactiveMagnet` | Likely |
| 50 | 52 | `eProc_Magnet_SetStrength` | Likely |
| 51 | 53 | `eProc_Magnet_SetFar` | Likely |
| 52 | 54 | `eProc_Magnet_SetNear` | Likely |
| 53 | 55 | `eProc_Magnet_SetDuration` | Likely |
| 54 | 56 | `eProc_FootPath_AddFootPrint` | Likely |
| 55 | 57 | `eProc_FootPath_Clear` | Likely |
| 56 | 58 | `eProc_SinEffect_SetFreq` | Confirmed |
| 57 | 59 | `eProc_SinEffect_SetAmplitude` | Confirmed |
| 58 | 60 | `eProc_SinEffect_SetState` | Confirmed |
| 59 | 61 | `eProc_SinEffect_SetFreq3D` | Confirmed |
| 62 | 66 | `eProc_SPO_SetDrawFlag` | Confirmed |
| 63 | 67 | `eProc_SPO_SetEngineDisplayModeFlag` | Confirmed |
| 64 | 68 | `eProc_DeactivateBut` | Confirmed |
| 65 | 69 | `eProc_ActivateBut` | Confirmed |
| 67 | 72 | `eProc_ChangeComport` | Confirmed |
| 68 | 73 | `eProc_ChangeComportReflex` | Confirmed |
| 69 | 74 | `eProc_ChangeMyComport` | Confirmed |
| 70 | 75 | `eProc_ChangeMyComportReflex` | Confirmed |
| 71 | 76 | `eProc_ChangeMyComportAndMyReflex` | Confirmed |
| 72 | 77 | `eProc_ChangeAction` | Confirmed |
| 73 | 78 | `eProc_ChangeActionForce` | Confirmed |
| 74 | 79 | `eProc_ChangeActionRandom` | Confirmed |
| 75 | 80 | `eProc_ChangeActionWithEvents` | Confirmed |
| 76 | 89 | `eKeyWord_Boucle` | Confirmed |
| 77 | 90 | `eKeyWord_FinBoucle` | Confirmed |
| 78 | 91 | `eKeyWord_Break` | Confirmed |
| 79 | 92 | `eProc_PlayerIsDead` | Confirmed |
| 80 | 93 | `eProc_ResetDynamicsWithCard` | Confirmed |
| 81 | 94 | `eProc_BreakAI` | Confirmed |
| 82 | 95 | `eProc_IgnoreTraceFlagForNextPicking` | Confirmed |
| 83 | 96 | `eProc_SetMainActor` | Confirmed |
| 84 | 97 | `eProc_ActivateObject` | Confirmed |
| 85 | 98 | `eProc_DesactivateObject` | Confirmed |
| 86 | 99 | `eProc_ChangeMap` | Confirmed |
| 88 | 102 | `eProc_SetActionReturn` | Confirmed |
| 89 | 103 | `eProc_FactorAnimationFrameRate` | Confirmed |
| 90 | 104 | `eProc_SetCharacterPriority` | Confirmed |
| 91 | 105 | `eProc_ForcePersoHandling` | Confirmed |
| 92 | 107 | `eProc_PlayerIsDeadWithPlacement` | Confirmed |
| 93 | 108 | `eProc_SwapLinkTableObjects` | Confirmed |
| 94 | 110 | `eProc_ChangeCurrentObjectTable` | Confirmed |
| 95 | 111 | `eProc_BuildObjectTableFromTableAndString` | Confirmed |
| 96 | 112 | `eProc_BuildObjectTableFromFormattedString` | Confirmed |
| 101 | 116 | `eProc_QuitGame` | Confirmed |
| 102 | 117 | `eProc_ActivateChannel` | Confirmed |
| 103 | 118 | `eProc_DeactivateChannel` | Confirmed |
| 104 | 119 | `eProc_PersoLightOn` | Confirmed |
| 105 | 120 | `eProc_PersoLightOff` | Confirmed |
| 106 | 121 | `eProc_SetPersoLightColor` | Confirmed |
| 107 | 122 | `eProc_SetPersoLightNearFar` | Confirmed |
| 108 | 123 | `eProc_SetPersoLightLittleBigAlpha` | Confirmed |
| 109 | 124 | `eProc_SetPersoLightGyrophare` | Confirmed |
| 110 | 125 | `eProc_SetPersoLightPulse` | Confirmed |
| 111 | 126 | `eProc_SetPersoLightParalleleType` | Confirmed |
| 112 | 127 | `eProc_SetPersoLightSphericalType` | Confirmed |
| 113 | 128 | `eProc_SetPersoLightHotSpotType` | Confirmed |
| 114 | 129 | `eProc_SetPersoLightAmbientType` | Confirmed |
| 120 | 130 | `eProc_DefaultDisplay` | Confirmed |
| 121 | 131 | `eProc_DisplayVignette` | Confirmed |
| 122 | 132 | `eProc_DeleteVignette` | Confirmed |
| 123 | 133 | `eProc_PRT_SetGeneratorOn` | Likely |
| 124 | 134 | `eProc_PRT_SetGeneratorOff` | Likely |
| 125 | 135 | `eProc_PRT_SetGenerator` | Likely |
| 126 | 136 | `eProc_PRT_SetModeNone` | Likely |
| 127 | 137 | `eProc_PRT_SetModeContinuous` | Likely |
| 128 | 138 | `eProc_PRT_SetModeCrenel` | Likely |
| 129 | 139 | `eProc_PRT_SetModeProbability` | Likely |
| 130 | 140 | `eProc_PRT_SetNumberConstant` | Likely |
| 131 | 141 | `eProc_PRT_SetNumberProbabilist` | Likely |
| 132 | 142 | `eProc_PRT_SetInfiniteLifeTime` | Likely |
| 133 | 143 | `eProc_PRT_SetConstantLifeTime` | Likely |
| 134 | 144 | `eProc_PRT_SetPobabilistLifeTime` | Likely |
| 135 | 145 | `eProc_Turn` | Confirmed |
| 136 | 146 | `eProc_Turn2` | Confirmed |
| 137 | 147 | `eProc_DeltaTurnPerso` | Confirmed |
| 138 | 148 | `eProc_TurnPerso` | Confirmed |
| 139 | 149 | `eProc_KillPerso` | Confirmed |
| 140 | 150 | `eProc_KillPersoAndClearVariable` | Confirmed |
| 157 | 171 | `eProc_SetPersoAbsolutePosition` | Likely |
| 158 | 172 | `eProc_SetPersoAtModulePosition` | Likely |
| 160 | 174 | `eProc_RelativeMovePerso` | Likely |
| 161 | 175 | `eProc_ChangePersoAnySighting` | Likely |
| 162 | 176 | `eProc_ChangePersoSightingWithOffset` | Likely |
| 163 | 177 | `eProc_RotatePersoAroundX` | Likely |
| 164 | 178 | `eProc_RotatePersoAroundY` | Likely |
| 165 | 179 | `eProc_RotatePersoAroundZ` | Likely |
| 166 | 180 | `eProc_RotatePersoAroundVector` | Likely |
| 167 | 181 | `eProc_RotatePersoAroundVectorWithOffset` | Likely |
| 168 | 182 | `eProc_RotatePersoAroundXwithOffset` | Likely |
| 169 | 183 | `eProc_RotatePersoAroundYwithOffset` | Likely |
| 170 | 184 | `eProc_RotatePersoAroundZwithOffset` | Likely |
| 171 | 185 | `eProc_SetFullPersoOrientation` | Confirmed |
| 172 | 186 | `eProc_SetFullPersoOrientationWithOffset` | Confirmed |
| 173 | 187 | `eProc_ZoomPerso` | Likely |
| 174 | 188 | `eProc_ChangeOneCustomBit` | Confirmed |
| 175 | 189 | `eProc_ChangeManyCustomBits` | Confirmed |
| 176 | 194 | `eProc_ImposeSpeed` | Confirmed |
| 177 | 195 | `eProc_ImposeSpeedX` | Confirmed |
| 178 | 196 | `eProc_ImposeSpeedY` | Confirmed |
| 179 | 197 | `eProc_ImposeSpeedZ` | Confirmed |
| 180 | 198 | `eProc_ImposeSpeedXY` | Confirmed |
| 181 | 199 | `eProc_ImposeSpeedXYZ` | Confirmed |
| 182 | 200 | `eProc_ImposeAbsoluteSpeed` | Confirmed |
| 183 | 201 | `eProc_ImposeAbsoluteSpeedX` | Confirmed |
| 184 | 202 | `eProc_ImposeAbsoluteSpeedY` | Confirmed |
| 185 | 203 | `eProc_ImposeAbsoluteSpeedZ` | Confirmed |
| 186 | 204 | `eProc_ImposeAbsoluteSpeedXY` | Confirmed |
| 187 | 205 | `eProc_ImposeAbsoluteSpeedXYZ` | Confirmed |
| 188 | 206 | `eProc_ProposeSpeed` | Confirmed |
| 189 | 207 | `eProc_ProposeSpeedX` | Confirmed |
| 190 | 208 | `eProc_ProposeSpeedY` | Confirmed |
| 191 | 209 | `eProc_ProposeSpeedZ` | Confirmed |
| 192 | 210 | `eProc_ProposeSpeedXY` | Confirmed |
| 193 | 211 | `eProc_ProposeSpeedXYZ` | Confirmed |
| 194 | 212 | `eProc_ProposeAbsoluteSpeed` | Confirmed |
| 195 | 213 | `eProc_ProposeAbsoluteSpeedX` | Confirmed |
| 196 | 214 | `eProc_ProposeAbsoluteSpeedY` | Confirmed |
| 197 | 215 | `eProc_ProposeAbsoluteSpeedZ` | Confirmed |
| 198 | 216 | `eProc_ProposeAbsoluteSpeedXY` | Confirmed |
| 199 | 217 | `eProc_ProposeAbsoluteSpeedXYZ` | Confirmed |
| 200 | 218 | `eProc_FixePositionPerso` | Confirmed |
| 201 | 220 | `eProc_AddSpeed` | Confirmed |
| 202 | 221 | `eProc_AddSpeedX` | Confirmed |
| 203 | 222 | `eProc_AddSpeedY` | Confirmed |
| 204 | 223 | `eProc_AddSpeedZ` | Confirmed |
| 205 | 224 | `eProc_AddSpeedXY` | Confirmed |
| 206 | 225 | `eProc_AddSpeedXYZ` | Confirmed |
| 207 | 226 | `eProc_AddAbsoluteSpeed` | Confirmed |
| 208 | 227 | `eProc_AddAbsoluteSpeedX` | Confirmed |
| 209 | 228 | `eProc_AddAbsoluteSpeedY` | Confirmed |
| 210 | 229 | `eProc_AddAbsoluteSpeedZ` | Confirmed |
| 211 | 230 | `eProc_AddAbsoluteSpeedXY` | Confirmed |
| 212 | 231 | `eProc_AddAbsoluteSpeedXYZ` | Confirmed |
| 213 | 232 | `eProc_PrepareMorph` | Confirmed |
| 214 | 234 | `eProc_StopMorph` | Confirmed |
| 215 | 236 | `eProc_Morphing` | Confirmed |
| 216 | 238 | `eProc_ReleaseAllModulesControl` | Confirmed |
| 217 | 239 | `eProc_ChangeModuleSighting` | Likely |
| 218 | 240 | `eProc_SetModuleAbsolutePosition` | Likely |
| 219 | 241 | `eProc_RelativeMoveModule` | Likely |
| 220 | 242 | `eProc_ChangeModuleSightingWithOffset` | Likely |
| 221 | 243 | `eProc_RotateModuleAroundX` | Likely |
| 222 | 244 | `eProc_RotateModuleAroundY` | Likely |
| 223 | 245 | `eProc_RotateModuleAroundZ` | Likely |
| 224 | 246 | `eProc_RotateModuleAroundVector` | Likely |
| 225 | 247 | `eProc_RotateModuleAroundVectorWithOffset` | Likely |
| 226 | 248 | `eProc_RotateModuleAroundXwithOffset` | Likely |
| 227 | 249 | `eProc_RotateModuleAroundYwithOffset` | Likely |
| 228 | 250 | `eProc_RotateModuleAroundZwithOffset` | Likely |
| 229 | 251 | `eProc_SetFullModuleOrientation` | Confirmed |
| 230 | 252 | `eProc_SetFullModuleOrientationWithOffset` | Confirmed |
| 231 | 253 | `eProc_ZoomModule` | Likely |
| 232 | 254 | `eProc_SetColliderType` | Confirmed |
| 233 | 255 | `eProc_SetColliderActor` | Confirmed |
| 234 | 257 | `eProc_SetColliderReal` | Confirmed |
| 235 | 259 | `eProc_ResetLastCollisionActor` | Confirmed |
| 236 | 260 | `eProc_ClearCollisionReport` | Confirmed |
| 239 | 266 | `eProc_StringAddChar` | Confirmed |
| 240 | 267 | `eProc_StringReplaceChar` | Confirmed |
| 241 | 268 | `eProc_StringRemoveChar` | Confirmed |
| 242 | 269 | `eProc_ChangeLanguage` | Likely |
| 244 | 272 | `eProc_SetMechanicAnimation` | Confirmed |
| 245 | 273 | `eProc_SetMechanicCollide` | Confirmed |
| 246 | 274 | `eProc_SetMechanicGravity` | Confirmed |
| 247 | 275 | `eProc_SetMechanicTilt` | Confirmed |
| 248 | 276 | `eProc_SetMechanicGi` | Confirmed |
| 249 | 277 | `eProc_SetMechanicClimb` | Confirmed |
| 250 | 278 | `eProc_SetMechanicOnGround` | Confirmed |
| 251 | 279 | `eProc_SetMechanicSpider` | Confirmed |
| 252 | 280 | `eProc_SetMechanicShoot` | Confirmed |
| 253 | 281 | `eProc_SetMechanicSwim` | Confirmed |
| 254 | 282 | `eProc_SetMechanicNeverFall` | Confirmed |
| 255 | 283 | `eProc_SetMechanicNewMechanic` | Confirmed |
| 256 | 284 | `eProc_SetMechanicCollisionControl` | Confirmed |
| 257 | 285 | `eProc_SetMechanicKeepSpeedZ` | Confirmed |
| 258 | 286 | `eProc_SetMechanicSpeedLimit` | Confirmed |
| 259 | 287 | `eProc_SetMechanicInertia` | Confirmed |
| 260 | 288 | `eProc_SetMechanicStream` | Confirmed |
| 261 | 289 | `eProc_SetMechanicStickOnPlatform` | Confirmed |
| 262 | 290 | `eProc_SetMechanicScale` | Confirmed |
| 263 | 291 | `eProc_SetMechanicGravityFactor` | Confirmed |
| 264 | 292 | `eProc_SetMechanicSlide` | Confirmed |
| 265 | 293 | `eProc_SetMechanicRebound` | Confirmed |
| 266 | 294 | `eProc_SetMechanicSlopeLimit` | Confirmed |
| 267 | 295 | `eProc_SetMechanicInertiaX` | Confirmed |
| 268 | 296 | `eProc_SetMechanicInertiaY` | Confirmed |
| 269 | 297 | `eProc_SetMechanicInertiaZ` | Confirmed |
| 270 | 298 | `eProc_SetMechanicInertiaXYZ` | Confirmed |
| 271 | 299 | `eProc_SetMechanicTiltIntensity` | Confirmed |
| 272 | 300 | `eProc_SetMechanicTiltInertia` | Confirmed |
| 273 | 301 | `eProc_SetMechanicTiltOrigin` | Confirmed |
| 274 | 302 | `eProc_SetMechanicSpeedMax` | Confirmed |
| 275 | 303 | `eProc_SetMechanicStreamPriority` | Confirmed |
| 276 | 304 | `eProc_SetMechanicStreamSpeed` | Confirmed |
| 277 | 305 | `eProc_SetMechanicStreamFactor` | Confirmed |
| 278 | 306 | `eProc_AddMechanicStreamSpeed` | Confirmed |
| 280 | 308 | `eProc_MoveLimit` | Confirmed |
| 281 | 309 | `eProc_MoveLimitX` | Confirmed |
| 282 | 310 | `eProc_MoveLimitY` | Confirmed |
| 283 | 311 | `eProc_MoveLimitZ` | Confirmed |
| 284 | 312 | `eProc_MoveLimitXYZ` | Confirmed |
| 285 | 313 | `eProc_StopMoveLimitX` | Confirmed |
| 286 | 314 | `eProc_StopMoveLimitY` | Confirmed |
| 287 | 315 | `eProc_StopMoveLimitZ` | Confirmed |
| 288 | 316 | `eProc_StopMoveLimitXYZ` | Confirmed |
| 289 | 317 | `eProc_SetPlatformLink` | Confirmed |
| 290 | 318 | `eProc_FreePlatformLink` | Confirmed |
| 291 | 319 | `eProc_MecSetScale` | Confirmed |
| 292 | 320 | `eProc_MecSetSlideFactorXYZ` | Confirmed |
| 293 | 321 | `eProc_MecSetSlideFactorX` | Confirmed |
| 294 | 322 | `eProc_MecSetSlideFactorY` | Confirmed |
| 295 | 323 | `eProc_MecSetSlideFactorZ` | Confirmed |
| 296 | 324 | `eProc_MecSetClimbSpeedLimit` | Confirmed |
| 297 | 325 | `eProc_MecSetHangingLimit` | Confirmed |
| 298 | 326 | `eProc_MecSetHangingOff` | Confirmed |
| 299 | 327 | `eProc_MecSetBaseCoeff` | Confirmed |
| 300 | 328 | `eProc_MecSetWalkCoeff` | Confirmed |
| 301 | 329 | `eProc_HierSetFather` | Confirmed |
| 302 | 330 | `eProc_HierFreeFather` | Confirmed |
| 303 | 331 | `eProc_HierListOfSon` | Confirmed |
| 304 | 332 | `eProc_HierSetPlatformType` | Confirmed |
| 305 | 333 | `eProc_HierControlLink` | Confirmed |
| 306 | 334 | `eProc_HierFreezeEngine` | Confirmed |
| 307 | 335 | `eProc_FixePositionZDM` | Confirmed |
| 308 | 336 | `eProc_FixePositionZDD` | Confirmed |
| 309 | 337 | `eProc_FixePositionZDE` | Confirmed |
| 310 | 339 | `eProc_ChangeLightIntensity` | Confirmed |
| 311 | 340 | `eProc_SPO_ChangeFlag` | Confirmed |
| 312 | 342 | `eProc_ActChangeSpoFlag` | Confirmed |
| 313 | 343 | `eProc_ChangeScreenSize` | Confirmed |
| 314 | 344 | `eProc_ChangeScreenClip` | Confirmed |
| 315 | 345 | `eProc_ChangeScreenPos` | Confirmed |
| 316 | 346 | `eProc_ChangeScreenPosPercent` | Confirmed |
| 317 | 348 | `eProc_ChangeScreenRatio` | Confirmed |
| 318 | 349 | `eProc_DisplayShadow` | Confirmed |
| 319 | 350 | `eProc_ChangeShadowHeight` | Confirmed |
| 320 | 351 | `eProc_ChangeShadowVector` | Confirmed |
| 321 | 352 | `eProc_ForceActivationZDD` | Confirmed |
| 322 | 353 | `eProc_ForceActivationZDM` | Confirmed |
| 323 | 354 | `eProc_ForceActivationZDE` | Confirmed |
| 324 | 355 | `eProc_ForceActivationZDR` | Confirmed |
| 325 | 356 | `eProc_ForceDesactivationZDD` | Confirmed |
| 326 | 357 | `eProc_ForceDesactivationZDM` | Confirmed |
| 327 | 358 | `eProc_ForceDesactivationZDE` | Confirmed |
| 328 | 359 | `eProc_ForceDesactivationZDR` | Confirmed |
| 329 | 360 | `eProc_LibereActivationZDD` | Confirmed |
| 330 | 361 | `eProc_LibereActivationZDM` | Confirmed |
| 331 | 362 | `eProc_LibereActivationZDE` | Confirmed |
| 332 | 363 | `eProc_LibereActivationZDR` | Confirmed |
| 333 | 364 | `eProc_ActiveZDR` | Confirmed |
| 334 | 365 | `eProc_SetNoCollisionWithMap` | Confirmed |
| 335 | 366 | `eProc_SetNoCollisionWithProjectile` | Likely |
| 336 | 367 | `eProc_SetNoCollisionWithSecondCharact` | Likely |
| 337 | 368 | `eProc_SetNoCollisionWithMainCharact` | Likely |
| 338 | 369 | `eProc_SetNoCollisionWithOtherSectors` | Likely |
| 339 | 370 | `eProc_SetNoCollisionZdeWithProjectile` | Confirmed |
| 340 | 371 | `eProc_SetCollComputeFrequency` | Confirmed |
| 341 | 372 | `eProc_SetBrainComputeFrequency` | Confirmed |
| 346 | 377 | `eProc_ReadAnalogJoystick` | Likely |
| 347 | 378 | `eProc_SetAnalogJoystickAxes` | Confirmed |
| 349 | 379 | `eProc_GetPadCalibration` | Confirmed |
| 350 | 380 | `eProc_SetPadCalibration` | Confirmed |
| 351 | 384 | `eProc_SetBooleanInArray` | Confirmed |
| 352 | 385 | `eProc_SetDefaultFormatCharacter` | Confirmed |
| 369 | 397 | `eProc_ShellExecute` | Likely |
| 370 | 413 | `eProc_FixePointsDeMagie` | Confirmed |
| 371 | 414 | `eProc_FixePointsDeMagieMax` | Confirmed |
| 372 | 415 | `eProc_InitPointsDeMagie` | Confirmed |
| 373 | 416 | `eProc_InitPointsDeMagieMax` | Confirmed |
| 374 | 417 | `eProc_AjoutePointsDeMagie` | Confirmed |
| 375 | 418 | `eProc_AjoutePointsDeMagieMax` | Confirmed |
| 376 | 419 | `eProc_EnlevePointsDeMagie` | Confirmed |
| 377 | 420 | `eProc_EnlevePointsDeMagieMax` | Confirmed |
| 378 | 421 | `eProc_FixePointsDair` | Confirmed |
| 379 | 422 | `eProc_FixePointsDairMax` | Confirmed |
| 380 | 423 | `eProc_InitPointsDair` | Confirmed |
| 381 | 424 | `eProc_InitPointsDairMax` | Confirmed |
| 382 | 425 | `eProc_AjoutePointsDair` | Confirmed |
| 383 | 426 | `eProc_AjoutePointsDairMax` | Confirmed |
| 384 | 427 | `eProc_EnlevePointsDair` | Confirmed |
| 385 | 428 | `eProc_EnlevePointsDairMax` | Confirmed |
| 387 | 430 | `eProc_FixeLumierePersoLocal` | Confirmed |
| 395 | 443 | `eProc_ChangeTypeOfWP` | Confirmed |
| 396 | 444 | `eProc_SetCapabilities` | Confirmed |
| 397 | 445 | `eProc_AddCapabilities` | Confirmed |
| 398 | 446 | `eProc_SubCapabilities` | Confirmed |
| 399 | 447 | `eProc_ChangeCapabilities` | Confirmed |
| 400 | 449 | `eProc_ReinitGraph` | Confirmed |
| 401 | 450 | `eProc_FixeVitesseTexture` | Confirmed |
| 402 | 451 | `eProc_ScrollingOnOff` | Confirmed |
| 403 | 452 | `eProc_FixeDecalageTexture` | Confirmed |
| 404 | 453 | `eProc_ScrollingPause` | Confirmed |
| 405 | 454 | `eProc_ChangeCurrFrame` | Confirmed |
| 406 | 455 | `eProc_ChangeRandomFrame` | Confirmed |
| 407 | 456 | `eProc_FreezeAnim` | Confirmed |
| 408 | 457 | `eProc_UnFreezeAnim` | Confirmed |
| 409 | 459 | `eProc_SetSuperimposed` | Confirmed |
| 410 | 460 | `eProc_MJ_SetSuperimposed` | Confirmed |
| 411 | 462 | `eProc_ReleaseSuperimposed` | Confirmed |
| 415 | 526 | `eProc_TurnToPositionAngle` | Confirmed |
| 416 | 527 | `eProc_TurnToPositionSpeed` | Confirmed |
| 418 | 529 | `eProc_ActiveJoystickAnal` | Confirmed |
| 419 | 530 | `eProc_UnActiveJoystickAnal` | Confirmed |
| 420 | 531 | `eProc_SetZDMSizeSphere` | Confirmed |
| 421 | 532 | `eProc_SetZDDSizeCone` | Likely |
| 433 | 536 | `eProc_ChangePersoSighting` | Confirmed |
| 435 | 540 | `eProc_InitKeyBoardDirections` | Confirmed |
| 436 | 542 | `eProc_PadSetCenterposition` | Confirmed |
| 437 | 543 | `eProc_PadSetMaximalValues` | Confirmed |
| 441 | 547 | `eProc_SaveSinusContext` | Confirmed |
| 442 | 548 | `eProc_RestoreSinusContext` | Confirmed |
| 444 | 568 | `eProc_Cam_UpdatePosition` | Confirmed |
| 445 | 570 | `eProc_Cam_ChangeShiftTarget` | Confirmed |
| 446 | 571 | `eProc_Cam_ChangeShiftPos` | Confirmed |
| 447 | 572 | `eProc_Cam_ChangeDistMin` | Confirmed |
| 448 | 573 | `eProc_Cam_ChangeDistMax` | Confirmed |
| 449 | 574 | `eProc_Cam_ChangeBoundDistMin` | Confirmed |
| 450 | 575 | `eProc_Cam_ChangeBoundDistMax` | Confirmed |
| 451 | 576 | `eProc_Cam_ChangeAngleAlpha` | Confirmed |
| 452 | 577 | `eProc_Cam_ChangeAngleShiftAlpha` | Confirmed |
| 453 | 578 | `eProc_Cam_ChangeAngleTheta` | Confirmed |
| 454 | 579 | `eProc_Cam_ChangeAngleShiftTheta` | Confirmed |
| 455 | 580 | `eProc_Cam_ChangeLinearSpeed` | Confirmed |
| 456 | 581 | `eProc_Cam_ChangeLinearIncreaseSpeed` | Confirmed |
| 457 | 582 | `eProc_Cam_ChangeLinearDecreaseSpeed` | Confirmed |
| 458 | 583 | `eProc_Cam_ChangeAngularSpeed` | Confirmed |
| 459 | 584 | `eProc_Cam_ChangeAngularIncreaseSpeed` | Confirmed |
| 460 | 585 | `eProc_Cam_ChangeAngularDecreaseSpeed` | Confirmed |
| 461 | 586 | `eProc_Cam_ChangeTargetSpeed` | Confirmed |
| 462 | 587 | `eProc_Cam_ChangeTargetIncreaseSpeed` | Confirmed |
| 463 | 588 | `eProc_Cam_ChangeTargetDecreaseSpeed` | Confirmed |
| 464 | 589 | `eProc_Cam_ChangeFocal` | Confirmed |
| 465 | 590 | `eProc_Cam_ChangeZMin` | Confirmed |
| 466 | 591 | `eProc_Cam_ChangeZMax` | Confirmed |
| 467 | 592 | `eProc_Cam_ChangeTgtPerso` | Confirmed |
| 468 | 593 | `eProc_Cam_ChangeSecondTgtPerso` | Confirmed |
| 469 | 594 | `eProc_Cam_ChangeChannel` | Confirmed |
| 470 | 595 | `eProc_Cam_Activate` | Confirmed |
| 471 | 596 | `eProc_Cam_AssociateViewport` | Confirmed |
| 472 | 597 | `eProc_Cam_ResetIAFlags` | Confirmed |
| 473 | 598 | `eProc_Cam_SetFlagNoDynamicTarget` | Confirmed |
| 474 | 599 | `eProc_Cam_SetFlagNoAverageMoveTgtPerso` | Confirmed |
| 475 | 600 | `eProc_Cam_SetFlagNoParseCutAngle` | Confirmed |
| 476 | 601 | `eProc_Cam_SetFlagNoVisibility` | Confirmed |
| 477 | 602 | `eProc_Cam_SetFlagNoVisibilityWithDynHie` | Confirmed |
| 478 | 603 | `eProc_Cam_SetFlagNoDynChangeTheta` | Confirmed |
| 479 | 604 | `eProc_Cam_SetFlagNoShiftUntilPosReached` | Confirmed |
| 480 | 605 | `eProc_Cam_SetFlagNoDynSpeed` | Confirmed |
| 481 | 606 | `eProc_Cam_ResetDNMFlags` | Confirmed |
| 482 | 607 | `eProc_Cam_SetFlagNoLinearParsing` | Confirmed |
| 483 | 608 | `eProc_Cam_SetFlagNoLinearInertia` | Confirmed |
| 484 | 609 | `eProc_Cam_SetFlagNoAngularParsing` | Confirmed |
| 485 | 610 | `eProc_Cam_SetFlagNoAngularInertia` | Confirmed |
| 486 | 611 | `eProc_Cam_SetFlagNoTargetParsing` | Confirmed |
| 487 | 612 | `eProc_Cam_SetFlagNoTargetInertia` | Confirmed |
| 488 | 613 | `eProc_Cam_SetFlagFixedOrientation` | Confirmed |
| 489 | 614 | `eProc_Cam_SetFlagNoObstacle` | Confirmed |
| 490 | 615 | `eProc_Cam_SetFlagNoCollisionWhenNotMoving` | Confirmed |
| 491 | 616 | `eProc_Cam_ChangeConstants` | Confirmed |
| 492 | 617 | `eProc_Cam_SaveConstants` | Confirmed |
| 493 | 618 | `eProc_Cam_RestoreConstants` | Confirmed |
| 495 | 620 | `eProc_Cam_ForceTarget` | Confirmed |
| 496 | 621 | `eProc_Cam_ForcePosition` | Confirmed |
| 497 | 622 | `eProc_Cam_ForceRefAxis` | Confirmed |
| 500 | 625 | `eProc_Cam_ForceNormalState` | Confirmed |
| 501 | 626 | `eProc_Cam_ForceMovingOnRail` | Confirmed |

### Function aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eFunc_GetPersoAbsolutePosition` | Confirmed |
| 1 | 1 | `eFunc_GetMyAbsolutePosition` | Confirmed |
| 2 | 2 | `eFunc_GetAngleAroundZToPerso` | Confirmed |
| 3 | 3 | `eFunc_DistanceToPerso` | Confirmed |
| 4 | 4 | `eFunc_DistanceXToPerso` | Confirmed |
| 5 | 5 | `eFunc_DistanceYToPerso` | Confirmed |
| 6 | 6 | `eFunc_DistanceZToPerso` | Confirmed |
| 7 | 7 | `eFunc_DistanceXYToPerso` | Confirmed |
| 8 | 8 | `eFunc_DistanceXZToPerso` | Confirmed |
| 9 | 9 | `eFunc_DistanceYZToPerso` | Confirmed |
| 10 | 10 | `eFunc_DistanceToPersoCenter` | Confirmed |
| 11 | 11 | `eFunc_DistanceXToPersoCenter` | Confirmed |
| 12 | 12 | `eFunc_DistanceYToPersoCenter` | Confirmed |
| 13 | 13 | `eFunc_DistanceZToPersoCenter` | Confirmed |
| 14 | 14 | `eFunc_DistanceXYToPersoCenter` | Confirmed |
| 15 | 15 | `eFunc_DistanceXZToPersoCenter` | Confirmed |
| 16 | 16 | `eFunc_DistanceYZToPersoCenter` | Confirmed |
| 17 | 20 | `eFunc_DistanceToWP` | Confirmed |
| 18 | 21 | `eFunc_GetWPAbsolutePosition` | Confirmed |
| 19 | 22 | `eFunc_Int` | Confirmed |
| 20 | 23 | `eFunc_RandomInt` | Confirmed |
| 21 | 24 | `eFunc_Real` | Likely |
| 22 | 25 | `eFunc_Sinus` | Likely |
| 23 | 26 | `eFunc_Cosinus` | Likely |
| 24 | 27 | `eFunc_Square` | Likely |
| 25 | 28 | `eFunc_SquareRoot` | Likely |
| 26 | 29 | `eFunc_RandomReal` | Likely |
| 27 | 30 | `eFunc_MinimumReal` | Likely |
| 28 | 31 | `eFunc_MaximumReal` | Likely |
| 29 | 32 | `eFunc_DegreeToRadian` | Likely |
| 30 | 33 | `eFunc_RadianToDegree` | Likely |
| 31 | 34 | `eFunc_AbsoluteValue` | Confirmed |
| 32 | 35 | `eFunc_LimitRealInRange` | Likely |
| 33 | 36 | `eFunc_Sign` | Likely |
| 34 | 37 | `eFunc_Cube` | Likely |
| 35 | 38 | `eFunc_Modulo` | Likely |
| 36 | 39 | `eFunc_TernInf` | Confirmed |
| 37 | 40 | `eFunc_TernSup` | Confirmed |
| 38 | 41 | `eFunc_TernEq` | Confirmed |
| 39 | 42 | `eFunc_TernInfEq` | Confirmed |
| 40 | 43 | `eFunc_TernSupEq` | Confirmed |
| 41 | 44 | `eFunc_TernOp` | Confirmed |
| 42 | 45 | `eFunc_TemporalRealCombination` | Confirmed |
| 43 | 46 | `eFunc_GetHitPoints` | Confirmed |
| 44 | 47 | `eFunc_AddAndGetHitPoints` | Confirmed |
| 45 | 48 | `eFunc_SubAndGetHitPoints` | Confirmed |
| 46 | 49 | `eFunc_GetHitPointsMax` | Confirmed |
| 47 | 50 | `eFunc_AddAndGetHitPointsMax` | Confirmed |
| 48 | 51 | `eFunc_SubAndGetHitPointsMax` | Confirmed |
| 49 | 52 | `eFunc_ListSize` | Confirmed |
| 50 | 53 | `eFunc_GivePersoInList` | Confirmed |
| 51 | 54 | `eFunc_AbsoluteVector` | Likely |
| 52 | 55 | `eFunc_RelativeVector` | Likely |
| 53 | 56 | `eFunc_VecteurLocalToGlobal` | Confirmed |
| 54 | 57 | `eFunc_VecteurGlobalToLocal` | Confirmed |
| 55 | 58 | `eFunc_GetMagnetStrength` | Likely |
| 56 | 59 | `eFunc_GetMagnetFar` | Likely |
| 57 | 60 | `eFunc_GetMagnetNear` | Likely |
| 58 | 61 | `eFunc_GetMagnetDuration` | Likely |
| 59 | 62 | `eFunc_SPO_GetDrawFlag` | Confirmed |
| 60 | 66 | `eFunc_GetTime` | Confirmed |
| 61 | 67 | `eFunc_GetElapsedTime` | Confirmed |
| 62 | 68 | `eFunc_GetDeltaT` | Confirmed |
| 63 | 69 | `eFunc_GetFrameLength` | Confirmed |
| 64 | 75 | `eFunc_InputAnalogicValue` | Likely |
| 66 | 78 | `eFunc_GenerateObject` | Confirmed |
| 67 | 79 | `eFunc_CountGeneratedObjects` | Confirmed |
| 69 | 81 | `eFunc_GetSubMapId` | Confirmed |
| 70 | 82 | `eFunc_AddColor` | Confirmed |
| 71 | 83 | `eFunc_AddRed` | Confirmed |
| 72 | 84 | `eFunc_AddGreen` | Confirmed |
| 73 | 85 | `eFunc_AddBlue` | Confirmed |
| 74 | 86 | `eFunc_AddAlpha` | Confirmed |
| 75 | 87 | `eFunc_ColorRedGreenBlueAlpha` | Confirmed |
| 76 | 88 | `eFunc_ColorRedGreenBlue` | Confirmed |
| 77 | 89 | `eFunc_ColorRed` | Confirmed |
| 78 | 90 | `eFunc_ColorGreen` | Confirmed |
| 79 | 91 | `eFunc_ColorBlue` | Confirmed |
| 80 | 92 | `eFunc_ColorAlpha` | Confirmed |
| 81 | 93 | `eFunc_GetVMTColor` | Confirmed |
| 82 | 94 | `eFunc_GetVMTSpecularCoef` | Confirmed |
| 83 | 95 | `eFunc_GetVMTSpecularExponent` | Confirmed |
| 84 | 96 | `eFunc_GetVMTDiffuseCoef` | Confirmed |
| 85 | 97 | `eFunc_GetVMTAmbientCoef` | Confirmed |
| 86 | 98 | `eFunc_GetVMTTextureScrollingCoefU` | Confirmed |
| 87 | 99 | `eFunc_GetVMTTextureScrollingCoefV` | Confirmed |
| 88 | 100 | `eFunc_GetVMTFrame` | Confirmed |
| 89 | 101 | `eFunc_GetVMTNumberOfFrames` | Confirmed |
| 96 | 137 | `eFunc_LitPointsDeMagie` | Confirmed |
| 97 | 138 | `eFunc_LitPointsDeMagieMax` | Confirmed |
| 98 | 139 | `eFunc_AjouteEtLitPointsDeMagie` | Confirmed |
| 99 | 140 | `eFunc_AjouteEtLitPointsDeMagieMax` | Confirmed |
| 100 | 141 | `eFunc_EnleveEtLitPointsDeMagie` | Confirmed |
| 101 | 142 | `eFunc_EnleveEtLitPointsDeMagieMax` | Confirmed |
| 102 | 143 | `eFunc_LitPointsDair` | Confirmed |
| 103 | 144 | `eFunc_LitPointsDairMax` | Confirmed |
| 104 | 145 | `eFunc_AjouteEtLitPointsDair` | Confirmed |
| 105 | 146 | `eFunc_AjouteEtLitPointsDairMax` | Confirmed |
| 106 | 147 | `eFunc_EnleveEtLitPointsDair` | Confirmed |
| 107 | 148 | `eFunc_EnleveEtLitPointsDairMax` | Confirmed |
| 114 | 168 | `eFunc_ReseauWPLePlusProche` | Likely |
| 116 | 173 | `eFunc_ReseauWPLePlusDansLAxe` | Likely |
| 117 | 174 | `eFunc_ReseauWPLePlusDansLAxe2` | Likely |
| 118 | 176 | `eFunc_NetworkNextWPWithCapa` | Likely |
| 119 | 181 | `eFunc_NetworkAffectTypeOfConnectedWP` | Confirmed |
| 120 | 182 | `eFunc_NetworkAffectTypeOfConnectedWPWithCapa` | Confirmed |
| 121 | 183 | `eFunc_ReseauCheminLePlusCourt` | Confirmed |
| 122 | 184 | `eFunc_NetworkBuildOrderedPath` | Confirmed |
| 123 | 185 | `eFunc_NetworkBuildOrderedPathCircular` | Confirmed |
| 126 | 190 | `eFunc_ReseauLitIndexCourant` | Confirmed |
| 127 | 191 | `eFunc_ReseauForceIndexCourant` | Confirmed |
| 128 | 192 | `eFunc_ReseauLitPremierIndex` | Confirmed |
| 129 | 193 | `eFunc_ReseauLitDernierIndex` | Confirmed |
| 130 | 194 | `eFunc_ReseauIncrementIndex` | Confirmed |
| 131 | 195 | `eFunc_ReseauDecrementIndex` | Confirmed |
| 132 | 196 | `eFunc_ReseauLitWPAIndex` | Confirmed |
| 133 | 197 | `eFunc_ReseauLitCapaciteLiaisonAIndex` | Confirmed |
| 134 | 198 | `eFunc_ReseauChangeCapaciteLiaisonAIndex` | Confirmed |
| 135 | 199 | `eFunc_ReseauLitPoidsLiaisonAIndex` | Confirmed |
| 136 | 200 | `eFunc_ReseauChangePoidsLiaisonAIndex` | Confirmed |
| 137 | 201 | `eFunc_NetworkGetIndexOfWPInMSWay` | Confirmed |
| 138 | 202 | `eFunc_NetworkForceWPToCurrent` | Confirmed |
| 146 | 211 | `eFunc_GetScrollSpeed` | Confirmed |
| 147 | 212 | `eFunc_MTGetScrollSpeed` | Confirmed |
| 148 | 213 | `eFunc_GetNbFrame` | Confirmed |
| 149 | 214 | `eFunc_DotProduct` | Confirmed |
| 150 | 215 | `eFunc_CrossProduct` | Confirmed |
| 151 | 216 | `eFunc_Normalize` | Confirmed |
| 154 | 222 | `eFunc_GetCenterZDEType` | Confirmed |
| 155 | 223 | `eFunc_GetCenterZDMType` | Confirmed |
| 156 | 224 | `eFunc_GetCenterZDRType` | Confirmed |
| 157 | 225 | `eFunc_GetCenterZDDType` | Confirmed |
| 162 | 239 | `eFunc_GetPersoZoomFactor` | Confirmed |
| 163 | 240 | `eFunc_GetPersoSighting` | Confirmed |
| 164 | 241 | `eFunc_GetPersoHorizon` | Confirmed |
| 165 | 242 | `eFunc_GetPersoBanking` | Confirmed |
| 166 | 243 | `eFunc_LitPositionZDM` | Confirmed |
| 167 | 244 | `eFunc_LitPositionZDE` | Confirmed |
| 168 | 245 | `eFunc_LitPositionZDD` | Confirmed |
| 169 | 246 | `eFunc_LitCentreZDM` | Confirmed |
| 170 | 247 | `eFunc_LitCentreZDE` | Confirmed |
| 171 | 248 | `eFunc_LitCentreZDD` | Confirmed |
| 172 | 249 | `eFunc_LitAxeZDM` | Likely |
| 173 | 250 | `eFunc_LitAxeZDE` | Likely |
| 174 | 251 | `eFunc_LitAxeZDD` | Likely |
| 175 | 252 | `eFunc_LitDimensionZDM` | Confirmed |
| 176 | 253 | `eFunc_LitDimensionZDE` | Confirmed |
| 177 | 254 | `eFunc_LitDimensionZDD` | Confirmed |
| 178 | 255 | `eFunc_VecteurPointAxe` | Likely |
| 179 | 256 | `eFunc_VecteurPointSegment` | Likely |
| 180 | 257 | `eFunc_VectorContribution` | Likely |
| 181 | 258 | `eFunc_VectorCombination` | Likely |
| 182 | 259 | `eFunc_TemporalVectorCombination` | Likely |
| 183 | 260 | `eFunc_ScaledVector` | Likely |
| 184 | 261 | `eFunc_GetVectorNorm` | Likely |
| 185 | 262 | `eFunc_RotateVector` | Likely |
| 186 | 263 | `eFunc_VectorAngle` | Likely |
| 187 | 264 | `eFunc_VectorCos` | Likely |
| 188 | 265 | `eFunc_VectorSin` | Likely |
| 189 | 266 | `eFunc_GetNormalCollideVector` | Likely |
| 190 | 269 | `eFunc_GetNormalCollideVector2` | Likely |
| 191 | 270 | `eFunc_GetCollidePoint` | Likely |
| 192 | 271 | `eFunc_GetCollidePoint2` | Likely |
| 193 | 272 | `eFunc_GetHandsCollidePoint` | Likely |
| 194 | 273 | `eFunc_GetCollideRate` | Likely |
| 195 | 274 | `eFunc_GetCollideRate2` | Likely |
| 196 | 275 | `eFunc_GetCollideMaterialType` | Likely |
| 197 | 276 | `eFunc_GetCollideMaterialType2` | Likely |
| 198 | 280 | `eFunc_GetCollisionPoint` | Confirmed |
| 199 | 281 | `eFunc_GetCollisionVector` | Confirmed |
| 200 | 282 | `eFunc_GetCollisionPerso` | Confirmed |
| 201 | 283 | `eFunc_GetCollisionPointMaterial` | Confirmed |
| 204 | 287 | `eFunc_GetCurrentCollidedGMT` | Confirmed |
| 205 | 288 | `eFunc_GetColliderType` | Confirmed |
| 206 | 290 | `eFunc_GetColliderVector` | Confirmed |
| 207 | 291 | `eFunc_GetColliderReal` | Confirmed |
| 208 | 292 | `eFunc_GetLastCollisionActor` | Confirmed |
| 209 | 293 | `eFunc_ComputeRebondVector` | Confirmed |
| 210 | 294 | `eFunc_GetModuleAbsolutePosition` | Confirmed |
| 211 | 295 | `eFunc_GetModuleRelativePosition` | Confirmed |
| 212 | 296 | `eFunc_GetModuleZoomFactor` | Confirmed |
| 213 | 297 | `eFunc_GetModuleSighting` | Confirmed |
| 214 | 300 | `eFunc_CastIntegerToChannel` | Confirmed |
| 221 | 308 | `eFunc_GetMechanicGravityFactor` | Confirmed |
| 222 | 309 | `eFunc_GetMechanicSlide` | Confirmed |
| 223 | 310 | `eFunc_GetMechanicRebound` | Confirmed |
| 224 | 311 | `eFunc_GetMechanicSlopeLimit` | Confirmed |
| 225 | 312 | `eFunc_GetMechanicInertiaX` | Confirmed |
| 226 | 313 | `eFunc_GetMechanicInertiaY` | Confirmed |
| 227 | 314 | `eFunc_GetMechanicInertiaZ` | Confirmed |
| 228 | 315 | `eFunc_GetMechanicTiltIntensity` | Confirmed |
| 229 | 316 | `eFunc_GetMechanicTiltInertia` | Confirmed |
| 230 | 317 | `eFunc_GetMechanicTiltOrigin` | Confirmed |
| 231 | 318 | `eFunc_GetMechanicMaxSpeed` | Confirmed |
| 232 | 319 | `eFunc_GetMechanicStreamPriority` | Confirmed |
| 233 | 320 | `eFunc_GetMechanicStreamSpeed` | Confirmed |
| 234 | 321 | `eFunc_GetMechanicStreamFactor` | Confirmed |
| 235 | 322 | `eFunc_GetSlideFactorX` | Confirmed |
| 236 | 323 | `eFunc_GetSlideFactorY` | Confirmed |
| 237 | 324 | `eFunc_GetSlideFactorZ` | Confirmed |
| 238 | 325 | `eFunc_JumpImpulsion` | Confirmed |
| 239 | 326 | `eFunc_GetSpeedAnim` | Confirmed |
| 240 | 327 | `eFunc_HierGetFather` | Confirmed |
| 241 | 328 | `eFunc_GetActivationZDD` | Confirmed |
| 242 | 329 | `eFunc_GetActivationZDM` | Confirmed |
| 243 | 330 | `eFunc_GetActivationZDE` | Confirmed |
| 244 | 331 | `eFunc_GetActivationZDR` | Confirmed |
| 245 | 332 | `eFunc_GetCollisionFrequency` | Confirmed |
| 246 | 333 | `eFunc_GetBrainFrequency` | Confirmed |
| 247 | 334 | `eFunc_GetLightFrequency` | Confirmed |
| 248 | 335 | `eFunc_GetBooleanInArray` | Confirmed |
| 249 | 336 | `eFunc_GetNumberOfBooleanInArray` | Confirmed |
| 252 | 342 | `eFunc_GetCurrentLanguageId` | Confirmed |
| 253 | 343 | `eFunc_GetNbLanguages` | Confirmed |
| 254 | 344 | `eFunc_GetLanguageText` | Confirmed |
| 255 | 345 | `eFunc_TextToInt` | Confirmed |
| 275 | 362 | `eFunc_Xor` | Confirmed |
| 276 | 363 | `eFunc_And` | Confirmed |
| 277 | 364 | `eFunc_Or` | Confirmed |
| 278 | 365 | `eFunc_Not` | Confirmed |
| 279 | 366 | `eFunc_DivUnsigned` | Confirmed |
| 280 | 367 | `eFunc_MulUnsigned` | Confirmed |
| 281 | 368 | `eFunc_AddUnsigned` | Confirmed |
| 282 | 369 | `eFunc_SubUnsigned` | Confirmed |
| 284 | 375 | `eFct_Cam_GetShiftTarget` | Confirmed |
| 285 | 376 | `eFct_Cam_GetShiftPos` | Confirmed |
| 286 | 377 | `eFct_Cam_GetDistMin` | Confirmed |
| 287 | 378 | `eFct_Cam_GetDistMax` | Confirmed |
| 288 | 379 | `eFct_Cam_GetBoundDistMin` | Confirmed |
| 289 | 380 | `eFct_Cam_GetBoundDistMax` | Confirmed |
| 290 | 381 | `eFct_Cam_GetAngleAlpha` | Confirmed |
| 291 | 382 | `eFct_Cam_GetAngleShiftAlpha` | Confirmed |
| 292 | 383 | `eFct_Cam_GetAngleTheta` | Confirmed |
| 293 | 384 | `eFct_Cam_GetAngleShiftTheta` | Confirmed |
| 294 | 385 | `eFct_Cam_GetLinearSpeed` | Confirmed |
| 295 | 386 | `eFct_Cam_GetLinearIncreaseSpeed` | Confirmed |
| 296 | 387 | `eFct_Cam_GetLinearDecreaseSpeed` | Confirmed |
| 297 | 388 | `eFct_Cam_GetAngularSpeed` | Confirmed |
| 298 | 389 | `eFct_Cam_GetAngularIncreaseSpeed` | Confirmed |
| 299 | 390 | `eFct_Cam_GetAngularDecreaseSpeed` | Confirmed |
| 300 | 391 | `eFct_Cam_GetTargetSpeed` | Confirmed |
| 301 | 392 | `eFct_Cam_GetTargetIncreaseSpeed` | Confirmed |
| 302 | 393 | `eFct_Cam_GetTargetDecreaseSpeed` | Confirmed |
| 303 | 394 | `eFct_Cam_GetFocal` | Confirmed |
| 304 | 395 | `eFct_Cam_GetZMin` | Confirmed |
| 305 | 396 | `eFct_Cam_GetZMax` | Confirmed |
| 306 | 397 | `eFct_Cam_GetTargetedSuperObject` | Confirmed |
| 307 | 398 | `eFct_Cam_GetTypeOfViewport` | Confirmed |
| 308 | 399 | `eFct_Cam_GetCameraOfViewport` | Confirmed |
| 309 | 400 | `eFct_Cam_GetMainCamera` | Confirmed |
| 310 | 401 | `eFct_Cam_ComputeTargetWithTgtPerso` | Confirmed |
| 311 | 402 | `eFct_Cam_GetCurrentTargetPosition` | Confirmed |
| 312 | 403 | `eFct_Cam_GetSectorCameraType` | Confirmed |
| 313 | 404 | `eFct_Cam_GetBestPos` | Confirmed |

### Condition aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eCond_Et` | Confirmed |
| 1 | 1 | `eCond_Ou` | Confirmed |
| 2 | 2 | `eCond_Not` | Confirmed |
| 3 | 3 | `eCond_XOr` | Confirmed |
| 4 | 4 | `eCond_Equal` | Confirmed |
| 5 | 5 | `eCond_Different` | Confirmed |
| 6 | 6 | `eCond_Lesser` | Confirmed |
| 7 | 7 | `eCond_Greater` | Confirmed |
| 8 | 8 | `eCond_LesserOrEqual` | Confirmed |
| 9 | 9 | `eCond_GreaterOrEqual` | Confirmed |
| 10 | 10 | `eCond_CollidePersoZDDNoWithPerso` | Confirmed |
| 11 | 11 | `eCond_CollideModuleZDDNoWithPerso` | Confirmed |
| 12 | 12 | `eCond_CollidePersoAllZDDWithPerso` | Confirmed |
| 13 | 13 | `eCond_CollidePersoZDDWithAnyPerso` | Confirmed |
| 14 | 14 | `eCond_CollideModuleZDDWithAnyPerso` | Confirmed |
| 15 | 15 | `eCond_CollidePersoZDENoWithPersoZDENo` | Confirmed |
| 16 | 16 | `eCond_CollideModuleZDENoWithPersoZDENo` | Confirmed |
| 17 | 17 | `eCond_CollidePersoZDENoWithModuleZDENo` | Confirmed |
| 18 | 18 | `eCond_CollideModuleZDENoWithModuleZDENo` | Confirmed |
| 19 | 19 | `eCond_CollidePersoZDENoWithPersoTypeZDE` | Confirmed |
| 20 | 20 | `eCond_CollideModuleZDENoWithPersoTypeZDE` | Confirmed |
| 21 | 21 | `eCond_CollidePersoTypeZDEWithPersoTypeZDE` | Confirmed |
| 22 | 22 | `eCond_CollidePersoAllZDEWithPersoAllZDE` | Confirmed |
| 23 | 23 | `eCond_CollidePersoTypeZDEWithPersoAllZDE` | Confirmed |
| 24 | 24 | `eCond_CollidePersoAllZDEWithPersoTypeZDE` | Confirmed |
| 25 | 25 | `eCond_CollidePersoZDENoWithTypeZDE` | Confirmed |
| 26 | 26 | `eCond_CollideModuleZDENoWithTypeZDE` | Confirmed |
| 27 | 27 | `eCond_CollideWithGround` | Confirmed |
| 28 | 28 | `eCond_CollideWithWall` | Confirmed |
| 29 | 29 | `eCond_CollideWithNothing` | Confirmed |
| 30 | 30 | `eCond_CollideWithCeiling` | Confirmed |
| 31 | 31 | `eCond_CollideWithPerso` | Confirmed |
| 32 | 32 | `eCond_CollideWithWater` | Confirmed |
| 33 | 33 | `eCond_CollideWithThisPerso` | Confirmed |
| 34 | 34 | `eCond_ZDMCollideWithGround` | Confirmed |
| 35 | 35 | `eCond_ZDMCollideWithWall` | Confirmed |
| 36 | 36 | `eCond_ZDMCollideWithNothing` | Confirmed |
| 37 | 37 | `eCond_ZDMCollideWithCeiling` | Confirmed |
| 38 | 38 | `eCond_IsPersoInList` | Confirmed |
| 39 | 39 | `eCond_IsModelInList` | Confirmed |
| 40 | 40 | `eCond_IsFamilyInList` | Confirmed |
| 41 | 41 | `eCond_ListEmptyTest` | Confirmed |
| 42 | 42 | `eCond_UserEvent_IsSet` | Confirmed |
| 43 | 43 | `eCond_UserEvent_IsSet2` | Confirmed |
| 44 | 45 | `eCond_PressedBut` | Confirmed |
| 45 | 46 | `eCond_JustPressedBut` | Confirmed |
| 46 | 47 | `eCond_ReleasedBut` | Confirmed |
| 47 | 48 | `eCond_JustReleasedBut` | Confirmed |
| 48 | 49 | `eCond_IsTimeElapsed` | Confirmed |
| 49 | 50 | `eCond_IsValidObject` | Confirmed |
| 50 | 51 | `eCond_IsValidWayPoint` | Likely |
| 51 | 52 | `eCond_IsValidGMT` | Likely |
| 52 | 53 | `eCond_IsValidVMT` | Likely |
| 53 | 55 | `eCond_IsValidText` | Likely |
| 54 | 58 | `eCond_SeePerso` | Confirmed |
| 55 | 59 | `eCond_IsActivable` | Confirmed |
| 56 | 60 | `eCond_IsAlreadyHandled` | Confirmed |
| 58 | 62 | `eCond_IsPersoLightOn` | Confirmed |
| 59 | 63 | `eCond_IsPersoLightPulseOn` | Confirmed |
| 60 | 64 | `eCond_IsPersoLightGyroPhareOn` | Confirmed |
| 61 | 73 | `eCond_IsZDMCollideWithObstacle` | Confirmed |
| 62 | 74 | `eCond_IsZDMCollideWithWall` | Confirmed |
| 63 | 75 | `eCond_IsZDMCollideWithGround` | Confirmed |
| 64 | 76 | `eCond_IsZDMCollideWithCeiling` | Confirmed |
| 65 | 77 | `eCond_CmtIdentifierContainsMask` | Confirmed |
| 66 | 78 | `eCond_HitByCollider` | Confirmed |
| 67 | 79 | `eCond_IsTypeOfGMTCollide` | Confirmed |
| 68 | 80 | `eCond_IsInComport` | Confirmed |
| 69 | 81 | `eCond_IsInReflexComport` | Confirmed |
| 70 | 82 | `eCond_IsInAction` | Confirmed |
| 71 | 83 | `eCond_ChangeActionEnable` | Confirmed |
| 72 | 84 | `eCond_EngineReinitRequested` | Likely |
| 73 | 85 | `eCond_IsThereMechEvent` | Likely |
| 74 | 86 | `eCond_CollisionWP` | Confirmed |
| 75 | 87 | `eCond_IsCustomBitSet` | Confirmed |
| 76 | 88 | `eCond_IsPersoActive` | Confirmed |
| 77 | 89 | `eCond_CheckActionEnd` | Confirmed |
| 78 | 90 | `eCond_IsCurrentStateCustomBitSet` | Confirmed |
| 79 | 91 | `eCond_IsGiBlock` | Confirmed |
| 80 | 92 | `eCond_IsMechanicBlock` | Confirmed |
| 81 | 93 | `eCond_IsMechanicAnimation` | Confirmed |
| 82 | 94 | `eCond_IsMechanicCollide` | Confirmed |
| 83 | 95 | `eCond_IsMechanicGravity` | Confirmed |
| 84 | 96 | `eCond_IsMechanicTilt` | Confirmed |
| 85 | 97 | `eCond_IsMechanicGi` | Confirmed |
| 86 | 98 | `eCond_IsMechanicClimb` | Confirmed |
| 87 | 99 | `eCond_IsMechanicOnGround` | Confirmed |
| 88 | 100 | `eCond_IsMechanicSpider` | Confirmed |
| 89 | 101 | `eCond_IsMechanicShoot` | Confirmed |
| 90 | 102 | `eCond_IsMechanicSwim` | Confirmed |
| 91 | 103 | `eCond_IsMechanicNeverFall` | Confirmed |
| 92 | 104 | `eCond_IsMechanicCollisionControl` | Confirmed |
| 93 | 105 | `eCond_IsMechanicKeepSpeedZ` | Confirmed |
| 94 | 106 | `eCond_IsMechanicSpeedLimit` | Confirmed |
| 95 | 107 | `eCond_IsMechanicInertia` | Confirmed |
| 96 | 108 | `eCond_IsMechanicStream` | Confirmed |
| 97 | 109 | `eCond_IsMechanicStickOnPlatform` | Confirmed |
| 98 | 110 | `eCond_IsMechanicPatformCrash` | Confirmed |
| 99 | 111 | `eCond_IsMechanicScale` | Confirmed |
| 100 | 112 | `eCond_IsMechanicExec` | Confirmed |
| 101 | 113 | `eCond_CanFall` | Confirmed |
| 102 | 114 | `eCond_IsMechanicCrash` | Confirmed |
| 103 | 115 | `eCond_IsNullVector` | Confirmed |
| 104 | 116 | `eCond_HierIsSonOfActor` | Confirmed |
| 106 | 118 | `eCond_CheckAnimEnd` | Confirmed |
| 107 | 120 | `eCond_HasTheCapability` | Confirmed |
| 108 | 121 | `eCond_HasOneOfTheCapabilities` | Confirmed |
| 109 | 122 | `eCond_HasTheCapabilityNumber` | Confirmed |
| 110 | 123 | `eCond_PersoHasTheCapability` | Confirmed |
| 111 | 124 | `eCond_PersoHasOneOfTheCapabilities` | Confirmed |
| 112 | 125 | `eCond_PersoHasTheCapabilityNumber` | Confirmed |
| 114 | 127 | `eCond_NEstPasEnCollisionAvecMap` | Confirmed |
| 115 | 128 | `eCond_NEstPasEnCollisionAvecProjectile` | Confirmed |
| 116 | 129 | `eCond_NEstPasEnCollisionAvecSecondCharact` | Confirmed |
| 117 | 130 | `eCond_NEstPasEnCollisionAvecMainCharact` | Confirmed |
| 118 | 131 | `eCond_NEstPasEnCollisionAvecAutresSecteurs` | Confirmed |
| 119 | 132 | `eCond_IsInFamily` | Confirmed |
| 120 | 133 | `eCond_IsInModel` | Confirmed |
| 128 | 153 | `eCond_Cam_IsActive` | Confirmed |
| 129 | 154 | `eCond_Cam_IsViewportOwner` | Confirmed |
| 130 | 155 | `eCond_Cam_IsFlagNoDynamicTarget` | Confirmed |
| 131 | 156 | `eCond_Cam_IsFlagNoAverageMoveTgtPerso` | Confirmed |
| 132 | 157 | `eCond_Cam_IsFlagNoParseCutAngle` | Confirmed |
| 133 | 158 | `eCond_Cam_IsFlagNoVisibility` | Confirmed |
| 134 | 159 | `eCond_Cam_IsFlagNoVisibilityWithDynHie` | Confirmed |
| 135 | 160 | `eCond_Cam_IsFlagNoDynChangeTheta` | Confirmed |
| 136 | 161 | `eCond_Cam_IsFlagNoShiftUntilPosReached` | Confirmed |
| 137 | 162 | `eCond_Cam_IsFlagNoDynSpeed` | Confirmed |
| 138 | 163 | `eCond_Cam_IsFlagNoLinearParsing` | Confirmed |
| 139 | 164 | `eCond_Cam_IsFlagNoLinearInertia` | Confirmed |
| 140 | 165 | `eCond_Cam_IsFlagNoAngularParsing` | Confirmed |
| 141 | 166 | `eCond_Cam_IsFlagNoAngularInertia` | Confirmed |
| 142 | 167 | `eCond_Cam_IsFlagNoTargetParsing` | Confirmed |
| 143 | 168 | `eCond_Cam_IsFlagNoTargetInertia` | Confirmed |
| 144 | 169 | `eCond_Cam_IsFlagNoObstacle` | Confirmed |
| 145 | 170 | `eCond_Cam_IsFlagFixedOrientation` | Confirmed |
| 146 | 171 | `eCond_Cam_IsFlagForcedPosition` | Confirmed |
| 147 | 172 | `eCond_Cam_IsFlagForcedTarget` | Confirmed |
| 148 | 173 | `eCond_Cam_IsFlagForcedAxis` | Confirmed |

The card #211 condition review (2026-12-04, the office box's Qwen with spot checks against the
decompilation) confirmed 30 of the 34 likely conditions by the fields each case reads: the
character, collision set, light and mind records have the same offsets in both games (collision
set +0x14, light +0x1C, collider priority +0x65 read and cleared, light bytes +2/+3, intelligence
+4 and reflex +8). The twelve ZDE conditions (15-26) are pinned by their arguments: which operand
takes a module or character zone, and how many type masks there are and on which side. Rayman 3's
own ZDE body is still a stub in the reference, so those are the first to recheck if it appears.
PC 53 is the only `!= -1` test among the validity cases, like Rayman 3's `eCond_IsValidText`, not
`eCond_IsValidAction`; the PC has five validity cases against Rayman 3's eight, and PC 50-52 share
one null test, so they stay likely. PC 72 (engine mode isn't 9, no argument) and PC 73 (a 16-bit
mechanics event read into an integer variable) match Rayman 3's 84 and 85 in shape.

### Operator aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eOperator_ScalarPlusScalar` | Confirmed |
| 1 | 1 | `eOperator_ScalarMinusScalar` | Confirmed |
| 2 | 2 | `eOperator_ScalarMulScalar` | Confirmed |
| 3 | 3 | `eOperator_ScalarDivScalar` | Confirmed |
| 4 | 4 | `eOperator_ScalarUnaryMinus` | Confirmed |
| 5 | 6 | `eOperator_PlusAffect` | Confirmed |
| 6 | 7 | `eOperator_MinusAffect` | Confirmed |
| 7 | 8 | `eOperator_MulAffect` | Confirmed |
| 8 | 9 | `eOperator_DivAffect` | Confirmed |
| 9 | 10 | `eOperator_PlusPlusAffect` | Confirmed |
| 10 | 11 | `eOperator_MinusMinusAffect` | Confirmed |
| 11 | 12 | `eOperator_Affect` | Confirmed |
| 12 | 13 | `eOperator_Dot` | Confirmed |
| 13 | 14 | `eOperator_GetVectorX` | Confirmed |
| 14 | 15 | `eOperator_GetVectorY` | Confirmed |
| 15 | 16 | `eOperator_GetVectorZ` | Confirmed |
| 16 | 17 | `eOperator_VectorPlusVector` | Confirmed |
| 17 | 18 | `eOperator_VectorMinusVector` | Confirmed |
| 18 | 20 | `eOperator_VectorMulScalar` | Confirmed |
| 19 | 21 | `eOperator_VectorDivScalar` | Confirmed |
| 20 | 19 | `eOperator_VectorUnaryMinus` | Confirmed |
| 21 | 22 | `eOperator_SetVectorX` | Likely |
| 22 | 23 | `eOperator_SetVectorY` | Likely |
| 23 | 24 | `eOperator_SetVectorZ` | Likely |
| 24 | 25 | `eOperator_Ultra` | Confirmed |
| 25 | 26 | `eOperator_ModelCast` | Confirmed |
| 26 | 27 | `eOperator_Array` | Confirmed |
| 27 | 28 | `eOperator_AffectArray` | Confirmed |

### Meta-action aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eMetaAction_FrozenWait` | Confirmed |
| 1 | 1 | `eMetaAction_ExecuteAction` | Confirmed |
| 2 | 3 | `eMetaAction_WaitEndOfAction` | Confirmed |
| 3 | 4 | `eMetaAction_WaitEndOfAnim` | Confirmed |
| 4 | 5 | `eMetaAction_CamCineMoveAToBTgtC` | Likely |
| 5 | 6 | `eMetaAction_CamCineMoveAToBTgtAC` | Confirmed |
| 6 | 7 | `eMetaAction_CamCinePosATgtB` | Likely |
| 7 | 8 | `eMetaAction_CamCinePosAMoveTgtBToC` | Likely |
| 8 | 9 | `eMetaAction_CamCinePosATgtBTurnPosH` | Likely |
| 9 | 10 | `eMetaAction_CamCinePosATgtBTurnTgtH` | Likely |
| 10 | 11 | `eMetaAction_CamCinePosATgtBTurnPosV` | Likely |
| 11 | 12 | `eMetaAction_CamCinePosATgtBTurnTgtV` | Likely |

### Keyword aliases

| PC index | Rayman 3 ID | Original identifier | Confidence |
| ---: | ---: | --- | --- |
| 0 | 0 | `eKeyWord_If` | Confirmed |
| 1 | 1 | `eKeyWord_IfNot` | Confirmed |
| 2 | 2 | `eKeyWord_If2` | Confirmed |
| 3 | 3 | `eKeyWord_If4` | Confirmed |
| 4 | 4 | `eKeyWord_If8` | Confirmed |
| 5 | 5 | `eKeyWord_If16` | Confirmed |
| 6 | 14 | `eKeyWord_IfDebug` | Confirmed |
| 7 | 15 | `eKeyWord_IfNotU64` | Likely |
| 8 | 16 | `eKeyWord_Then` | Confirmed |
| 9 | 17 | `eKeyWord_Else` | Confirmed |
| 10 | 18 | `eKeyWord_EngineGoto` | Confirmed |
| 11 | 19 | `eKeyWord_Me` | Confirmed |
| 12 | 20 | `eKeyWord_MainActor` | Confirmed |
| 13 | 21 | `eKeyWord_Nobody` | Confirmed |
| 14 | 25 | `eKeyWord_NoSuperObject` | Confirmed |
| 15 | 26 | `eKeyWord_Nowhere` | Confirmed |
| 16 | 28 | `eKeyWord_EmptyText` | Confirmed |
| 19 | 31 | `eKeyWord_NoAction` | Confirmed |

## Running the scripts

**Which actor first** (0x40ADA0, the actor frame, from the main loop through 0x49F37C): pass 1
(0x40AA10) runs the active world's (0x500FD0) children from the head while they are moving
(standard block +0x28 non-zero) and stops at the first static one; pass 2 (0x40A7C0) walks the
world tree for the rest, carriers before what they carry; pass 3 (0x40BAD0) a player-slot list.
Each actor runs once per frame (standard block +0x18 stamped with the frame number 0x5003E4).
Waking an actor (0x40B4C0, from the wake pass 0x40B620) moves it from the inactive world
(0x500FC4) to the active one: a moving actor at the head, a static one at the tail. So the
order is the moving actors newest first, then the static ones in the order they woke. Per actor
(0x40A5C0) the animation steps first, then the brain and mechanics (0x412230); the clock and
frame number advance after all actors (0x409DD0); effects and screen text are drawn in a later
pass (0x40B150 → 0x419A30 → 0x460670 → 0x465C10). Where this came from: a DeepSeek read of the
decompile (2026-11-06), with 0x4120D0, 0x418170/0x418340, 0x40AA10 and 0x40B4C0 checked by us;
the helper had the head/tail of 0x40B4C0 reversed.

**Activation on a sector change.** Before the actor passes, 0x40B7B0 compares Rayman's
sector (first word of the sector information at actor +0x20) with the previous one.
On first entry and every change, 0x40B290 sends active actors without actor +0x10 to
the inactive world (0x500FC4); camera objects retain their membership. 0x40B620 tries:

1. The current sector's ordered actor list (sector data +0, count +8).
2. The actor lists of its wake sectors (+0x3C, count +0x44), one level deep. These differ
   from drawn-with sectors (+0x24) and movement neighbours (+0x30). Each wake-list entry
   holds a sector super object and the next pointer at +4.
3. 0x419BC0's list, generated slots, then 0x45B990's explicitly detached actors.

0x40B4C0 accepts only actors still in the inactive world with standard +0x29 mask 0x02
set. Mask 0x01 must be clear, except that a fresh sector can wake a removed actor whose
standard type (+0x14, signed integer) is below 2. Moving actors (+0x28 nonzero) join the
active head; static actors join its tail. Successful wakes set +0x29 mask 0x04; fresh
wakes also set custom bit 0x800 at +0x24. This is the out-of-view bit subsequently
maintained by the visibility pass (0x45C450), not an unconditional brain-enable flag.

**Drawing sleeping actors.** The world actor visibility routine 0x45C450 returns immediately
unless standard +0x29 mask 0x04 is set. Thus actors in the inactive world are not drawn with
their saved or stale poses. This does not mean all distant actors disappear: the current sector's
wake list and the always-wake and detached lists above can keep actors active beyond Rayman's
own sector. Screen objects have a separate pass, 0x45CC80 -> 0x45CA30, which does not apply
that active-bit test. OpenRayman applies the world test to actor parts and shadows, leaving
screen objects to their separate pass. Own analysis of the local GOG executable, 0x44B1B0,
0x45C450, 0x40B4C0, 0x40B410 and 0x45CC80/0x45CA30 (2026-11-07).

Learn_31 node 8 illustrates why: its saved Z axis is tilted; with Rayman at (-159, 381, 22),
the node wakes and its script calls procedure 433 (0x46A890), making Z (0, 0, 1) by tick 2.
With Rayman at the level start, it remains inactive with the saved tilt. For a nonzero horizontal
direction, 0x46A890 and our handler agree on -Y forward and world Z up. The exe falls back to
the old axes for a zero horizontal direction, while our handler currently leaves the transform
alone in that case; this difference does not affect the observed call.

Freshness includes first entry. Otherwise 0x40B290 stamps the old sector and its wake
sectors at data +0x7E with the low byte of frame 0x5003E4; 0x40B620 compares that stamp.
Sectors shared by the old and new wake regions are not fresh. 0x40B410 clears mask 0x04
on actors left inactive, including actor children of moving objects. Regular passes
0x40AA10/0x40A7C0 require mask 0x04 and an unstamped frame (+0x18). The player-object pass
0x40BAD0 -> 0x40AB90 requires mask 0x02 instead. Updates stamp the frame before the
brain/animation/mechanics gates.

Procedure 139 -> 0x4062A0 -> 0x406220 sets mask 0x01, keeps 0x02 for placed types other
than 5, and clears 0x04 for types other than 1. Type 1 goes through its mode-4 reset;
type 5 clears 0x02. A removed placed type-3 actor cannot wake again. Learn_10 node 4's
first rule removes node 3 (the kids' director) when story bits 1133 and 1095 are both
set. With activation, that rule runs before node 3 ever wakes. That rule is the only thing
that takes the director out: `apply_revisit_state` no longer removes node 3 by hand
(2026-11-14, card 78). Until then the default revisit start (no `--save`, story bits without
1095) hid the kids' scene, while the game, and our `--save` start, replay it when only
Learn_10 is cleared: node 3 wakes when Rayman's sector change reaches its sector, goes to
behaviour 2 and starts the scene within 4.5 of its waypoint. The other snapshot removals remain. Snapshot-only removals of low
standard types also suppress wake eligibility so fresh entry cannot undo that interim
completed scene.

OpenRayman keeps an ordered active list, reads saved sector actor/wake lists, and adds
Fix placements to runtime sectors. Nonspatial Fix actors join the fallback sector;
Rayman follows his live placement. Live membership uses `level_lights::follow` (0x44BF80),
including priority in overlapping boxes. When an actor crosses out of the current wake
region, 0x4128D0 clears its active mask unless standard mask 0x10/0x40 exempts it; runtime
sector information is kept in live memory too. The existing `follow` fallback outside all
boxes (keep current/nearest) differs from the executable's last-sector fallback.
`0x419BC0`'s always-wake list (`0x50056C`, read from `level.gpt` at `world_header + 0x258`)
is walked in GPT order before the standard-mask `0x40` fallback (used by synthetic tests);
because `Fix.sna` is shared, Fix actors such as Rayman and Global in `Ski_10` (and Rayman
in `Chase_10`/`Chase_22`) rely on this GPT list rather than bit `0x40` in `standard + 0x29`.
In `0x40A5C0`, live sector following skips only explicitly detached super objects (`+0x30`
mask `0x20`) and fixed cameras — never super-object flag `8` — so when procedure 83 swaps
`main_actor` to a ride actor (`Ski_10` / `Ski_60`), Rayman still follows his live sector as
the ride carries him. Procedures 409 and 410 (`0x4710C0` cases `0x199`/`0x19A`) call
`0x45B9B0` (which sets super-object `+0x30 |= 0x21` and appends the actor to the screen-object
table `0x514E20[0x4B98DC++]`) and `0x412810` (which unlinks it from its sector list), so
camera-reprojected screen-pass actors (such as `Jail_10` node 4, `Morb_00` node 60, and
`Vulca_20` node 8) are skipped by `0x40A5C0` and woken across sector changes by `0x40B620`
via `0x45B990`. Procedure 411 (`0x4710C0` case `0x19B`) calls `0x45B9F0` (clearing `0x21`
when `0x20` was set and removing the table entry) and relinks the actor to the main actor's
sector (`0x42DB20` + `0x412740`); actor removal (`0x40C0C0`) likewise calls `0x45B9F0` when
bit `0x20` is set. Procedure 413 (`0x45BA60`) stacks the active table without clearing `0x20`
on `+0x30`. Initial tick-0 wake preserves loaded sector / fallback-sector membership before
live sector following begins (matching `0x403150` calling `0x40B040` only for the main actor
before the first `0x40B7B0`). Own analysis of the GOG executable (`0x403150`, `0x403730`,
`0x40A5C0`, `0x40B620`, `0x40C0C0`, `0x412810`, `0x419BC0`, `0x45B990`, `0x45B9B0`,
`0x45B9F0`, `0x45BA60`, `0x4710C0`) and all 70 installed levels, 2026-12-13..14 (card #240
and audit). These extra
lists are reconstructed in file order. The existing camera-last policy remains. Generated
actors made during a tick can still update that tick; +0x18 prevents duplicate updates
when a generated actor is also reached through the active list.

Screen wake order (own GOG decompile analysis, 2026-12-14) follows the table
at 0x514E20. 0x45B9B0 appends once on setting bit 0x20, up to 32 entries.
0x45B9F0 fills the removed slot with the last entry. 0x40B620 reads increasing
indices through 0x45B990. 0x45BA60 saves in table order and restores in reverse.

**Reset on entering a wake region, 2026-11-14.** Sector entry has a reset pass
before the activation pass. After the main actor's sector changes, `0x4128D0`
calls `0x4063E0`: visit the new sector and its +0x3C list, excluding sectors
already in the old sector's region. `0x406360` resets an actor if it is absent
(standard +0x29 mask 0x01) and its standard type (+0x14) is 0 or 1, or if it is
present and standard +0x10 is zero. Standard flag 0x10 exempts it. Initial level
activation does not run this sector-entry reset, and shared sectors retain their
actors' current state.

The reset is `0x405E50` with mode 4. It dispatches through the actor-part
callback table at `0x49F4D8`, stride 24 bytes: 3D `0x418340`, standard game
`0x4132A0`, dynamics `0x412F20`, brain `0x417F40`, and other present parts.
It restores initial placement/state, custom flags from standard +0x2C,
eligible health, draw flags/opacity, initial normal/reflex behaviours and
reset-level-4 variables; transient dynamics and running actions are cleared.
The brain callback reaches `0x466D30`, `0x466CC0` and `0x466950`. The following
`0x40B620` / `0x40B4C0` activation relinks the actor and sets standard mask 4
and fresh custom mask 0x800. That mask does not itself request a reset.

Learn_10 node 39 has no reflex or scripted return from behaviour 1 to 0.
Sector-entry reset returns it to behaviour 0 and its initial state;
its next brain update selects the return animation when story bit 1092 is set
and 1095 is clear, then switches to behaviour 1 and disables its brain.
Consequently every return from the cave starts its vocal animation again.
This state (6, file +0x8EAC, animation 334) plays `0x00090003` (`troisBB.wav`)
at the start and `0x01410000` (`bb_norm1.wav`) later. The scene's separate
`0x00C30000` cries belong to animations 329/332, not this return state.
OpenRayman performs the reset before relinking the newly entered sectors in
`interpreter::update_activation`; headless teleports can therefore reset,
activate and run behaviour 0 within the same tick. The native sector-follow
pass occurs after movement, before the next frame's activation.

Where this came from: own reading of the executable at the addresses above,
including the raw callback-table words and `0x417F40` assembly (not a separate
function in the supplied decompile), and `ortool brain Learn_10 39`.
The user's `build/helpers/rec_kids_back` recording shows behaviour 1 -> 0,
custom 0x10800 -> 0 and initial state 0x21E38CCC at 5.375, 23.250 and 51.875 s;
16 ms later behaviour 0 -> 1, return state 0x21E38EAC, custom 0x10800 and
standard 0x0A -> 0x0E. This order identifies the reset-before-wake path.
No executable code or game assets copied.

**The far flag (standard +0x29 bit 0x80), 2026-11-14.** Awake is not the same as running.
All three actor passes (0x40AA10, 0x40A7C0, 0x40AB90) do the same thing just before they
update an actor (0x40A5C0): for the main actor they clear bit 0x80; for any other actor
whose custom bits (standard +0x24) carry one of 0x4C0000 they add up the absolute
differences of its global position and the main actor's on the three axes (a Manhattan
distance, super object +0x24 position) and set bit 0x80 when that sum is at least the
unsigned byte at standard +0x33, else clear it. Actors without those custom bits keep
whatever the bit was. The update then reads it: 0x412230 skips the brain (0x4120D0) of an
actor with custom 0x80000 while the bit is set and the mechanics (0x412150) of one with
0x400000; 0x40A5C0 skips the animation step of one with 0x40000 (unless 0x800000). The
byte at +0x33 is saved per actor and procedure 438 writes it (function 270 reads it).
OpenRayman had the three readers but never computed the bit, so such actors ran as soon
as their sector woke. Learn_10's hanging cage, scene node 53 (custom 0x00E80020, +0x33 =
90), showed it: Rayman's step into sector 0 at the cave exit wakes it about 100 units
away, its first think picks the swinging state, and that animation's creaks and
`helpitch.wav` call played at full gain (its own sound distances are 1000/2000). In the
user's `run4` recording of the real game the same actor gets the fresh-wake custom bit
0x800 at 368.1 s, and its behaviour changes 0 -> 1 with the first sound (0x00540001) only
at 384.03 s, when Rayman at (21.458, 154.914, 3.967) is 89.87 from it by that sum (one
sample earlier, at z 2.992, it is 90.85). Code: `game::step`'s `update` in
`game/src/animation_player.cc`.

Where this came from: own reading of the decompiled 0x40AA10, 0x40A7C0, 0x40AB90,
0x40A5C0 and 0x412230; the byte and custom bits read from Learn_10's data; the timing
checked against the user's `run4` recording (actors.txt, rayman.txt, sound.txt).

**Where this came from:** own reading of the local GOG executable's decompilation at
0x40B7B0, 0x40B290, 0x40B620, 0x40B4C0, 0x40B410, 0x40B930, 0x40AA10, 0x40A7C0,
0x40AB90, 0x406220, 0x412670, 0x412740, 0x4128D0, 0x419BA0 and 0x45B9B0, checked
against relocated Learn_10/Jail_10 data. No executable code was copied. Reconstruction
of the extra lists uses their flags and Jail_10's recorded order; their complete runtime
construction and carrier-tree traversal have not been reproduced.

Live recordings `H:/r2export/live/run4` and `run9` corroborate activation: run4's director
changes behaviour 0 -> 2 at clock 60289 (62.812 seconds after Learn_10 loaded). Rayman's
preceding recorded position is (-98.748,243.186,-7.507), entering a sector whose +0x3C
includes the director's sector. With both story bits, the director never thinks. Jail_10
`run7`/`run8` records camera,6,7,9,10,11,Rayman,4,3,5,8,12: the director precedes the bars,
which precede the HUD, preserving the new-game counter-flash fix (2296480).

`ORTOOL_WAKE=1` adds sector/order changes, traced actor flags and update counts, and the
number of ticks with visible HUD number slots 15/16. `ORTOOL_START=new` bypasses manual
revisit removals; `ORTOOL_STORY_BITS=1133,1095` supplies completed-story input, and
`ORTOOL_PLACE=x,y,z,yaw@tick` isolates entry from route/input timing. By default, headless ortool
treats active actors as in view after each update. `ORTOOL_VISIBILITY=1` uses the same actor
bounding-sphere test as the renderer, with the game camera at 4:3. See
[Camera visibility and falling actors](#camera-visibility-and-falling-actors-card-204).

### Actor distance limits and the Ski_10 chickens (card 235)

Custom mask `0x200000` enables an actor-specific fade start and far distance at
standard-game +0x2A and +0x2B (unsigned bytes, procedure 439 at 0x472020).
With no global distance limit the far byte sets the cutoff, with zero disabling it.
The test uses camera-forward depth of the transformed sphere centre minus the
scaled radius. Only a value strictly beyond the cutoff sets out-of-view bit
`0x800` for distance. With `0x1000` set this suspends both brain and mechanics
until the sphere comes back in range. Before the cutoff the actor fades: with no global far
distance (0x4A7204 = 0), 0x45C450 sets the far distance to +0x2B and the fade length to
+0x2B - +0x2A (0x41EE50), and 0x41EE90 writes the draw alpha 0x501520 = 1 - (d - far + fade) / fade,
1 up to +0x2A and 0 at +0x2B. OpenRayman keeps that alpha per actor (`interpreter::distance_alpha`)
and the renderer multiplies the actor's parts by it. Without it the actors popped in and out
(Learn_30, card 245). A non-zero global far distance is not handled (none seen in Rayman 2).

Ski_10 nodes 25-27, 33 and 34 share model 0d/01+0x9AE0. Only 26 starts with
var0 nonzero and enters behaviour 2, which aims at the main actor each tick
(procedure 182). The others enter behaviour 1 and launch once using procedure
176 (both speeds at 0x46CBD0). Nodes 33 and 34 have upward components 1.4 and
2 respectively. Their distance limits are 26, with a radius of 5 for node 33.
An unbounded headless run without visibility bypasses this check by design.

In behaviour 1, `var0` is reused only as a random 2000–5000 ms cluck-sound timer
and `var1` is never read again, so nodes 33 and 34 have no scripted transition
out of behaviour 1. As a deliberate gameplay bug fix (`install_gameplay_fixes` in
`game/src/gameplay_fixes.cc`, listed in [IMPROVEMENTS.md](../IMPROVEMENTS.md)),
OpenRayman identifies nodes 33 and 34 in `Ski_10` by level, node index, start
position and AI model structure, and calls `interpreter::change_behaviour` to
switch their normal intelligence to behaviour 2 once they rise 2.5 units clear
of the static floor underneath them (floor −5.56 under node 33's start at −7.63,
floor −0.02 under node 34's start at +0.52). Behaviour 0's
`procedure_175(0x203000, 0x203000)` also sets custom bit 14 (0x2000), which freezes the
animation, and only the hit and death rules clear it: any state would stay on its first
frame. So when the rise starts the fix clears that bit and moves the chicken from the
saved resting state 11 (animation 332, nearly still) to state 3 (animation 325, reared
up), and when the chase starts it asks for state 1 (323, the glide), which the family's
transition reaches through state 2 (324, wings thrown out). That is the order Chase_10's
chicken (node 41, the same family states) goes through. Behaviour 2 omits behaviour 1's
`condition_66()` hit rule (`0d/01 +0x9C90`: state `@04/01 +0x59B4` -> `+0x5A04`,
effect kind 1, `procedure_175(237568, 229376)`), so while node 33 or 34 is in
behaviour 2 a pending collision event (`+0x14` -> `+0x65 != 0`) switches it back
to behaviour 1 before normal rules run so the original hit rule handles the shot
(card #246). River nodes 25–27 (where Rayman rides behind Ssssam without a
shooting action) are untouched.

While they are paused the shot's event (+0x14 -> +0x65) stays pending, since only a thinking actor
consumes it, and behaviour 1's hit rule then killed them on their first tick awake. With Visual
improvements they were also drawn from afar in their resting place: 34's origin is above the floor and
its resting pose 4.1 units tall. So the fix also buries them (`rest_depth`), clears that event while
they are in behaviour 0, and takes them out of `keep_far_pause` once they leave it (own analysis of an
F10 recording, 2026-12-25).

Where this came from: own analysis of the GOG executable in Ghidra, actor
visibility 0x45C450, getters 0x413750 and 0x413770, sphere test 0x41F3C0 →
0x41EE90, update gate 0x412230 and fast mechanics 0x431AD0. Checked against
installed Ski_10 scripts, variable buffers, node 33 standard block 04/01+0x98D8
and sphere 05/02+0x75424, a fixed-camera runtime test, and `ortool brain` /
`ortool floor` / `ortool run` inspection of nodes 25–27, 33 and 34 (2026-12-14).

### Camera visibility and falling actors (card 204)

In the GOG executable, the actor passes at 0x40AA10, 0x40A7C0 and 0x40AB90 apply their
activity and distance gates before calling 0x40A5C0. Moving out of the current wake region
can also clear activity at 0x4128D0. Camera visibility alone leaves mechanics running.
0x412230 skips brain and mechanics on the combination of custom masks 0x800 (out of view)
and 0x1000 (run only in view). It separately checks masks 0x8000 and 0x400000 for mechanics,
with the latter requiring the far flag. At 0x40A5C0 the out-of-view animation gate checks
custom mask 0x1001, subject to the 0x800000 override. OpenRayman already implements these gates.

- **Learn_10 node 41 and Jail_20 node 13.** In `run4/actors.txt`, L4 actor 39 and L3 actor 11
  match the saved positions and change custom flags from 0x200000 to 0x200800 while dipping
  slightly on their first updates. Their flags allow mechanics to keep running while awake
  and off camera. The log samples positions when state or flags change, so it leaves their
  subsequent off-camera heights unknown. Their first scene positions in the recording are
  approximately (-68.228, 206.381, -0.147) and (393.220, 321.303, 275.923), respectively.
  Node 3 in each level switches off its stand-in at startup when it runs, then uses procedures
  84 and 200 to bring it into the scene. Procedure 200 at 0x46BF20 leads to 0x432DA0, which
  sets the dynamics placement and clears accumulated speed. The headless runs with visibility
  enabled still fall to Z -2867 and -4148 before seeding the respective scene approaches.
  Setting only Rayman's approach with `ORTOOL_PLACE` lets node 3 wake and the installed scripts
  restore the stand-ins to the recorded scene heights within two ticks.
- **Ball.** Node 7 spawns its stand-in from actor 04/01 +0x14 (function 66, 0x47CC30 →
  0x40BCC0) and copies its position to Rayman. The stand-in's behaviour 3, rule 0d/01 +0xB28,
  explicitly allows a loss of ground contact (condition 27 at 0x48A330), with a fallback after
  250 ms without it. Node 8 requests `ile_10` through procedure 86 (0x467970 → 0x4054D0) when
  its destination byte is 225. The request has no ground-contact requirement. Both headless
  visibility modes request the cut on tick 639, with the stand-in at about Z -116.82. Any
  continued fall in a longer single-level run takes place after the request, when the engine
  would have changed levels. The recordings checked contain no Ball trace to establish whether
  the original leaves the platform at the same point or reaches the same height.
- **Chase_10 and Nave_10.** The hazards' fall behaviours use condition 75, bit 12 (0x48B0C0),
  to call removal procedure 139 (0x467850). With camera visibility on, all three Chase_10
  hazards (89, 91 and 92) are removed by tick 299. The two Nave_10 hazards (75 and 78) end
  near Z -0.82 and 2.43 after 3,600 ticks, compared with approximately -1,900 and -1,450 when
  using the default always-in-view pass.

The shared OpenRayman pass updates custom 0x800 after each tick in opt-in headless runs. It uses
the current transform to place and scale the bounding sphere at super object +0x34 and tests
it against four side planes and the near plane. It includes live generated actors. This is the
engine's frustum approximation. The original draw path (0x44B2E0 → 0x44B1B0 → 0x45C450) also
uses draw sectors, activity, hiding and render flags. Its accepted-draw flag at standard +0x29
mask 0x20 is separate from the shared OpenRayman pass.

**Where this came from.** Own analysis of the local GOG executable at the addresses above,
installed scripts inspected with `ortool brain`, the read-only `run4` recording and OpenRayman
`ortool run` comparisons. No executable code was copied.

Each frame, for each actor (0x4120D0):

1. Its brain may be slowed: 3D data +0xFE is a period set by the scripts (procedure 341), +0xFF counts
   frames, and the brain runs only when the count wraps to 0. A 1999 time saver; OpenRayman runs
   every brain every frame unless asked to honour it.
2. 3D data +0x100 (u16) counts the frames the actor has thought; it is raised before the rules
   run and its low byte is copied to 0x4A7070, which the every-N-frames ifs test (keyword handler
   0x489250, jump table 0x48932C: every 2/4/8/16 frames = (count & 1/3/7/0xF) == 0). The 3D data
   constructor (0x418170) and the state reset (0x418340) start it at a pseudo-random 1..17
   (0x449C10(0, 1, 0x11)), so the actors' every-N tests are staggered and differ from run to run.
   OpenRayman keeps the value from the level file.
3. The reflex intelligence runs first (mind +0x10 = 0 while it does). If it didn't start a
   meta-action, the normal intelligence runs (mind +0x10 = 1).

Running an intelligence (0x480D80): run the behaviour's rules, then, unless a rule stopped or a
meta-action ran, its schedule from where it last stopped. If a behaviour changed (flag 8), run the
new behaviour's rules the same frame. The rules (0x480E00) run in order and the first one that
doesn't reach its end stops the rest. The schedule (0x480ED0) starts over once it reaches its end.

A statement block (0x480BD0) runs statements in order and stops on these flags in a statement's
result: 0x01 stop for this frame, 0x02 wait here (the schedule resumes at this statement), 0x08
the behaviour changed, 0x10 end of the script. Procedures report flags through a global the
procedure node returns (changing behaviour sets 0x08).

**Actions in progress** (intelligence +0x10): +0x00 entries, +0x04 u8 capacity, +0x05 u8 used,
+0x06 u8 current. An entry (0x68 bytes) is 0x60 bytes of scratch for the meta-action, +0x60 the node
to resume, +0x64 u8 used, +0x65 u8 which script (0 the schedule, n rule n), +0x66 and +0x67 saved
signal state. Meta-actions and macros waiting inside a script keep their place here.

**Changing behaviour** (procedure 69, 0x469600, 0x481080): the old behaviour goes to intelligence
+0x0C (scripts read it as fields 7 and 8), the new one to +0x08, the actions in progress are
cleared, and the schedule starts at the new behaviour's beginning.

**Hit points and a custom bit.** Own analysis of `Rayman2.exe` (2026-11-01): procedure 0
(0x467D90 → 0x467E80 → 0x4949C0) writes the low byte of its second argument to the named actor's
standard game +0x21 (hit points). Procedure 6 (0x467FA0 → 0x468060 → 0x494A90) writes it to
+0x22 (maximum hit points); function 46 (0x47C940 → 0x494A80) reads that byte. Neither changes
the animation or state, and these direct writes do not clamp the other hit-point fields.
The scripts use maximum hit points as a mailbox: `var0 := function_46(me)` then
`procedure_6(me, 0)` reads a number another actor left there and clears it (node 45's end scene
steps through its states this way, nodes 2 and 39 the same).
Procedure 318 (0x46DEA0) sets or clears standard game +0x24 bit 0x100 on the selected actor.
**Switching actors on and off.** Own analysis of `Rayman2.exe` (2026-11-02): standard game +0x29
bit 1 means "active"; the frame loop (0x40AB90) runs only active actors. Procedure 84 (0x467970 →
0x405FA0) moves the actor into the dynamic world and sets bits 1 and 2. Procedure 85 (→ 0x4061B0)
tears down its animation links and sounds and, if it is in the world (bit 0 clear) and active,
clears bits 0..2. The Globox kids' director switches its stand-in Rayman (node 41) off at the
start and at the hand-back. 0x405FA0 relinks the super object from the inactive world (0x500FC4)
into the active one (0x500FD0), at its head when standard +0x28 is set, else at its tail.
**Correction, 2026-11-07:** 85 does not move it back: 0x4061B0 contains no world-list
relink. The user's `rec_jail20_3` confirms node 14 stays under the active root with flags
0x28 until spatial sleeping later. Ours keeps that list as `interpreter::run_order`;
84 adds the actor there and 85 retains membership, clearing the activity bits only.
Neither ends the running
script: the handler's case 0x55 returns the next node normally, so an actor that runs
`procedure_85(me)` carries on with the rest of the rule. Jail_20's pirate carrying Globox (node 7)
does exactly that in its behaviour 0 (85 on itself, then `procedure_69(behaviour 1)`); stopping
there kept it in behaviour 0 forever and the cell scene had no Globox (#36).
The combined node-7 actor also supplies the gameplay Globox after node 14 is switched off;
its different AI model and the teleport-matrix fix are documented in
[jail20-handover.md](jail20-handover.md). **Condition 76**
(0x48B920 → 0x40B250) is the matching test: the actor's super object hangs under the active world
(directly or one level down) and its standard game +0x29 has bit 4. Jail_20's director (node 8)
switches an actor on with 84 when 76 says it isn't, before sending it a cue: dialog `/e` cue 1301..1399
picks actor `var0[n]`, 1400..1499 sends it message `cue - 1400` through procedure 6 (the maximum hit
points, read back with function 46). Checked against the user's recording of the real game
(2026-11-07): the pirate changes state at 16.0 s and steps into the cell at 24.4 s, reaching
(709.071, 130.369), and ours now does the same within a tick or two. **Procedure 410** (0x4710C0 case
0x19A) registers the actor in the same screen pass as 409 (0x45B9B0, 0x412810) but writes its three
arguments — reals, not integers — straight into the transform position (0x446590, which also turns a
type-1 identity into a type-2 translation): no 0x422940 unprojection, no viewport scale, so they are
already a point in the fixed pass camera 0x4052C0's own space (at (0, 0, 5), identity turned a
quarter about X by 0x445BE0 and half about Z by 0x445C70, combined by 0x445130 to axes X = (-1,0,0),
Y = (0,0,1), Z = (0,1,0): it looks along world -Z with +X right and +Y up). It then teleports the
dynamics through 0x419B90/0x432DA0 when the actor has them and rebuilds the global transform with
0x45C030. The only caller in the shipped scripts is Fix's always actor id 7 (`04/00 +0x15CA8`, the
same brain in all 70 levels), whose behaviour 3 places the story picture before a dialog with values
like `procedure_410(0, -1.2, 1)` — screen-centre line, above the pass centre, 4 units in front of its
camera — driven by story bits through var2. We store the point in `screen_object::at` beside the 409
screen units and let `screen_pass_position` (game/src/camera.cc) turn it into the world point our
pass shows at the same place. **Procedure 411** (0x4710C0 case
0x19B, 0x45B9F0) takes an actor out of the screen-object pass that 409 put it in. Procedure 139 on a placed actor (0x406220) sets bit 0 and, unless
type 5, bit 1, then for type 1 resets it (0x405E50 mode 4, whose 0x4132A0 puts it back in the
world) unless its id matches one of the level's always actors (0x40BC80, list at 0x4A6B1C).

**Fields** (type 9, table 0x4A6598, 12-byte entries: kind, get, set): 0 position (super object
+0x24, the global transform: position at +4), 1 a direction, 2 and 3 speed (vector, length), 4 to 6
not used, 7 and 8 the previous normal and reflex behaviours, 9 and 10 the shadow size (3D data
+0xD4, +0xD8, settable), 11 to 17 seven global registers shared by every actor (a vector, two
16-bit integers, three floats, an integer; settable).

**Variable types** (table 0x4A4278, 12-byte entries: size, get, set): 0 to 6 integers (signed and
unsigned 8, 16, 32 bits), 7 float, 8 waypoint, 9 actor, 10 a buffer reference, 11 vector, 12
behaviour, 13 state, 14 an id (-1 = none), 15 and 16 references not identified yet, 17 waypoint graph, 18 to 23 arrays
(u32 element type, u8 count, elements from +8; vectors take 12 bytes), 24 super object.

From an actor to its super object: actor +0x04 (standard game) +0x0C (0x4136D0).

**Actor variables are stored as super objects.** Type 9's getter (0x481350) reads the stored
pointer, checks that the pointed-to object's type is 2, and returns its actor at +4 as value
type 0x0B. Its setter (0x481680) converts the evaluated actor back through its standard game's
super object pointer. This applies to array elements of type 9 too. Returning the stored pointer
as an actor prevented cross-actor variable access and calls through these variables from working.

### Native startup checks and Learn_10's hanging cage

Own analysis of Rayman2.exe with GPT-6 Astra (2026-10-31), checked against the GOG executable
and Learn_10 data; no reference-project code or native payload code was copied.

There is a startup pass outside the script interpreter: 0x404550 selects actors whose standard
game custom bits include 0x01000000 (bit 25), then calls 0x467210 and 0x467350 on their minds.
The latter recognizes initial var0 = 2. It decodes embedded native code in initial var1 and its
argument in initial var3, invokes the code with the helper table built by 0x467130, and writes
the returned integer to initial var4. These are ordinary type-21 integer arrays, not special
variable getters. Their elements begin at +8; decoding XORs each word with the preceding
encrypted word, seeded from the first word XOR (first word OR 0x00EC8B55).

Learn_10 node 82 has this bit set (custom bits 0x0100A000). Its initial var0/var2/var4 are 2/5/0,
whereas its saved current buffer contains 100/1/0. Its decoded probe temporarily changes the
Windows error mode, calls helper slot 4, restores the error mode, and returns the helper result.
That drive-type helper, 0x448EC4, returns 5 unconditionally in the supplied GOG executable.
The probe's first 47 decoded bytes have FNV-1a-32 fingerprint 0xB5546264.
After the startup pass, 0x4062F0 initializes actors; the brain path reaches 0x466D00/0x466A60,
which restores each variable whose declaration +0x0C is nonzero from the initial buffer.
Thus the script compares 5 with 5, not the stale saved 1 with 0. Declaration +0x08 is separate
post-initialization processing (0x466BD0), not the restore flag.

**All the CD checks.** `ortool run <level> 0` lists every actor with custom bit 25: 65 actors in
25 levels, every one with this layout (mode 2, var1 200 bytes of code, var3 a 50-byte argument,
var4 the result, var2 the expected answer) and every one with the same script: equal results count
towards a counter actor, any other sets the pirate flag (Learn_10: `actor 6.var63 := 1`). The probe
code gets the argument (a path; with var5 set, its first letter becomes the CD's drive letter,
0x4A6AD8) and a table of file functions filled by 0x467130. The kinds seen, by what the code does:
the drive type (10 actors, Learn_10 among them: the 0xB5546264 kind), clearing a file's read-only
attribute and reading the attributes back (expected 57931 = 0xE24B x 1: still read-only), a file's
size times 0xD21F, comparing two files' times, and creating a file, which must fail (expected 0). In
the GOG executable that table points at stubs (0x448xxx) instead of the Windows functions, which
answer as the CD would, so every probe passes. `initialize_native_check` therefore gives every probe
of this layout its expected value (var4 := var2) and restores the scalar inputs/results before
scripts run; it never runs the embedded x86. A probe with another layout would be left alone (none
exist in the 70 levels). Own analysis of Rayman2.exe (0x467350, 0x467130) and the probes decoded
by `ortool run` with `ORTOOL_PROBES=1` (output kept outside the repository), 2026-10-31.

**The CD checks run from scripts (function 273, 0x47AEB0).** Eight more actors, one each in
Bast_10 (node 82), Cask_30 (95), GLob_10 (75), GLob_20 (69), GLob_30 (44), Helic_10 (102),
Plum_20 (115) and Whale_00 (91), don't use the startup pass. Their script first decodes var1 (200
words) and var3 (50 words) itself, four or two words a frame, with function 275 (XOR) chained as
0x467350 does. Then it runs `var4 := function_273(var1, var3, var5)` and, when `var4 != var2`
(condition 5), bumps a counter on var6 and sets the pirate flag (Bast_10: `actor 8.var63 := 1`).
Function 273 takes an optional actor (operator node) before each of its two variable arguments,
reads the code pointer at the first variable (a zero first byte returns 0 and skips the rest),
evaluates the flag (non-zero writes the drive letter 0x4A6AD8 into the argument's first byte),
calls the code with the 0x467130 table, and returns its integer (type 6). Like the startup probes,
we don't run the code: the handler returns the actor's var2, which is what the GOG stubs make the
code answer. Without a handler var4 was 0 and the check would have set the pirate flag. Own analysis
of Rayman2.exe; the office-box Qwen read 0x47AEB0 first and was checked against the decompile and
the scripts (2026-11-22).

Condition 126 (0x48BBA0 → 0x459BD0) returns the sound system's global stream slot flag 0x4B95B8:
set when 0x459950 starts that slot successfully, cleared only when the sound system resets
(0x457DE0 → 0x4597E0). Bonux's node 5 starts sound event procedure 117 only when it is clear. We
don't model that slot yet, so the condition is always false. Own analysis, 2026-11-22.

The resulting wake path uses the unmodified scripts:

- Node 82's behaviour 1 adds its var7 (10) to node 83's var12 through var6, clears node 83's
  custom bit 17, then removes itself.
- Node 83 compares its count with var0 (3), clears custom bit 17 on its var1 (node 67), clamps
  its count to 3 and puts its own brain to sleep. Procedure 311 is not needed on this path.
- Node 67 can then run behaviour 0. With story bit 840 clear and var1 = 0, it selects state
  04/01 +0xFB10, animation 427 (cage and chain), and changes to behaviour 1.

Both the missing startup result and the type-9 pointer conversion were necessary fixes. No
special wake-up in Murfy or the tutorial controller, nor a change to actor ordering, was needed.
In a 600-tick `ortool run` with `ORTOOL_START=new`, node 67 changes from animation 433 to 427
at tick 1 (live state address 0x07E5FB30). The default revisit start follows the same wake path;
it sets story bit 1133 but does not imply that bit 840, the cage-broken flag, is set.

**Story bits of a new game.** Logged in the real game with `r2live.py --story-only`
(`H:\r2export\live\story_newgame_2026-11-01.txt`; a new game, the pirate ship, then all of Learn_10 into the Hall of
Doors). They are actor 6's variable 42, a type-21 bit array, numbered as function 248 counts them.

| Bit | Set when | Read by (Learn_10) |
| --- | --- | --- |
| 1089 | the pirate ship level ends | — |
| 1091 | the intro hands Rayman over, at (30.27, 295.21) | node 4 (an intro effect, particle 110, until set) |
| 1176, 1175, 1177 | Murfy's talks: by the stone, the Lum tutorial, near the bridge | set through variables |
| 840 | the tutorial cage breaks | node 69; node 4 counts 840..841 (function 249) |
| 1396..1400 | each of the five Lums is collected (one bit each) | the scene directors (1399, 1400) |
| 1092 | talking to the Globox kids | node 39: crying pose, brain off (1095, the silver shot, makes them cheer) |
| 841 | the Teensies' cage breaks | nodes 2 (the end scene's Rayman), 4, 62 |
| 1133 | jumping into the exit gate: the level is finished | nodes 4, 43, 62 |
| 960, 961, 989 | the Hall of Doors: arriving, Murfy's tutorial | — |

1027, 1028, 1059 and 1060 survive starting a new game (options or the save slot, not the story).
Our starts set 1089 and 1091 for a first visit and 1089, 1091 and 1133 for a revisit
(`first_visit.h`). The recorded completed game retains the first two bits when 1133 is set.
Node 4's startup behaviour draws a full-screen kind-110 rectangle at constant alpha 249 and
switches to behaviour 4. That behaviour keeps drawing it while the camera is in its intro
behaviour and bit 1091 is clear; otherwise it switches to behaviour 1. The portal shortcut used
to set only 1133, leaving this intro cover stuck on screen. Where this came from: own analysis of
node 4's script and the `run4` story recording.

**Scene directors.** Six Learn_10 actors (nodes 3, 38, 46, 56, 57, 58) share one model, 0d/01
+0x11BEC: a director that hands a scene from Rayman to a stand-in. Its var2 is the actor whose
custom bit 28 arms the scene, var3 the subject (Rayman), var4 the stand-in, var1 a waypoint and
var6 a distance. In behaviour 5, while var2 has bit 28 and Rayman is not in the portal arrival
(the `actor 84: condition_78(...)` test), it hides Rayman (procedure 312), sets his custom bits 14
and 17 (brain off), puts the stand-in where he stands and lets it walk the scene; at its end it
clears var2's bit 28 and removes itself. Node 38 is the intro's (var2 itself, stand-in node 40): on
a first visit it takes Rayman over at tick 1. The type-9 fix above is what lets var3 read back as
Rayman, so before it the scene never took hold of him. Until cutscenes play (Phase 4) the
first-visit start ends node 38 the way it ends itself (`game/include/openrayman/game/first_visit.h`).
Own analysis with `ortool brain`/`run` (2026-10-31).

**A carried main actor changes wake region a frame late (card #213).** At the start of every frame
0x40B7B0 compares the main actor's sector with the last one; on a change 0x40B290 moves every
active actor without cine info (actor +0x10, test 0x40B930) to the inactive world, and 0x40B620
wakes the new sector's characters, its wake list (sector +0x3C, count +0x44), the always list
(0x50056C, empty in Bast_22), the generated pool and the detached actors. The main actor's sector
itself moves in his own update (0x40A5C0 -> 0x4128D0). Bast_22's Ly cutscene carries Rayman to her
cage with procedure 200 from her script; her director (node 34) then places its subtitle speaker
(node 38, model 0d/01 +0x283C8) at its own position every frame. Taking the new region at once left
node 38 asleep in the old one, so it never read event 120, never showed Ly's lines, never set its
custom bit 29, and the director (paused by event 102 until var5 or var65 sets bit 29) waited for good.
OpenRayman therefore takes a region change caused by another actor's procedure 200 one pass later,
only while the main actor's brain is off (custom bit 17, a cutscene): Bast_20's pond capture and
timed-Lum carry need the immediate change. Inferred from the exe's per-frame order rather than read
from a live game; `tests/ortool_ly_cutscene.cmake` holds it. Own analysis (2026-12-03), with
`ORTOOL_REMOVE` / `ORTOOL_HP` in `ortool run`.

**Custom bit 14 (0x2000) freezes the animation.** The per-actor update 0x40A5C0 skips the
animation step (0x40E9E0, which also fires its sound events) when the actor's custom bits
(standard game +0x24) carry 0x2000 and its super object has children (the parts), unless 0x800000
asks for it anyway. Scripts put an actor away with `procedure_312(1, 1)` and `procedure_174(14, 1)`
together: Learn_10's end-of-level Rayman (node 2) waits that way until the last cage breaks. Its
idle animation's "Hey!" stayed audible while we kept animating it. Brain and mechanics still run
(0x412230 follows unconditionally). Own analysis of the Ghidra decompile (2026-11-01).

**Cutscene detection for OpenRayman's skip (#159).** Own reading of the GOG executable and
`ortool brain` for Jail_20 node 3 and Learn_10 node 38 shows that the directors set custom bits
14 and 17 on Rayman through procedure 174 (`0x4698A0`). The animation pass `0x40A5C0` reads
mask `0x2000` and the brain pass `0x412230` reads `0x10000`. The scripts clear both at the first
handover cue, with the final camera and story cues still pending. The active view 1 black bars
from procedure 314 (`0x46BD40` → `0x404E70`) cover this tail. The skip uses either signal, also
when drawing the bars is disabled. Procedures 64/65 (`0x469520`) change individual input actions.

The stock Enter shortcuts read Fix action 20 (`06/00 +0xC54`). OpenRayman leaves those reads to
the player's input. Learn_10's two Murfy actors (nodes 42 and 68, model `0d/01 +0x22530`) use a
separate script lock. Their page behaviours 3 and 10 gate Rayman's control with his var16. Function
158 (`0x475680`) reveals each page and emits `/E9:`. Once the page has finished, only behaviour
10's fresh-press test (condition 45, `0x489C80`, rule `0d/01 +0x25990`) receives a synthetic press
of Fix action 21. The press is scoped to the page's actor, so a Space binding cannot fire a shot
or invoke another actor's shortcut. The skip yields at save and menu prompts or when an unclassified
dialog checks directional, confirm or back input. Further page scripts need their own verified wait
sites before they can receive automatic confirmation.

**Waypoints and graphs.** A waypoint has three floats at +0 for position, a float radius at
+0x0C, and an optional super object pointer at +0x10. When attached, its position is transformed
by that object's global transform; otherwise it is already in world coordinates (0x487860).
Function 18 returns that world position (0x47B860), function 17 measures distance to it
(0x47B8D0), and condition 74 tests the actor against the waypoint sphere (0x48B190).
Learn_10's waypoint 0d/01 +0x46C7C is unattached and reads (30.2676, 295.213, -3.66803).

A graph has a first node pointer at +0 and node count at +8. Nodes link through +0, name a
waypoint at +0x0C, hold flags at +0x10 and point at an outgoing link list at +0x18 (0x480050,
0x47FD20). A link has next at +0, destination node at +0x0C, capability bits at +0x10 and an
integer cost at +0x18 (0x480190, 0x4801F0, 0x487B10, 0x487B90). Function 114 selects the
nearest waypoint (0x477630); its nonzero second argument also requests an obstacle test, which
OpenRayman does not yet implement and these actors do not request.

Functions 122 and 123 (0x4770F0, 0x47FD20) build an actor's path starting at a waypoint, repeatedly
choosing the cheapest link to an unvisited node; 123 makes path indexing wrap. Function 126 reads
the current index, 130 advances it, 132 reads a waypoint by index and 133 reads the capability bits
of the link leaving that index (0x477300). Condition 109 (0x48B7A0) tests a numbered capability bit.
The path state belongs to the actor and is replaced by the next path-building call.
Function 181 (0x47C350) blends two vectors: the second argument weights the first vector and
one minus that weight multiplies the third argument.

These waypoint and graph findings are own analysis of Rayman2.exe with GPT-6.1 Terra.

**Direction turns and the dust creature (card 66).** Procedure 161 (`0x46AB20`,
direction branch `0x46B3D9..0x46B785`) sets -Y along its argument, then removes roll.
It does not project the actor's old up axis onto the new facing. It builds a horizontal
right axis and an up axis perpendicular to the facing, keeping the sign of the old Z's
world-Z component. A zero argument retains the old Y but still rebuilds the other axes.
Near vertical (both horizontal components below 0.001), old Y supplies the reference;
if that too is vertical, old Z does. The nonvertical reference is
`(-Y.x, -Y.y, Y.z + 2)`; cross it with Y, explicitly zero the result's Z, cross that
with Y to obtain up, choose its hemisphere, then normalize up and `Y cross up`.
`0x445D00` installs these axes while retaining scale.

Learn_31 node 8's patrol behaviour 4 calls 161 with a blend of its forward axis
(function 163, `0x478A20`) and the direction to its waypoint. Preserving old up here
kept its saved roll: with Rayman at (-170,390,22), our old tick-20 Z was approximately
(-0.045,0.942,0.333). Rebuilding it as above gives (-0.011,0.003,1.000).
Close approach instead calls 433 (`0x46A890`), which sets world +Z immediately and
had concealed this patrol bug. Procedure 171's two-axis orientation is a separate path.
The family's five states use animations 317/318, both single-frame, nine-channel poses;
317 has identity part rotations. The six world-space placements from 218, rather than
bank motion or mesh look-at, make the trail (see below). No level-specific rotation
correction is needed.

Where this came from: own study of the local GOG Rayman2.exe exports `0046ab20.c`,
`0046a890.c`, `00469cb0.c`, and disassembly of `0x46B3D9..0x46B785` (including
constants `0x49CBF4 = 0.001`, `0x49CC00 = -2`), plus `ortool brain`, `states`,
`motion`, `pose`, `anim` and timed `run` on Learn_31, 2026-11-16. The real-data
doctest exercises patrol and close attack, checks world up/right and all six delayed
head positions through the renderer's pose path. Live comparison with Rayman2.exe
has not been performed for this change.

**Turning and moving.** Procedure 171 (0x469CB0) turns an actor so that two given directions A and
B become two of its axes, picked by a mode (tables 0x46A848, 0x46A860; 0x445F20 splits a
transform into its X, Y, Z rows): A becomes -Y, -Y, Z, Z, X, X and B becomes Z, X, -Y, X, Z, -Y for
modes 0 to 5. A zero vector keeps the current axis. A stays exact, the third axis is the cross
product of the other two, and B is rebuilt from them (the mode 5 case at 0x46A086). Procedure 172
is the same code (case 0xAC) with a fourth argument, a point in the actor's own axes: the
transform maps it to the world before and after the turn and the position moves by the
difference, so the actor turns about that point (0x4449A0, then 0x4465C0/0x446590 read and write
the position). Rayman's slide (behaviour 38) turns every tick about a point 0.9 above his feet,
towards a direction at most 50 degrees off his speed that the stick picks. Procedures 176
and 182 set a speed at dynamics +0x24, in the actor's own axes (176) or the world's (182, bit 0x4000
of +8). Node type 30 is a sound event: procedure 115 with one is a sound request (the invisible
actors 31 and 32 of Learn_10 only play ambient sounds).

**Dialogs: function 158** (0x475680). It makes and updates a generated text
actor, reveals its text over time and returns events to the script; procedure 139 removes it. The
text argument is a string or a text id (0x4829D0 → 0x494C70): ids below 20000 index the current
language's string table (`*(0x50026C) + language * 8`, first word; language = low byte of
0x500FA8), 20000 and up a shared table (`*(0x500270)`, id − 20000). Strings are NUL-terminated
bytes with control codes read by 0x409060: `/L:` new line, `/C:` centre, `/H`, `/W`, `/Z` layout,
`/E<n>:` returns event n, `/D<n>:` and `/P<n>:` the reveal timing, `/%I…:` and `/%F…:` insert
values. Murfy (node 42) builds each page with procedure 430 (0x470560, appending `/e9:`), calls
function 158 until it returns 9, then waits for a fresh press of Space (condition 45). His box is
drawn separately, by particle kind 110 (procedure 503) between two corners. The Globox kids'
scene (director node 3) steers the kids and the camera by function 158's events, so without it the
scene stalls. The 30 text actors are listed at 0x4FF8C0 (free markers 0x4FFD40; 0x14-byte state
records at 0x4FFDC0: +4 timing, +8 last update, +0xC last event, +0x10 i16 reveal cursor into the
prepared string). The menu's 50 screen slots (`menu.md`) are a different path. From a helper
(GPT-6.1 Terra, read-only, 2026-11-01), its addresses checked against the decompile.

**Dialogs: implementation notes.** Own analysis of the decompile at 0x475680, 0x409060,
0x409720, 0x470560 and 0x469AC0: procedure 430 resolves three text arguments and writes the
first two concatenated into the third; procedure 243 resolves its first argument as a destination
and writes its second argument as a decimal integer (real values are truncated). The reveal
cursor counts bytes in the prepared string, including controls; `/E` emits an event, `/D` changes
the stored delay and `/P` asks for a temporary delay. Function 158 writes the resulting timing
back to its fifth argument. Generated actor removal releases its pool slot.

Own analysis of Fix loader 0x402960 and the relocated GPT stream: offsets 0xCB8 and 0xCBC hold
the language-record and shared-table roots, respectively. In this installation the language 0
record is at 0e/00 +0x125A0, its pointer array at +0x456D0, and the upper half of its second word
is 666, matching the recorded English IDs 0 through 665. The meaning of the lower half remains
unconfirmed. The resolver uses relocated live memory and currently defaults to language 0; reading
the config remains to be done. The shared table's bounds are not yet established.

The `game/dialog` module is registered by the viewer and ortool, and resolves IDs through those
tables. It stores changed ID strings separately and exposes revealed text. Parser 0x408DD0's `/O`
sets the glyph index offset used by 0x409720; its relationship to highlighting remains to be
confirmed. Procedure 443 (0x470270) sets the global placement mode used when function 158 creates
an actor: zero selects world placement, nonzero selects the screen branch. The viewer now preserves
that mode. The parser and timing are preliminary: substitutions are not implemented. The first-visit 3000-tick ortool run
did not reach Murfy's conversation, so it does not establish that he waits for Space. Set
`ORTOOL_TEXT=1` to print dialog event, clock, creator, ID and cursor for further comparison.
Own comparison against `run4/text.txt`: in Jail_10, ID 1 events 10, 11, 3 occur at cursors
12, 110, 114 and clocks 8300, 14350, 14366 ms in ortool; the recording has 8209, 14257,
14273 ms at those cursors. The full Learn_10 comparison and interactive Murfy check remain open.
The recorded dump's mutable ID 286 differs from its initial Fix contents, consistent with the
script writing that destination; the table tests therefore use unchanged IDs instead.

The placement byte initially contains 1, so new dialogs default to screen placement until
procedure 443 changes it. The glyph mapper at 0x409720 rejects bytes below 0x20; lowercase ASCII
and bytes above 0x9f subtract 0x40, and other printable bytes subtract 0x20, before adding the
current `/O` object-list offset. In Learn_10, Murfy's template's initial object list has 0x372
entries; the mapped index for `A` identifies a textured four-vertex, two-triangle object. The
viewer caches those objects and textures by template and draws their own triangles and UVs; it
measures the complete block before centring, even while characters are still being revealed.
Procedure 352 (0x46FD70, setter 0x408590) resets the width table and sets default line height
and glyph scale. In the Learn_10 first visit it supplies 0.38, 0.45 and 1.0. The `/-W` and `/-Z`
strings configure the width table and scale sequence without creating a dialog. The screen-space
glyph magnification remains provisional: it was enlarged by 25% after comparison with the user's
captures; the precise screen projection still needs confirmation, as do world-space text and other
resolutions. Where this came from: own analysis of the executable and loaded game data.

The physical object's visual set points at a chain of colour blocks: visual set +0x10 -> block
list, list +0 -> first block, first block +4 -> per-vertex colour block. The latter has a u32 count
at +0 and a pointer at +4 to four u16 RGBA channels per vertex. Murfy's `/O400` A has four colours:
the lower pair is orange and the upper pair pale, producing the yellow gradient on the glyph's
white texture. Other offsets select other painted objects. A null physical object means no glyph:
the final colon in Murfy's page strings maps to a null entry and is invisible. Where this came from:
own analysis of the loaded Fix objects and comparison with the user's original-game captures.

Murfy's portrait is not a generated actor: his macro calls particle kind 125 with slot 5, viewport
corners (4, 80) and (14, 95), a material pointing to the Murfy icon texture, and opacity in the
second vector's Z component. 0x4605A0 writes the slot and 0x460600 draws nonzero slots; a later
zero-opacity write clears it. Where this came from: own analysis of Murfy's script and the executable.

Learn_10 node 44 formats its Lum and cage counts through procedures 243 and 430 and sends them
to screen-text slots 15 and 16 with procedure 505. Procedure 505 resolves IDs through the same text
table as function 158 and retains the third position component as the slot size (0x465A50). The
viewer draws these slots with the available Fix alphabet objects; its menu-slot layout is still
approximate. Dialogs and screen images are rasterized at viewport resolution using 640x480 reference
coordinates. Dialogs have a provisional four-reference-pixel left inset: 0x409500 places each glyph
at the pen plus half its advance, but the remaining observed bearing difference is not established.
Where this came from: own analysis of node 44's script, 0x465A50 and 0x409500, and user captures.

Kind 110 (0x4648B0) makes a type-0x11 particle whose two vectors are opposite screen corners;
0x460A10 draws it once through 0x429820 and 0x429670 as a black rectangle, with the supplied
opacity. The coordinates are percentages of the viewport. The alpha setter at 0x42A300 divides
the value by 255 and clamps it: 249 is nearly opaque. The draw path checks that the supplied game
material exists, but 0x429820 uses its own black material; the supplied material does not choose
the rectangle's colour or opacity. Scripts renew it while it is visible.
Where this came from: own analysis of the executable; no reference implementation was used.

**Text boxes fade themselves.** The text actor template (Fix 04/00 +0x15CA8) has its own AI
model (in Jail_10 at 0d/00 +0x5242C, 3 variables): behaviour 0 waits for custom bit 28, switches
transparency on (procedure 11(1)) and moves to behaviour 1, which raises var2 by
var1 × function 62 / 16 a frame up to var0, writing it with procedure 12; custom bit 29 starts
behaviour 2, which lowers it the same way and takes the actor out (139) at 0. The narrator
(Jail_10 node 6) sets bits 28 and 29 with procedure 174 on its event codes 10 and 2/3, and its
codes 300..399 set the speed (var1). So the renderer only has to apply the text actor's super
object transparency (draw flag 8 at +0x2C clear, level at +0x38). Own analysis of the scripts
(`ortool brain Jail_10 04/00+0x15CA8`).

Procedure 393 (0x470F20, shared with 392 and 394) evaluates one argument and calls 0x416D70
on the object at the calling actor's +0x1C. It writes mode 1 to +0x38, the low byte of the
argument to +0x39, zero to +0x3A, and floating-point zero to +0x3C. This selects a saved vertex
colour set: 0 means none, and other values are one-based. The intro logo's template selects set 1.
Where this came from: own analysis of the executable by GPT-6.1 Sol/Terra via Codex, checked in
the data; no reference implementation was used.

## Numbers

Over all 70 levels: 5,020 actors with a brain, 1,944 AI models, 15,679 behaviours, 2,151 reflexes,
6,920 macros, 37,845 scripts, 3,319,729 nodes and 47,915 variables. Learn_10: 82 actors with a brain
and 38 models; Rayman (node 84, from Fix) has 46 behaviours, 16 reflexes, 65 macros and 115
variables.

## Where this came from

- Own analysis of `Rayman2.exe` with capstone: the interpreter (0x480B90) and its handler tables,
  the behaviour runner (0x480D80, 0x480E00, 0x480ED0), the keyword and operator handlers, the
  macro runner (0x480220), variable access (0x4815F0). The structures were then confirmed against
  the data of all 70 levels (the tests in `tests/level_tests.cc`).
- Raymap was consulted for orientation (that actors have a brain, mind, AI model, behaviours, macros
  and designer variables); every offset and meaning above was confirmed in the exe and the data, and
  the names are our own.

**Taking an actor out: procedure 139** (0x467850 → 0x4062A0). Own analysis of the decompile
(0x4062A0, 0x406220, 0x405E50, 0x466CC0/0x481060, 0x466950, 0x418340), checked against the
`run4` recording. A generated actor (standard game +0x08 at or above 0x10000) frees its slot
(0x40C0C0). A placed actor leaves the world and is marked inactive (standard +0x29 bit 0x1),
and when its standard type (+0x14) is 1 it is reset as the level started it (0x405E50, mode 4):
its saved transform, both intelligences back to their initial behaviour (intelligence +0x14),
the designer variables whose reset level (declaration entry +0xC) is 4 or more from the initial
buffer (type 10: first byte cleared, second restored), and its 3D data's initial state and object
list. Learn_10's tablet tip (node 42, recorded actor 40) is such an actor: after each tip, and
after Murfy's first full scene, it is back at (7.414, 311.965, -6.993) in behaviour 0 and then
waits (behaviour 5) for Rayman to come near again. We keep type-1 actors in the world after the
reset; what re-activates them in the exe isn't traced yet. Only that one actor took this path in
our Learn_10 runs; the others procedure 139 removes are of type 0, 2, 3 or 5 and stay out.


## Handler census, second pass (2026-11-05)

Where this came from: own analysis of the local GOG executable's decompiled handlers and
small callees; descriptions and implementation are independently written. Addresses below
identify the observations, not source code to copy.

- Procedure 62 (0x472C40) takes a super object, zero-based draw bit, and mode 0/1/2
  (clear/set/toggle); it changes only super object +0x2C. Other modes leave it alone.
  Procedure 311 (0x46D8A0) instead changes +0x30, masking the shift to five bits;
  any nonzero third argument sets the bit.
- Procedures 334..339 (0x46E180, callees 0x4179C0..0x417A60) set/clear bits
  1, 2, 4, 8, 0x20, 0x40 of collision set +0x42. Only the argument's low byte matters.
- Procedure 439 (0x472020) stores its two arguments' low bytes at standard-game +0x2A/+0x2B.
- Procedures 264,265,267..269,271..273,275,277,293..295 (0x46C710) store a real at
  dynamics base +0x1C,+0x20,+0x154,+0x158,+0x15C,+0x1DC,+0x1E0,+0x1E4,
  +0x160,+0x164,+0x168,+0x16C,+0x170 respectively. Procedure 266 stores
  tan(degrees * pi/180) at +0x14. These are direct writes, with no clamping.
- Condition 69 (0x48A950, case 0x45) compares the named actor's current reflex with
  a behavior pointer. Condition 104 (0x48B6E0) checks the target's supporting actor
  (+0x284) when dynamics end flag 4 is set, otherwise checks whether the target is
  an immediate child of the named actor (children +8, siblings +0x14).

- Functions 126..132,137..138 (0x477300, callees 0x4170D0..0x417210): actor +0x18
  is a graph-path cursor (graph +0, current index +4, loop byte +8). Index 0 names the
  last node in the graph's forward list. 126 reads the index, 127 sets it (wrap/clamp),
  128 gives 0, 129 gives count-1, 130/131 advance/retreat without changing on failure,
  132 reads a waypoint by index, 137 finds an index by waypoint, 138 finds and selects it.
  An absent cursor/graph returns integer -1, including 132's absent-cursor case.
- Procedures 25/27/28 (0x4682B0; 0x483120/0x483340/0x4832B0) append an actor's super
  object, remove by byte index (255 = last), or remove the first matching actor.
  Procedures 32/33 retain a family's / model's actors; 36/37 remove those actors.
  Procedure 303 (0x46DA50) fills a list with the target's immediate actor children.
- Function 1 (0x47B830) reads the running actor's global position without an override.
  Functions 169..171 (0x474B60) read the midpoint of a kind-1/2/0 box, or vertex 0
  for sphere elements. No geometry returns zero.
- Procedure 146 (0x472600 -> 0x4249E0) clears dynamics base +0 bit 0x400000 for a nonzero
  argument, otherwise sets it. Procedure 150 (same handler -> 0x424B80) selects the
  nth (1-based) dynamics entry: list head +0x64, next +8, selected pointer +0x68;
  any index not found falls back to the head. Procedure 305 (0x46E3C0) sets/clears
  dynamics +8 bit 0x40000000 according to the argument's low byte.
- Procedure 270 (0x46C980) writes three real arguments to +0x154..0x15C. Procedures
  276/278 (0x46CA40) replace/add a vector at +0x184. The scalar/vector fields accept
  their real bits directly; unlike the byte-index helpers they do not coerce integers.
- Procedure 1 (0x467D90 -> 0x4949B0) writes a byte at standard-game +0x30;
  4/5 add/subtract a converted byte of health, bounded by maximum / zero
  (0x467EE0/0x467F40 -> 0x4949E0/0x494A30).
- Condition 124 (0x48BB70) returns menu-request byte 3 (truth as a condition).

- Procedures 307..309 (0x46BFE0, assembly checked at 0x46C01F) evaluate actor,
  zone index, then position. The index survives in EDI (the decompiler misleadingly
  prints the vector's low word). They translate kind-1/0/2 zones to put vertex 0
  or the first box corner at that position, keeping a box's extent. Procedure 420
  (0x471A90 -> 0x41E6C0) replaces kind-1 sphere radius. Ours invalidates the surface
  cache; native cached normals/bounds are not used by our zone tests.
- Functions 211/212/213 share 0x478AA0 with 210: local part position, local scale
  lengths and minus-Y direction. 213 takes a second argument, zero for local or
  nonzero for world. Verified both dispatch tables at 0x478D88 and 0x478DD8.
  Channel 255 returns zero and skips any remaining argument.
- Conditions 38..40 (0x48A6F0 -> 0x4831D0/0x483210/0x483260) ask whether a list
  contains the named actor / an actor of a model / an actor of a family.
- Procedure 340 (0x46E2A0 -> 0x417AA0) stores the low byte in collision +0x40.

- Condition 33 (0x48A430 -> 0x437A20): report +4 bit 0x10000 must be set;
  the super object at report +0xA4 (or its first actor ancestor via +0x1C) must name
  the actor argument. A zero report/object is false.
- Function 238 (0x47A660) computes a launch velocity from start to finish with an apex
  height above the higher endpoint, using the target's gravity. Negative height or
  zero gravity returns zero. Own analysis includes constants 0x49CCEC=-0.5 and
  0x49CCF0=4; the apparent integer conversion in the decompile is a float sign flip.
- Functions 178/179 (0x4750F0) return the displacement from a point to its closest
  point on a line (origin, direction) / segment (two endpoints). A line direction with
  all components below 0.0001 returns zero; a degenerate segment returns start-point.
- Functions 140..143 (0x476F20, 0x47F7A0..0x47F8C0, 0x487A80..0x487B90)
  query/change a directed link's capability (+0x10) or cost (+0x18). Capability modes
  0/2 OR, 1/3 replace, 4 remove, 5 zero. A missing link returns -1 (capability query: 0).
  Function 144 (0x477CC0) reads the matching graph node's capability +0x10.
  Procedure 400 (0x470D60 -> 0x47F920) restores every node's capability from +0x14
  and each link's capability/cost from +0x14/+0x1C.

- Procedure 80 (0x467770 -> 0x412040 -> 0x419990 -> 0x435DF0) reinstalls the
  current state's mechanics immediately, even when the mechanics pointer did not change.
- Condition 56 (0x48AE60) compares standard-game +0x18 with the frame number at
  0x5003E4 (incremented by 0x409DD0). 0x40A5C0 stamps that field before updating
  animation/brain/mechanics. Ours stamps at the beginning of the actor's tick too.

- More scalar speed forms share 0x46CE00: 183..187 impose world X/Y/Z/XY/XYZ;
  189..193 propose local X/Y/Z/XY/XYZ; 195..199 propose world X/Y/Z/XY/XYZ;
  202..206 write the third local speed; 208..212 set the third world-speed flags.
  Local forms clear the group's world bit; world forms retain it. All scalar values
  are stored as raw real bits. The 208..212 cases actually write +0x24..0x2C, despite
  setting the third group's flags (confirmed in the decompile; retained as observed).
  Procedures 281..284 write X/Y/Z/XYZ at +0x19C, setting 0x4000000..0x10000000;
  285..288 clear the corresponding bits without touching the stored vector.

- Functions 70..80 (0x47D190) work with four packed percentage bytes (type 0x27).
  75/76 construct four/three channels with numeric conversion and clamping to 0..100;
  77..80 extract a channel, capped at 100. 70 adds channels with saturation; the native
  helper 0x47D5D0 crosses the second input's middle bytes (also verified in assembly).
  71..74 use that same helper after byte truncation and shifting their scalar argument.
- Function 311 (0x488DC0 -> 0x42DE30) reads the vector at +0x10 of the secondary
  dynamics block, the pointer at [actor+8]+4; it is not the primary dynamics base.
  Procedure 364 (0x46FF00 -> 0x42DB20/0x42DE40) stores its two arguments shifted
  left 16 into actor +0x2C's block, words +0/+4. Procedure 262 (0x46C1D0) controls
  primary dynamics +8 bit 0x2000, like the neighboring flag setters.

- Function 121 (0x4770F0 -> 0x47F960) makes a shortest-cost directed path from
  start to finish. Only links sharing a bit with the target actor's capabilities
  (standard-game +0x1C, 0x494B60) participate. The executable uses an ordered open
  list: the first minimum wins, a strictly cheaper route updates a queued node,
  and a closed node is not revisited. The result is an owned path with cursor 0,
  no wrapping, copied node/link capabilities, and the number of waypoints returned.
  No route clears the existing path; absent cursor/graph returns 0 without changing it.

- Procedures 97/98/99/216 (0x468970 -> 0x419530) change the running actor's channel
  entry byte +0x10 (20-byte table at 3D data +0x90, count +0x94). They respectively
  give scripts control of one or the first N channels, or return one or all
  channels to animation control. 0xFFFF selects all for 97 and 99.
- Function 148 (0x477F90 -> 0x40FE50) returns the current state's animation frame count
  (u16 at the animation reference's start).
- Function 118 (0x477A80) returns the waypoint at the cheapest outgoing link sharing a
  capability bit with its mask; ties keep the earlier link. No match returns no waypoint.
- Procedure 395 (0x4713E0) changes a graph node's capability. Modes 2/3 first remove the
  mask / clear all graph nodes; 0/2 OR and 1/3 replace the selected node. Native mode 4
  falls through the clear case and clears the selected node entirely, as does mode 5.

- Functions 270..272 (0x47AE10), newly exposed by the census after implementing
  procedure 439, read standard-game +0x33/+0x2A/+0x2B as unsigned bytes. These pair
  with procedures 438/439, use the redirected actor, and return zero without standard data.

- The final path-enabled census exposed condition 107 and function 239. Conditions
  107/108 (0x48B7A0) test all/any bits between two values; 110/111 apply all/any to
  the target's standard-game capabilities +0x1C; 112 tests a low-byte bit number
  (0..31). Function 239 (0x47A150) reads the primary dynamics motion vector +0x54;
  without dynamics its native result is real zero.

- Procedure 82 (0x467770, case 0x46778D) clears the segment cast object-ignore mask;
  functions 198/199/201 restore it to 0x40 after casting. Own analysis of Rayman2.exe.
- Procedure 313 (0x46BD40, case 0x46BDFE) sets view width and height percentages,
  clamped to 0..100. Own analysis of Rayman2.exe.
- Procedure 315 (0x46BD40, case 0x46BE72) sets the view's raw base offsets.
  Own analysis of Rayman2.exe.
- Procedure 347 (0x46F830, case 0x46FA47) selects the analog movement actions.
  Own analysis of Rayman2.exe.
- Procedure 418 (0x471A50) reacquires the pads after a cutscene (pad state passes 0x42E1E0,
  0x42E220); ours reads the real key state every tick, so it does nothing. Own analysis of Rayman2.exe.

## Placing animation parts and testing zone contact (218, 19/20)

Procedure **218** (`0x46AB20`, argument branch `0x46AFF0`, position write
`0x46B846`, shared tail `0x46B8B4`) takes a vector, an unsigned-byte channel
number and flags. Channel 255 skips the remaining argument without evaluating it.
With the low byte zero, the vector is a point in the target actor's frame. A
nonzero byte means the point is already in world space. The chosen part keeps its global rotation
and scale and takes the new position. The exe stamps the part's super object
`+0x28`, rebuilds its local transform from its parent (`0x45C030`), refreshes
children (`0x45C170`) and sets 3D data `+0xFC` to 1. Missing parts do nothing;
this procedure does not move the actor or submit a dynamics displacement.

A script channel number is the animation channel's **ID**, the signed 16-bit
field at channel `+2`, rather than its index in the animation array. `0x41A400`
copies this ID into its cached channel records; `0x40F2C0` builds the 20-byte
entries at 3D data `+0x90` using those IDs and links parents using hierarchy
IDs. `0x41A610` reads channel `+2` again to select the table entry while posing.
Entry `+0` points to the transform-bearing super object. Entry `+4` is an
optional visible super object: show/hide (`0x4195A0`, procedures 102/103) prefers
that pointer and falls back to `+0`. Placement and position queries use `+0`
unconditionally. These are distinct operations, not contradictory field layouts.

The interpreter stores positions by actor and channel ID. The shared pose
resolver applies each placement in world space for the current tick and
composes descendants from the resulting matrix, even when the placed channel
is hidden. An explicitly placed child can override its inherited translation.
On a script-controlled channel, 218 also saves the equivalent parent-local
transform. That transform survives the next tick and follows the parent.
Reset or removal clears the channel's state.

Learn_31 node 8 stores a history of head positions and places channels 3..8 at
positions from 3, 6, 9, 12, 15 and 18 ticks earlier. Thus its six trailing segments
can follow a moving head independently of the bank animation. Rayman's own
scripts also use 218 with actor-local points for channels 2 and 3.

Conditions **19/20** (`0x489EE0`, branch `0x48A012`) take actor A, an unsigned-byte
zone/channel number, actor B and a 16-bit surface mask. `0x40D350` requests
collision **kind 2** from `0x40D290`: selector 0 (condition 19) reads A's
collision-set list using zone number minus one and A's global frame; selector 1
(condition 20) reads the channel number directly from A's `+0x90` table,
including channel zero. For selector 1, geometry may come from the fallback
entry at channel +0x8000 when the original part lacks type bits 0x18, but the
frame remains the original part's global matrix. `0x444790` selects the kind-2
geometry slot at `+8` (kind 0 is `+4`, kind 1 is `+0`, kind 3 is `+0xC`).

`0x40CFA0` requires B's standard-game `+0x29` bit 0x4, tests B's enabled kind-2
zones and collision-bearing active parts, and accepts an overlapping element
only if its collide-material surface flags contain every mask bit. Mask zero
ignores material flags. The element's game material leads through `+0xC` to
the collide material, whose flags are the u16 at `+2` (`0x42DB70`, `0x42DB30`,
`0x42DE00`, `0x42DDD0`). A missing zone or actor returns false. The mutual
custom-bit 0x8 / collision-set `+0x42` bit 0x40 exclusions belong to the sector
walk in `0x40CD30` (procedure 22); the direct two-actor `0x40D350` call does not
apply that walk's exclusions. Both conditions reuse our existing sphere/sphere,
sphere/box and box/box overlap helpers. Node 8's contact reflex uses condition 19 with zone
1 and mask 1, then sends Rayman collision events through procedures 232..234.

The pirate laser doors (Bast_20 node 8, Bast_22 node 41, card 222) test Rayman with
`var0 := actor 114: function_5(me)`: function 5 is the running actor's offset from the argument
actor, in the argument's axes, Y component (`0x47B8D0` -> `0x482C50`: self minus other, then the
other's inverse matrix), so var0 is Rayman's signed distance from the door's plane. Within 1
unit (and 5 of the door) they send event 2 with `procedure_233(100, 0, function_163() *
function_33(var0))`; function 163 is the door's -Y axis and 33 the sign, so the push points at the
plane whichever side Rayman is on. Rayman's hit reaction (behaviour 39, then 18) faces `-var69`
and slides along `var69`, so he slides into the beam. While his var78 says he is being hit, the
rule's other branch sets his mechanic stream instead: procedures 275 (priority, dynamics +0x160),
277 (factor, +0x164), 276 (speed, +0x184, here the door's -Y × -20 × the side, away from the
plane) and 260 (dynamics flag 0x800). That stream is what knocks him back in the real game (4 ticks
at 20 units/s, to 2.2 from the door; docs/formats/dynamics.md), so the event's push toward the beam
only adds a short slide back afterwards. Where this came from: own analysis of the scripts
(`ortool brain`), function 5 checked in the exe, the hit traced in an F10 recording and an r2live log.

### Animated part handlers in the PC scripts

The GOG survey counts call sites once per AI model per level. It covers all 70
DSB levels, including each scene model's behaviour rules, reflexes, schedules
and macros. Shared Fix models appear in each level. The scan is static and
covers models read by `read_brains` from the scene tree. A spawnable template
whose model has no actor in that tree falls outside this count. Run
`ortool brain "<game folder>" all` with `ORTOOL_HANDLER_USAGE=1` to repeat it.

| Handler | Sites | Levels | Where |
| --- | ---: | ---: | --- |
| Procedure 102 | 1555 | 70 | All 70 |
| Function 210 | 1019 | 70 | All 70 |
| Procedure 218 | 715 | 70 | All 70 |
| Procedure 103 | 511 | 70 | All 70 |
| Procedure 219 | 402 | 17 | Bast_10, Bast_20, Cask_30, Chase_10, Chase_22, Earth_10, GLob_20, Learn_31, Learn_40, Learn_60, Morb_10, Nave_20, Plum_00, Rodeo_10, Rodeo_40, Water_10, Whale_00 |
| Function 211 | 142 | 70 | All 70 |
| Procedure 97 | 113 | 16 | Bast_20, Bast_22, Earth_10, Earth_20, Earth_30, GLob_10, GLob_20, Helic_10, Learn_31, Mapmonde, Morb_10, Plum_00, Plum_10, Seat_10, Vulca_10, Water_10 |
| Procedure 158 | 18 | 13 | Bast_20, Bast_22, Cask_10, Cask_30, Morb_10, Plum_00, Plum_10, Rodeo_40, Seat_10, Seat_11, Vulca_10, Water_10, Whale_00 |
| Procedure 14 | 12 | 4 | Bast_10, Mine_10, Morb_20, Plum_20 |
| Procedure 16 | 10 | 5 | Mine_10, Morb_20, Plum_20, Seat_10, Seat_11 |
| Function 213 | 6 | 2 | Seat_10, Vulca_10 |
| Procedure 99 | 3 | 3 | Earth_20, Earth_30, Morb_20 |
| Procedure 219 world | 3 | 1 | Plum_00 |
| Procedure 221 | 3 | 2 | Plum_00, Seat_10 |
| Procedure 222 | 3 | 1 | Plum_00 |
| Procedure 223 | 2 | 1 | Seat_10 |
| Procedure 216 | 1 | 1 | Morb_10 |
| Procedure 217 | 1 | 1 | Seat_10 |
| Function 212 | 0 | 0 | None |
| Procedure 98 | 0 | 0 | None |
| Condition 11 | 0 | 0 | None |
| Condition 20 | 0 | 0 | None |

All 402 procedure 219 sites have a literal third argument. A nonzero low byte
adds the vector in world axes. A zero byte rotates and scales it by the **actor's**
transform before adding it to the part's current world position (`0x46B7E1`).
The three world-space sites are included in the 402 total.

The table-less pose resolves the channel and its parents from the animation
bank before applying the current overrides. Rendering, functions 210–213,
procedure 158 and part-attached collision queries share this composition.
Procedure 158 copies the source part's full world transform.

- Procedures 102 and 103 show and hide respectively (`0x468B10`, `0x4195A0`,
  `0x419580`). The table's initial +0x11 byte is 1 (`0x4194D0`). Procedure 102
  writes 1 and clears super-object flag 0x2 among others, allowing the part to
  draw. 103 writes 0 and sets the flag. The channel's transform remains available
  to descendants and scripts.
- Procedure 14 (`0x472450`) selects whether the part uses transparency. Turning
  it off also releases the explicit opacity set by procedure 16. Procedure 16
  sets opacity on a 0–255 scale. `0x40E0D0` also applies the animated object
  choice's opacity when the actor's draw flags carry 0x8. The renderer uses the
  resulting part's opacity in its blended pass.
- Procedure 217 aims the part's minus-Y axis (`0x46B3D6`). Procedures 221,
  222 and 223 turn it about its own X, Y or Z axis (`0x46B240`). The interpreter
  stores those edits in parent-local space. An unlocked edit lasts through the
  current script tick. The script-controlled local transform survives across
  frames until the channel returns to animation control.
- The byte at entry +0x10 is a transform write gate. `0x41A610` skips the
  keyframe's local-matrix write when it is nonzero, while `0x40E0D0` still
  updates the chosen object, its visibility and its opacity. The table-less
  implementation keeps the local transform and continues sampling that object
  data and the hierarchy.
- Condition 11 (`0x489D60` → `0x40D7A0` → `0x40D290`) tests the other actor's
  origin in kind-0 geometry in the part's frame. Condition 20
  (`0x489EE0` → `0x40D350` → `0x40D290`) tests overlap and the requested
  material flags against kind-2 geometry. Geometry comes from the selected
  physical object in the active object list. If the companion channel at
  index +0x8000 supplies it, the requested channel still supplies the frame.

Sources are our own reading of the PC executable's disassembly and Ghidra
exports at the addresses above, plus counts from the installed GOG script data.
The layout and semantics were reimplemented in OpenRayman. No executable code
was copied.

**Where this came from (animated part handlers):**

Own reading of the Ghidra exports of Rayman2.exe at `0x46AB20`, `0x489EE0`,
`0x40D350`, `0x40D290`, `0x40CFA0`, `0x40CD30`, `0x4195A0`, `0x4194B0`,
`0x4194C0`, `0x42DE30`, `0x444790`, `0x41A400`, `0x40F2C0`, `0x41A610` and
`0x40E0D0`, prompted by a DeepSeek reading in `build/helpers/learn31_missing.md`.
The pointer distinction and ID mapping were checked independently against those
functions, and behavior was checked with synthetic tests and the real Learn_31
scripts (six distinct current-tick positions for channels 3..8). No decompiled
code copied. Codex, 2026-11-07.


## Procedure 79: return after the death animation

Procedures **79..82** share **0x467770**, as confirmed directly from the procedure
table at **0x4A43E0** (8-byte entries). They are unrelated to conditions 79..102
at `0x48B380`. The previously implemented siblings retain their meanings:
**80** reinstalls current-state mechanics; **81** resets the running intelligence's
schedule/actions and stops/restarts its script; **82** clears the cast ignore mask.

**79** calls **0x406490**: reset the saved player/camera return transforms to
identity (`0x4447E0`), clear the saved-placement byte at **0x500FAB**, stop the
sound playback group (`0x453080`), and request game mode **8** (`0x404BF0`).
It does not change behaviour, clear a dynamics flag, or interrupt the current
script. Our handler records a return request and asks the host to clear sound effects.
The adaptive theme continues through the return.
The next game step consumes the return before running another frame of actors.

The return path is chosen by **0x403150**, which checks the main actor's
current hit points (`standard + 0x21`):

- **Mode 4 (health remaining, `0x403150 -> 0x406600`)**: checkpoint return.
  **0x406620** resets standard types 0/1/2 and present types 3/5; absent types
  3/5 and other types retain their absence (routed to `0x405F00`). Eligible
  actors regain their initial placement, brain behaviours, reset-level-4
  variables, state, draw flags and opacity; persistent variables and
  custom-bit-31 health survive.
- **Mode 2 (0 HP, `0x403150 -> 0x4032A0 -> 0x406470 -> 0x406310(2)`)**: full
  level restart from the start. **0x4032A0** resets the saved player/camera
  return transforms (`0x4447E0` on `0x50058C` and `0x5005E4`) and clears
  `0x500FAB = 0` so temporary checkpoint placements are discarded, releases
  generated actors (`0x40C200`), unparents children (`0x40B0E0`), restores the
  `0x10` snapshot (`0x449E80(0x10)`), calls `0x406470 -> 0x406310(2)`, resets
  screen objects (`0x45B940`), clears the active sector (`0x500FB0 = 0`), and
  restarts the clock (`0x409D40`). Unlike mode 4, **0x406620** case 2 runs
  **0x405E50(actor, 2)** on **every** placed actor type regardless of its
  removed bit (`standard + 0x29` bit `0x1`):
  - **3D data (`0x418340`, slot 0 at `0x49F4D8`)**: cases 2/3/4 restore draw
    flags (`+0xE4 -> +0xE8` and `so + 0x2C`), opacity (`+0x102 -> so + 0x38`),
    think divider (`+0xFF = 0xFF`), initial object list (`+0x10 -> +0x0C`),
    and initial state (`+0x00`).
  - **Standard (`0x4132A0`, slot 1)**: clears `+0x18`, restores `+0x24 = +0x2C`,
    and restores `+0x21 = +0x30` unless custom bit 31 (`0x80000000`) is set.
    Case 2 clears removed bit `0x1`, sets activable bit `0x2`, and at the end
    (`mode == 1 || mode == 2`) copies the low 3 bits of `standard + 0x32`
    (snapshotted by `0x4135A0` and already stored in SNA data) back into
    `standard + 0x29`. Because Rayman carries custom bit 31, his `+0x21` stays
    `0` across the reset until his initial behaviour 0 checks `!function 43`
    and restores HP via `procedure 2`.
  - **Brain (`0x417F40`, slot 3)**: clears `brain + 8` and calls
    `0x466D30(mind, 2)` -> `0x466CC0` / `0x466D20` (reset intelligences) and
    `0x466950(mind, 2)` (reset variables with reset level `>= 2`). Level-0
    variables survive (e.g. `Ski_10` node 9's collected-Lum bit array `var42`
    and remaining count `var43`), so a collected yellow Lum restarts in
    behaviour 0, hits its `function 248` guard and calls `procedure 139(me)`
    again, while a collected type-3 red Lum has no persistent flag and
    reappears.

In both modes, **0x412F20 -> 0x435B70/0x435AC0** clears transient dynamics
while retaining the block kind/contact allocation. Generated actors and
movement/animation caches are cleared, then sector activation is rebuilt at
the restored position, even when the checkpoint is in the same sector as the
death (Learn_31 checkpoint node 25). The return also restarts the level clock.
Before the actor reset, 0x403150 calls 0x409D40, which starts a new timer
sample for 0x5003EC and initializes the frame counter at 0x5003E4 to 1.
0x409DD0 advances both. OpenRayman uses its fresh-level tick sequence (first
simulated tick at 16 ms, frame 1). We invalidate actor update stamps and reset
transient particles and emitter deadlines so timestamps from the previous
attempt cannot suppress updates or leave effects alive on the new clock.

Where this came from (mode 2 vs mode 4, 2026-12-20): own analysis of the local
GOG `Rayman2.exe` decompilation and disassembly at `0x403150`, `0x4032A0`,
`0x406470`, `0x406310`, `0x406600`, `0x406620`, `0x405E50`, the `0x49F4D8`
callback table (`0x418340`, `0x4132A0`, `0x4135A0`, `0x412F20`, `0x417F40`),
`0x466D30`, `0x466CC0` and `0x466950`, confirmed against `Ski_10` SNA
`standard` blocks (`node 39`, `node 10`, Rayman) and synthetic + real-data
`Ski_10` tests. No executable code was copied.

Pending meta-action 0 waits survive on actors excluded from the mode-4 reset.
The new clock must reach the old absolute deadline, so such a wait can last longer
after a death. Own analysis of the GOG executable (2026-12-14) shows 0x403150
restarts the clock before 0x406600 calls 0x406310 and 0x406620. For excluded
actors the latter selects 0x405F00. Its brain callback (table 0x49F4DC, fourth
entry at stride 0x18) is 0x418060, which only validates pointers. Neither it nor
0x409D40 adjusts script scratch. Meta-action 0 (table 0x4A6418) stores clock plus
duration in slot zero at 0x48CDC0. The check at 0x48CE00 compares 0x5003EC
directly against that slot (verified by disassembly).

### Ski_60 tow and return (card #242)

Node 24 (Ssssam) starts node 23 (the rider). Procedure 83 gives the rider control,
and macro 16 keeps the original player object (node 50) three units above the
snake. Track node 23 for the visible ride. Its opening behaviours are 1, 2, 9 and
3. Behaviour 10 hands control back to node 50 for death. The recorder reports a
level load whenever the main object changes **or** the clock rolls back. The
handoff alone is insufficient evidence of a disk reload.

Where this came from (2026-12-14): own analysis of the GOG executable at the
addresses above, Ski_60 scripts via ortool brain, and ski10_ride session, actors,
rayman and rayman_frames logs. L4 enters behaviour 10 at 4689 ms near the pole
(Y -4934.906). L7 does so at 5376 ms near the bomb (Y -4957.797, actor 19 in
that recording, scene node 43). L6 and L9 show the zero clock, then L7 and L10
show the rider again at 32 ms. The real-data test drives the bomb approach
without steering and places the rider at the L4 approach for the pole check.
It also checks steering and jumping after repeated returns.

#### Falling off: the tick between rider and Rayman (2026-12-25)

While towed, Rayman waits as a passenger: normal behaviour 10, reflex 1, var9 = 100. The rider's
behaviour 10 makes him the player again and gives him behaviour 9 with var8 = 2 (fall). Reflexes
run before behaviours, so on the next tick reflex 1 still answers. If he is hit in that tick
(Ski_10's piranha, node 19, bites whoever is the player), macro 16 sends him to behaviour 14,
which returns him to behaviour 10 because var9 is still 100 and the hit's kind is below 50. No
one takes him out of it: he hangs in the air for good. `add_tow_fall` gives him behaviour 9 again.

Where this came from: own analysis of both levels' scripts (`ortool brain`), two of our own F10
recordings of the hang, and a headless replay that hits the tick (Left held 8 ticks before the fish).

#### Steering, tow path and ramps (card #242 follow-up, 2026-12-14)

The rider actor (`Ski_10` node 24, `Ski_60` node 23) and Ssssam (`Ski_10` node 18,
`Ski_60` node 24) run identical steering and tow scripts across both levels:
- **Tow pull**: Ssssam follows waypoints along the river (`var5` ~30 units/s, rising
  towards ~40 units/s during crouch/boost behaviour 7) with a periodic `every 4 frames`
  lateral wiggle (`var13`). The rider stays ~14 units behind Ssssam via `procedure_346`
  (`0x46E450`) and `procedure_165` (`0x46AB20`).
- **Steering**: holding Left/Right ramps the keyboard stick (`-39, -63, -78, -87, -92,
  -95, -97`) and turns the rider up to ~`3.1°/tick` into a lateral swing; releasing
  auto-returns at ~`0.72°/tick`. Against `ski10_ride_full\rayman_frames.txt` on the
  straight stretch (`rt=66..123`) and 7-tick Left turn (`rt=124..130`), our yaw matches
  within `0.10°–0.20°` (`23.74°` vs `23.64°`), velocity within `0.1` units/s (`(+10.82,
  -25.43)` vs `(+10.76, -25.41)`), and horizontal position within `0.07–0.09` units.
- **Rope snag (`Ssssam macro 0`)**: tests line-of-sight to the rider (`condition_54` +
  `function_198`); when obstructed it pulls the rider's yaw with `procedure_165(-30 * sign)`
  and `procedure_433`.
- **Ramps (`beh 4 -> beh 1`)**: the rider carries complex dynamics (`end_flags = 0x1006007`,
  `flags = 0x686` on ramps/airborne) with Zone 0 sphere radius `1.2`, centre `(-0.05, -0.4,
  1.1)`. Routing complex blocks without `flags & 0x70` through `0x437E60` swept-sphere
  dynamics (see `docs/formats/dynamics.md`) resolves both `Ski_10` ramps (`rt=259..264`
  and `rt=805..814`, matching launch velocities `(+25.34, +43.10, +23.00)` vs `(+25.16,
  +43.21, +23.00)` and completing the full 1,500-tick ride within `0.08–0.98` units except
  a transient `2.72`-unit offset after Ramp 1) and `Ski_60` L10's double-ramp / wall-bounce
  sequence (`tk=514..676`).

Where this came from (2026-12-14): own analysis of `Ski_10`/`Ski_60` scripts (`ortool brain`),
`Rayman2.exe` Ghidra decompilation (`0x46E450`, `0x46AB20`, `0x46A890`, `0x4329B0`,
`0x431AD0`, `0x437E60`), and real-game logs `H:\r2export\live\ski10_ride_full\rayman_frames.txt`
and `H:\r2export\live\ski10_ride\rayman_frames.txt`.

Bast_20's piranha capture illustrates why this matters: held behaviour 9/10 is
followed by event 50's death/return behaviour **21**. Its finished animation runs
macro 7, which requests procedure 79 while health remains. Without the return,
Rayman and the fish remain in their terminal/capture loops. The full kill chain,
including the separate collision-sector error that prevented ordinary falls,
is recorded in [collision.md](collision.md#bast_20-piranhas-falling-through-the-pond-capture-and-return).

**Where this came from (Bast_20 piranha handlers):**

Own reading of the local GOG Rayman2.exe at the table and addresses above, plus
`0x4132A0`, `0x418340` and the installed Rayman/Bast_20 scripts. The helper's
suggested `0x48B380` address was checked and rejected. Verified with synthetic
procedure/query tests and real Bast_20 capture, fall, rim-walk and return tests.
No decompiled code copied. Codex, 2026-11-07.


## Waypoint selection and script loops (114–117, 76–78)

Functions 114–117 share `0x477630`. Each takes a graph and visibility flag;
115 and 117 then take a capability mask and two excluded waypoints. Functions
116 and 117 take a direction vector as the last argument. The first two select
the nearest waypoint; the latter two select the largest dot product of the
direction and the normalized displacement from the target actor. The mask must
be entirely present in the graph node. Ties keep the earlier node, subject to
the native -1 score sentinel. A null graph gives a null waypoint.

For a nonzero visibility flag the native `0x45D8F0` walks the target actor's
current sector hierarchy and tests its collision objects. The current engine
uses sector-scoped static collision triangles for this query; it does not yet
represent every native hierarchy element, notably collision spheres and boxes.

Procedures 76, 77 and 78 share the same loop stack: 76 starts a counted loop,
77 repeats or pops it, and 78 exits the requested enclosing level. Bast_20's
node 89 uses 78 to stop processing dialog cues. Separate stacks let it overwrite
the 99 activation message to node 90 before the controller could read it.

**Where this came from (waypoint and loop-stack handlers):**

Own reading of Rayman2.exe at `0x477630`, `0x480050`, `0x45D8F0`, `0x48EE70`,
`0x472E90`, `0x472F00`, and `0x472F30`; the directional displacement was also
checked in the machine instructions at `0x477963`. Verified against synthetic
handler tests and Bast_20 dialog and projectile traces. No decompiled code copied.

## Hall of Doors: selected player and entry context (card 39, 2026-11-14)

A level's player is **not necessarily Fix Rayman**. The loader at 0x403730 reads a separate
super-object pointer into 0x500578 after the world lists and the 0xC30-byte global block.
It is at +0xCA0 relative to the start of the four world roots in the GPT stream. Mapmonde
selects scene node 90 (05/02 +0x5E4E4), its glowing selection Lum. Fix Rayman is node 4;
node 28 is the visible Rayman who walks and jumps between doors. The camera targets the
selection actor. Wake regions and far-distance tests must use the selected player too.
Using the first Fix placement left most of the Hall asleep.

Procedures 343/344 (0x46BB10, global bytes at 0x500FA4) carry an entry pair across level
loads. These are script identifiers, not indices into Game.dsb. Learn_10's completed exit
supplies **3,1**: the first door has pair 3,0, and the Fairy Glade door has pair 3,1. The
Hall controller (node 5) reads the pair, clears the pending request, sets bit 960, then
waits for the 22 door actors to initialize. Each door checks its metadata against that
pair before setting its availability bit **960 + door index**. It filters its links to
unavailable neighbours. Thus completion unlocks the next door through data, without a
host-side level/unlock table. The player initially selects the Woods door (identifier 3).
Down moves to the Fairy Glade; A makes Rayman jump in. The Fairy Glade door requests
`Learn_30`. Entry 10,0 selects that door on return; it does not itself unlock it, so its
existing story bit 961 must survive the load.

The first visit's Murfy is node 77. Once Rayman reaches the Fairy Glade it flies into
place and explains the Hall in six pages. Space advances them. While it talks, selection
input (node 90 var7) is disabled; completing the pages sets story bit 989 and restores it.
On later visits the nearby help message uses the same actor without replaying the tutorial.
Level names and collection counts are screen-text slots 15..17, written by the selection
actor's own scripts. Locked doors never become candidates for directional selection.

OpenRayman carries the entry bytes and registered general progress between script-requested
loads. Registered level progress is retained in memory for visited levels. A selected save
seeds the session once; loading a new level no longer rereads its old general progress over
new story bits. This is session persistence, not writing save files. The initial command-line
start presets apply only to the initial load. A diagnostic `--entry level,reason` (ortool:
`ORTOOL_ENTRY=level,reason`) supplies procedure 343's pair when starting directly in a hub.

Newly reached handlers:

- 405/406, 0x471020 -> 0x40FD30: evaluate the target actor and seek its current animation to a
  signed frame (405), or a random frame (406). Clamp to the animation bounds; 0x8000 on 405
  means frame zero, whereas 406 passes the random sentinel directly. Reset finished/event
  traversal state and rebase elapsed playback time. This lets the Hall's pose initialization
  match its scripts.
- 426/427, 0x471E40 -> 0x4536D0/0x453700 -> 0x4580B0/0x458110: suspend existing sound voices
  and release their suspension group. Later voices continue playing; nested groups retain
  earlier suspensions. This is separate from pausing the entire audio device.

When simulating `--time` without drawing intermediate frames, the engine must still update
visibility every tick. A sector wake sets custom bit 12; a visibility-gated portal otherwise
stops after setting custom bit 13 and never hands off to the next level. ortool clears the
visibility bit on active actors by default. Set `ORTOOL_VISIBILITY=1` for the 4:3 game-camera
frustum during headless runs.

**Where this came from (visibility pass and Mapmonde):**

Own independent analysis of the installed GOG Rayman2.exe loader 0x403730; handlers
0x46BB10, 0x471020, 0x40FD30, 0x471E40, 0x4536D0, 0x453700, 0x4580B0 and 0x458110;
Mapmonde GPT and nodes 5, 7..27, 28, 77 and 90, printed with ortool. No executable code
was copied. Cross-checked against the user's read-only `H:\r2export\live\run3` recording:
Mapmonde loads with Learn_10 completed, sets 960 at game clock 49, 961 at 65, and 989 when
the tutorial finishes at 13796. run3 stops in the Hall: it does **not** record a Fairy Glade
exit. That exit is verified independently by the installed scripts, a headless integration
test, and an engine screenshot after loading Learn_30. Exact visual timing and audio parity
still require comparison in interactive play.

Procedure 346 (`0x46E450`) mode 2 maps movement onto the controlled actor's X and Z
axes. Its vertical sign and weighting come from the dot product of the camera's Z axis
and the actor's Z axis; the horizontal weighting uses their X axes. The climb script
uses the result as its proposed speed. Using the camera's Y axis for the vertical dot
can reverse the speed as the camera turns.

Where this came from: own reading of Rayman2.exe at `0x46E450`, compared with Rayman's
behaviour 27 and the Bast_20 and Learn_31 recordings, 2026-11-16.

## Learn_30 oxygen sources (card 135)

Node 58 at (-70.6005,241.001,-25.501) is a **repeatable oxygen source**, not a
consumable Lum. Its model (0d/01 +0x8C34), behaviour 1 rule at +0x8F20, tests
`main actor: function_10(me) < var1`. Function 10 (0x47B480) measures world
bounding-sphere-centre distance; var1 is 4 for this actor and node 57 nearby.
No zone overlap, sector test or collision triangle participates in collection.

Node 58 has var0=4: while in reach it calls procedure 382(50), emits particles
every four frames, and plays the entry sound once using var4 as a latch. It
explicitly skips procedure 139 (0x467850, actor removal) for variant 4. Leaving
reach clears var4, so returning plays the sound again. Node 57 has var0=3 and
adds 50 once before removing itself. Procedure 382 (0x470770) adds to global
0x4E9308, capped by 0x4E930C: Rayman's oxygen gauge. This visual persistence is
the level's intended script behavior and needs no collection-radius change.

Where this came from: installed Learn_30 scripts and initial variables via
`ortool brain/run`; own analysis of Rayman2.exe at 0x47B480 and 0x470770.
`rec_20261116_211316` shows node 58 active throughout, with Rayman passing
within 1.157 units at clock 84133. A real-data test at that recorded position
pins gauge increments 0 -> 50 -> 100, leaving and returning -> 150, source
persistence and var4 reset, and node 57's single refill -> 200 with removal.

## Checkpoint return procedure 92

Procedure 92 (`0x467C60` -> `0x4064D0`) evaluates player and camera marker actors. Their current transforms temporarily replace the corresponding reset transforms; a null marker leaves that reset transform unchanged. It stops the sound group and requests mode 8. After the mode-4 world reset, `0x403150` restores the original saved reset transforms. OpenRayman snapshots the marker placements when called and applies them to the next reset; procedure 79 clears any pending markers. This implements the return operation, but does not establish that every deadly-water or pit route reaches it.

**Where this came from (procedure 92 return markers):**

Own reading of Rayman2.exe at `0x467C60`, `0x4064D0`, `0x406490` and `0x403150`, and Rayman's macro 7 in the installed level scripts. No executable code was copied. A synthetic test checks argument handling and snapshot values; a complete playing-state hazard reproduction remains open.

Learn_30 nodes 35 and 36 set controller node 6's var29 to themselves when Rayman enters their zones. Rayman's macro 7 passes this marker to procedure 92 after the death animation. A real-level test sets node 35 as the marker, drops Rayman onto node 155's `0x4400` water at (-19.467, 194.857, -5), and verifies loss of two health and return to the marker; it also checks the no-marker return to the entry. The test assigns the marker directly and does not verify walking through its zone or the fade.


### Additional script globals

Where this came from: own reading of the executable decompilation, guided by the helper notes; no executable code copied. These globals are retained by the interpreter; their host audio, rendering, movement and level-selection effects are not yet connected.

- Procedure 152 (0x46BC60 case 0x98): set channel 1 volume, unsigned-clamped to 127.
- Procedure 153 (0x46BC60 case 0x99): set channel 0 volume, unsigned-clamped to 127.
- Procedure 502 (0x47F560): store the scripted-camera byte.
- Procedure 357 (0x46FE40): clamp and store the display offset as a fraction.
- Procedure 296 (0x46DE50): store the stationary-speed threshold.
- Procedure 513 (0x4730E0 case 0x201): store the random-level selection byte.
- Function 257 (0x47ABA0 case 0x101): read channel 0 volume.
- Function 263 (0x47AD10): read the display offset as an integer percentage.


### Batch 23 handlers

Where this came from: own reading of the executable at the addresses shown, guided by the helper notes. No executable code copied. Display enumeration, applying mode changes and saving the display profile are not connected to the host.

- Procedure 91 (0x467970 case 0x5B): invalidate the actor's current frame stamp and its tree's matrix stamps.
- Procedure 342 (0x46E2A0 case 0x156): set the animation limit and reset its signed counter when reached.
- Procedure 437 (0x46FBC0): extend the analog calibration window to the current axis values.
- Procedure 349 (0x46F830 case 0x15D): write packed analog calibration values to variables.
- Procedure 219 (0x46AB20 case 0xDB): move an animation part relative to its position.
- Procedure 158 (0x46AB20 case 0x9E): copy another actor's part world matrix to the receiver.
  The executable rebuilds the receiver's local transform through 0x45C030 and hands the
  displacement to dynamics through 0x4329B0. Bast_20's carry macro on node 13 uses this
  procedure with Rayman's channel 14, then turns the barrel with procedure 163. OpenRayman
  samples the same fractional animation pose as function 210 when the part table is absent.
  The handler and call sites come from our executable analysis and the Bast_20 script dump.
- Procedure 231 (0x46AB20 case 0xE7): set an animation part's scale.
- Procedure 356 (0x46FE00): queue a display-mode request.
- Function 64 (0x47CBF0): read an analog input value as an integer.
- Function 112 (0x476960 case 0x70): select a target with fixed cone limits.
- Function 260 (0x47AC50): find the current display-mode slot.
- Function 261 (0x47AC70): request display-profile persistence and return success.
- Function 262 (0x47AC90): read a display-mode availability byte.
- Function 264 (0x47ACD0): format an enumerated display mode in the shared text buffer.
- Function 284 (0x488590 case 0x11C): read the selected camera offset vector.
- Function 285 (0x488590 case 0x11D): read the selected camera aim vector.
- Function 286 (0x4886A0 case 0x11E): read selected minimum camera distance.
- Function 287 (0x4886A0 case 0x11F): read selected maximum camera distance.
- Function 292 (0x4886A0 case 0x124): read selected camera pitch parameter.
- Condition 15 (0x489EE0 case 0x0F): test two collision zones for overlap.
- Condition 146 (0x4894D0 case 0x92): test the selected camera block's fixed-position flag.
- Condition 71 (0x48A950 case 0x47): test whether a state transition is permitted.

Condition 54 (0x48ACE0 -> 0x48ABF0 -> 0x45D8F0/0x48EE70) evaluates the target and argument's offset world positions and checks the target sector, the argument sector, and the target sector's drawn-with list. Actor children are skipped; collision material flags 0xC000 are ignored and triangles are one-sided. OpenRayman queries its sector-tagged static triangles; static sphere and box primitives are not represented in this world cast, so those can be missed. Own reading of these executable routines and 0x482A00 / 0x4914D0; no executable code copied.

Function 313 (0x488E20) returns the camera object's world position when its recovery request byte is clear. When set, it backs up the camera block and searches for a recovery candidate, clearing the request on success. OpenRayman reuses its approximate camera obstacle search; its collision and sector limitations are described in camera.md. Own analysis of 0x488E20, 0x486EA0 and the existing camera solve.

Procedure 135 (0x4697D0 -> 0x432EE0) integrates the argument as degrees per second and rotates the dynamics matrix at +0xD0 unless end flag 0x80 is set, preserving translation. Flag 8 chooses the world-Z branch; otherwise the rotation is composed in local axes. OpenRayman also publishes the result to the actor transform because its mechanics does not otherwise hand off the dynamics matrix. This handoff is an approximation pending a matched movement replay. Own analysis of 0x4697D0, 0x432EE0, 0x4454A0 and 0x43E870.


Procedures 301 and 302 (0x46DA50; 0x43DA30/0x43DA60) attach and release the
target actor. Kind-1 dynamics store the carrier at +0x284 and latch bit
0x40000000 at +0x08; a second attach leaves the existing carrier intact.
Procedure 304 (0x467970 case 0x130) changes the running actor's moving byte
(+0x28), releasing actor children when the previous byte was nonzero.
OpenRayman keeps explicit relationships separately from collision supports because
its renderer and mechanics use world placements. It does not yet reproduce all
super-object sibling links or native mutable traversal. Own analysis of the
local executable decompilation, 2026-11-18.

### Bast_20 timed Lum trail (#296)

The five tunnel Lums are scene nodes 55, 57, 58, 59 and 60. The sector wake pass schedules
them, and their distance flag (custom 0x80000) defers the init rule until Rayman gets closer.
At the reported camera coordinates the headless run schedules all five but the first Lum stays
in its saved animation 276. From the next point in the tunnel it selects state 2 (animation 278).
Controller node 56
links the five actors through its variable array. Each pickup increments its counter (variable 5).
The first pickup makes the controller enable the other Lums' kind-9 particle bursts and start the
clock on the camera actor. It requests bank 140 event 0 (`TITAC2.WAV`, resource +0x30 is 1).
Five pickups trigger the completion sound. After 8 seconds, the timeout path instead spawns a
burst at each remaining Lum and removes it. Both paths send bank 140 event 1 to stop the clock.

Own analysis of the GOG level scripts and bank data using `ortool brain`, `ortool bank` and
`ortool run` with Rayman placed at the tunnel approach and pickup positions. The headless run
confirms the state changes, clock requests, completion and timeout. The rendered appearance and
audible clock still need a gameplay comparison.

The chosen state is a small animated sprite by design in the installed
scripts. Animation 278 has one channel, object 12 of the Fix Lum object list,
which points to physical object `05/01+0x65F440`. Its only element is a
four-frame sprite starting with `gra01r_my_ad.tga`. The saved animation 276
uses four parts, including the wing mesh. The second screenshot
`Bast_20_20261119_210510.bmp` therefore establishes the reported appearance
but does not identify which state is playing. Source: the GOG data inspected
with `ortool anim`, `ortool peek` and `ortool mesh`.

## Level names with an entrance

Procedures 86 and 87 (0x467970 -> 0x4054D0) take a level name that may carry an entrance: `rodeo_40$01`,
`Plum_00$01$00`. The name ends at the first `$`; then come a number and an optional part (0 without one).

- **Another level** is loaded by its plain name, and Rayman starts at that level's ordinary start. The
  numbers are remembered at 0x50063C (0x404D00: the first one only if the word wasn't 0 before) and
  function 69 returns the first (0x47CC30, case 0x45).
- **The running level** isn't loaded again. If the number differs from the remembered one, the entrance is
  looked up in the level's list ([gpt.md](gpt.md#level-gpt-header)) and the main actor moves there at once.
  It also becomes his start (3D data +0x18), so a death brings him back there. He is reset with mode 3,
  which leaves his health and custom bits alone, and the camera starts over 2 units behind him and 2 up. An
  entrance the level doesn't have does nothing (`morb_10$02$01`).

Own analysis of the executable. Checked against a recording of the real game (Rodeo_40's exit to `$02`,
2026-12-26): Rayman and the camera land on the same coordinates, and the level's clock runs on.
