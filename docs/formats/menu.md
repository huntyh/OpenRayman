# The main menu

## Engine Options (cards 25 and 61, 2026-11-18)

The main menu's Options entry now opens our own page, with the game's screen-slot
font, blue/white gradient, yellow selection, pulsing letters and butterfly. This
replacement applies to the **Menu level main menu** and, since 2026-11-25, to the
**in-level pause menu**: Fix's pause controller (actor `04/00 +0x13E64`) shows its main
list in normal behaviour **7**, with the selection in var16. Its confirm rule (`0d/00
+0x2D388`, input action 9) builds the stock Options list (IDs 0x173, 0x174, 0x175, 0x172)
for var16 == 2 and switches to behaviour 6. Ours catches that confirm first, runs our page
while the controller's think is held, and on Back restores the pause list (relabelled when
the language changed). Provenance: own bytecode reading with `ortool brain <game> Learn_10
04/00+0x13E64`; checked headless with `--keys` (Esc, Down, Down, Enter). The pages are
Sound, Display (screen, display mode, Vsync, FPS limit), Graphics (antialiasing, renderer
in Vulkan builds, loading screens, visual improvements) and Game. The labels and layout of the replacement are OpenRayman's design.

The stock path was traced with `ortool brain <game> Menu 6` (and node 39 for the
scene/cursor context). Node **6**, normal behaviours **2 and 11**, handles the two
main-menu variants. Confirm action 9 (`06/00 +0xB4C`) at `var17 == 3` hides the
main slots, sets IDs **0x173, 0x174, 0x175, 0x172** at y=200/400/600/800, and
switches to **behaviour 3, reflex 0**. These entries lead to display, sound,
controls and Back. The display branch reads mode function 260, availability 262
and brightness 263; the sound branch reads 256/257, draws two kind-120 gauges
through 503, and uses behaviour 4 / reflex 4 to change volumes through 152/153.
Procedures 505..507 own the text slots, as described below. These old display
and control pages are not useful configuration for our SDL/OpenGL engine.

`src/main.cc` installs `interpreter::before_think` for this controller. Before
either main-menu behaviour can consume confirmation on selection 3, it saves
the text table and opens `game::options_page`. While open, that hook skips
**both the controller's reflex and normal scripts**. No stock Options branch,
gauge or input handler runs. The rest of the Menu scene keeps animating. Our
page fills the same `screen_text` table used by 505..507, so it goes through
the existing font, tint, pulse and centred 4:3 drawing path, rather than a new
overlay font. The butterfly still reads controller variables 53/54; these now
follow our selected row. Move uses sound event **29**; confirm/back uses **28**,
queued through procedure 119. The dump's 0x66C03F0 / 0x66C03D0 are saved
references replaced by Menu.snd at load, not playable event IDs.

Up/Down selects a row; Left/Right changes its value; Enter opens a sub-page or
selects Back; Esc returns one page. Closing the root restores the saved slots,
refreshes the six main-menu labels in the current language, restores the
butterfly target to Options, and waits for the navigation keys to be released
before resuming the original controller. Its behaviour, selection, schedules
and variables have otherwise remained on the main menu throughout the visit.

| Page | Entries |
| --- | --- |
| Sound | Music and effects volume, 0..100% in 10% steps; affects existing playback immediately |
| Display | Windowed/Borderless/Exclusive, exclusive resolution/refresh; Vsync On/Strict/Off (the same implementation as F9); FPS limit Off/30/60/90/120/144/165/240; loading screens On/Off; visual improvements On/Off |
| Game | English, Français, Español, Italiano, Deutsch (the five language-prompt choices); autosave for the active slot; cutscene skip |

Autosave displays **No active save** and cannot be changed until a slot is
active. A choice updates the existing `autosave_SlotN.txt` and live save session;
it does not write a save or choose Slot1 implicitly. Config values are in
**`save_root()/openrayman.cfg`**, a simple `key=value` file beside the slots.
Keys are `music`, `effects` (0..10), `fullscreen` (0=Windowed, 1=Borderless, 2=Exclusive), `vsync` (0=On,
1=Strict, 2=Off), `fps_limit` (0=Off), `loading_screens` (0/1), and `language`
(0..4; -1 leaves the existing preference/prompt in charge). Missing, unknown
or malformed entries retain defaults. Writes stage a complete temporary file
before replacing the config contents. Failure is reported on the page.
Language selection also retains compatibility with our `language.txt`.
Config loads before command-line parsing, so `--vsync`, `--fps-limit` and
`--loading-screens` override it. Menu edits and F9 persist the resulting choice.

The theme mixer and the separate music preview player multiply the user's
music gain by `script_volume[1]/127` (152, read by 256) and channel-1 factor
(423). Sample voices, including dialogue, multiply the effects gain by
`script_volume[0]/127` (153, read by 257), global channel-0 factor (424), and
per-source channel-0 factor (422). Existing resource volume, spatial gain,
panning, music transition fades and the loading-screen master fade still
multiply these gains. Mixer settings are transferred under its audio mutex,
so changing a slider also changes voices and music already playing.

The small entry tables in `game/src/options.cc` are the extension point.
Explicitly reserved, with no controls implemented yet: cutscene bars **#5**,
widescreen/HDR **#43**, antialiasing **#51**, rumble **#102**.

Validation: headless tests cover config round trips, invalid/missing entries,
write failure, wrapped navigation, page back/close, volume bounds, read-only
no-slot autosave and selection-slot flags. Engine captures exercise opening,
editing, sub-pages, Esc return, active synthetic-slot autosave and CLI
precedence at 1280x720 and 960x720. Capture paths and run notes are in the
maintainer's local `NOTES_OPTIONS.md`; screenshots remain outside the repository.

Provenance: own reading of Menu node 6 bytecode and the existing clean-room
screen-slot implementation; read-only Ghidra text exports for **0x451880**
(channel factors), **0x453680** (volume getter) and **0x469960** (language
selection). The stock slots/rendering provenance is detailed below. All new
page/navigation/config code is ours; assets are loaded from the installation
at runtime. No executable code or game assets were copied into the repository,
and no installed saves or original-game options files were read or written.

See [text.md](text.md) for the 2026-11-07 comparison of dialog/narration and
menu/HUD paths, corrected screen-camera projection, font-root loading, inline
texture-bank selection, and the remaining colour/spacing live reads.

The game's front end. Unlike most engines of its time, Rayman 2 does not draw its menus with a
separate UI system: the menu is an ordinary OpenSpace level (`World/Levels/Menu`) with scenery,
actors and AI scripts, and the engine adds a screen-space text layer on top. This note records what
that level is made of, what it loads and runs, and how the text on it is drawn.

What it does *not* yet answer is the exact screen layout: where each button sits and what it says.
The text itself is drawn from a table of 50 screen slots that the scripts fill a character at a
time; how it is arranged is described under [the screen-text layer](#the-screen-text-layer).

## The Menu level

`Menu` is the first of the 70 levels in `Game.dsb`, and the one the engine boots into.

- `Menu.sna` 638,463 bytes — scenery, actors, AI brains (the usual SNA block set)
- `Menu.gpt` 286,888 bytes — level header (Fix actors, world roots) and the animation bank
- `Menu.ptx` 7,180 bytes — texture slots and names
- `Menu.dsb` 369 bytes — sound banks and one vignette texture
- `Menu.snd` 1,160 bytes — the level's `(event id, slot address)` pairs

A GFX card from the original 3-CD release is not needed: the exe contains a three-entry table of
per-disc file lists (`MENU0.DAT`, `GRAPHICS0.DAT`, `LEVELS0.DAT`, …, then the `…1` and `…2` sets at
0x4a2090..0x4a20ec). Only the `0` set is ever used on the PC build, because the code that reads the
table loads `LEVELS0.DAT` unconditionally (0x44DE60, 0x44EB40). The `MENU*.DAT` entries are looked
up by nothing.

### What the level contains

Read with `ortool scene Menu`, `ortool level Menu` and `ortool brain Menu`:

- 61 super objects in one tree: 38 of type 2 (actors), 15 of type 0x20, 4 of type 4 and 4 of
  type 1 (sectors and containers).
- 58 level textures and 257 Fix textures. The level's own textures are the woods it stands in
  (`textures_foret`, `textures_petibois`, the stream and fern textures) — the same art as
  The Woods of Light, because the main menu shows Rayman standing in that scenery.
- Characters: `frans_corps`/`frans_corpstete` (Fransesco, the whale-like thing behind Rayman at the
  start of the game), `baleine_*` (a whale), Lums and their wings.
- 30 actors with a brain, 16 AI models, 163 behaviours, 325 scripts, 47,866 script nodes.

The main menu brain is node **39** (model at `0d/00 +0x1C`, 46 behaviours, 16 reflexes, 115
variables) with node **2** (11 behaviours, 97 variables) alongside it.

### What its scripts do

`ortool brain Menu 39` shows ordinary gameplay script, not a special UI dialect: it reads the input
actions from Fix (`condition_44(input @06/00 +0xC24)`, `+0xC0C`, `+0xBF4`), compares the cursor
actor's position against the entries it can point at (`actor 39.field_0 - field_0`, a 2D distance in
the XZ plane), and switches state as the cursor moves. The states of node 39 are plain animations of
Rayman and the cursor: 312 states, mostly 4–48 frames, several of them looping.

