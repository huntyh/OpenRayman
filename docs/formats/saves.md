# Saves

OpenRayman saves can be restored in game mode with `--save <slot>` (1 to 999, like the menu's slots).
Without a save, a plain Learn_10 launch is a first visit. Explicit `--start portal` still uses
the interim revisit snapshot. Scripted writing
(functions 90/93/95, card #24) now drives the original success and failure screens.

## Files and loading

Each slot has `General.sav` and level files such as `Learn_10_0.sav`. The final number is the
level variant returned in the upper half of 0x404DB0 (0x410450), not the user slot number; the
installed files all use variant 0. OpenRayman currently loads variant 0 only. `--save` chooses
`Slot1..3` under OpenRayman?s save root. A missing general
file, invalid slot, checksum failure or registry-size mismatch is an error. A missing level
file leaves that level's initial state. `HiddenSlot` is not a selectable user slot.

0x403730 reads level and general files separately (0x410450, 0x410410), applies the registered
values (0x449E80), then refreshes activity (0x406340). OpenRayman restores the bytes before the
first script tick and adjusts type-5 activity. With a slot selected, neither the revisit snapshot
nor first-visit hand-over runs. Explicit `--story-bits` overrides run after restoration. The slot
seeds the initial load. Script-requested level changes carry registered general progress and
retain registered state for visited levels in memory; they do not reread the initial slot over
new progress. Function 90 writes the general registry and visited levels to the active slot.

On Windows the root is `%APPDATA%\OpenRayman\OpenRayman\SaveGame`. A `portable.txt` beside the executable selects its `SaveGame` folder; `OPENRAYMAN_SAVE_DIR` overrides either location. The game?s own saves are never used by default. `ortool mksave <level> <slot> [--story-bits a,b,...]` writes a synthetic revisit state and refuses destinations inside the game folder.

## Registry order

0x4062F0 initializes the dynamic subtree, children before parent (0x406620), then the always list
in forward order (0x40BC30). Registration order is **not Fix header order**. 0x466BD0 walks variable
declarations in increasing index order. Flag 0x80 selects current general values, 0x200 current
level values; 0x40/0x100 select registration snapshots. 0x44A0F0 adds load-group flags 4/8.
0x44A240 **prepends ordinary entries but appends packed bits** (storage type 0x8000).

Arrays register elements in increasing order, so they appear reversed in the file. Their eight-byte
runtime header is not saved. Non-vector elements occupy four-byte runtime slots, even if their
saved scalar width is smaller. `read_save_registry` reconstructs the list from declarations, the
dynamic tree and always actors; every entry identifies its actor, variable/element or standard
field, file offset and size. Unsupported flagged types, including pointers, fail explicitly;
none occur in the installed general/level registries checked here.

## General.sav: all 196 bytes matched

The global controller is **scene node 6** in Learn_10, Fix header index 2; Rayman is scene node 84,
Fix header index 0. Earlier notes called node 6 "Fix actor 6". All entries below carry 0x80.
Types 0 and 2 are signed/unsigned bytes; type 5 is signed 32-bit integer.

| Offset | Bytes | Destination |
| --- | --- | --- |
| 0 | 1 | Rayman standard game +0x23 (meaning not yet identified) |
| 1 | 1 | Rayman standard game +0x22 (maximum hit points) |
| 2 | 1 | Rayman standard game +0x21 (hit points) |
| 3 | 4 | Global controller var67, type 5 |
| 7 | 1 | Global controller var50, type 0 |
| 8 | 1 | Global controller var49, type 0 |
| 9 | 1 | Global controller var46, type 2 |
| 10 | 1 | Global controller var45, type 2 |
| 11 | 180 | Global controller var42: 45 words, word 44 first, word 0 last |
| 191 | 1 | Global controller var20, type 0 |
| 192 | 4 | Global controller var6, type 5 |

The global controller's var46 is the overall freed-cage count. Its var5 is the chapter's
freed-cage count. In our survey of the 70 GOG levels' scripts, 37 levels increment both in
the same rule that sets the cage's story bit with procedure 351 (0x46FC60). The Learn_10
cage at node 53 and Learn_30 cage at node 13 are examples. Rumble watches both increases
so a chapter HUD count being initialized does not look like a cage break (#102).

There are 55 registrations: three standard bytes, seven scalar variables, 45 story words.
Story word `i` starts at `11 + 4*(44-i)`; bit numbers are one-based (`i*32 + bit-in-word + 1`).
The requested seven scalar variables account for only eight bytes before and five after the
story words. The remaining three prefix bytes are **not script variables**: 0x4135E0 registers
standard game +0x21, +0x22, +0x23 for actors with custom bit 31 (mask 0x80000000 at +0x24).
Rayman has this flag and is initialized after the controller, so his bytes precede its variables.
The scalar variables' gameplay meanings beyond their script indices remain unnamed.

Slot1 and HiddenSlot's general saves both decode to this layout with zero checksum. Restoration
tests check all destinations. Slot1's story array agrees with the previously identified Learn_10
bits. **Slot2 and Slot3 are empty as of 2026-11-06**, including hidden files, so the requested
comparison of three installed user-slot saves cannot be completed. No raw saves or value dumps
are stored in the repository.

## Level saves: exact packed entries in the installed files

0x4135C0 registers standard game +0x29 bit 0 of type-5 actors under 0x200. 0x44ACD0 packs bits
LSB first in initialization order. 0x44AD80 flushes the final partial byte. No placed actor's
script variable has 0x100/0x200 in these levels. Always actors can exist outside the scene tree.

| Level | Decoded bytes | Entries, in file/bit order |
| --- | --- | --- |
| Learn_10 | 1 | byte 0 bit 0: node 71; byte 0 bit 1: always actor 04/01 +0x29B8 |
| Learn_30 | 1 | byte 0 bit 0: always actor 04/01 +0x1D00 |
| Bast_20 | 1 | byte 0 bit 0: always actor 04/01 +0x43B4 |
| Ski_60 | 1 | byte 0 bit 0: always actor 04/01 +0x2830 |
| Chase_10 | 1 | byte 0 bit 0: always actor 04/01 +0x7130 |
| Ly_10 | 1 | byte 0 bit 0: always actor 04/01 +0x30A0 |
| Water_10 | 1 | byte 0 bit 0: always actor 04/01 +0x3EF4 |
| Menu, Jail_10, Jail_20, Mapmonde, Bonux, Learn_31, Bast_22, Learn_60, Ski_10, Batam_10, Chase_22, nego_10, Water_20, poloc_10, Raycap | 0 | No entries |

The block/offset identifies the actor structure. There are 25 installed `.sav` files, including
HiddenSlot's general and empty Menu save. Current tests use generated data and do not open installed save files.

## File encoding (0x48D890)

Every `.sav` and `Options/Current.cfg` uses the same wrapping:

- Byte 0 XOR 0x53 is a checksum seed; little-endian bytes 1..4 XOR 0x54555657 are expanded length.
- Each further byte is XORed with 0xB9 and the bit-reversed byte counter starting at 0x57 and
  wrapping at 256 (0x48D5A0, 0x48D420). Subtract each deobfuscated **compressed-stream** byte from
  the seed modulo 256: the result must be zero. The checksum is not over expanded bytes.
- The dictionary has 256 eight-byte blocks, block `i` initially eight copies of `i` (0x48D660).
  Each token selects a block and provides an LSB-first replacement mask, followed by one byte
  per set bit. Changes persist when that block is reused.
- Each complete token supplies the next eight-byte output block. EOF after a complete token
  emits the last block whole; a lone final byte instead specifies how many bytes (1..7) of the
  pending block to emit. A zero-length file needs no stream.
- The reader checks checksum, token bounds, partial-block count and exact expanded length, and
  bounds allocation by token stream size. Malformed files throw `format_error`.

The encoder emits full-mask dictionary blocks, padding the last block and appending its partial length when needed. It computes the checksum over the unwrapped compressed stream.

The current `Current.cfg` expands to 87 bytes with zero checksum; the earlier 72-byte observation
was a different options/slot-name state. Options are not applied.
`ortool save <slot>` (using `OPENRAYMAN_GAME_DIR`) prints scalar entries, sorted set story bits
and each installed level file's actor bits. `ortool save <game folder> <slot>` also works.

## Registry writing notes

0x44A650 iterates the same registry with selected flags, writes a temporary plain stream, flushes
pending packed bits, then calls the compression/wrapping path through 0x48D2C0. 0x44A730 chooses
cached snapshots (0x40/0x100) or current bytes (0x80/0x200). Pointer entries, if present, store a
two-byte module identifier and four-byte offset; null pointers use module 0xFFFF. 0x44AAF0 reads
cached entries, 0x44A500 applies them, 0x44AD20 consumes packed bits LSB first. A writer must
preserve registry order, reversed array elements, Rayman's standard bytes and always actors,
and checksum the compressed stream. The temporary revisit snapshot is not a save format.

## The HUD's counters

The HUD (Learn_10 node 44, Learn_30 node 65) shows the world controller's variables. Cages are
var 5 (freed) out of var 4 (chapter total). Lums are var 44 − var 43 out of var 44. Learn_10
starts with 0/2 cages and 0/5 Lums. The completed revisit's story bits give 2/2 and 5/5.

Learn_30's own startup script (node 2) sets the 50-Lum total and counts collected Lums from
bits 1–50. The Fairy Glade cage total normally comes from Mapmonde's portal (node 8): its vars
5–6 select bits 842–848 inclusive, and its departure rule writes both the total and the number
of set bits to the world controller. These two counters are transient and are absent from
`General.sav`. OpenRayman rebuilds them from the same range after the story and save data have
been restored on Learn_30 load. The cage script still sets its bit and increments var 5 when
broken. Own analysis of the installed GOG scripts and Mapmonde's variable data with `ortool brain`
and `ortool peek`.

The counters live in Fix, and that is what carries them across levels (2026-12-20). The world
controller is Fix actor 2, so its variables sit in Fix memory, which the exe does not reload
between levels: the cage vars 4/5 and the chapter Lum vars 44 (total) / 43 (left) still hold what
the last level's scripts left. Raycap's score screen just draws them — there the actor is node 3,
and node 6's macro 1 (`0d/00 +0x4D7AC`) draws `actor 3.var44 - actor 3.var43` out of
`actor 3.var44`. Fix's own initial values are 40 and -1, so a screen reached without a level
setting them shows "41/40". OpenRayman reloads Fix with every level, so it carries the four
variables across level changes itself (`carried_cages` in `src/main.cc`, commit `3e76a8f`, the
same mechanism as the cage counters, `14525a9`). Own analysis of the installed Fix data with
`ortool brain Raycap` and `ortool peek` (helper report `H:/r2export/handlers/raycap_lums.md`),
commit `3e76a8f`.

## Which actor checks which bit (Learn_10)

The five placed Lums are nodes 12, 11, 13, 70 and 36, for bits 1396..1400; each removes itself at
startup when its bit is set (node 70, the caged Lum, is frozen by the tutorial controller node 69
before it can). The kids' director, node 3, starts its scene unless bit 1092 and its own var115
are both set. Node 62 removes itself for bit 1133. The last cage (node 53) checks its cage bit and
skips the Lums it has already given.

## The revisit snapshot (ours, interim)

Story bits alone don't give a finished level: some actors only leave through their own scenes.
When a launch uses the revisit mode without `--save`, `apply_revisit_state` (game/include/openrayman/game/first_visit.h) takes
nodes 11, 12, 13, 36, 53, 56..61, 70 and 71 out of the world (bit 0 set; type 5 also loses bit
1), which matches the finished level the user sees in the game. It is a stand-in for the requested
end state, not a decoded save. Node 3, the kids' director, was on this list until 2026-11-14
(card 78): that hid the kids' scene on the default revisit start, although the game replays it
when only Learn_10 is cleared (recording run10) and a `--save` start of ours did too. The level
removes the director itself (node 4, story bits 1133 and 1095), so `--story-bits 1095` gives the
revisit without the scene. `ortool run` takes `ORTOOL_SAVE=1..999` to start from a slot of our save
folder, as the viewer's `--save` does.

## Direct Woods of Light start and the Hall of Doors (card 122)

The plain Learn_10 launch now uses the same first-visit setup as `--start new`. The initial
bits are 1027, 1028, 1059, 1060 and 1089. The opening scene sets 1091 at the hand-over.
Learn_10 node 4 sets the chapter totals to 5 Lums and 2 cages and counts bits 1396..1400 and
840..841. A first visit therefore starts at 0/5 and 0/2. The previous default used the revisit
bits, including all seven collectible bits and completion bit 1133. Those bits give the
Woods HUD 5/5 and 2/2. The snapshot removes the collectible actors, and node 62 sees
1133 and retires the first-clear sequence, including actor 2. The already-open revisit
portal can return to the Hall without the Fairy Glade unlock pair.

On the first clear, the gate cutscene's mailbox command 99 reaches the stand-in Rayman
(node 45). That rule sets 1133, supplies entry pair (3,1) through procedure 343 and
requests Mapmonde. The general registry carries the story array across the transition.
The Hall's Woods door (node 7) counts the same collectible ranges into vars 12 and 13.
The Fairy Glade door (node 8) matches the entry pair and sets bit 961. There are no
separate saved per-door counters. The door's vars were right in a headless comparison,
but the arrival text was not: node 90 (the Hall's level text) prints the entry door's
vars 12/13 on the same tick the door first counts them (both wait for controller node 5's
var7 to reach 22). Node 90 wakes as a moving actor (standard +0x28) at the head of the run
order, so it printed 0/5 and 0/2 with the swirl already red (every start, card 122 again
2026-11-28; `ORTOOL_TEXT=1` shows it). `initialize_hall_door_counts` (first_visit.h) now
writes each door's two counts from the same story-bit ranges when Mapmonde loads; the
door's rule writes the same values a tick later. Whether the original gets this order
differently was not settled (0x40AA10/0x40A7C0 read only roughly).

Provenance for card 122 is own analysis of OpenRayman's startup/transition code and
installed GOG level scripts using `ortool brain`, `ortool run`, and `ortool save` with a
synthetic slot. Relevant rules are Learn_10 node 4 at `0d/01 +0x6750` and `+0x6754`,
node 62 at `+0x3B418`, node 45 at `+0x26D88`, and the Mapmonde door model's first
rule at `0d/01 +0x197C`. The scripted exit and Hall arrival are covered by a headless
test that carries the general registry in memory. The executable was not re-examined
for this change.

## Where this came from

Own independent analysis on 2026-11-06 of the GOG `Rayman2.exe`: decoder 0x48D890 / 0x48D660 /
0x48D5A0 / 0x48D610, registry 0x466BD0 / 0x466B50 / 0x481260 / 0x44A240 / 0x44A0F0,
initialization 0x4062F0 / 0x406620 / 0x40BC30 / 0x4132A0 / 0x4135C0 / 0x4135E0,
IO 0x44A650 / 0x44A730 / 0x44AAF0 / 0x44A500 / 0x44ACD0 / 0x44AD20,
level loading 0x403730 / 0x410410 / 0x410450. No decompiled code is copied.
Cross-checked against Fix declarations, each saved level's dynamic tree and always list,
Slot1 and HiddenSlot, with synthetic malformed-stream and installed-file restoration tests.
The exact meaning of standard +0x23, visual parity with the real game and Slot2/3 values remain
unverified. Earlier HUD/story/snapshot observations came from independent executable and
Fix/Learn_10 analysis (2026-11-02), including `ortool run` with `ORTOOL_IDS=1` /
`ORTOOL_VARS=6:4,5,43,44`.

## Scripted writing (card 24, 2026-11-15)

Function **90** (`0x47D830`) evaluates one slot argument. The executable writes the level
and general registries to HiddenSlot (`0x4103A0`, `0x410360`, `0x449EC0`, `0x449EA0`),
then publishes the working files to the selected slot (`0x410870`). It returns a nonzero
byte on success. Function **94** returns the active slot without arguments. In OpenRayman,
a zero write argument selects the active slot, or Slot1 before one has been selected.

Function **93**, in the same handler, starts a fresh slot: `0x4110E0` clears the working
folder and the handler sets a deferred reset flag. The next level request (`0x4054D0`)
runs `0x47D9C0`/`0x47D9E0` and restores designer values with reset level zero
(`0x466D30`, `0x466950`). OpenRayman clears carried level progress and performs that reset
on transition. To make the initial save immediately loadable, it writes registered initial
designer values at name confirmation, with the 15/30 health/max that Menu behaviour 16 sets
on Continue. This snapshot is our equivalent of the fresh working folder. Array reset now
copies the full runtime storage; serialization still omits its header and reverses elements.

Function **95** (`0x47D730`) evaluates a name, an unused value and an excluded slot. It skips
leading formatting commands, keeps **three bytes** of the name and returns a colliding slot,
or zero. Procedure **431** (`0x4702A0`) sets the name and completion count (0..1000).
Functions **215..217** (`0x478E10`) supply the scripts' slot text. The original options file's
11-byte display record per slot (`0x407B80`) does not allow an 11-character player name.
OpenRayman's name editor supplies the whole name to these handlers. See
[Save names up to 12 characters](#save-names-up-to-12-characters-210).
Functions 91/92 implement menu Load/Delete. The `--save` option uses the same loader.

The writer stages a complete slot beside its destination, keeping unchanged level saves on
ordinary saves and discarding them for a new game. It encodes the original payload format,
closes every file, then replaces the destination directory, rolling back failed publication.
A failure returns zero to the scripts. Destinations and copied files must be outside the game
installation. Labels/completion use our own `SlotN/slot.txt`; original options are not applied
or modified. A process/power failure between the two directory renames can leave a
`.SlotN-*.previous` backup next to the slots.

Mapmonde actor **89**, model `0d/01 +0x1C178`, owns the Hall of Doors save question.
Behaviour 1 calls 431, 94, 216 and 90; success displays text **0x183**, and behaviour 2
waits for Enter before restoring the clock, screen-object stack and world. Menu node 6 uses
the same success text after name confirmation. These original branches now run.

Ours: after a successful Load (function 91) the Menu shows text **0x184**, "the game has been loaded
successfully", and behaviour 15 waits for Enter before `procedure_87`. OpenRayman hides that text and
answers the Enter test once behaviour 15 runs, so the game starts at once (user, 2026-11-25).

## List positions, not slot numbers (card 199, 2026-11-25)

The scripts never name a slot folder. Functions 90..95, 215..217 and 258 (occupied, `0x404E20`, which walks
the list itself) take or return a **position**
in the game's list of saves, counted from 1. The exe keeps that list at `0x4A706C` (nodes: slot
number, next, name), with its count at `0x4A7064`. `0x4081D0` walks it from a position to a slot,
for Load (case 0x5B → `0x410F20`), Delete (case 0x5C → `0x410FF0`, `0x4083D0`) and the slot texts
(`0x478E10`). `0x410EC0` refuses a position past the count.

- **Order:** `0x410A80` bubble-sorts the list with `0x410C50`, which compares the slots'
  `General.sav` file times (`difftime`). Newest first, so a save just written is position 1.
  `0x410A00` puts a new save at the head. `0x407E60` reorders the list from Current.cfg's records
  at start.
- **Which functions use positions:**
  - **94** returns the active position (`0x500244`), which is 1 after a save.
  - **90/93** with a position past the count make a new save. New Game passes count + 1.
  - **95** returns the colliding save's position.
- **The Delete lists start at position 2** (texts from `2 + 5 × page`, `function_92((row + 1) +
  page × 5)`), while the Load lists start at 1. So the newest save, normally the one being played,
  is never offered for deletion.
- **Phantom page:** the Delete lists count their pages as `(count − 1) / 5`, like Load. With 6, 11,
  … saves, their last page holds only a position past the end. In the exe, `0x4081D0` stops at the
  list's end there (probably repeating the last save), and deleting it fails.
- **Ours:**
  - `save_order()` builds the same list: slots with a `General.sav`, newer file time first, then
    lower slot number. Every handler above maps through it. A new save takes the lowest free slot
    number. The folder names don't matter to the menu, and deleting still packs the slots.
  - Position 0 (94 without an active save, a session started with `--level`) saves to the lowest free
    slot. It used to be slot 1, whatever was in it (2026-12-24).
  - *Improvement:* texts for a position past the end are empty, not the default "RAY".
  - *Improvement:* `menu_back_entry::update` keeps a Delete list's last page at `(count − 2) / 5`.
    The Load list reads the same var30 without setting it again, so leaving Delete puts the
    script's own `(count − 1) / 5` back: without that, Load was stuck on one page after a visit to
    Delete (user, 2026-11-26). A slot without `slot.txt` (saves from before it existed) is listed
    as "RAY" 0%.
  - *Improvement (2026-11-28, user):* the Delete list shows **every** save, newest first, the
    newest one's name in yellow (`/o400:` before it). While the Menu controller's var55 is 4 (the
    Delete list), functions 92 and 215–217 read a position p ≥ 2 as save p − 1, and 265 counts one
    more save, so the script's rows 2..6 show saves 1..5 and the oldest still fits. The script
    builds the list's rows from var25 without counting again on the tick Delete is chosen (behaviour
    11, the main menu with saves) and after a page flip or a delete, so `menu_back_entry::update`
    keeps var25 at saves + 1 while Delete is highlighted on the main menu or the list is in use, and
    puts the plain count back after (on the main menu only the highlighted entry decides, since
    var55 stays 4 after leaving Delete). The last page is (saves − 1) / 5, as Load's.
  - Found from the user's log line `slot 7 … row 1, page 1`, and checked against the decompile of
    the routines named above.

## Optional autosave (card 40, ours)

Ours: the first new-game success text (0x183) is replaced by **Enable autosave?** (a replaced text takes its slot as an empty string, so the name screen's text doesn't stay behind). Yes then shows the saving Lum with a short explanation until Enter. Left/right selects Yes/No
(default No); Enter stores the answer and continues. The choice belongs to that save:
`autosave_SlotN.txt` in our save root (beside the slot folders, since a save replaces the slot
folder itself) contains `1` for on or `0` for off. A new game in a slot forgets that slot's choice
and asks again; a missing/invalid file means the original prompts. Change it later with
`--autosave on` or `--autosave off` (for the `--save` slot, or slot 1), or edit the file while
closed. Later an entry in our own Options (card 61) can change the loaded save's choice.

With autosave on, the Hall question (0x18F/0x190) uses the scripts' original Yes/write/success/cleanup
path. The Menu's save-before-exit question (node 6 var55 = 6, composed text 0x5043) is always
asked: answering it automatically also saved the Hall portal selected when Esc left the Hall
(Fix actor var67, set by Mapmonde node 5 behaviour 1), so the next load started at that portal
rather than at the last level's (user, 2026-11-15). Only that actor's Enter conditions are supplied automatically; the question and success
acknowledgement are hidden. Failed writes follow the original failure branch. With autosave
off none of these substitutions run. Successful automatic writes show **Saving...** with the
game's `lums_corpsvert_mxy.gf` and `lums_aile_adnzw.gf`, loaded from Textures.cnt at runtime.
The bottom-right indicator holds for four seconds, then fades over half a second (4.5 s in all); a
level change clears its timer (`b80d2ea`). No game assets are included in sources.

**Where this came from (autosave and save slots):**

Own independent reading of the GOG executable's function table at `0x4A5460` and the handlers
and callees listed above (2026-11-15), plus Menu node 6 and Mapmonde node 89 bytecode read with
`ortool brain`. The deferred reset was traced through `0x4054D0`. Tests run Menu through name
confirmation, compare all 196 general bytes with the reset state, restore them through
Learn_10's independent registry, and exercise current scalar/array/packed level writing.
Hall tests run both manual confirmation and input-free autosave through its bytecode.
Captures and progress notes: `build/helpers/saves_report.md`. Installed-save observations
elsewhere in this document are historical: this work reads no installed saves. All generated
saves use OpenRayman's isolated save root. Autosave UI, metadata and publication are our own
design. No executable code or other project's implementation was copied.

## Menu2 confirmations and typed names (2026-11-18)

OpenRayman's centred Yes/No screen replaces the Menu's composed 0x5043 questions
(overwrite, delete, quit) and the pause menu's Abandon question. No is the initial
choice; Esc supplies No. The original scripts receive var41 (Menu) or var77
(pause) and run their existing write/delete/exit branches. Tests exercise actual
overwrite Yes and Esc No with synthetic saves and assert the saved name/completion.
## Save names up to 12 characters (#210)

The name editor accepts 1–12 cells and folds ASCII lowercase to uppercase.
Names can contain digits, internal spaces, hyphens, apostrophes and the menu
font's ß à á ä è é ì í ñ ò ó õ ö ù ú ü. É shares the é glyph and Ç/ç uses the
renderer-composed cedilla. Supported base-letter and combining-mark sequences
also map to their single menu byte. Leading and trailing spaces are removed
when committing a name.

The first line of OpenRayman's `SlotN/slot.txt` stores the label in UTF-8 and
the second still stores completion in tenths of a percent. The reader also
accepts the legacy three-byte label, including its original menu encoding, and
uses `RAY` and zero completion when the metadata is absent. Script text IDs and
function 216 still return one font byte per cell. The original
`Current.cfg` label is three bytes and the original General and level
payloads have no player-entered label.

Function 95 compares the full name after stripping the slot's formatting
prefix and folding supported case equivalents. The overwrite question draws
the name, the localized existing-name message and the overwrite question on
separate lines. Procedure 431 stages a label and completion for the next
write. Function 90 or 93 updates the active label only after the slot
publication succeeds. Declining an overwrite leaves the active slot metadata
and session name intact.

The Menu Load and Delete lists and the pause save list still compose their
rows using 216 (name), 217 (completion) and 215 (date). The shared screen-slot
path caps the display size of these rows at 13, including on selection, so a
full name, 100.0% and a date with the year can fit together. It adds the percent
sign for the pause script's row and preserves the inline `/o400:` prefix that
highlights the newest Delete entry.

Provenance comes from our reading of the Menu script and save handlers and
the card #210 save-name research report, which traced the label functions and
original `Current.cfg` layout and checked the installed menu font. The
editor, UTF-8 metadata and publication behavior are OpenRayman's own.
Validation uses isolated save roots. See [menu.md](menu.md) for input routing.


## Erasing a slot (card 126)

Own analysis of the executable and Menu scripts (2026-11-24): function 92 at
0x47D830 case 0x5C substitutes slot 1 for argument zero, calls 0x410FF0 and
then returns the low byte from 0x4083D0. The latter removes the selected list
entry and returns 1; 0x410FF0 / 0x410EC0 / 0x4081D0 move the last slot into
the gap. The handler clears the active slot when it equals the erased argument.
Menu node 6 calls function 92 for `var17 + 1 + var31 * 5` after delete
confirmation and branches on its result.

OpenRayman moves the complete slot directory, preserving `slot.txt` and file
timestamps, and moves its separate autosave preference with it. If the active
slot was the last one moved into the gap, its active number follows the move;
if erased, it is cleared. This bookkeeping is ours. A missing or unsafe slot,
or an I/O failure, returns 0; the original list removal assumes a valid menu
selection. Renames are staged within the save root and reversed on failure;
an interrupted process or failed rollback can leave a `.Slot-delete-*` folder
for recovery. No game save files were accessed for this investigation.

## Mid-level and Hall saves return to the right Hall portal (#238)

Both `Menu` node 6 behaviour 15 (`0d/01 +0x2C534`) and the Fix pause controller behaviour 13
(`0d/00 +0x37B70`) load a save with the same rule: if story bit `1133` (Woods of Light completed,
Hall of Doors unlocked) is set, they call `procedure_343(global.var67, 99)` and
`procedure_87("mapmonde")`; otherwise they call `procedure_87("jail_10")`.

In the shipped scripts across all 70 levels, only `Mapmonde` node 5 behaviour 1 (`0d/01 +0xE8C`,
pressing Esc in the Hall of Doors) ever writes `global.var67`. Neither `Mapmonde` node 89 (the
Hall arrival save prompt) nor OpenRayman's mid-level "Save before abandoning?" path updated it, so
loading a mid-level or arrival save could return Rayman to Woods of Light (`0`) or an older door.

OpenRayman derives the canonical `var0` portal id (`global.var67`) for every level reached from
the Hall of Doors once bit `1133` is set (`hall_portal_for_level` in `game/src/saves.cc`):

- **Save time:** `save_game` writes the current level's Hall portal into `global.var67` before
  capturing `General.sav`, and records the non-Menu level name on an optional third line of
  `SlotN/slot.txt`. Inside `Mapmonde` (arrival prompt / autosave), `save_game` reads the active
  door actor from `actor 90.var5` using `Mapmonde` node 5 behaviour 1's door table and writes that
  door's `var0` into `global.var67`.
- **Load time:** `load_position` (used by both Load / function 91 and main-menu Continue) also
  maps `slot.txt`'s third line through `hall_portal_for_level` when present, so saves whose
  `General.sav` still held a stale `var67` still open the Hall at that level's portal. Legacy
  two-line `slot.txt` files keep `General.sav`'s stored `var67`.
- **Pre-Hall saves:** Levels reached before bit `1133` is set (`Jail_10`, `Jail_20`, and the
  first visit to `Learn_10`) return no portal and keep the scripts' existing `jail_10` load path.

### Level → Hall portal table (all 70 `Game.dsb` levels)

| Door node | Portal `var0` (`var67`) | Hall door (English) | Entry `var8` | Levels mapped |
| --- | ---: | --- | --- | --- |
| 7 | `3` | The Woods of Light | `Learn_10` | `Learn_10` *(only when bit `1133` is set)* |
| 8 | `10` | The Fairy Glade | `Learn_30` | `Learn_30`, `Learn_31`, `Bast_20`, `Bast_22`, `Learn_60` |
| 9 | `25` | The Marshes of Awakening | `Ski_10` | `Ski_10`, `Ski_60` |
| 10 | `135` | The Cave of Bad Dreams | `Vulca_10` | `Vulca_10`, `Vulca_20` |
| 11 | `15` | The Bayou | `Chase_10` | `Chase_10`, `Chase_22`, `Batam_10` *(`!bit 1097`)* |
| 12 | `20` | The Walk of Life | `Ly_10` | `Ly_10` |
| 13 | `160` | The Sanctuary of Water and Ice | `Water_10` | `Water_10`, `Water_20`, `poloc_10`, `nego_10` *(`!bit 1008`)* |
| 14 | `55` | The Menhir Hills | `Rodeo_10` | `Rodeo_10`, `Rodeo_40`, `Rodeo_60` |
| 15 | `130` | The Echoing Caves | `Bast_10` | `Bast_09` *(`!bit 1093`)*, `Bast_10`, `Cask_10`, `Cask_30` |
| 16 | `210` | The Canopy | `Glob_30` | `GLob_30`, `GLob_10`, `GLob_20` |
| 17 | `45` | Whale Bay | `Whale_00` | `Whale_00`, `Whale_05`, `Whale_10` |
| 18 | `195` | The Sanctuary of Stone and Fire | `Plum_00$01$00` | `Plum_00`, `Plum_10`, `Plum_20`, `poloc_20`, `nego_10` *(`bit 1008 && !bit 1010`)* |
| 19 | `80` | The Precipice | `Nave_10` | `Nave_10`, `Nave_15`, `Nave_20`, `Batam_10` *(`bit 1097 && !bit 1131`)* |
| 20 | `40` | The Top of the World | `Seat_10` | `Seat_10`, `Seat_11` |
| 21 | `95` | The Sanctuary of Rock and Lava | `Earth_10` | `Earth_10`, `Earth_20`, `Earth_30` |
| 22 | `115` | The Walk of Power | `Ly_20` | `Ly_20` |
| 23 | `105` | Beneath the Sanctuary of Rock and Lava | `Helic_10` | `Helic_10`, `Helic_20`, `Helic_30`, `poloc_30`, `nego_10` *(`bit 1008 && bit 1010 && !bit 1011`)* |
| 74 | `118` | Tomb of the Ancients | `Morb_00` | `Morb_00`, `Morb_10`, `Morb_20`, `Batam_10` *(`bit 1097 && bit 1131`)* |
| 24 | `12` | The Iron Mountains | `Learn_40` | `Learn_40`, `Ball`, `ile_10`, `Mine_10`, `poloc_40`, `nego_10` *(`bit 1008 && bit 1010 && bit 1011`)* |
| 25 | `140` | The Prison Ship | `Boat01` | `Batam_20` *(`!bit 1108`)*, `Boat01`, `Boat02`, `Astro_00`, `Astro_10` |
| 26 | `145` | The Crow's Nest | `Rhop_10` | `Rhop_10` |

Door node 27 (`Astro_20`, unlock `(99, 99)`) is unused and absent from both `Mapmonde` node 5
behaviour 1 and node 90 behaviour 0. The remaining 8 levels (`Menu`, `Mapmonde`, `Jail_10`,
`Jail_20`, `Bonux`, `Raycap`, `end_10`, `staff_10`) have no fixed door override.

**Where this came from (#238):** Own analysis of all 70 installed GOG levels on 2026-12-13 using
`ortool brain`, `ortool info`, `ortool run` (`ORTOOL_VARS`), and headless level-script scans:
`Mapmonde` node 5 behaviour 0 (`0d/01 +0x7B0..+0x7D0`, shared cutscene routing) and behaviour 1
(`0d/01 +0xE8C`, canonical `var0` → `actor 3.var67`), `Mapmonde` node 90 behaviour 0
(`0d/01 +0x7868`, all accepted `var0` IDs per door), `Mapmonde` door actors nodes 7..27 and 74
(variables `var0..var8` and Fix strings `0x5044..0x505E`), `Menu` node 6 behaviour 15
(`0d/01 +0x2C534`), Fix pause controller behaviour 13 (`0d/00 +0x37B70`), and every level's
connector (`Learn_30` node 61 model), exit-portal (`Learn_30` node 63 model), and `procedure_86`/
`87`/`343` calls. No installed save files were read.
