# Sound: banks, level placement files and the music themes (Rayman 2 PC)

Everything the game plays that isn't the music stream itself: footsteps, Lums, voices, impacts,
ambient loops. It lives in 405 **BNM banks** (`Data/World/Sound/Bnk_0.bnm` … `Bnk_404.bnm`, 76 bytes
to 6.6 MB, 38.2 MB in all), and each level's `<Level>.snd` says which of them a level loads and
where its sounds go.

A bank is `header (0x2C bytes) + events (0x20 each) + resources (0x5C each) + group data + sample
data`. Everything is addressed by a 32-bit id, `(bank << 16) | index`, and that id names an
**event** — never a resource directly. An event says what to do: play the resource it points at,
or stop the voices some earlier event started. A resource is one sound: 16-bit PCM inside the bank
or an external `.apm` file, a group of them, or — type 11 — a **music theme**, an ordered list of
`.apm` pieces. The APM stream format is in [FORMATS.md](../FORMATS.md#apm-music).

The scripts and the animations never hold a real event pointer: they hold a *slot* that `<Level>.snd`
fills in at load. That indirection is what makes the whole thing work, and it is the part easiest to
get wrong, so it has its own section below.

An earlier pass at this format (notes in `H:\r2export\sound-report.md`) got the header size, the
resource record layout and the `.snd` pair format wrong; this document supersedes it. See
[Where this came from](#where-this-came-from) for what specifically was wrong.

## The bank file

### Header (0x00–0x2B, 11 u32)

| Offset | Value in the shipped banks | What |
| --- | --- | --- |
| 0x00 | 0 | unused |
| 0x04 | 0x2C | header size, and the offset of the event array |
| 0x08 | n | **event count** |
| 0x0C | 0x2C + n·0x20 | offset of the resource array |
| 0x10 | m | **resource count** |
| 0x14 | a | start of data region 1 (MPEG) |
| 0x18 | b | start of data region 2 (MIDI) |
| 0x1C | c | start of data region 3 (PCM samples) |
| 0x20 | d | start of data region 4 (ADPCM) |
| 0x24 | e | end of data region 4 |
| 0x28 | file size | = the file's length |

All 405 banks agree on `[0x04] = 0x2C`, on the resource offset being exactly `0x2C + events·0x20`,
and on the size field. The five region offsets are non-decreasing absolute file offsets, giving
regions `[a,b)`, `[b,c)`, `[c,d)`, `[d,e)`. In every shipped bank `a == b == c` and `d == e`, so only
region 3 carries data: 269 banks have a PCM region, 136 have none and reference only external files
and groups.

The four regions belong to four decoder modules the sound engine registers, each with a "can free
data" callback that decides whether its region is copied or used in place:

| Region | Module | Test at load |
| --- | --- | --- |
| +0x2C | MPEG | `_SND_fn_bCanFreeDataMPEG@0` |
| +0x30 | MIDI | `_SND_fn_bCanFreeDataMidi@0` |
| +0x34 | PCM sample | `_SND_fn_bCanFreeDataSample@0` |
| +0x38 | ADPCM | `_SND_fn_bCanFreeDataADPCM@0` |

`Snd_Cpa.ini` in the game's `DLL` folder names the modules behind them: `WAVMW`/`WAVPW` (MMX or
plain) for samples, `APMMX`/`APMPW` for ADPCM.

`0x453990` reads the file: the header, then everything up to region 1, then each region. Then
`0x453BF0` walks the events and resources and turns their ids into pointers. The two lookups
everything else uses are `_SND_fn_pGetBinEvent@4` (0x453F50) for events and `_SND_fn_pGetBinRes@4`
(0x453F90) for resources; both take `bank = id >> 16`, `index = id & 0xFFFF`, and walk fixed strides
of 0x20 and 0x5C.

### Event records (0x20 each, at 0x2C)

1012 in the shipped banks: 875 of type 1, 137 of type 2.

| Offset | Type | What |
| --- | --- | --- |
| +0x00 | u32 | editor id, unique per record (`_SND_fn_czGetResNameFromEdId@4` looks names up by it) |
| +0x04 | u32 | **type**, see below |
| +0x08 | u32 | target: a resource id for types 1 and 6–10, an event id for types 2 and 4 (`0xFFFFFFFF` = none) |
| +0x0C | u32 | type 1: random **pitch variation** in 16.16 (0 = exact); types 4/5: the second event |
| +0x10 | u32 | 0 |
| +0x14 | u32 | types 6–8: pitch variation in 16.16 |
| +0x18 | u32 | what a stop does to its voices (`0x451DC0`, `0x451E20`): 1 = cut off, 0 = let go, the voice plays on to its end (46 events of type 1, among them the explosion 0x00500000; own analysis, card 249) |
| +0x1C | u32 | 0 or 1, not decoded |

The types, read from the play switch `0x452D50` (jump table at 0x45300C):

| Type | What it does | In the shipped banks |
| --- | --- | --- |
| 1, 6, 7, 8, 10 | play the resource at +8 | 875 (all type 1) |
| 2 | **stop** the voices a given event started (`0x451E20`) | 137 |
| 3 | stop every voice of a channel (`0x451DC0`) | – |
| 4 | play the event at +8, then the one at +0x0C | – |
| 5 | rejected with an error | – |
| 9 | theme/music control (`0x4581E0`) | – |
| 11 | channel volume, pushed onto the channel's list (`0x451880`) | – |

Type 2 is a stop, not a play. `0x451E20` → `0x451D50` walks the running voices and kills
the ones on that channel whose owning event pointer is the one passed. 1472 of the 11880 level
`.snd` pairs are stops, which is how the ambient loops get switched off.

The pitch variation goes through `0x4527D0`: 0 means no variation, otherwise the voice plays at
`0x10000 - v + rand()·2v`, so `0x3333` is ±20%. The non-zero values in the data are `0x51D`,
`0xA3B`, `0xCCC`, `0xF5C`, `0x147A`, `0x1999` and `0x3333`.

`0x453DB0` resolves the +8 word: with `pGetBinRes` for types 1 and 6–10, with `pGetBinEvent`
for type 2, with both for types 4 and 5, and not at all for 3, 9 and 11.

### Resource records (0x5C each, at header[3])

2055 in the shipped banks. The name is 16 NUL-padded bytes at +0x48; a record with a zero name is a
perfectly good resource addressed by index only (225 of them: every group and every theme is
unnamed).

| Offset | Type | What |
| --- | --- | --- |
| +0x00 | u32 | editor id, unique (`czGetResNameFromEdId` looks names up by it) |
| +0x04 | u32 | **type**: 1, 4, 8, 10, 11 in the shipped banks |
| +0x08 | u32 | 1 = data embedded in the bank, 0 = external file |
| +0x0C | u32 | data size in bytes |
| +0x10 | u32 | data offset inside the resource's data area, 4-byte aligned |
| +0x14 | u32 | static volume 0–127 (127 in most records) |
| +0x18 | u32 | type 10: entry count; type 11: restart segment |
| +0x1C | u32 | type 10: gain; otherwise a flag |
| +0x20 | u32 | type 8: entry count; type 11: number of list passes, 0 = unlimited |
| +0x24 | u32 | type 11: entry count; otherwise a flag |
| +0x28 | u32 | type 4: entry count; type 11: offset of the tail entry, or `0xFFFFFFFF` |
| +0x2C | u32 | 1 = external file with no data region, 0 = embedded |
| +0x30 | u32 | 0 or 1; tentative loop flag (see below) |
| +0x34 | u32 | 0 |
| +0x38 | u32 | the size again for an embedded type 1, 0 for an external one |
| +0x3C | u32 | sample rate; 22050 in every shipped type-1 record |
| +0x40 | u32 | format: `0x00010010` = 1 channel, 16-bit; `0x00020010` = 2 channels, 16-bit |
| +0x44 | u32 | data format: 1 = PCM, 2 = MPEG, 4 = external `.apm` |
| +0x48 | 16 bytes | NUL-padded file name (`*.wav` embedded, `*.apm` external) |
| +0x58 | u32 | padding up to the next record |

`0x453BF0` picks the base of a record's data from its type before calling `0x457A10`:

| Type | Data base | Loader |
| --- | --- | --- |
| 1 | the region its sub-format names: +0x34 for 1 (sample), +0x2C for 2 (MPEG), +0x38 for 4 (ADPCM); none when +0x2C is 1 | 0x455200 (WAV module), 0x4554E0 (MPEG), 0x4558A0 (CD) |
| 2 | the MIDI region, +0x30 | 0x4554E0 |
| 3 | the sample region, +0x34 | 0x4558A0 |
| 4, 6, 8, 10, 11 | the **extra area**, +0x28 | 0x45AB70, 0x457D50, 0x45A940, 0x45A440, 0x459840 |
| 5 | converted to type 8 and loaded as one (`0x45A9A0`) | – |

### Samples (type 1, 1830 records)

| Kind | Records | +0x08 | +0x2C | +0x44 | Data |
| --- | --- | --- | --- | --- | --- |
| Embedded PCM | 740 | 1 | 0 | 1 | region 3, offset +0x10, size +0x0C |
| External APM | 1090 | 0 | 1 | 4 | the loose `World/Sound/<name>` file |

Embedded data is **headerless signed 16-bit little-endian PCM**, mono, 22050 Hz (`0x00010010`). It
begins directly with samples: no `RIFF`, no `WAVE`, no `fmt ` chunk anywhere in the banks.

The embedded records **tile the PCM region exactly**. Sorted by offset, each one ends where the next
begins after rounding up to 4 bytes, and the last ends at the region's end; all 467 adjacent gaps
and all 269 tails are zero, so nothing is padded or hidden. Records can still share an offset, which
is the same sample used by several resources.

External records name a loose `.apm` file, and the banks hold no APM payload (no `00 20 02 00 22 56`
header anywhere). For all 1090 records the loose file exists and its size equals +0x0C exactly.

### Groups (types 4, 8, 10)

Their data lives in the **extra area**, from the end of the resource table (`header[3] + count·0x5C`)
to the start of the PCM region (`header[7]`); `0x453990` points the bank's +0x28 field at it and
the loaders use it as the base for +0x10. The loaders resolve the id word of each entry with
`pGetBinRes` and leave the rest as data.

| Type | Records | Entries | Stride | Count field | Id at | Other words |
| --- | --- | --- | --- | --- | --- | --- |
| 4 | 17 | 54 | 0x10 | +0x28 | +0xC | 3 parameters, then the id |
| 8 | 10 | 126 | 0x08 | +0x20 | +0x00 | a selector, 0–16 |
| 10 | 51 | 154 | 0x0C | +0x18 | +0x00 | gain, flag |

All but 16 entries point at a type-1 sample: five type-8 and nine type-4 entries point at a type 10,
and two type-10 entries at a type 11. `0x45A510` matches the type-8 selector against a value
derived from the playback context, with a default selector fallback. `0x45A0A0`, called by
`0x45A1E0`, selects one type-10 entry using the second word as a weight and tracks previous
selections; it does not start all entries together. `0x45AD30` starts the first type-4 entry
and sets up state for later transitions. The remaining sequence and selection details need work.

The experimental sound player uses uniform selection for type 8, starts all type-10 entries,
and starts only the first type-4 entry. These are approximations, not the rules above. It treats
sample resource +0x30 as a whole-sample loop flag: it is 1 on `FORET5.wav` and `RIVIERE3.wav`,
and 0 on `DECOL.WAV`. This correlation is not proof; `0x454F40` dispatches through a WAV DLL,
whose loop handling still needs tracing. No sample loop points have been established.

### Themes (type 11) — the adaptive music

147 themes in 85 banks, 2093 segments. All unnamed, and **every segment is an external `.apm`**
(2088 of them; five entries point at a type-10 group). The theme is the ordered playlist and the
`.apm` files are the 2–3 second pieces, so this is where the game's adaptive music actually lives.

- Entries are 6 words (stride 0x18), count at +0x24, base +0x10 off the extra area. Word 0 is the
  segment's resource id; word 1 marks a repeat point, word 2 makes the sequencer jump back to
  that point while its counter is nonzero, word 3 supplies that counter, and word 4 selects the
  transition when a new theme is requested. Initial playback begins at entry 0. After the list
  ends, +0x18 selects the restart entry and +0x20 limits the number of passes (0 means unlimited).
  These fields follow the executable's loader 0x459800 and sequencer 0x459460; the 9:12 repeat
  sequence in `H:/r2export/live/run4/music.txt` corroborates the interpretation.
- +0x28 is either `0xFFFFFFFF` (no tail) or an offset **from this theme's own entry block** holding
  one more resource id, played when the list runs out. `0x459840` computes it as
  `entry_base + resource.offset + [+0x28]`, not from the start of the extra area. 9 themes have one,
  and in all 9 it sits immediately after the last entry, i.e. +0x28 = `count·0x18`. The tails are
  `Sk10.apm`, `PL3F.apm`, `ROR07.apm`, `VU1R06F.apm`, `HE06.apm`, `BOF.apm`, `ASF.apm`, `BOF.apm`
  and `RHF.apm`.
- Examples: `Bnk_106` theme 2 is `PL301.apm` … `PL312.apm` with tail `PL3F.apm`; theme 16 is
  `PL501`–`PL504`; theme 21 is `PL505`–`PL514` then `PL501`–`PL504` again, 14 entries, so a list
  may repeat a piece. `Bnk_0` theme 15 is `JINGLE8.apm`, `silence.apm`; theme 203 is `new01.apm`,
  `silence.apm`. A transition to `silence.apm` can make a theme fade out.
- Playing one: an event whose resource is type 11 goes `0x457E60` case 0xb → `0x459950`, which
  sets up the theme state at `DAT_004B95B8` and starts a segment through the APM decoder.
  `_SND_fn_lPlayTransitionSxd` and `_SND_fn_bSetNextTransitionSxd` change segment, and
  `dbgSND_fn_bGetAskedTheme` / `dbgSND_fn_bGetThemePosition` read that state. Event type 9
  (`0x4581E0`) is the matching stop request.
- **Who asks for one:** the scripts, through an ordinary sound id. 1425 of the 11880 level `.snd`
  pairs name an event that plays a type-11 theme, across 58 of the 70 levels; `Fix.snd` adds two
  (ids `0x13` and `0x75`) for the `Bnk_0` jingles.

## The ids are events

The 32-bit id used everywhere in the data is `(bank << 16) | index`, and it always names an **event**.
`_SND_fn_pGetBinEvent` is the lookup; `pGetBinRes` is only used from inside an event and from group
entries. A level's `.snd` file can therefore only contain event ids.

A resource id inside an event is the same format with a different meaning: `(bank << 16) | resource
index`. Both are resolved by the same arithmetic, against the event table and the resource table
respectively.

## How the scripts and animations name a sound

Neither one stores a real event pointer. Both store a **slot** — a word somewhere in the level's or
Fix's memory image — and `<Level>.snd` fills it in at load.

### Animation events (type 0)

An animation event points at a descriptor; descriptor +0 is the id field, +4 the type and +6/+7 the
gates (see [animation.md](animation.md#events)). For type 0, `0x41AFB0` calls
`0x452D20(actor, sound_channel, id, 0, 0)` with the descriptor's +0 field. Before the `.snd` pass
that field holds an editor address; afterwards it holds an event pointer.

### Script node type 30

The interpreter's sound-event node (type 0x1E) is `{u32 param, u16 skip, u8 indent, u8 type}`, and
`param` is the same kind of slot. In Learn_10's script block `0d/01`, `+0x8720` is
`[0x066A02F0][0x00000000][0x07][0x1E]`.

### The `.snd` file fills the slots

`<Level>.snd` and `Fix.snd` are lists of 8-byte pairs:

| Type | What |
| --- | --- |
| u32 | event id (`(bank << 16) \| event index`) |
| u32 | address of a slot in the level's (or Fix's) memory image |

`0x44D2F0`, after `0x44D1E0` opens the file, reads the pairs, calls
`_SND_fn_pGetBinEvent(id)`, adjusts the slot address for the current block layout and writes the
event pointer into the slot. It runs for `Fix.snd` from `0x402960` and for each level's `.snd`
from the level loader.

Across the whole data set, every one of `Fix.snd`'s 281 slot addresses falls inside a block Fix
announces, and all 11880 level slot addresses fall inside the level's **own** data blocks. So the
adjustment is a per-block delta, and a stored address already points into the block the slot lives
in.

The slots are ordinary fields in the level and Fix data: script node parameters (block `0d/01`),
animation descriptor ids (block `04/00`), and sound fields in object data (block `04/01`). Their
on-disk values are the sound editor's 1999 addresses and must not be trusted; `.snd` overwrites them.

A cross-check on Learn_10/Fix: the descriptor at `04/00 +0xF660` has kind 4 and id `0x066C05F0` at
+0xF664. `Fix.snd` maps slot `0x001B1864` (= Fix base `0x001A2200` + `0xF664`) to id `0x2D` = bank 0,
event 45; bank 0 event 45 is type 1 → resource 39 `Swhish5.wav`. The stored pointer `0x066C05F0` is
`0x066C0050 + 45·0x20`, the sound editor's event table. Those build-time tables start at
`0x066A0050` and `0x066C0050` in the data, both 143 entries (bank 0's whole event array), the two
bases 0x20000 apart.

### Playing one

`0x452D50` takes a play request. It switches on the event type (the table above), and for the
playing kinds resolves the resource and hands it to `0x457E60`, which switches on the *resource*
type:

| Resource type | Player |
| --- | --- |
| 1 | sample voice (0x454F40, the WAV module) |
| 2 | MIDI (0x455580) |
| 3 | CD audio (0x455940) |
| 4 | group (0x45AD30) |
| 6 | 0x457BF0 |
| 8 | variant set (0x45A610) |
| 10 | layered (0x45A1E0) |
| 11 | **theme** (0x459950) |

The scripts reach this through procedures **115, 117, 118 and 119** (`0x4691E0`, switching on
node ids 0x73/0x75/0x76/0x77). Each evaluates its script argument into a sound id and calls
`0x452D20` with a different sound-channel object (`DAT_004FF7D0`, `DAT_004FF788`,
`DAT_004FF78C`), which is why the same id is 3D-positioned or not depending on which procedure was
used.

## Which banks a level loads

A level's DSB section 0x5C holds the bank ids: entry 0x5D is a counted list, 0x5E a single id.
`0x4507B0` reads them and calls `_SND_fn_bInitBank@4` for each, then `_SND_fn_bEndLoadBanks@0`.
`Snd_Cpa.ini`'s `FORCE_LOAD_BANKS=ON` is the switch behind `_SND_fn_bStartLoadBanks2@4`, the 0x5D
bulk path. `Game.dsb` loads banks 3 and 9 (pinned by `tests/format_tests.cc`); `Learn_10.dsb` lists
72, starting `0, 3, 4, 9, 10, 11, …`. Every id in the `.snd`, animation and script data refers to
these loaded banks.

## Music

The 1284 loose `.apm` files are the pieces: IMA ADPCM, 4 bits per sample, typically 2–3 s, format in
[FORMATS.md](../FORMATS.md#apm-music). The banks only ever reference them by name.

The sequencing is in the banks, not in a separate file: a type-11 theme is the ordered segment list
above. The DSB sections 0x5A, 0x5E and 0x6E have nothing to do with it.

Transitions and mixing go through the APM mixer server DLLs (`APMmxSVR.dll` / `APMP5SVR.dll`, chosen
by `Snd_Cpa.ini`'s `[DLL_Adpcm]` section); the in-process side is the `_SND_fn_lPlayTransitionSxd` /
`bSetNextTransitionSxd` / `vPauseTransitionSxd` family, reached from the theme player.

The executable prepares the next segment in advance and advances at segment boundaries. A request
uses the current entry's transition word: 1 schedules the new theme at the boundary, 2 schedules
this theme's tail first when one exists, and 0 calls the transition DLL's immediate path. The DLL's
exact fade shape has not been traced; the Bast_20 timing is described below. `SXD_DIST_SATUR` and `SXD_DIST_FADE` relate to sound
placement and do not establish a music transition rule.

For Bast_20, sector sound entries are dispatched by 0x412880; event 251:0 requests theme
404:0, whose sole entry is resource 0:237 (`silence.apm`). In the real-game recording the request
at 5.266 s is followed by the theme-player switch at 6.266 s. The immediate transition path in
0x459950 normally calls 0x458370, the mixer DLL's own transition with its default length. Only
when the one-shot flag 0x4A2438 is 0 does it call 0x4583C0 with an explicit length from 0x4B74A4
(then sets the flag back to 1). Procedure 363 (0x46FEC0) is the only thing that arms it: 0x453850
clears the flag and stores the script's float × 65536 (seconds in 16.16 fixed point) there. In the
shipped exe the flag starts at 1 and 0x4B74A4 at 0 (uninitialised .data), nothing resets either on
level load, and **no script in any of the 70 levels calls procedure 363** (2026-12-20, every actor's
scripts dumped). So every mode-0 change in the game uses the DLL's default, and the one second
in the Bast_20 recording is that default, not a script value. OpenRayman uses a one-second linear
fade for mode 0; the DLL's curve is still untraced. Event type 2 stops are a separate path and are
not established as this transition.

Where this came from: Rayman2.exe functions 0x412880, 0x4595D0, 0x459950, 0x458370, 0x4583C0,
0x455350, 0x455820, 0x46FEC0 and 0x453850; bank 251 and bank 404; and the read-only
`rec_bast20music` sound and theme-player logs; the flag's and 0x4B74A4's start values from
Rayman2.exe's .data; the procedure 363 search from helper report `music_fade.md` (Pi on Qwen4,
checked against the decomp, 2026-12-20). No mixer DLL curve was inferred from the timestamps.

The theme player's state is a block at 0x4B95B8 (`dbgSND_fn_bGetThemePosition`, 0x459760, returns
+0x14, +0x2C, +0x20): +0 active, +0x14 the theme resource, +0x18 a remembered repeat entry and +0x1C
its index, +0x20 the repeat state, +0x28 the current entry and +0x2C its index, +0x34 the entry
being prepared and +0x38 its index, +0x3C the resource prepared next, +0x40 a requested theme. A
loaded theme has its entry count at +0x1C, the tail at +0x20, the entries (0x18 bytes, first word a
resource pointer after loading, 0x459840) at +0x2C. 0x459460 advances: an entry whose +4 is nonzero
is remembered as a repeat point, +0xC drives repeating; 0x4595D0 queues a requested theme and picks
a transition from the current entry's +0x10. Scripts ask for themes with the ordinary sound
procedures (115, 117..119, 0x4691E0).

## Playing sounds in memory

For watching the running game (`tools/r2record.py`): voices are a linked list from 0x4B7470 (count
0x4B7478; inserted at 0x451B60, updated and removed at 0x452B70 on the sound thread). A record has
+8 the emitter (a super object, -1 for none), +0xC the channel, +0x10 the event, +0x18 the player
wrapper, +0x1C the resource, +0x20 nonzero while active, +0x28 a request serial, +0x34 next. Loaded
banks are listed from 0x514D50 (+0x3C next, +4 bank number, +0x24 tables: +4/+8 the events, 0x20
bytes each, +0xC/+0x10 the resources, 0x5C bytes each), which turns an event address back into
`(bank << 16) | index`. Both from a helper (GPT-6.1 Terra, read-only, 2026-11-01); the theme
accessor's fields and the list functions were checked against the decompile, the live chains wait
for a recording.

## Checks

A parser built from the above passes all 405 banks:

- header `[0]=0`, `[1]=0x2C`, `[3]=0x2C+events·0x20` and `[10]=file size`, with the five region
  offsets ascending and inside the file;
- only event types 1 and 2, and only resource types 1, 4, 8, 10 and 11;
- every embedded type-1 payload fits the PCM region, its offset is 4-byte aligned, and the payloads
  tile the region with no gaps;
- every group's size, offset and count fit the extra area, and each of the nine themes with a tail
  (+0x0C exceeding `count·0x18` by exactly 0x0C) resolves its +0x28 word to a real `.apm` resource;
- every external type-1 name exists as a loose file with the size the bank records.

Totals: 1012 events, 2055 resources — 1830 type-1 (740 PCM + 1090 APM), 78 groups, 147 themes across
85 banks with 2093 segments — 225 unnamed resources and 1764 distinct names.

## Where this came from

- Own analysis: the whole bank layout, the event and resource records, the four regions, the PCM
  tiling and the external-file sizes, all checked against the 405 files rather than a sample.
- Own analysis of `Rayman2.exe` (Ghidra decompilation and capstone, notes under `H:\r2export\re\`):
  `0x453990` (loading), `0x453BF0` (id fix-up and the region choice per type),
  `0x453F50`/`0x453F90` (the two lookups), `0x453870` (the `bnk_%d.BNM` name),
  `0x452D50` and `0x457E60` (the play dispatch and the type-2 stop), `0x4527D0` (pitch
  variation), `0x459840`/`0x459950` (theme load and play), `0x44D2F0` and
  `0x44D1E0` (the `.snd` fix-up).
- Own analysis of `0x45A510`, `0x45A0A0`, `0x45A1E0` and `0x45AD30` for group selection;
  the tentative +0x30 loop interpretation comes from comparing the installed bank records.
- Own analysis of `DLL/Snd_Cpa.ini`: the module names behind the four regions and the
  `SXD_DIST_*`/`FORCE_LOAD_BANKS` options.
- Not decoded yet: the complete group selection and transition rules (types 4, 8, 10), the transition DLL fade and the meaning of remaining resource flags, including +0x30. Event types 3, 4, 5, 9, 11 and resource types 2, 3, 5, 6 are handled by
  the exe but absent from the shipped banks, so their layouts are known only from the handlers.

What was wrong in the earlier notes (`H:\r2export\sound-report.md`), for anyone who still has them
open:

- the header is 0x2C bytes, not 0x40; the words it called header fields at 0x2C/0x30 are event 0's
  first two words;
- there is no variable pre-name metadata block, and the "outlier name gaps" in `Bnk_9` are simply
  unnamed resource records at the same 0x5C stride;
- `.snd` entries are `(event id, slot address)`, not `(size, pointer)`;
- the ids name **events**, not resources;
- `.apm` music is not embedded in the banks — the `.apm` names are external files;
- event type 2 stops rather than plays;
- resource type 11 is the music theme list.

Implemented in `libopenrayman` as `bnm_bank` (`include/openrayman/bnm_bank.h`, `src/bnm_bank.cc`),
which reads a bank's header, events, resources, PCM payloads, group and theme entries, including the
theme tail. `game_data::sound_bank(id)` finds `Bnk_<id>.bnm`. The data checks above live in
`tests/bnm_tests.cc`; `ortool bank` lists a bank and exports its samples, and `ortool sound` resolves
an id. Implemented since: the `.snd` reader (`snd_file.h`), the slots filled with event ids at load
(`game/include/openrayman/game/sound_slots.h`; ids, not pointers, which our player resolves), and the play requests queued
by procedures 115/117/118/119 and animation events of type 0 (`interpreter::take_sounds`). In
Learn_10, 496 slots are filled (Fix's 281 and the level's), and the first seconds ask for the
ambient loops (FORET5, RIVIERE3/4, WATERF2, AMBEGOUT), the portal's spirale.wav and Magic33.wav,
Rayman's stop events and his DECOL.WAV take-off.

### Where a sound comes from

Procedure 115 plays from the running (or named) actor through channel `DAT_004FF7D0`, and so do
animation events (0x41AFB0). Procedures 117, 118 and 119 pass -1 as the object (`DAT_004FF788`,
`DAT_004FF7D0`, `DAT_004FF78C`): no emitter, and 0x4520A0 starts them centred (pan 0x40, flags 3).
0x40A3E0 gives `DAT_004FF7D0` the actor callbacks; 0x40A0A0 measures a distance, clamped to
0.1..200 in 16.16 and shifted right 7, before the sound DLL turns it into volume and pan (not
traced further). The sample modules are WAVMWBVR.dll (with MMX) or WAVPWBVR.dll, resolved at run
time (`_SND_fn_lPlaySxd@20`, 0x1000B690 in WAVMWBVR). Our falloff is a stand-in: full within 8
units, silent at 30, named after `SXD_DIST_SATUR=8` and `SXD_DIST_FADE=30` in Snd_Cpa.ini; the loop
flag at resource +0x30 is likewise unconfirmed. Traced with GPT-6.1 Terra, 2026-10-31.

### Footsteps: variants by the ground

A variant set (resource type 8, 0x45A510) is a list of (resource id, selector) entries. A set of kind
1 (bank +0x24) is chosen by the sound type of what the actor touches (0x40A180: its contact report,
slot 5 at +0xF0 with dynamics flag 0x10 and report flag 0x10, else the wall at +0x78 with 0x40 and
0x04, else the ground at +0x50 with report flag 0x01; the game material's u32 +0x08); the first entry
whose selector matches plays, else the one matching the set's default (+0x1C), else nothing. Rayman's
footstep sets (bank 0 resources 125 and 109, 17 entries) go 0 PAS6/7, 1 PASBOU, 2 PASBOID, 3 PASPIER,
4 PASBOIP, 5 PASTER, 6 PASHERB (grass, Learn_10), 7 PASFEU, 8 PASMOU, 9 PASFLO, 10 PASSABL, 11 PASPLAN,
12 PASGRIL, 13 PASMET, 14 saut1 (the elastic launch), 15 AGRIPMUR, 16 bones. Procedures 117..119 have
no actor and use the default.

A weighted set (type 10, 0x45A0A0) first draws a number below 0x10000: under the set's +0x1C nothing
plays; the rest walks the entries' weights (second word). Rayman's panting set has 51760 (it plays
about one time in five), his jump voices 29788 (about half the jumps). The game also avoids repeating
the last pick; we don't yet. Traced with GPT-6.1 Terra, 2026-10-31.

### Level startup music (2026-11-04)

The Menu music does not come from an actor or a script handler. The last two u32 words of its
GPT are an enable flag and a sound event ID. Own analysis of the GOG executable: 0x403730 reads
the flag's low byte into 0x4A6ACC, resolves the next word as an event into 0x5013CC, and in
engine states 3 and 5 plays it directly through 0x452D20. In state 7, 0x403150 plays the stored
event via 0x40A5B0 and the same sound entry point. The event has no actor emitter. The exact
engine-state transitions and other state-specific behavior remain to be traced.

Menu's words are 1 and 0x01160000: bank 278 event 0, which plays theme resource 278:0, the
ten external segments MM01.apm through MM10.apm. Mapmonde has the same pair; Learn_10 has
1 and 0x00090009 (theme 9:12). The real game's Menu recording in
`H:/r2export/live/run1/music.txt` confirms theme 278:0. `Menu.dsb` loads bank 278; the event is
directly in GPT and has no Menu.snd slot. `ortool run Menu 600` reaches no music script request.
Procedure 117 (handler 0x4691E0) can start other levels' themes from scripts; Learn_10 also
uses the sector transition described below. OpenRayman now starts the enabled GPT event on
level load, through the existing theme player. Its simplified startup path does not yet model
all of the original engine states.

**The restart replays it (2026-12-20).** The restart entry 0x403150 ends by re-sending whatever
the checkpoint replay slot holds: 0x40A5B0(0) reads the stored event and 0x452D20 plays it, only
when the main state word 0x500380 is 7 (restart). The mode-2 full restart (a 0-HP death, at
0x4032A0) first puts the level's startup event (0x5013CC) back into that slot through 0x40A5A0,
so what comes back is the level's own theme — Ski_60's after its death script had replaced it
with silence (it is the replay slot that procedure 365 fills with the theme procedure 117 last
played; see "Player status").
OpenRayman replays it in `restart_level` (commit `3f1a2d9`); `ORTOOL_SOUNDS=1 ortool run` shows
the replay. Own analysis of Rayman2.exe at 0x403150, 0x4032A0, 0x40A5A0 and 0x40A5B0
(helper report `H:/r2export/handlers/music_31.md`), commit `3f1a2d9`.

**The "no music" startup event (2026-12-20).** Twelve levels name event 0x00FB0000 as their GPT
startup event: Astro_00, Bast_20, Bonux, Cask_10, Cask_30, GLob_30, Plum_10, Rodeo_10, Rodeo_40,
Rodeo_60, Whale_00 and Whale_05. It resolves (bank 251 event 0) to bank 404's only resource, a
theme with one segment: `silence.apm`. It is the data's way of saying "no startup music", so a
level like Bonux playing nothing at start is faithful, not a missing source — its scripts never
ask for another theme except the pause handler's menu music (checked with `ORTOOL_SOUNDS=1 ortool run Bonux 6000`). Own analysis
of the level GPT tails and the banks with `ortool sound` (helper report
`H:/r2export/handlers/music_31.md`).

### Sector sounds

Who asks for a theme: in Learn_10 not a script but a **sector**. A sector's data holds a list of
sounds played when the listener walks in (0x412880, called from the sector updates 0x4128D0 and
0x4054D0): first element +0x54, last +0x58, count +0x5C; an element is the sector super object
come from (null = from anywhere), the event slot (filled by the `.snd` files like the scripts'),
and the next element. The exe plays the entries whose "from" is the sector just left or null.
It does this for the actor at 0x4FF764, which is read from the level's header right after the main
actor; we take it to be Rayman (not confirmed). `ortool lights` lists each sector's entries.

Learn_10 has a single entry: sector 11 (the woods around the start, node 135) plays the 9:5 theme
when entered from sector 4 (node 102, where Rayman stands during the crash intro). That is the
hand-over in the recorded first visit (run4, 255.3 s: Rayman jumps from (64, 249, 33) to (30, 295,
-4), 0x90008 plays "from none" in the same frame). The other themes come from scripts (procedure 117,
no emitter); `Learn_10.snd` names the slots: 0x90009 (theme 9:12, the intro's) is played by node 45,
a level director, in its mailbox-98 step that also clears story bit 1133 at the level's start, so
it belongs to the intro and stops at the hand-over; 0x9000A (9:13) by node 39, a Globox kid, in its
mailbox-4 step mid-cutscene; 0x00EF0000 (239:0) by node 41 about 30 s later (ortool: 1811 ticks
apart; recording: 29.5 s), switching at the end of the playing segment.

Own analysis of the decompile and the run4 recording, 2026-11-02.

Which sector the listener is in: the one the sector update (0x4128D0) follows from the sector it was in and its neighbours, by priority, the same per-actor sector that wakes actors (interpreter `actor_sector`), not the smallest box that holds him. Jail_20 has the case that tells them apart: sector 1 (node 37, the chute) starts the chute theme (0x00DE0001, 374:0) only when entered from sector 3 (node 42, around the grate). A jump onto the broken grate's lip puts Rayman in sector 2's smaller box (node 40) for a moment, so by the box rule he entered the chute from there and the music did not start (user, 2026-11-08); followed, he stays in node 42 and the music starts as in run4 (197.8 s). Own analysis with a key replay in the engine, 2026-11-08.

### Player status (2026-11-02)

The player (`src/audio/sound_player.cc`, written by GPT-6.1 Terra from our task, reviewed here)
resolves theme events, decodes the external APM segments from the installed game and mixes them
with the effects. It follows the repeat and restart fields above; transition 0 is a cut for now, and
type-10 segment groups pick their first entry. The engine follows Rayman's sector each tick (the
lighting's smallest-box rule, not the exe's own sector search) and plays the sector lists, so a
first visit of Learn_10 starts the 9:5 theme at the hand-over. `OPENRAYMAN_MUSIC_LOG=1` logs each
segment: the first 12 segments of 9:5 switch within 0.02 s of the recorded game's (FO02 at 0,
FO03 at 4.78 s, ..., FO13 at 36.01 s against 36.02 s).

A theme is decoded on a loader thread when it is asked for and joins the music once ready, so the
mixer never waits on it (decoding under the mixer's lock stuttered the Globox kids' scene); decoded
segments are kept, since themes share many. A stop for that theme drops a load still under way.

Loudness: `tools/r2audio.py` measures the sound output (Windows loopback, RMS and peak every 50 ms)
for both the real game (r2record's `audio` topic) and ours. Lined up on the same segments, the real
game's woods theme (volume options at maximum, run5) measured 6.4 dB below ours at the samples' full
level, so the music now plays at 0.48 of it; ours then measures 0.8 dB from the game's. The
effects, from run6 (sound.txt tells which effect made each loudness peak): Rayman's jump take-off
(DECOL) peaked 8.5 dB under its sample's peak, the landing roll (ROULSOL) 8.3, the ricochet 6.0,
the splash (GERBE) 11.9, so effects play at 0.38 (-8.4 dB). Ours had peaked at -0.1 dBFS over the
same route, the game at -6.9. Where the game's DLL applies these levels is not read; both stand in
for it, measured with the volume options at maximum.

Open: the transition DLL's fade; group selection; the intro's theme (comes with the intro). These rules come from our reading of 0x459460, 0x4595D0, 0x459670 and 0x459800
and the run4 recording.

## Distance volume

The sound DLL's distance-to-volume callback reaches 0x459C90 / 0x459D30 in Rayman2.exe. With
Snd_Cpa.ini's saturation 8 and fade 30 the curve is 127 at 8 units and below, falls linearly towards a
zero at 8 x saturation (64), and stops falling at the fade distance: beyond 30 units a sound keeps
volume 77 (127 x (64 - 30) / (64 - 8), in 16.16 fixed point). A fade below the saturation removes the
hold. Our earlier stand-in went silent at 30, which hid far sounds such as the Jail_10 intro
counter's click (event 0x008A0000, bank 138 event 0, procedure 115). Panning and the listener remain
our approximation. Code: game/sound_placement.h.

Where this came from: own reading of the exe at those addresses (Sol, 2026-11-07), prompted by the
user hearing the counter click in the real game and not in ours.

**Per-actor distances.** An actor can carry its own saturation and fade (actor +0x2C: a pointer to two 16.16 values). 0x415930, the actor sound type's +0x5C callback, copies them into the emitter info for 0x451F30, which sets info flag 0x10; the wave DLL's `_SND_fn_vParam3Dto2D` (WAVMWBVR.dll 0x1000B1E0) then computes each microphone's volume with `_SND_fn_ucDistanceToVolumeEx` (0x459D80, the same curve with those two numbers) instead of the default. Most actors that have them use a fade beyond 8 x saturation, so there is no held floor and the sound goes to nothing at 8 x saturation: Jail_20's chute fans (nodes 29, 30) carry 8 and 80, so they are silent beyond 64 units and not heard from the starting cell (user, 2026-11-08). Others hold at a quieter floor (Jail_10 nodes 9 and 10: 1 and 7). Per microphone the DLL also skips an emitter whose 0x40A1F0 gate is 0: the camera sector's hearing list (sector data +0x48, count +0x50; element sector, flag, next) names the actor's sector with flag 0; Rayman's own sounds always pass. Where this came from: own reading of the exe and WAVMWBVR.dll in Ghidra and capstone, 2026-11-08, after a DeepSeek job (H:2exportean95) found the gate. Code: `sound_placement` and `camera_hears` in src/main.cc.

### Learn_10 distant creak investigation (2026-11-13)

The sound log's node number is an index into the rendered actor array, not necessarily a scene-tree
node number. In the reported recording, logged actor 51 maps to scene node 53. Its actor +0x2C
points to the 16.16 pair 1000, 2000, so the distance curve gives full gain at 96.6 units. Event
0x00A80000 resolves to bank 168's GRINCE3.WAV. This identifies the reason for its placement gain;
it does not establish whether that actor should have started the sound while hidden or inactive.

Own analysis: inspected the level data with `ortool scene` and `ortool peek`, resolved the event
with `ortool sound`, and inspected 0x452B70: the sound thread recalculates placement for active
voices. OpenRayman likewise updates voice placement from the current actor transform and camera.
Whether the listener and source eligibility match the original remains to be established.

The follow-up engine trace found event 0x00540002 (bank 84 event 2, resolving to bank 363
resource 0, `helpitch.wav`) repeating every 960 ticks from logged actor 51 after placing Rayman
near (18.9, 185.4, -4.7). It started at gain 1.000 at 91.4 units. The same sound occurs from
logged actor 65 near the starting cage. The resource's +0x30 word is zero, so our player treats
it as a one-shot, not a loop. The nearby creak is a separate animation event from the same
emitter. These are candidates for the reported crying and creak, pending a listening comparison.

At the instant of the actor 51 event in this reproduction, its super-object hidden bit was clear
and its standard active flag was set. Thus suppressing sounds merely because their source is
hidden or inactive would not explain this reproduction. Own analysis: instrumented an engine
run and resolved its event and sample with `ortool`; compared the active-voice update with
0x452B70 and animation event dispatch with 0x41AFB0. The exact reason for the difference from the
original game remains unresolved; no change to the placement or animation rules has been made.

### Distance pair units and metric (2026-11-13)

The raw pairs provide no evidence of a divide-by-100 or a float encoding. Learn_10's logged
actor 51 (scene node 53) and actor 65 (scene node 67) each store `03E80000 07D00000` at their
actor +0x2C target; Jail_20's scene nodes 29 and 30 store `00080000 00500000`; Jail_10's nodes
9 and 10 store `00010000 00070000`. Interpreting these as 16.16 gives 1000/2000, 8/80, and 1/7
respectively. Procedure 364 at 0x46FF00 evaluates two script integers and writes them shifted left
16 to that actor block (the setters at 0x42DB20 and 0x42DE40 write the first and second words).

Own analysis: 0x58CB0 calls 0x58B60 for the INI pair, then 0x459CF0 and 0x459C90 install the
defaults. The installed INI supplies saturation 8 and fade 30. 0x459D80 compares a signed distance
against the first word and the second word, replacing a second word below the first with an
unlimited value; it uses eight times the first as the zero point. In the installed WAVMWBVR.dll,
0x1000B1E0 subtracts listener and source positions, calls the export resolved as
`_SND_fn_rPseudoNormeVectorSnd` at 0x45B2F0, and passes the result with the optional pair to the
extended curve. 0x45B2C0 implements the approximate norm by combining two components as the
larger absolute value plus half the smaller, applied twice. Thus the distance is not squared.
OpenRayman now uses the same approximation (it used the straight-line distance before). It runs
up to about 1.2 times longer, and that matters at the edge of a curve: from the Jail_20 corridor
(camera 714.0,133.5,459.6) the chute fan (660.5,152.1,450.8; its own pair 8 / 80, silent past 64)
is 57.3 units in a straight line but 67.2 by the approximation, so the exe keeps it silent there
(card 114; found by a DeepSeek helper, checked against the decompilation of 0x45B2F0/0x45B2C0).
For the earlier 89.2-unit placement either distance stays far below 1000.
The separate callback at 0x415930 is an unnamed code label absent as a separate file from the
provided decompile; its precise input and copies have not been independently rechecked here.

In an instrumented OpenRayman start with the requested fixed camera and a placement to wake the
emitter, event 0x00540002 still started at gain 1.000 at 89.2 units. A near-cage camera logged
the same event from actor 65 at gain 1.000. Neither result establishes what the original game
actually plays there; the underlying discrepancy remains open and no rescaling was applied.

### Crying and actor sleep (2026-11-13)

The real-game `rec_crying/sound.txt` recording identifies the crying as event 0x00C30000,
not `helpitch.wav`: bank 195 event 0 chooses bbpleur1/2/3. The emitter is the three-kids
actor, scene node 39 (actor-array log index 37). Its five-frame animation in states 1 and 7
contains two cry events; state 4 also contains two. The earlier helpitch identification above
was an incorrect candidate, not the crying.

A diagnostic engine run positioned Rayman beside the kids and gave node 39 the same script
signal used to enter its scene. The cries began at ticks 225 and 236. Moving Rayman farther
into the cave to (-40,181,1.6) put him in scene sector 100; by tick 303 the kids left the
active set, and the last cry start was tick 263. At (-49.9,178.9,1.6), Rayman remained in
sector 98, whose wake list includes the kids' sector 127, so that position alone did not put
them to sleep. The real recording specifies the camera, not Rayman's exact position.

Own analysis of the executable: the sector transition 0x40B7B0 sends departing actors to the
sleep list, then 0x40B410 clears their active flag and calls 0x453040; 0x451DC0 stops all
voices associated with that actor and sound type. OpenRayman already stopped advancing an
inactive actor's animation, but left previously started one-shot voices playing until their
samples ended. It now stops those voices on sector deactivation; ordinary hidden or removed
objects retain the existing one-shot behavior. Unpositioned script sounds use source zero,
matching the executable's lack of an emitter, so actor sleep does not stop them by accident.
The sound log records starts rather than voice endings; it confirms the actor stopped issuing
new cries, and diagnostic logging confirms the new stop path ran. The manual signal and
teleport exercise this transition but are not a complete replay of the user's route.

### The "crying" far from the kids was the cage (2026-11-14)

The kids (scene node 39) do not wake again after the cave. A headless replay of the whole
route (`ortool run` with `ORTOOL_START=new`, Rayman put at the kids' scene waypoint
(-66.5, 206.5), the scene played, then moved through the cave to the far spot and into
sector 0) gives: cries 0x00C30000 in pairs every 40 ticks during the scene; node 39 leaves
the active world when Rayman enters sector 3 (the mushrooms; its wake list is sectors 19, 10,
2, the kids are in 9) and its flags stay 0x0A with no sound from it through sectors 10 and
0, whose wake lists (19, 3, 0 and 19, 10, 1, 14) do not name sector 9 either. That matches
0x40B7B0/0x40B290/0x40B620, which only ever wake the main actor's sector and its +0x3C list.

What starts at the far spot (camera -12.1, 196.8, -2.6: Rayman just inside sector 0's box,
x >= -13.1) is the hanging cage, scene node 53 in sector 1, woken by sector 0's list: GRINCE2,
GRINCE3 and the prisoner's `helpitch.wav` (0x00540002), at full gain from about 100 units
because the cage carries its own sound distances 1000/2000. The real game wakes it there too
but keeps its brain off until Rayman is within 90 (the far flag, standard +0x29 bit 0x80,
see scripts.md "The far flag"), so it stays in its silent one-frame state. With the flag
computed the replay is silent from the mushrooms to the far spot and beyond; the cage starts
its creak the tick Rayman comes within 90, as in the user's `run4` recording.

Where this came from: own headless replays and reading of the decompiled exe (addresses in
scripts.md); the real timing from the user's `run4` and `rec_crying` recordings.

### Returning to the kids (2026-11-14)

The outbound route above keeps node 39 asleep; walking back into its wake region
must reset it before waking it. The native path is the main actor's sector-follow
`0x4128D0 -> 0x4063E0 -> 0x406360 -> 0x405E50` (mode 4), followed by activation
`0x40B620 / 0x40B4C0`. The indirect actor-part callbacks restore its initial
brain, state and custom flags. Its first behaviour then chooses the vocal return state
again. See scripts.md, "Reset on entering a wake region", for eligibility and
callback addresses. OpenRayman now applies that general sector-entry rule.

Where this came from: own executable/table analysis and the user's
`rec_kids_back` recording: three returns at 5.375/5.391, 23.250/23.266 and
51.875/51.891 seconds show behaviour 1 -> 0 -> 1 and custom flags
0x10800 -> 0 -> 0x10800. The transient initial state is 0x21E38CCC;
0x21E38EAC is the return state selected immediately afterwards. Its sound is
`0x00090003` (`troisBB.wav`), followed by `0x01410000` (`bb_norm1.wav`), exactly
the events in this recording. The scene's `0x00C30000` is a separate cry event;
the return-state animation does not contain it. The kids have
no reflex or script branch that returns behaviour 1 to 0. Headless repeated-return
sound verification and regression details are in `build/helpers/wake110b_report.md`.

### Learn_30 one-time oxygen Lum

The ordinary and reusable oxygen Lum branches request two effects on pickup. In the ordinary
pickup recorded at tick 3213 in `rec_20261118_145746`, bank 50 event 0 (`RIGOL8.wav`) played from
the Lum at placement gain 0.976, and bank 23 event 0 (`air6.wav`) played from the camera actor at
1.000. Both bank resources use volume 127. Those gains describe distance attenuation before the
effects mix, which also applies the global and per-source script factors. A matched original-game
recording is needed to compare audible levels. Own analysis of the OpenRayman F10 capture, the
shared Lum model in Learn_30, and the installed banks with `ortool brain`, `sound` and `bank`.