So the menu's logic is the game's own AI bytecode and needs no new interpreter features. What it
*draws* is the missing half.

## Textures the menu uses

The interesting part is where the words come from. They are not in the level.

- **`textures_alphabet`** in `Textures.cnt` holds **238** glyph textures, one per character:
  `s_a_aaa`, `s_b_aaa`, … `vs_a_aaa`, accented `s_accae_aaa`, digits and punctuation
  (`s_2point_aaa`, `s_interro_aaa`, `s_guillemet_aaa`, `s_pcent_aaa`). The names separate an ASCII
  families (`s_`, `vs_`); the sizes differ per glyph, so each glyph is cropped from
  its own texture rather than read out of a shared atlas. They are resolved through Fix's texture
  table, so they are available in every level, not just this one.
- **`textures_background/logo_*`** are the title art: 18 textures in six groups of three
  (`logo_00/01/02` … `logo_50/51/52`), each group a short animation.
- **`menu_maa_txy.gf`** (`effets_speciaux`), plus from `textures_objets/divers`
  **`bouton.gf`**, **`support_bouton_anu.gf`** and **`haut_bouton2_nz.gf`** (button, support and
  highlight), and the two mouse cursors **`curseur_nz.gf`** and **`curseur_nz_drag.gf`**.
- `Vignette.cnt` supplies `Rayman.gf` and `UbiSoft.gf` (the logos shown before the menu) and one
  loading picture per level (`VigLoadLearn01.gf`, …); `Menu.dsb` names `Vignette Rayman.bmp`. On a
  normal game start the engine shows `UbiSoft.gf` before the menu (`game/include/openrayman/game/startup_splash.h`,
  `loading_screen::draw_splash` in `src/renderer/loading_screen.cc`, wired in `src/main.cc`),
  fading in and out over black (~2.25 s total, skippable, disabled with `--no-splash` or `OPENRAYMAN_SPLASH=0`).

### The text is typed out, with sound

`Menu.snd` resolves bank 0, event 0 to `alphabe1.wav`, and `Menu.dsb` loads sound bank 0. Bank 0
also carries `Menu1.wav`, `Menu3b.wav` and `Menu4.wav`. Together with the 238 per-character
textures this is the familiar Rayman 2 flourish: the menu text appears letter by letter, each
letter with the alphabet sound. The scripts drive the letters; the engine only draws them.

Proven: the glyph set, the sound, that the level asks for both. The letter-by-letter order is not a
special effect at all — it falls out of the design below.

## The screen-text layer

Screen text never touches the level's geometry. The engine keeps a table of **50 text slots**, and
the scripts fill them one character at a time through procedures 505..507. A slot holds the text,
its screen position, its colour and a few flags; a per-frame pass draws every visible slot.

### The slot table: 0x4E1080, 50 slots of 0x1C bytes

Cleared at load by 0x465A20 (which walks to 0x4E1608), so `(0x4E1608 - 0x4E1080) / 0x1C` = 50.
Fields, from the setter code (0x465A50, 0x465AA0, 0x465BE0):

| Offset | What it is |
| --- | --- |
| +0x00 | `char*` to the text, or 0 for an unused slot |
| +0x04 | screen X (`param_2[1]`) |
| +0x08 | screen Y (`param_2[2]`) |
| +0x0C | size / scale, a float (`param_2[3]`) |
| +0x10 | alpha, 0..255; the drawing pass halves it for the selected character |
| +0x12 | pulse flag: non-zero expands and contracts each glyph on a sine |
| +0x13 | flag byte: 0x01 alpha ramping in, 0x02 ramping out, 0x04 flash a character, 0x08 shake, 0x10 colour mode set; the setters clear single bits with 0xEF / 0xF7 / 0xFB |
| +0x14 | one-based character index being flashed |
| +0x18 | colour mode: 0 default, 1..2 red, 3 yellow |

The bytes at +0x11 and past +0x19 are not read by anything found yet.

### Procedures 505..507 (handler 0x4731B0)

The same handler serves all three, switching on its own node's parameter (`[node-8]`), which holds
the procedure index, so the branches carry the constants 0x1F9, 0x1FA and 0x1FB:

- **505** (`0x1F9`, `FUN_00465A50`) = `(slot, position, string, value)`: sets the slot up. The
  second argument is a vector used as its screen position, the third is the text (0x4829D0 turns
  the value into a pointer; a text value's pointer is its first word), and the fourth is stored
  beside it — the slot's +0x10 byte, the alpha field. It also zeroes the wobble and flag bytes.
- **506** (`0x1FA`, `FUN_00465AA0`) = `(slot, what, value)`: the field setter. It switches on an
  integer `what`: 0 sets the alpha, 1 the flash flag, 2/3 the colour mode, 4 the size, 5 the flash
  character index (and flag bit 0x04), 6 the shake flag, 7 a three-way mode that sets flag bit 0x10.
- **507** (`0x1FB`, `FUN_00465BE0`) = `(slot, index, character)`: writes **one character** into the
  slot's buffer at that index.

That last one is the whole typing effect. A Menu-level actor runs a loop like
`procedure_507(var17, var59 + 3, var58)` followed by a sound event and a wait, so the next letter
appears a tick later: the letters and the `alphabe1.wav` come from the same loop. The three Menu
actors that use these are nodes 3, 5 and 6 (3 and 5 set slots up with 505, 6 also walks the
characters). No Learn_10 actor calls any of them.

### Drawing: 0x465C10, once per frame

Called from the frame update at 0x460670 (after the world, 0x4658B0 and the screen rectangles).
For each slot with a non-zero text pointer it:

- runs the alpha ramps: flag 0x01 lifts the alpha towards 255 and clears itself at the top, flag
  0x02 lowers it towards 0 the same way. The step is the frame time (0x4B9B04, seconds) times 200
  (constants -200 at 0x49CBD0, 200 at 0x49CBD4), subtracted from the byte and truncated by ftol,
  so at 60 frames a second a fade in climbs 3 a frame and a fade out drops 4; slots at alpha 0 are
  skipped entirely, which is why setter mode 2 lifts a zero alpha to 1 (own analysis, capstone);
- if flag 0x08 is set, it asks 0x465E30 for the string's bounding box and lays the text out with
  the shake phase folded in;
- then draws the string with 0x4660B0.

### A string becomes quads: 0x4660B0

The text is a plain byte string plus **inline control codes**, all introduced by `/`:

| Sequence | Effect |
| --- | --- |
| `/L:<x>:` | left-align and centre the block on x (the centring maths is `(1000 - width) / 2`) |
| `/C:<x>:` | centre on x, and it toggles a flag each time it is seen |
| `/O:<colour>:` | colour code: 0 and 600 are the default blue (0x6E, 0xBE, 0xFF), 200 is red (0xFA, 0x46, 0x46), 400 is yellow (0xFF, 0xFF, 0x78) |
| `/c:` | toggles a colour/state flag |

Between codes, each character advances by a slot-size-dependent fixed width. Spaces advance by 60% of that width; punctuation is vertically offset as described below. The flash counter counts each character including spaces, but excludes control codes.

The glyph comes from `0x424E90(character)`: a font object's pointer at 0x4A727C holds an array of
0x14-byte entries, one per character, each pointing at a texture. The object itself is part of the
level's loaded data — 0x403730 sets `DAT_004a727c` through 0x44CFC0, which is the engine's
relocation reader (it adds a block's load delta to a stored address), not a constructor. So the
font object is saved in Fix with the rest of the engine's data, and its glyphs are the
`textures_alphabet` set above — 238 of them, which is why every letter, digit and accented
character works in every level. The character is mapped by 0x465D40: bytes 0x61..0x7A (`a`..`z`)
are shifted down by 0x20 onto the upper-case slots, so the font is case-insensitive.

Whether the alphabet lives only in this level's Fix data or is shared by all 70 is the one link not
yet read; the glyph entry shape (0x14 bytes, texture pointer per character) matches the 238.

### The menu's own strings

The strings sit in the level's data, not in the exe. In `Menu.sna` block `0d/01` (base
0x7920020), as `u8 length + bytes + padding + u32 kind` records:

| Virtual address | Record |
| --- | --- |
| 0x7948CA0 | `/c:/o200:cheat active` |
| 0x7949380 | `http://www.rayman2.com/` |
| 0x79291F8 | `/o200:` — a colour code on its own |

So the menu's text is written in these codes inside the level the same way a level's own text is.
The `cheat active` line confirms it: the menu shows status lines, not only buttons.

The `http://www.rayman2.com/` record is the **Site Rayman2** entry's target. Node 6 runs it from
the rule at `0d/01 +0x4A7C` — behaviour 2, guarded by input action 9 (`+0xB4C`: Enter, Space or pad
button 10) — in the branch `var17 == 4`, i.e. when the cursor sits on entry 4 of the six the menu
types (ids 0x166, 0x167, 0x16D, 0x168, 0x16A, 0x16B: New game, Load, Delete, Options, Site Rayman2,
Exit; "The boot flow" above). The statement is `procedure_369("http://www.rayman2.com/")`, and
procedure 369 is the level scripts' only way to ask the desktop to open something.

Procedure 369 (`0x470210`) checks its node's own parameter is `0x171`, evaluates its single
argument, resolves it through 0x4829D0 — the same helper 505 uses, so the argument may be a string
or a text id — and calls `ShellExecuteA(nullptr, nullptr, string, nullptr, nullptr, 0)`
(`SHELL32.dll`, import slot 0x49C220; the strings are ours to read, nothing here is copied). The
shipped executable carries this function **twice**: at 0x470210 in `.text`, where the call is
replaced by NOPs, and byte-identical at 0x587210 in the `.extra` section (`0x117000..0x1B3000`, the
section the entry point 0x5FCC0 also lives in), where the six pushes and the call are intact. So the
entry is dead twice over: the address is gone, and the copy the procedure table names no longer
calls the shell.

OpenRayman implements 369 as an engine hook (the `game/` library has no SDL): the handler resolves
the argument and hands it to `interpreter::on_open_url`, which `src/main.cc` points at
`SDL_OpenURL`. Any URL a script asks for opens `https://github.com/huntyh/OpenRayman` instead — a
deliberate difference, listed in `docs/IMPROVEMENTS.md`.

**But most of the menu's labels are not strings at all.** The calls that set them up pass an *id*
(type 0x24) rather than a text value, and the exe resolves both through the same helper (0x4829D0):
a text value's pointer, or 0x494C70 for an id. That function indexes the game's string table, and
the table it picks is chosen by the low byte of 0x500FA8 — the **language**. At start-up 0x403730
reads `RAYMAN2 / Language` from the ini (the GOG install ships `Language=English` in `ubi.ini`),
matches it against a table of 0x28-byte entries, and stores the matching index there. The strings
live in Fix with the rest of the engine's data, one array per language, and the id is the index
into it.

That is why this level's own strings read like leftovers: the direct strings are the CD-insert
warnings (`"/c:cd missing!"`, `"/c:insert the cd"`, `"/c:and"`, in node 3's `if var63` branch), which
never show on a hard-disk install. The real labels (`New game`, `Options`, `Quit`) are ids.

Reading the id table is the next step, and it needs the language arrays in Fix. Until then the
engine's `screen_text` has the slot state but no words for those slots.

Named actors give the rest of the shape. The scene's own name table (first 0x2000 bytes of the SNA)
has `Levelmenu`, `YAM_GenMenu`, `YAM_CurseurMenu`, `ARG_CurseurMenu`, `YAM_PtizetreMenu`,
`YAM_GenCibleCamera`, `YAM_PosCam_Smooth`, `GenCamera`, besides the characters the level shows
(`francesco`, `baleine`, `bebe_globox`, `Krabos`). The cursor actor is `CurseurMenu`; `Levelmenu` is
the menu's own controller.

### The FON module

The font itself is a **licensed third-party module**, statically linked: its identity strings sit in
`.data` at 0x49F6C0, `Module FON`, `FON V1.0.0`, `2D-FONT module`, `Oct 15 1999`, right after the
per-module descriptor of the engine's own module table.

Its API is a 6-pointer record at 0x49F5B8 (start 0x414910, then 0x414680, 0x414690, 0x414720,
0x4147B0, 0x4148A0), reached through the engine's attribute table at 0x49F4C8 — 14 records of
0x18 bytes, walked by 0x40BCC0 with the callback at +0x10. Each record is an engine attribute
(rather than a super-object type): the init callbacks create the `+0x28`, `+0x2C`, `+0x30` and
`+0x34` objects the module owns in the engine's UI object, and the FON entry points sit at records
10, 11 and 12.

Read from the entry points: 0x414690/0x414720 create and destroy a font object at `+0x28`;
0x4156E0/0x415770 the same for `+0x2C`; 0x415440/0x415550 and 0x414F40/0x4150C0 for `+0x30` and
`+0x34`; 0x4147B0 resets an object (and asks 0x4123D0 whether it can); 0x415430 and 0x414E80 are
size queries (0x24 and 0x78); 0x4155E0 and 0x4150C0 validate. They use the engine's allocator
(0x414710) and error reporter (0x402810, message 0x30).

Raised by the Menu level's own actors, not by the engine: node 3 sets six slots up with
`procedure_505(0, vector(0, 700, 16), ...)` and its siblings, node 5 fills in more, and node 6 runs
the character loop.

Still not read: which of the four objects draws what, and the exact screen positions of the menu's
buttons. The level's data refers to them by path in the form `menu\menu.wp^Isolate^WayPoint:`
(found twice in `Menu.sna`, around offset 0x9B6E8), and no `.wp` file exists anywhere in the
install — so those are references into the level's own waypoint list rather than to a separate
file.

## The boot flow (2026-11-02)

Node 6 types the menu. At startup it reads procedure 344's two bytes (0x500FA4, both 0 at
boot; 343 sets them and 345 the third, so a level can ask the menu to open somewhere else) and,
when both are 0, tests story bit 1006 in the Fix actor's bit array (`actor 3.var42` in this
level):

- bit 1006 clear: the **language prompt**, ids 0x5030..0x5034 (English, Français, Español,
  Italiano, Deutsch), with the current language (function 252, 0x47AAD0: the low byte of
  0x500FA8) highlighted. The GOG game shows it at every start too (user, 2026-11-02): the
  installed saves don't carry bit 1006.
- picking a language sets bit 1006 (procedure 351) and types the **main menu**, ids 0x166,
  0x167, 0x16D, 0x168, 0x16A, 0x16B: New game, Load, Delete, Options, Site Rayman2, Exit.
  Macro 0, the new game's reset of the general variables, sets 1006 as well.
- Load and Delete are greyed (`procedure_506(slot, 7, …)`) by the save count, function 265
  (0x47AD30 -> 0x408290 -> 0x408200): the folders in the save folder whose names start with
  `Slot` (so not `HiddenSlot`). Its argument is evaluated and ignored.
- With a request pending (344 gives non-zero bytes), the menu opens on a variant whose first
  entry is id 0x16C instead.

Our engine implements 252, 265 and 343..345, so the prompt, the main menu and the cursor's
skipping of greyed entries all run from the level's own scripts.

### How an entry looks (0x4660B0)

The slot path draws a textured screen-space rectangle per glyph. Own analysis of the GOG
executable, 2026-11-04: 0x429670 supplies white at both upper corners and the slot colour at
both lower corners, with the slot alpha throughout, to `GLI_DRV_vSendSpriteToClipWithCol`.
The texture and interpolated colour produce the gradient. Colour mode 0/1 (or flag 0x10 clear)
is blue (110, 190, 255), 2 red (250, 70, 70), and 3 yellow (255, 255, 120); `/O` overrides it.

Disassembly of 0x465DD0 shows a single width for the slot, not per-character widths: with
`d = size - 15`, the advance and quad width are trunc(32 + 2d), height trunc(38 + 2.5d),
and line height trunc(46 + 4d). 0x465D60 measures spaces at trunc(0.6 * advance).
At 0x4660B0 a period is shifted down by height / 4, a comma by height / 2, and an apostrophe
up by height / 4 (integer shifts); their horizontal advance remains unchanged. The coordinates
are scaled by 0.1 into the driver's percent-of-viewport space, so they do not depend on camera
depth. The font textures themselves have differing contents, but there is no per-glyph advance
in this screen-slot path.

A nonzero +0x12 expands the top and bottom edges by `sin(5t) * 7` slot units, rather than
lifting the whole string. Flag 0x04 applies the same effect to one character at half alpha;
ours implements it now (the name screen's selected character, 0393b66). Flag 0x08 draws a box
behind the text (0x465E30 measures it, 0x429820 draws it). Node 6 uses alpha 90 for greyed entries.

### Conversation continue arrow

Its placement remains unresolved. The screen-image pass at 0x460600 forwards the corners
stored by 0x4605A0 to 0x429670; this alone does not identify the arrow or explain its inset.
No arrow-position adjustment has been made. Own analysis of the GOG executable, 2026-11-04.

### New Game

The Load list's reflex 6 draws its paging hands as kind-125 screen pictures in
slots 21 and 22. Its Back branch clears them, but its success and failure
branches leave them behind. OpenRayman clears both when behaviour 10 ends,
including when a failed load leads back to the main menu. This is our cleanup;
the paging pictures themselves are drawn by the game's script. Provenance:
own analysis of the installed Menu node 6 scripts and OpenRayman's screen-picture
state, with an isolated damaged-save regression (card 189).

New Game (entry 0) opens the name entry (`AAA`, behaviour 7: arrows pick the three letters).
Enter on it checks for a slot of that name (function 95, 0x47D730: the slot number holding the
same three letters, or 0), names the slot (procedure 431, 0x4702A0: name plus percentage, as
`Current.cfg` lists them) and writes the save (function 90/93, 0x47D830). When the write works the
menu shows message 0x183 and the next Enter calls `procedure_86("jail_10")`; when it fails it
calls `procedure_87("jail_10")` at once. Procedures 86/87 (0x467970 -> 0x4054D0) change the level
by name; 86 passes a flag the level loader gets (not read yet).

New Game now writes a real slot: function 95's name check picks an existing save, and our writer
stages the complete slot, publishes it and rolls back a failed write (functions 90/93/95, 62b6aec
and 9609543; the format and writer are in [saves.md](saves.md)). Nothing in the install's save
folder changes. The engine loads the requested level after the tick and carries the Fix story-bit
array over, as Fix stays loaded in the game; the Menu level itself starts with Fix's own bits (no
save loaded), not with our revisit bits.

### Language selection and menu targets

Own analysis of the GOG executable at 0x469960: procedure 242 stores the low byte of its
argument as the current language and writes its name to the original game's ini file. OpenRayman
updates the runtime language and resolves subsequent text IDs from that language's table. It saves
the choice in its own `language.txt` in the save folder, reads it on each level load, and sets
story bit 1006 on the Menu's startup when a valid choice exists. This storage and startup handling
are OpenRayman's own implementation; the executable finding above is from our own analysis.

The Menu scripts for node 7 select from eight waypoint references according to node 6's behaviour,
then use function 18 and procedure 200 to place node 7. Its initial waypoint also depends on story
bit 1006. This is based on our own reading of the level scripts.

### Dropping the Site entry (ours)

Both menus keep parallel per-entry arrays on their controller: main menu (Menu node 6) text var11,
draw x/y var12/13, state var14, butterfly target x/y var15/16, count var21, selection var17;
pause menu (Fix 04/00 +0x13E64) text var9, x/y var10/11, state var12, target var13/14, count
var17, selection var16 (own analysis of the scripts, `ortool brain`). Navigation (reflex 0 on the
main menu) only moves to entries whose state is above 1 and not 4, and the draw loop skips state
0. After each tick `drop_site_entry` finds the entry with text 0x16A wherever a (re)build put it
(main menu row 4 in both versions: boot menu when procedure 344's pair is 0, var24 = 1, and the
from-game one; pause menu row 3), sets its state to 0, empties its screen slot and re-spaces
the rest 100 apart, centred on the old column. When the main menu (behaviour 11, entry 0 = 0x166)
has at least one save in OpenRayman's save folder, it instead shifts the remaining five rows down
to y = 350..750 so `menu_continue_entry` (card #147, slot 44 at y = 250) sits cleanly at the top
of the original 250..750 column and is selected by default. Confirming Continue invokes function
91's loader for list position 1 (the newest save) and hands off to behaviour 15 (or behaviour 25
on load failure), keeping all script entry indices unchanged. The version line uses screen slot 45.

### The butterfly cursor

Where we aim it (ours, user 2026-12-01): the scripts aim it at an entry's centre at the entry's
height, and it settles on top of the text, so every target we set does the same through
`menu_perch`: our Options rows, the selected key of the name grid or the name's last letter, and
the selected Yes/No of our question screen (the pause menu's Lum, var46/47, likewise).

Own analysis of the Menu scripts and GOG executable: node 6 creates the butterfly from the actor
template at `04/01 +0x14` and gives it a reference back to node 6. The butterfly reads the screen
target from that controller's variables 53 and 54. It eases its own coordinates towards the target
with random offsets and calls procedure 409; when it reaches the target it switches animation and
stops calling the procedure until the target moves again. Node 32 is a different, waypoint-flying
actor.

Procedure 409 (0x4710C0, case 0x199) takes three integers, scales them by 0.001 and unprojects
them through 0x422940. It registers the actor in the screen-object list (0x45B9B0), which is drawn
in a separate pass (0x45CC80); the list persists after the last call. OpenRayman retains the screen
coordinates and updates the actor's world position after the camera moves, preserving its own
rotation and scale. It uses the viewer's 0.9-radian vertical field of view and 0.1 near plane,
with a centred 4:3 mapping consistent with the menu text at wide aspect ratios. The original
viewport scaling and separate draw pass have not been fully reproduced; the placement and size
still need comparison with the real game, especially at other aspect ratios.

The separate pass (own analysis, 2026-11-06): 0x405180 sets up a second viewport record at
0x5004D4 (display 100 x 100, 0..1000) with its own camera 0x50054C, built once by 0x4052C0: kind
0x67, angles 1.5 and 0.75 (0x422660), near 0.1, far 1000, at (0, 0, 5), turned a quarter about X
(0x445BE0) and a half about Z (0x445C70). 0x419A30 draws the world 0x5003E0 through it every
frame. Procedure 409 also makes the actor's transform type 4 and writes viewport width / 640
(0.0015625 at 0x49CC58) to the diagonal entries 0 and 8 of its combined matrix, leaving the rest.
So a screen object keeps its own orientation relative to that fixed camera. The intro's Ubisoft
logo (Jail_10 node 4 spawns actor `04/01 +0x680` with var3 = 1; object list `04/01 +0x9A0`: the
"Ubi Soft"/"Entertainment" plate and the arc, both lying in their XZ plane facing -Y) has an
identity transform. Left in its world orientation in front of the Jail_10 camera it showed its back,
mirrored. OpenRayman now turns each screen object's own orientation with the game camera,
followed by a half turn about the camera's up axis. Originally settled by eye on the logo, this
orientation is now checked against the fixed view and projection signs (see below). The menu camera looks
along +Y, where that turn is nearly none. Since the pass is a world of its own, the level's lights
don't reach it. The logo arc's white-to-yellow gradient comes from its saved vertex colours,
selected by procedure 393; its own light is switched off by procedure 387. OpenRayman applies
those colours without its stand-in white ambient light. Other screen objects without saved colours
still use that stand-in. The 409 scale (width / 640) isn't applied.

The logo fades in and out with procedures 11 and 12 (0x472450, cases 0xB and 0xC; first read by
a DeepSeek helper, checked against the decompile). 11 sets draw flag 8 at super object +0x2C
(and 3D data +0xE8) when its argument is 0, and clears it otherwise. Actors are saved with +0x2C =
0xFFFFFFFF, so flag 8 (opaque) is on by default. 12 writes a transparency level, clamped to
0..255 (0x49CC60 = 255, below 0 gives 0x49CBFC = 0), as an f32 to +0x38. Then 0x40F260 copies it
to the super objects listed at 3D data +0x98 (entry: super object, -, next) that lack flag 0x10000
at +0x30, passing flag 8 on to them. The logo's actor calls 11(1) once, then 12 each frame
while its var9 rises by var4 x frame time / 16 and falls again. OpenRayman draws an actor whose
flag 8 is clear at level / 255, blended.

### Exit game (2026-11-04)

Node 6 behaviour 11 handles the main menu. Entry 5 sets var55 to 6 and switches to behaviour 9
and reflex 3. Reflex 3 composes slot 9 from text IDs 0x18D and 0x193 (initial choice) or
0x192 (other choice); directional input toggles var41. These strings contain `/O` colour codes,
so the two choices are coloured within the same slot. The screen renderer must apply those codes
as gradient endpoint colours to subsequent glyphs, independently of the slot's starting tint. The default is No;
selecting Yes and confirming calls procedure 101. No returns to the main menu.

Procedure 101 (handler 0x468AB0) requests engine state 2 through 0x404BF0 and sets script state 3
through 0x4808E0. OpenRayman raises a quit request and closes through SDL after the current tick.
An `ortool run` from language selection through Yes reached no missing node 6 handlers on the
exit path itself. Other actors also reach missing handlers. These findings come from our own analysis of the GOG
executable's handlers and 0x4660B0, and the Menu scripts and an input replay, 2026-11-04.

## Where this came from

The dialog glyph path is distinct from the menu's slot renderer: own analysis of 0x409720 and
0x409500 shows that each byte selects an entry in the generated actor's font object and creates a
glyph child using the entry's object pointer. Lowercase maps to the uppercase range; bytes above
0x9F use a different offset. The font-object root, glyph geometry, and byte mapping have not yet
now connected to the viewer. The template's initial object list contains the glyphs; `/O` changes
the list offset (0x408DD0), reset to zero by 0x4085E0. The visual set supplies signed 16-bit RGBA
per vertex: 0x431400 divides by 256, and the material conversion at 0x42D520 doubles and clamps
before rasterization. The examined glyphs in ranges 0, 200, 400 and 600 have black ambient and unit diffuse;
range 800 has white ambient. This is own
analysis of the GOG executable and Fix data, 2026-11-02; matching the finished colours and positioning
by eye against the game remains open.

Further own analysis of 0x409060, 0x409500, 0x409B20 and 0x409BB0 (2026-11-06): the
character position is the accumulated previous advances plus half its own width times scale.
The `/-w` and `/-z` commands populate global width and scale tables respectively. The current
dialog layout follows this rule, but the intro counter's observed spacing remains unexplained.
The renderer already doubles saved vertex colours; applying the material ambient and diffuse terms
in an experiment did not remove the pink narration gradient. Its cause remains unverified.

- Own analysis of the retail GOG install (`Rayman2.exe`, timestamp 1999-10-15 23:19:39) and of the
  game files, on 2026-10-30.
- Which level it is, its super objects, textures, Fix textures and brains: `ortool scene`,
  `ortool level`, `ortool brain` against the real install.
- The glyph set and the logos: `Textures.cnt` and `Vignette.cnt` names, read through `ortool cnt`
  (the names are XORed with the archive's key byte, `mask`).
- The sound side: `ortool dsb Menu.dsb`, `ortool sound`, `ortool bank 0`.
- The disc table, the FON module's identity strings and API record, the attribute table at 0x49F4C8
  and the four font-object fields: own analysis of `Rayman2.exe` (the project's Ghidra
  decompilation, plus raw PE reads to find the pointers and the call sites).
- The 50-slot table, procedures 503..507, the drawing pass and the `/L` `/C` `/O` `/c` control
  codes: own analysis of `Rayman2.exe`, reading the decompiled setter and drawing functions
  (0x465A20, 0x465A50, 0x465AA0, 0x465BE0, 0x465C10, 0x4660B0, 0x465E30, 0x424E90).
- The menu's own strings and the actor names: the decoded `Menu.sna` (block `0d/01`, base
  0x7920020) read with the project's own mask decoder.
- Procedure 369 and the Site Rayman2 entry: own analysis — the rule and node from `ortool brain Menu
  <node>`, the procedure table entry at 0x4A43E0 + 369 × 8, capstone 5.0.7 disassembly of 0x470210
  and of its duplicate at 0x587210, and pefile for the `ShellExecuteA` import slot 0x49C220 and the
  `.extra` section's bounds (2026-11-08).
- Nothing here was taken from Raymap, Rayman2Lib or any other project; no game data is included.

### View aspect

Own analysis of 0x465DD0 and 0x4660B0 confirms the metrics above. The latter multiplies
both coordinates by 0.1 (0x49CA04); 0x429670 then multiplies X and Y by 0.01 of the
view width and height respectively. Thus both slot axes are thousandths of the view.
OpenRayman keeps the screen-slot layer in a centred 4:3 area in wider windows (the HUD's
counters at the screen edge instead, see text.md), while the 3D view still fills the window. At 4:3 its glyph dimensions retain the executable's ratio.
The reported difference at 4:3 remains to be checked with a matched capture.

## Pause menu and Murfy (investigation, 2026-11-14)

The shared Fix controller at `04/00 +0x13E64` owns the in-game menu. Its behaviour 1
(rule `0d/00 +0x230BC`) tests input action 7 (Esc); its next rule tests action 23
(F1) with additional story and player-state guards. The tutorial tablet's Learn_10
node 42 behaviour 7 instead tests action 22, also F1, to replay its scene.

The Esc branch creates six labels from text IDs 0x16F, 0x167, 0x168, 0x16A,
0x170 and 0x169, at y=200..700 in steps of 100, with slot 0 initially selected.
In the English data these appear as Resume Game, Load, Options, OpenRayman 0.1.0
(the project's replacement text), Abandon and The Hall of Doors. The scripts disable
Load when there are no saves and conditionally disable the Hall of Doors. They generate
two temporary actors, including the visual effect, and fill screen slots through 505/506.
Behaviour 2 (`0d/00 +0x25410`) removes both temporary actors, restores Rayman's
saved variable, clears the menu state and returns the controller to behaviour 0.
The scripts request `menu` or `mapmonde` in different exit branches; the latter is the
Hall of Doors level, and its full flow still needs verification.

The executable's procedure 504 handler `0x4730A0` sets byte `0x4B9BC8`; the
particle update `0x4607E0` and draw routines `0x44B1B0`/`0x44B2E0` inspect it.
Procedure 306 (`0x467970`, branch `0x4679EE`) stops and resumes the game clock via
`0x409E90` and `0x409F00`. Procedure 413 (`0x4710C0`, branch `0x47131E`) calls
`0x45BA60`, which saves and restores a stack of special actors. Procedure 426
(`0x471E40`) and 427 call the sound pause/resume paths `0x4536D0`/`0x453700`.
How the pause works (implemented 2026-11-15):

- **306** (case 0x132) with a nonzero argument sets byte `0x500FAA` and notes the clock
  (`0x409E90`); with zero it sets the clock back to that note (`0x409F00`), so script timers
  skip the time spent paused. While the byte is set, the three actor passes (`0x40AA10`,
  `0x40A7C0`, `0x40AB90`) skip every actor whose custom bits (standard block +0x24) lack
  0x100000. The menu controller and its temporary actors carry that bit; Rayman, the camera
  and the rest of the world don't, so they stand still. The particle draw `0x460600` keeps
  only a few slots visible while paused.
- **413** (case 0x19D, `0x45BA60`) keeps a stack over the screen-object pass (up to 32
  objects at `0x514E20`, count `0x4B98DC`, level `0x4B98D8`): nonzero puts the current
  objects aside at a new level, zero ends the level and brings them back if their actor still
  exists (`0x413790`). Ours keeps a stack of our screen-object maps.
- **504** sets byte `0x4B9BC8`. While it is set the sector draw `0x44B2E0` skips the level's
  geometry and the actor draw `0x44B1B0` skips every actor without custom bit 0x100000, so
  only the menu shows. Each time the byte changes, the particle update `0x4607E0` empties the
  whole particle pool (its copy of the byte is `0x4B9B14`).
- **The swirl** behind the menu: the Esc rule generates actor `04/00 +0x1B0A4` (function 66)
  at the camera. Its script also calls 503 with op 83 every frame:
  `0x463030` emits one particle (flags 0x87007) every 0.05 s, 5 units along the camera's
  sight and 4 below, up to 4 to either side, rising 2.5..4.5 units a second. Fade 0x7000
  starts at alpha 5 and rises 350 a second; at 255 it holds (0x8000) for the particle's
  life (0.5 s), then fades out at 260 a second (0x3000) (`0x4600C0`, `0x461120`).

Before this, ours ran every actor during the pause, so the swirl's generated actor drifted
off as the camera moved (the "stuck swirl") and Rayman kept moving. Ours now freezes the world, lets the menu run
(selection skips the disabled Load) and resumes on Esc. Still open: the F1 glossary, and
checking Abandon / Hall of Doors against the game.

### Pause swirl colours (card 38, 2026-11-15)

The generated swirl actor `04/00 +0x1B0A4` places mesh `05/01 +0x656BB4` at the camera,
turned along its view. Its physical object is `+0x65BF84`; there are 258 vertices, a saved colour
set starting with `(109,109,109,255)`, and two 240-triangle elements. The pale water material
`+0x659B68` (`0x45DC03FF`, `foret_eau_anu_nzwtxy`, texture flags `0x80000048`) is submitted
before the darker vortex material `+0x65B3D0` (`0x4DDC03FF`, `bato_vortexnzw_txy`, texture flags
`0x80000008`). Both use ordinary alpha blending. Texture `0x40` controls depth writes; the
deferred alpha queue ultimately disables writes for both. Equal-depth triangles draw in reverse
submission order, placing pale water over vortex; see [geometry.md](geometry.md#texture-binding-and-deferred-alpha-triangles-card-38).

The actor's super-object flag `0x20000` disables sector **lights**, not depth testing
(`0x45C450` -> `0x426BD0`). Its single-LOD object selects its saved colour set automatically
(`0x45CDD0`), with the usual ambient/diffuse conversion and no specular contribution. Sector fog
remains independent. The material scroll offsets start at `(0.01,0)` and `(0.005,0)` respectively;
their speeds are the same values per nominal frame, advancing at the renderer's 60 Hz clock.

There is also a separate **dark animated background**, not just the level's fog-clear colour.
After the sector draw, `0x40B003` tests pause byte `0x4B9BC8` and calls `0x424440`. It submits
a full-screen grid of 6 by 5 vertices, before the alpha queue flush. `0x4241C0` generates
horizontal and vertical sine waves, interpolating byte RGB between cool `(8,23,34)`, dark
`(5,5,5)` and warm `(94,17,9)`, with four central vertices fixed at the dark colour. Its five
phases advance per paused render frame. The transparent swirl reveals this grid; leaving the
teal level clear underneath was the main source of OpenRayman's wrong colours. Missing default
saved colours, actor light suppression and the queue's layer ordering also needed correction.

Where this came from: own analysis of the installed GOG executable and Glide driver at the
addresses above, `ortool mesh`/`peek` on Learn_10, and comparison with the user's
`real_pause.webp` and local before/after screenshots (Codex, 2026-11-15). The captures are not
at a synchronized animation phase. The renderer implements these general draw rules without
recolouring either texture. Images and the detailed report stay under git-ignored `build/helpers/`.

When **The Hall of Doors** is available: the Esc rule greys it (`var12[5] := 1`) unless the
first byte of the entry pair that procedures 343/344 carry between levels (0x500FA4, read with
344 into var61) is 145. So it unlocks only in a level entered from the Hall itself, and stays
grey in Learn_10 reached from the intro, as in the real game. Not yet checked in ours: entering
the Fairy Glade from the Hall and pressing Esc should show it available.

F1 (Knowledge of the World, behaviour 10) closes on F1 *pressed this frame* (condition 45,
action 23 at `06/00 +0xC9C`), or on Esc / Backspace / Enter (`+0xB1C`, `+0xB34`, `+0xB4C`), and
returns through behaviours 2, 0 and 11 to behaviour 1, whose F1 rule (`0d/00 +0x230C0`) opens it
on F1 *held* (condition 44) once story bit 1399 is set.

### F1 Knowledge of the World (card 38, 2026-12-20)

Trace of the Fix actors on `Chase_10` (matched against the real-game recording in
`H:\r2export\live\f1_menu`):

- **Menu/F1 controller** (`04/00 +0x13E64`, `Chase_10` node 109 / `Learn_10` node 43, custom bits
  `0x00100800`):
  - Behaviour 1 rule `0d/00 +0x230C0` opens on `condition_44(action 23)` (F1 held) when story bit
    1399 is set and Rayman is idle on the ground (`var9 == 0`, `var16 != 0`, `condition_27()`).
    It counts yellow Lums (`var69` via `function_249` over bits `1..800` and `1201..1400`),
    computes unlocked pages `var68 = floor(var69 / 50) + 1` (21 at 999) and Lums needed `var70`,
    formats the rank title (`0x1c6..0x1ca` into `0x5062`) and `"FIND N LUMS TO ADVANCE."`
    (`0x1cb`/`0x1cc` into `0x503f`), sends Rayman to behaviour 9 (`var8 := 11`), and switches to
    behaviour 12.
  - Behaviour 12 (`0d/00 +0x364B4`) zooms the camera actor (`04/00 +0x12C4C`, `Chase_10` node 22,
    which switches `behaviour 0 -> 8`) towards `Rayman.pos + (0, 0, 1.8)` while F1 stays held
    (aborting to behaviour 2 if released early). Once distance `var65 < 1` (~1.3–1.5 s), it pauses
    sounds (`procedure_426`), stacks screen objects (`procedure_413(1)`), freezes the world clock
    and non-`0x100000` actors (`procedure_306(1)`), spawns the swirl actor `04/00 +0x1B0A4` at the
    camera in state `04/00 +0x1B33C` (animation 275, physical object `05/01 +0x656B78` sharing
    funnel geometry `05/01 +0x656BB4`), hides world geometry and non-`0x100000` actors
    (`procedure_504(1)`), fills screen text slots `0..3` (page `0x1b1..0x1c5`, rank `0x5062`, Lum
    counter `0x503f`, and when `var68 > 1` page arrows `0x505f`), sets `var17 := 4, var16 := 4`
    (no selectable menu row), and enters behaviour 10 (`reflex 0`).
  - Behaviour 10 (`0d/00 +0x3419C`, `+0x341A0`, `+0x341A4`): closes on `condition_45` of actions
    7 (Esc), 8 (Backspace / pad button 11), 9 (Enter / Space / pad button 10), or 23 (F1 / pad
    Back). Browses pages on `condition_45` of keyboard-only arrow actions 5/3 (Left/Down = prev)
    and 4/2 (Right/Up = next), playing `0x66c03d0` (mapped by `Fix.snd` to event `0x0000001C`,
    bank 0 resource 23 `Menu1.wav`) via `procedure_119` on every page move and close.
- **Rayman** (`04/00 +0xD0`, `Chase_10` node 128): enters behaviour 9 (`0d/00 +0xC2C`, reflex 13),
  then behaviour 42 (`0d/00 +0xDB8`, reflex 3, thinking states `04/00 +0xE7B0` -> `+0xE814`,
  `var9 := 9`) until F1 closes.
- **HUD counters in `text_draw.txt`**: slots 15 and 16 (`50;50`, `7;7`) belong to the in-level
  HUD actor (`04/00 +0x1411C`, `Chase_10` node 108) with `alpha 0`; `0x465C10` skips slots `>= 15`
  while paused (`0x500FAA != 0`). Knowledge of the World's own Lum progress counter is slot 2.

OpenRayman's fixes in `game/src/menu.cc`, `game/src/dialog.cc` and `src/main.cc`:

- **Close once without reopening**: behaviour 0 calls `procedure_341(2)` (`0x46E2A0` ->
  `0x418850`, think every 2 frames) and `procedure_88(1)` (`0x467970`), then enters behaviour 11
  (`0d/00 +0x36448`), which waits only for Esc (`+0xB1C`) and an unbound action 48 (`+0xEF4`,
  `slots == 0`) to be released, not F1 (`+0xC9C`). Because OpenRayman runs brains every frame
  (`honour_brain_period == false`), behaviour 1 ran 2 ticks (~33 ms) after closing and immediately
  re-entered behaviour 12 while the closing press was still held. `install_pause_input_routing`
  holds behaviour 11 on action 48 while the closing F1 press (`action 23`) remains held, so F1
  closes once like Esc and reopens cleanly on the next press.
- **Mouse/touch**: `script_menu_entry` now returns `false` while `pause_knowledge_open` is true
  (behaviour 10), so hovering over the paragraph/title/counter text no longer highlights, wobbles,
  or selects it. Only slot 3's page arrows (`◄▼` / `▲►`) are clickable (`Left`/`Right`), while
  scroll wheel turns pages and right-click closes.
- **Gamepad**: `feed_pad` routes pad 0's d-pad and left stick into actions 2..5 (via extra button
  slots 36..39) while `pause_knowledge_open` is true, so a controller can browse pages as well as
  close with A, B, Start, or Back/Select.

**Where this came from (pause menu and F1 help):**

Own analysis of the installed GOG executable (`0x465C10`, `0x467970`, `0x469600`, `0x46E2A0`,
`0x418850`, `0x478A20`, `0x480BD0`, `0x480D10`, `0x480E00`, `0x489C80`), the game's Fix,
`Chase_10`, and `Learn_10` scripts (`ortool scene`, `ortool input`, `ortool brain`, `ortool peek`,
`ortool mesh`, `ortool sound`, `ortool run`), the real-game `Chase_10` `r2record` capture
(`H:\r2export\live\f1_menu`), and OpenRayman headless screenshots. Addresses above are executable
virtual addresses unless marked as data block offsets. No original code or game assets are
included here.

### Selection Lum: screen depth and ordering (follow-up to card 38)

The generated selection Lum is `04/00 +0x1B40C`. Procedure 409 keeps it in the persistent
screen-object list while procedure 173 pulses its scale. Animation 287 supplies channels 57
(face, object 7) and 58 (orange body sprite, object 8, channel scale 1.95). The face mesh is
`05/01 +0x65C97C`: keyed teeth/eyes plus additive wings; the body sprite is `+0x65DCB4`.

The fixed camera at `0x4052C0` composes a quarter turn about X and a half turn about Z
(`0x445BE0`, `0x445C70`, `0x445130`), then orthonormalizes it (`0x444F90`). Including the
projection signs from `0x422AB0`, own +X goes screen-right and own +Z goes upward. The
existing equivalent turn in `screen_object_placement` is therefore retained; flipping it would
mirror the Ubisoft logo. The placement still preserves the actor's own scripted rotation and
scale independently of the matrix drawn after reprojection. A regression checks handedness,
upright orientation, nonuniform scale, and that a face in front of a sprite stays nearer.

The keyed teeth and eyes must occlude the orange body. Texture binding (`0x424A00`) keeps
material depth writes unless texture `0x40` suppresses them; the Glide material setup applies
that bit at `0x10007E18`. Source flags `0x12` on these textures include keyed-edge preparation:
exe `0x425240` prepares transparent texels, and the driver can clear `0x10` during loading
(`GliVd1vf.dll 0x1000894F`). The keyed material can then draw immediately, while the additive
body/wings are deferred (`0x10007EAD`). OpenRayman had instead blended every screen cut-out
without writing depth to keep its sharpened edges smooth, then added all sprites afterwards.
It now writes depth for opaque screen cut-outs while retaining their smooth edges, before the
screen view's deferred glow draws. Faded screen objects continue to blend without depth writes.
Screen sprite width and height also use separate row lengths of the model/view matrix
(`0x4291E0` calling `0x446200`/`0x446250`); the old volume-average scale made this Lum's
nonuniformly pulsing glow too wide. Its channel scale of 1.95 and sprite half size 1.10 are retained.

World particles also precede screen objects: `0x44BBFB` calls `0x4607E0`, which updates and
draws them through `0x461120` and `0x460A10`. The later `0x40B1A4` calls `0x419A30`, drawing
the screen list through `0x45CC80`/`0x45CA30`, without sector fog. Ours previously drew world
particles after screen objects, allowing a blue pause sparkle to burn over the Lum's face even
after the orange glow was correctly occluded. Screen meshes and their sprites now share their
own depth pass after world geometry, sprites and particles.

The optional swirl-centre twist and dark tip are a deliberate renderer improvement, separate
from these executable findings; see [IMPROVEMENTS](../IMPROVEMENTS.md). Its switch is
`OPENRAYMAN_SWIRL_CENTRE=0`. Identification requires both funnel materials, its 258-vertex,
two-element shape, and the active pause background; ordinary water is unaffected.

Where this came from: own reading of the installed GOG executable and `GliVd1vf.dll` at the
addresses above, `ortool mesh`/`anim`/`peek`, renderer winding/normal diagnostics, and before/after
captures of Learn_10's pause, Jail_10's Ubisoft logo at 2 seconds, and Menu at 4 seconds
(Codex, 2026-11-15). Compared with the user's `real_pause2.webp` and `lum_cmp.png`; captures
are not synchronized to the real game's animation phase. No executable code or assets copied
into sources. Images, diagnostic output and the progress report stay in `build/helpers/`.

## Menu saves (cards 24 and 40, 2026-11-15)

Menu node 6's name-confirmation rules call function 95 (collision), procedure 431
(name/completion), then 93 for a new game or 90 for current progress. A nonzero return
shows text 0x183, **The game has been saved successfully / press Enter to continue**,
and enters behaviour 16. The previous zero stub skipped that screen on a new game.
The handlers now write into OpenRayman's own save root; see [saves.md](saves.md).
The original name storage is three bytes. OpenRayman's current editor is
described under name selection drawing below.

Our optional autosave asks once below the first success message. Left/right selects Yes/No,
Enter persists it and continues; a known preference adds no question. `--autosave on|off`
changes it later. When on, the Hall save questions use automatic confirmation
only for the actor handling the save. Its original write and cleanup branches still run;
a runtime green Lum and Saving... replace the prompts. When off the original prompts run.

Where this came from: own analysis of executable handlers 0x47D830 (90/93/94),
0x47D730 (95), 0x4702A0 (431), 0x478E10 (215..217), and Menu node 6 / Mapmonde node 89
bytecode. Scripted tests and screenshots are recorded in `build/helpers/saves_report.md`.
Autosave UI and settings are our own additions, listed in IMPROVEMENTS.md. No executable
code, external implementation or game assets were copied into source files.

## Menu2 display improvements (2026-11-18)

Our display choice is `fullscreen=0` Windowed, `1` Borderless (compatible with
old configs), or `2` Exclusive. Exclusive adds a Mode row populated from the
window display's SDL fullscreen modes. `display_width`, `display_height` and
`refresh_millihz` persist the mode independently of enumeration order. Missing
or stale modes fall back to that display's preferred mode. Borderless explicitly
clears the mode; Exclusive supplies one before entering fullscreen. The SDL
platform guard hides these desktop entries on Android. Options rows use size 11 (fitted down for long mode strings)
and the butterfly perches on the selected row (see "The butterfly cursor").
Provenance: our UI design; SDL3 official video API documentation for mode semantics.

## Centred confirmations (#142)

Own bytecode analysis with `ortool brain <game> Menu 6`: behaviour 9 and
reflex 3 share composed text ID 0x5043 in slot 9 at (70,825). Reflex rule
0d/01 +0x38060 chooses the question using var55 (1 new-game overwrite,
2 save overwrite, 3 load confirmation, 4 delete, 5 abandon, 6 quit/save before leaving).
Var41 is Yes=1/No=0. Behaviour rule +0x173B8 consumes action 9 via condition
45 and follows the chosen original branch. OpenRayman's on_screen_text hook
suppresses that composed slot, records the kind, and draws a separate centred
screen. Its input hook blocks the controller's input until our answer is ready,
then sets var41 and supplies that one confirmation. Esc supplies No through the
same branch. This does not perform any save/delete/quit operation itself.
Provenance: own reading of the installed Menu bytecode; replacement UI is ours.

## Keyboard save names (#74)

### Name selection drawing (#105)

Where this came from: own reading of the installed Menu node 6 bytecode and the
GOG executable's 0x465AA0 and 0x4660B0, 2026-11-20. Rule 0d/01 +0x12FF4
sets the selected slot to colour mode 3, then procedure 506 field 5 to var59+1;
reflex rule +0x3792C updates that index when moving between the three characters.
0x4660B0 counts characters from one, including spaces and excluding formatting
commands. When flag 4 is set, it halves the selected glyph's alpha and pulses
only that glyph; other glyphs keep the slot alpha and do not pulse. Slot colour
mode remains the base gradient for the whole string, unless an inline /O code
changes it. Thus the examined code does not establish a separate yellow colour
for the selected character: a matched visual comparison remains necessary.

Menu node 6 behaviours 7/8 with reflex 2 are name entry. Stock reflex +0x3792C
cycles ASCII 48..57 and 65..90 and writes procedure 507 at var17, var59+3.
Var59 wraps 0..2 and var58 holds its current character. The three leading bytes
are `/c:`.

OpenRayman's name editor (#210) suspends reflex 2 during name entry and draws its
own draft, grid and localized hints with the menu font on the centred menu
canvas. It takes over right after the tick in which the script opens its name
screen, so the stock three-letter screen is never drawn (it flashed for a frame
before, user 2026-11-30). The script reaches that screen two ways: New Game
goes through behaviour 7 to 8, and Enter on a failed Load's "can't be loaded" screen
(in the original; ours returns to the main menu, see docs/IMPROVEMENTS.md) goes through behaviour 11, which writes the stock name (`AAA`) and turns on reflex 2
200 ms before moving to 8 (own analysis of the Menu scripts). Both count as the name
screen, so neither path shows the stock line. The draft is yellow, like a selected
entry; without the grid the title, draft and hint sit mid-screen. The butterfly perches
on the draft's last letter, or on the selected key with the grid (user, 2026-12-01). The letter grid is for pads: it shows when the last
input before the screen opened was a pad button, or once the pad or the arrow
keys are used; typing on the keyboard hides it again and leaves only the name
and the "type the name, then press Enter" hint. Keyboard and platform text input
use the same draft as the grid. On a
pad, the d-pad or left stick moves, A activates a key, B deletes and backs out
when the draft is empty, and Start confirms. The action row switches pages and
offers Space, Delete, Done and Back. Enter confirms and Esc takes the stock
back branch. A desktop keyboard can type directly, including spaces, and
Backspace removes one cell. The frontend asks SDL for single-line input without
autocorrect or autocapitalization on backends with a screen keyboard, with the
input area near the name.
The Steam X11 backend is enabled by default for Steam Deck or Big Picture
launches. SDL's environment hints can override that default.
[SDL Steam keyboard hint](https://wiki.libsdl.org/SDL3/SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD)
and [Steam Input developer documentation](https://partner.steamgames.com/doc/features/steam_controller/getting_started_for_devs)
describe the backend switch and Big Picture environment flag.

On Done, the editor replaces the contents of the selected slot's mutable text
ID, keeping the `/c:` prefix, then supplies one confirmation edge to the normal
behaviour. Duplicate checking, overwrite and save writes still run through
the Menu scripts. Returning directly from overwrite No restores the draft.
See [saves.md](saves.md) for the name encoding and metadata.

Provenance comes from our reading of Menu node 6's bytecode and slot-source
handlers, the card #210 save-name research report's executable and font-table
inspection, and the pinned SDL3 headers and source. The editor and input
routing are OpenRayman's own implementation.

## Mouse and touch (#143)

Our hit test measures the same screen-slot glyph layout as the renderer, including
inline codes, glyph advance/height, punctuation and pulse extent. It uses the
renderer's centred 4:3 transform in window coordinates (also on high-DPI displays).
Only selectable entries get targets; blank, transparent, disabled and heading slots
are excluded. Main-menu var14 flags 2/3 select var17 and target arrays 15/16;
pause var12 flags 2/3 select var16 and target arrays 13/14 (targets vars46/47).
This mapping comes from our own bytecode reading of Menu node 6 and Fix actor
04/00 +0x13E64 (`ortool brain <game> Learn_10 04/00+0x13E64`).

Mouse and touch share hit_test_menu and selection. Mouse hover updates selection
and plays 0x66C03F0 only on a change. Click queues Enter; value rows queue Left/Right
according to the clicked half. Right click queues Esc, wheel queues Up/Down. Virtual
presses are merged with physical keys, with release ticks between queued presses.
Touch confirms a tap on release; drags beyond 12 window pixels, cancelled touches
and secondary fingers do not activate entries. SDL's synthetic touch mouse events
are ignored. Android AC_BACK maps to Esc. Gameplay/fly-camera controls stay outside
this route when no menu is showing. Autosave and confirmation questions expose their
actual Yes/No slots to this same layout path. Esc answers autosave No as well.

The pause controller also has a broken 0x5043 Abandon question, using var77 as the
answer (reflex +0x484F4 / +0x484F8, behaviour +0x3CB38). It uses the centred
confirmation takeover and returns its answer through var77. Main-menu variants
continue to use var41. Provenance: own bytecode/layout analysis; all new UI code
is OpenRayman's deliberate addition.

For kind 6, var40 distinguishes Save before leaving (1) from Quit (0); the replacement preserves that distinction. Kind 3 is a load confirmation, kind 4 delete; kind 5 and the pause question abandon the active game.

For a loaded game, the pause Abandon confirmation is preceded by our own save-before-abandon
screen. Yes writes the active slot using the same save operation and completion-bit ranges as
Menu's save-before-quit path; No or Escape skips that write. The original Abandon Yes/No
screen follows. Only its Yes clears the active slot and cached session levels before the
pause script requests Menu, so Menu function 94 reports no active save. Autosave does not
answer either prompt. This is an OpenRayman improvement: our own inspection of Fix's pause
controller shows its Yes branch requests Menu without a save step (2026-11-18).

Confirmation answers are latched through the original meta-action delay. A narrow
skip_reflex hook suspends only the controller's directional reflex while the
normal script consumes the single supplied confirm and leaves that behaviour.
This prevents a held arrow or stick from changing an already-submitted answer.
The prompt remains drawn until the transition finishes. Empty typed names cannot
confirm through Enter, pad or pointer. Held-direction overwrite and pause-return
regression tests exercise the normal scripts rather than bypassing that delay.

## Menu round 3 (2026-11-18, cards 143, 148 and 25)

`game::menu_back_entry` supplies a final Back row in slot 7 for controller 6's
save-slot, Load and Delete lists. Up from the first selectable row or Down from
the last reaches Back. The same row is a pointer target. Its tint, pulse, font
and butterfly target use the existing screen-slot path. Activation queues Esc
for the following tick, when the original exit branch runs. The name editor
has its own Back key on the grid and uses the same scripted exit branch.

Custom labels, prompts, saving messages and language names are all in
`game/src/ui_text.cc`, with columns English/French/German/Spanish/Italian and an
explicit mapping from VM order English/French/Spanish/Italian/German. Tests
require five nonempty translations per key and verify every extended byte we
use has a font object. Enter on Language cycles the value, as do Left/Right and
the clicked halves. The language byte read by function 252 changes immediately;
our config and language.txt persist it. Switching discards the dialog system's
typed copies of localized IDs below 20000, keeping common composed buffers.
Returning to the main menu resolves its labels in the newly selected language.

Stock main-menu size is 20. Options now start at size 20 and fit long label/value
rows individually into 720 units of the centred 4:3 area. Butterfly x=60 leaves
room before that block. Node 7 is the camera-anchor actor: its behaviour-1 rule
at 0d/01 +0x43FF0 normally chooses var0[1] when controller 6 is in stock Options
behaviour 3. While our page is open we select that same waypoint and temporarily
clear its watched actor (var2), so its original movement and camera scripts keep
running without its main-menu rule overwriting the target. Closing restores the
watched controller; the original rules choose the main-menu waypoint again.

Sound verification: node-6 confirm/exit references 0x66C03D0 map through Menu.snd
to bank-0 event 28 (resource 23, Menu1.wav); movement 0x66C03F0 maps to event 29
(resource 24, Menu4.wav). Options and pointer movement use these IDs. Autosave
question/explanation input now plays them too; stock confirmations and added
Back rows leave confirmation/exit playback to the original scripts.

Provenance: own reading of the installed Menu node 6/7 bytecode, sound slot pairs
and bank 0, plus runtime font-object inspection. New UI behavior and translations
are OpenRayman's design. Regression tests compare Load/Delete Back against Esc
and check that leaving name entry never writes a save. No game code or assets
were copied. Captures and isolated test saves are described in `NOTES_MENU3.md`, the maintainer's
local notes.

Menu node 6's sub-page rules distinguish action 7 (Escape, global exit via behaviour 1)
from action 8 (Backspace, the page's parent transition). OpenRayman routes Escape to
action 8 on sub-pages as a deliberate improvement; the main-page exit is unchanged.
This finding comes from our own `ortool brain` and `ortool input` inspection of the
installed GOG Menu scripts (2026-11-18).
