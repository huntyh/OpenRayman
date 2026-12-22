# Roadmap

Rayman 2 runs on Ubisoft's OpenSpace engine (originally "CPA"). Most of the gameplay — Rayman's
moves, enemies, triggers, cutscenes — is compiled AI bytecode stored inside each level's `.sna`
files. The original `Rayman2.exe` is mostly a renderer, physics and collision, and a virtual
machine running that bytecode.

So instead of decompiling the executable, OpenRayman reimplements the engine and the bytecode VM.
Once the VM works, the game's own logic runs from your data files.

Dated investigation notes and the user's look-by-look feedback live in
[ROADMAP_LOG.md](ROADMAP_LOG.md); this file keeps only what is done and what is open.

## Phase 0: modern foundation ✅

- C++20, CMake presets, Windows (MSVC) and Linux builds, dependencies fetched automatically
- SDL3 for window, input and audio; OpenGL 3.3 on desktop, OpenGL ES 3.0 on mobile
- Readers rewritten and tested: CNT texture archives, GF textures, APM music, DSB scripts
- Case-insensitive file lookup, since the game assumes Windows paths
- Texture browser and music player as an end-to-end check; `ortool` for exporting data
- Unit tests, plus checks against a real installation

## Phase 1: level data ✅

- ✅ SNA block decoding, relocation tables, the hidden tables in LEVELS0.DAT
  ([format notes](formats/levels0-dat.md)), and a memory image where every pointer of all 70
  levels resolves ([format notes](formats/sna.md))
- ✅ `ortool level <name|all>` loads levels and checks their pointers
- ✅ GPT and PTX files: the level header with its world roots, how Fix's actors (Rayman, the
  camera, ...) join each level, and every level's texture list ([format notes](formats/gpt.md))
- ✅ The super object hierarchy: every level's scene tree rebuilt, with all links cross-checked
- ✅ Static geometry: sectors, meshes, UVs, materials and their textures
  ([format notes](formats/geometry.md)); `ortool obj` exports a level for any 3D viewer

## Phase 2: one level, looking and moving like the game ✅ (merged 2026-10-26)

Goal: The Woods of Light (`Learn_10`) looks like the real game and comes alive, without gameplay
yet: everything that moves on its own moves, but nothing reacts to Rayman.

- ✅ **2a the viewer**: static geometry with textures, a free-fly camera starting from the game's
  camera start, level picker for all 70 levels (Page Up / Page Down), actors posed at the first
  frame of their animation, sprites and textures' see-through, glowing and mirrored modes, no
  seams at texture edges; P copies the camera position for bug reports
- ✅ **2b things move**: animation playback with keyframe blending, cards that turn to the
  camera, animated textures (Lum wings, cage lights, flames) and scrolling textures (assuming the
  game's 60 fps: compare the speed with the game), state preview (F4/F5). Many actors are saved
  in a still or placeholder state (Lums without flapping wings, mushroom clusters with 3 of
  their 5 mushrooms, cages without chains); the scripts pick their real state, so those came with
  Phase 3
- ✅ **2c the game's light and sky**: the game's own lighting exactly as `Rayman2.exe` does it,
  fog by depth like the Glide fog table, water and glass, the sky, shadows under characters
- Moved on: the fireflies (done in 3b), a modern lighting mode with HDR (Later)

Phase 2 ended when Learn_10 side by side with the real game looked the same, apart from the parts
that need gameplay (2026-10-26).

## Phase 3: make it a game ⬅ in progress, alongside Phase 4

Goal: Rayman runs around The Woods of Light (`Learn_10`) as in the real game, with its characters
behaving as their scripts say. Everything targets Learn_10 first; the other levels get their turn
once it plays right (they have issues of their own, found on a first look). Phase 4 work runs
alongside it, the menu and the pirate ship's two intro levels first.

**Done**

- ✅ **3a reading the scripts**: each actor's brain (AI model, behaviours, reflexes, macros,
  designer variables), the interpreter's 41 node types (from `Rayman2.exe`), `ortool brain`
  prints the scripts as text with our own names, and conditions/functions/procedures get theirs
  as each is read from the exe and implemented in 3b
- ✅ **3b the scripts run** (merged into master 2026-10-28): the interpreter rebuilt from the
  exe at 60 ticks per second (about 150 conditions, functions and procedures; `ortool run` lists
  the ones Learn_10 still reaches that aren't written), states and transitions picked by the
  scripts (the cages hang and swing, the mushroom clusters dance, the Lums float and face
  Rayman), the fireflies (four small actors, nodes 73 to 76, steered by their scripts), and
  particles (the effect spawner, procedure 503)
- ✅ **3c Rayman**: walking, running, jumping and animation rates (user confirmed), the portal
  exit's spin state, walls and actors push him out (only by their slice at body height),
  inertia, ledge grab and the climb, the portal hop (dropping under it as in the game) and
  its pull with the spark particles, the shallow-water depth cast with splashes and ripples,
  Rayman's shot as a generated actor (its flight, hit on actors, fade and slot freeing
  ([formats/generated.md](formats/generated.md)); homing (user confirmed 2026-11-02)), the
  long-idle animations (the "basketball" one), and the game camera following him: scripts
  fill the parameter blocks, the solve and mechanics move it, Q/W turning swings round in pi/8
  steps like the exe, camera collision, and the exe's obstacle search (f24609d replaced the interim one)
  ([formats/camera.md](formats/camera.md)).
- ✅ **3d sound**: the BNM format and reader ([formats/sound.md](formats/sound.md), all 405 banks;
  `ortool bank` / `ortool sound`), effects and voices from the scripts and animations, and the
  music: themes play segment by segment on the recorded game's beat, started by sectors as Rayman
  walks in (the woods' theme at the hand-over) and by scripts (the Globox kids' scene, the Teensie
  end scene). Music and effects sit at the game's own levels, measured from recordings of the real
  game with `tools/r2audio.py` (user, 2026-11-02: "way better").
- ✅ **First-visit start**: `--start new` works (user 2026-11-01): Rayman starts where the
  intro hands him over (`first_visit.h`; the intro itself is Phase 4), the tutorial cage hangs
  until the game's CD check passes as on the GOG release, Murfy appears and whispers, the cage
  breaks, its Lum flies its loops and collecting it opens the trapdoor.
- ✅ **Standing on actors** ([formats/collision.md](formats/collision.md)): actors' collision
  zones and animated parts count as floor, wall and ceiling, so the tutorial's closed trapdoor
  holds Rayman, and moving supports carry him. Ceilings (user retested 2026-11-02): the bridge,
  the ears and the Globox kids' cave roof all stop him.
- ✅ **Dialogs and the HUD, first pass** (user 2026-11-02): dialogs in the game's own glyphs and
  colours, sharp and fast (OpenGL), Murfy's box and portrait, the tablet tips coming back and F1
  replaying Murfy; the HUD's icons and Rayman's health bar (particle kinds 50/120); a breaking
  cage's golden burst (kinds 5/45); the revisit start looking like a finished level (interim
  snapshot, [formats/saves.md](formats/saves.md)).
- ✅ **The main menu** ([formats/menu.md](formats/menu.md)): the language prompt and its run-time
  selection (remembered between launches since 0b49d29), New Game through the name screen into
  Jail_10, the Exit prompt (Yes quits), the white-to-colour text gradient with the selected
  entry's height pulse, the menu camera's path, the butterfly placed at a screen point, and the
  startup theme played from the level's GPT.
- ✅ **The cutscene black bars**: they slide in and out with a scene (procedure 314 sets the world
  view's bounds).
- ✅ **The intro, first pieces**: the Ubisoft logo and the tiled Rayman 2 logo as screen objects
  (smooth edges, turning with the camera), the text boxes' fades, and the logo arc's saved vertex
  colours (procedure 393); the animation morph records are read and blended (the Teensy's hat).
- ✅ **The exe's per-frame actor order**: when Rayman changes sector the run order relinks his
  sector first, so the intro's "SLAVES ON BOARD" counters no longer flash
  ([formats/scripts.md](formats/scripts.md)).
- ✅ **Sector rendering**: only the camera's sector and its +0x24 drawn-with list are drawn, with
  fog per drawn sector, and `--screenshot` draws solid scenery again; the texture colour keys
  (+0x2C) and the one-sided materials (flag 0x400) match the game
  ([formats/geometry.md](formats/geometry.md)).
- ✅ **Reading real saves** ([formats/saves.md](formats/saves.md)): `--save 1..999` restores a slot,
  `ortool save` decodes one, and saves live in OpenRayman's own folder (per-user, or `portable.txt`
  beside the executable, `OPENRAYMAN_SAVE_DIR` overrides); `ortool mksave` writes test slots.
- ✅ **Woken actors only**: an actor thinks only after the exe's wake pass moves it to the active
  world, with the sector wake lists, so the scripts' pacing holds
  ([formats/scripts.md](formats/scripts.md)).
- ✅ **Revisit settling**: a `--save` start runs four ticks before the first frame (no flash of
  Rayman at the new-game spot), and a teleport moves a dynamic actor at once (its dynamics block
  too).
- ✅ **The jail levels, Jail_10 and Jail_20** (board #33..#36, #65, #71, #73, #75, #79, #83, #84,
  #85, #88, #90..#92, #95): Jail_10's sea-and-ship pan with its far backdrop, the cave's lighting
  and lightning flash, the Ubisoft and the Rayman 2 logo, the sky and fog there, and no falling
  through the map after the cage; then Jail_20's cell with its bars, laser bars and cage light,
  Rayman and Globox in it, the chute with its ceiling and fan and its fall backdrop, and the
  chute's end camera and cutscene.
- ✅ **Wide windows** (#93, #109): the HUD stays at the screen edges at 4:3 proportions; all other
  screen text, boxes and pictures sit as one block in the centred 4:3 area (docs/formats/text.md).
- ✅ **Particles, sounds and animation details**: particle kinds 30, 46, 49 and 99 (the Jail_20
  grate's burst and a shot's stars, #99), actors' own sound distances with the camera's hearing
  list (the chute fan is silent in the cell), and animation transitions that keep their place, so
  starting to move mid-throw no longer replays the throw and its sounds (#87).
- ✅ **Slopes and jumps** (#32, #89, #96): jumps on slopes and from the slide, a roof that slopes
  across the move stops the body, and the slide steers and throws its dust.
- ✅ **Details of the week of 2026-11-15**: the Lums' halo line is gone (#124), immediate theme
  switches fade over a second (#115), the Bast_20 pirate's barrels fly a flat arc with a fiery
  trail (#121), the fight camera returns after the side tunnel (#125), and the oxygen bar's two
  halves line up underwater (#130).
- ✅ **The 2026-11-14/15 loose ends**: entering a new wake region resets its residents, and the
  exe's "far" flag means actors beyond their own distance don't think, move or animate (card 110,
  fdbb169, 12a9ab9); Bast_20's first pirate wakes and fires, one loop stack with the waypoint
  functions 115-117 (card 112, ee05525); the camera mechanics' eases follow the exe and the floor
  fitting happens only with ground contact (card 120, b8ffc7d), with the Bast_20 cutscene end
  cutting to Rayman (card 63, 3d8a891); Rayman keeps the ground over crests and follows it down
  steps again, with the F10 floor log and `ortool floor` (368c920, 16560d2); a level that opens with
  a cutscene starts with its black bars already in (Learn_10 and Bast_20, f3bfc2e, 6619fe0); and the
  look-at card's mode 2 keeps the card's own axis while mode 1 uses the camera's up (card 98,
  3a49330).
- ✅ **Swimming and the water's look** (#118, #53): Rayman stays at the river's surface, can't rise
  out of the water, turns, and neither surfacing nor jumping out throws him onto the floor or into
  water above the surface (939df50, 0f552b5, 0a11c29, 78b8f4a); a V-shaped wake stays put and opens
  up behind swimmers as subtle wave lines, and running in shallow water throws drops and foam with
  each ripple (aba5c79, cce76bd, fa57041, 66c2a30, 9e5f206).
- ✅ **Ladders and vines** (cards 129, 133, 166): steady upward on ladders and vines with no
  shrinking, and the Learn_31 ladder's wall contacts carry their material (2defe02, cc7e963).
  Rayman hangs 2.34 under overhead vines as r2live shows and slides along their edge; the wall hold
  reaches its length only along the held normal, so it no longer bridges the Learn_31 vine gap and
  climbing down onto ground steps him off at the tree bottom (0dc7eb3, f9ff3c8).
- ✅ **The script handlers we were missing** (2026-11-17): the game's missing commands landed in
  batches (Learn_30's, then Learn_31's and Bast_20's, then the rest), with the commands every level
  uses (condition 54, function 313, procedure 135) and the checkpoints for the Learn_30 markers
  (procedures 140 and 365) (5ff02f9, b8b2969, b01e3ee, 22e0e07, 2c6843a, c8711d2); the carriers are
  procedures 301, 302 and 304 (card 141, a386249), and `ortool brain` with `ORTOOL_COVERAGE=1`
  lists the handlers we still don't have (8e2f1b8); procedure 410 places a screen object at a
  point in the screen pass's own space, its arguments straight into the transform in the fixed
  pass camera's space, and was the last handler missing on any level's first visit (5b785a6),
  and first visits of Bast_22, Learn_60, Ski_10 and Ski_60 now run with no missing handlers,
  guarded by a test (072f0f0)
- ✅ **Handlers take their "actor:" target as the exe's flag tables say** (2026-11-22): checked
  case by case, 13 handlers read the target first and three stopped taking one their table refuses;
  procedures 232-234 take their target before the arguments, and function 273 (the script-run CD
  check) and condition 126 are read (9c52de0, 94abd11, e76f011, 9669e59, ca44ec7). Far actors take
  their first brain step from afar (94abd11, card 149, our change).
- ✅ **Particles read and drawn**: every kind of the effect spawner (procedure 503) is now read with
  its PC handler and how many levels use it, kinds 8, 10, 26, 27, 47, 48, 52, 67, 69, 71 and 158
  line by line, and the pool slot layout is found (6dbbc6a, bd57a4c, 878c57a); the mover's missing
  falling types, size and fade classes landed (0x461120, 37f5993) and kinds 8, 26, 27, 69 and 71
  draw, with the streak and ribbon modes (6950036, 76662a1); the gathering twinkle ends when any
  axis arrives (0c4101a).
- ✅ **Collision and the levels' fixes**: Bast_20's barrels hit the floor instead of passing through
  it, with swept spheres for basic-dynamics actors, and moving actors change sector after their move
  as the exe (#127, 469ef4a, e984438, d8d6edb, 7b60a7d); the Jail_20 chute entry, where Rayman sinks
  over a lip and the body is a sphere, not a cylinder (#106, c58c1e3, 4121b2b); actors without a
  bounding volume of their own take their family's, as the exe at 0x40BCC0, so the Learn_31 cave's
  red Lums are within his pickup radius (8a53775); the Learn_30 bouncy mushroom throws Rayman up
  (card 128, 18301bb); deadly water returns him to the checkpoint (card 136, e61a16e); the Learn_31
  dust creature patrols upright (card 66, d665995); the Jail_20 cell fan no longer grows 3.3x when
  its region wakes (card 160, 3097f8c); generated actors start in their creator's sector when it
  holds the spawn point (card 127, 35d09a6); 0x432EE0's turning path turns about -Z from the actor's
  current axes (58ead2f); and the camera's view and movement rays are one-sided, as
  0x45D8F0 -> 0x48EE70 (c41c8c2, card 137's ray test); and standing on the Jail_20 chute lip,
  the edge support sets the slip flag 0x40 and the horizontal outward direction as 0x43FF20
  does, so Rayman's reflex 3 pushes him over the lip (3ab56f8, card 106)
- ✅ **Learn_30 plays through** (#134, #150, #152, #153, #154, #155, #157; 36c9ab4, tested by
  huntyh): the overhead vines hold from the ceiling's 0x20 triangles with no floating shadow under
  Rayman, the oxygen Lum pickup gets its sparkles and sounds, the cage and Lum HUD counts come from
  the world controller's variables, a checkpoint respawn keeps the music theme, deadly water
  rebuilds the sector's activation even in the same sector, and the hanging cage auto-targets.
- ✅ **Sound across the lake**: an actor the exe stops running when far fades out from three
  quarters of that distance and is silent past it, and continuous loops play through their seam, so
  the Learn_30 Globox kids are no longer heard across the lake and the helicopter's ear spin no
  longer stalls at every turn (3edfbf6).
- ✅ **Vines and climbing, settled** (cards 166, 172, 173): overhanging vines hold with no float
  (the hold's wall push leaves out faces within 45 degrees of the held vine, so only what sticks
  out blocks), the held face at a bend is tried where he is first so he no longer jitters,
  stopping a sideways climb keeps him exactly in place, grabbing a wall from the ground works
  again, the hold reports the move asked along the wall so its sideways states no longer flicker
  on angled faces, and with Visual improvements on only the drawn turn onto each new wall face
  eases in over about 0.06 s, the game state unchanged (6abf8f1, 4369ae3, 70b9910, 086c837).
- ✅ **Actor parts in the scripts**: without the exe's per-part table, over the posed channels,
  cleared on reset — show/hide a part, part position, scale and direction, placement and moves,
  scripts taking a channel from the animation and giving it back, the part copy, transparency,
  aim and rotate, and zones attached to parts (27b0be6; usage table in
  [formats/scripts.md](formats/scripts.md)); part scale and move reach the pose, the scale
  replacing the animation's, so the Bast_20 lasers grow their beams to the right length and keep
  them and the ladder slides its sections (b2cefde, 70b9910); the wake reset drops the kept moves
  and scales and the ladder's physical-part collision follows them, so the extended ladder is
  where it's drawn (b45ed25, card 172); and the Bast_20 barrel follows Rayman's channel every
  tick and launches on the throw (c79236e, card 141).
- ✅ **Controller rumble** (#102, our extra): hits, deaths, high landings (above 22 u/s on solid
  ground), freed cages, mushroom bounces, explosions, vine-hang loops, purple Lum catches and
  swings, Ly's imbue, barrel catches, cutscene cues (Jail_20 silver Lum, Globox on the ledge,
  Learn_10's crash, Bast_20 drop thud), sliding (behaviour 38 on the ground) and the pause swirl
  shake open pads, scaled by distance and the strength option; pads with impulse triggers also get
  a short trigger kick on hits and deaths. Menus, pause, loading and cutscene skips stop it.
  Options -> Game -> Rumble on/off and strength, default on at 50%, five languages, saved in
  `openrayman.cfg` (`fcfef0c`, `6ecaa26`, `b143f86`, `af24c39`, `290addd`, `1129304`, `6608c54`,
  `b8272a2`, `7ff208e`, `37a38fd`). F10 recordings log every pulse in `sounds.txt`.
- ✅ **Camera, slopes, climbing and combat polish** (2026-11-26 to 2026-12-08): exe camera orbit
  search, obstacle transitions, dynamic occluders, cutscene mode 4 and review fixes (#13, #14,
  `ce14081`, `3a115ac`), stairs cutscene camera (#215, `a6a1326`); slope slide gravity fix (#1,
  `f84e831`); purple Lum swing (#217, `3f333b4`); laser doors shove Rayman back (#222, `1a66055`,
  `9821375`); overhanging-wall slide and separating wall filter (#223, `004c3fe`); edge contacts
  carry face normals (#208, `feb7dc8`, `bbd4996`); climbable faces on actors (`b614b4c`) and
  facing-only vine grabs (`89104a7`, `4a9fed1`); Bast_22 Ly cutscene wake region (#213, `64770e2`)
  and cutscene stand-ins appearing with the cut (`4ea29b5`); Learn_31 piranha floating (`9533593`);
  generated actors inherit their family's bounding sphere (`8115298`); procedure 22 (touching
  actors) skips deactivated actors, so Ski_10's cage shots pass the hidden snake (#236, `ba5aed6`).
- ✅ **Script handler names and variables**: original handler names from Rayman 3's debug info
  confirmed against the exe (#211, `c5b39ba`, `6b55795`, `bb61c8e`), and the shared-buffer
  variable fallback verified by live read (#202, `a8c302f`).

Dated details of everything above, and the user's look-by-look feedback, are in
[ROADMAP_LOG.md](ROADMAP_LOG.md).

**Open.** The open items are tracked on the maintainers' own task board (Vikunja), which is the
source of truth and has the detail; in short:

- 3c leftover: the font running off the screen (#6)
- The game's camera: Rodeo_10's camera stuck on the narrow hole (#9)
- Sound (#7): music and effect levels (loudness by distance follows the exe already; immediate
  theme switches fade over a second, #115)
- The cutscene black bars: an option to turn them off, with darker text behind (#5)
- Particle effects (#17), to check in-game: the 70-level scan includes generated actor
  scripts, and all kinds it finds have handlers. The per-particle draw value is recorded,
  and the screen-image depth sets the overlap order. See [formats/particles.md](formats/particles.md).
- Bast_20's pirate fight: the barrels' arc and trail are done (#121); moving objects now change
  sector after their move, so the barrels bounce off the slope above the cave (#127, 7b60a7d,
  huntyh to check)
- Bast_20: the ladder's camera jumps out of bounds for 1–2 frames (#137), the timed Lum trail's
  look and timing need a check by eye (#149, the headless test passes), and the lower spider
  web's climb passes headless, to check in game (#156)
- The other levels' first issues: Bast_22's barrels and its silent shots and steps (#68), Ski_10's
  swamp creatures and missing kill zone (#69), Chase_22's exit animation and camera hunting (#70)
- Performance measured with the profiler and tuned (#12)

## Phase 4: the whole game ⬅ in progress, alongside Phase 3

Everything the PC game has, working before we port it anywhere.

**Done** (the closed cards, one line each; the detail is in the Phase 3 list):

- The menu: the language prompt, now remembered between launches (#56), the menu font (#57), the
  Exit prompt (#58), the menu camera's pans (#59), F1 and Esc's elements (#21)
- The intro: the sea pan without its jitter (#33), the logos (#65, #75), the counters (#76, #77),
  and the text colours (#80)
- The cutscene bars, engine side and sliding in (#4, #16)
- Optional cutscene skip (#159) runs the 60 Hz ticks in muted batches, on Pause twice or by
  holding Enter or the pad's Y for 1.5 seconds (a tap still reaches the game), and the scene's
  music ends with the skip, moved on by the skipped time (13d92fc, b89c80a, 0bd6126); the
  draw-time visibility pass runs in normal play again, not only fly mode, so in-view-only
  actors wake (f64bea2). The Jail_20 and Learn_10 opening hand-overs match normal playback in
  headless tests.
- Reading the real saves (#19, #37)
- Saves (#24, 2026-11-15): New Game writes the slot, the Hall and level exits save, Load from the
  menu and the name check work, and autosave is a per-slot choice asked on the first save, with
  the green Lum while saving for 4.5 seconds (#40). Quitting always asks.
- The Hall of Doors, first pass (#39, still open for #122): the star well and lake,
  the beams between portals and the selection sparkles (#117), red portals for completed levels
  (#119)
- The new-game intro cutscene in front of the first-visit start, Jail_10 and Jail_20 (#23): the
  sea pan, the logos, the counters and the cell, then Learn_10's opening scene on a new game and
  on the Jail_20 -> Learn_10 fall (user confirmed 2026-11-14)
- Loading screens between levels (2026-11-16): started after the scripts ask for the level, with the
  level's own picture while the new level waits under it, the sound paused (not just silent) under
  the picture and none when the menu loads a save, the picture fading out in 0.2 s, the Lums
  coming in after the load with their hops starting once shown, and the level's DSB found
  case-insensitively (Linux had none for many levels) (fd0ad9d, 967ac6c, 57ce79c, 1fbc03d,
  867fdb3, 6166b5c, 119c9b0, 1068f16, b80d2ea)
- The pause menu and F1 Knowledge of the World (#38): Esc freezes the world and only the menu runs, the HUD's level counters wait
  and the HUD head gives way to the selection Lum, and the swirl draws with the exe's dark
  background, alpha order and actor colours, its centre a seamless polar spiral that continues the
  funnel's own spiral to a soft dark point (8a2a0c7, 314fc5f, f5bc014, ea71f43, 624c9c4, 0d9340a,
  ae5560b, 6fbb85a); F1 Knowledge of the World opens with Rayman's thinking pose and camera zoom,
  browses pages with keyboard arrows, gamepad d-pad/stick, mouse wheel or arrow clicks (playing
  `0x0000001C`), no longer treats text blocks as hoverable menu items, and closes once on F1/Esc
  without immediately re-entering behaviour 12 (see `docs/formats/menu.md`)
- The Options page (cards 25, 61): our own, engine-driven, in the game's look (6985334), with the
  visual improvements behind one On/Off switch in Options > Display (#146, 36c9ab4) and fullscreen
  modes and prompts on their own screen (b256bdd)
- Menus, round three (cards 143, 148): Back entries, the real menu sounds and strings in all five
  languages (aa50283), typed names and mouse and touch (b256bdd), Abandon asking "Save before
  abandoning?" first so Quit only confirms (834dbd2), Esc on a sub-page going back to the main menu
  and not the Hall of Doors (d44581f), and the name screen marking one character with a screen-slot
  flash while Up/Down change only the letter, never select Back (#105, 0393b66, d201edc)
- Saves, round two (#24, card 40): no limit of three slots — slots go up to 999 in every save
  handler, with the slot labels and dates as the game writes them, so a New Game with three used
  slots saves into slot 4 (353e5e5), and `--save` takes 1..999 to match the menu (eff9a03); the
  Saving Lum sits to the left of "Saving..." rather than on top of it, with its wings a touch closer
  and beating 20% faster (3129570, 823873b, b857b91); a level change ends its countdown, which
  otherwise froze under the loading picture and finished in Jail_10's first frames (b80d2ea)
- New Game starts clean (#161): the story and general state the menu inherited are dropped, a New
  Game carries the exe's new-game general block (health 15/30, designer values reset) and Rayman's
  own Fix health, and the Menu sending the game to the pirate ship always resets (34d9b2e, bbd2e04,
  7eab3d0, 46ca154, c0bf9b6)
- The Hall of Doors' loose ends: the portal takes Rayman before the first frame again, and answering
  No to the save prompt no longer costs a black second (card 123, 15ebb05, a6b0ddf)
- Builds and speed: CI builds and tests on Ubuntu and Windows and installs SDL3's Linux build
  packages (card 144, 55e8983, eda697e); the renderer makes far fewer draw calls and state changes
  with the same pixels (card 55, 1684d62); holding F12 runs the game 8x faster as a testing aid
  (a5fd360)
- Deleting a save (card 126): the Menu's Delete page erases a slot and moves the last occupied
  slot into the gap, as the exe, with its label, completion, file dates and autosave
  preference; the active slot is cleared if erased and follows the save if moved; missing or
  unsafe slots and file errors return failure to the scripts (7641745)
- The menu's cloud sky, as a distant sky (#170, #174, Visual improvements): the Menu's bowl picks
  its clouds by the view direction, rising up the screen as in the game; levels keep their authored
  cloud skies (`b4ed10f`, `9db2420`, `bc37384`)
- Renderer groundwork (#164, #175): the audit of the 274 OpenGL call sites with the
  GL -> thin backend -> Vulkan plan ([renderer_backend.md](renderer_backend.md), `c69626b`), and
  `tools/renderer_baseline.py`, which renders and hashes 44 reference shots at two resolutions
  with Visual improvements off and on (`51ecf83`)
- The renderer backend and Vulkan (#176, #177, #178, #180): `gl_device` owns the window, context,
  resources, pipelines and draws behind typed handles (`18bf9ec`, `b09d302`, `d7230c5`); Vulkan
  stages 1-3 draw the full pass set with GPU timestamp queries behind `OPENRAYMAN_VULKAN` /
  `--renderer vulkan` / Options -> Graphics -> Renderer (`11b4c14`, `6fe14a0`, `fe168a0`,
  `2d6810b`, `0a91e50`), and HDR step 1 adds the Vulkan float scene (`cec7563`, `0bc2109`, #191,
  #192). Antialiasing (#51, #52, our improvement): MSAA 2x/4x/8x with alpha to coverage for
  cut-outs, Options -> Graphics -> Antialiasing, default 2x (`e966ee5`, `d2181b8`, user,
  2026-11-25)
- Smooth motion and visual improvements: actors and the camera interpolate between 60 Hz ticks
  (#214, `5db1f49`, `466bccf`), and continuous loops interpolate across their final wrap and close
  per-channel local seams, so the Learn_31 vine-hang head no longer snaps (#214, `e3ac606`,
  `b845a33`); Hall of Doors star lake twinkles without a checkerboard (#206,
  `8532be0`, `fd1697c`, `6d0a669`); wading foot rings (#53, `3e80e4d`, `331e8f3`, `092f0a7`);
  Ly's cage electric arcs (#220, `b3fbd2e`..`9dcd45f`); sloshing green liquid and swamp water,
  uneven tar lake ripple rings (a 3D fall column was tried and dropped, `35dc05e`), fading green
  mist, lantern halos and laser floor/wall glow (#221, `9009680`,
  `b61d8d5`, `07b46c5`, `820b9ce`, `1b5c527`, `9a525d4`); Learn_30's bellows pleats stay tucked
  under the top plate (`2de6849`); Ski_10's duckweed water sloshes gently (`f2bfd20`); jumping piranhas keep
  their splash rings (`e7b7ae2`)
- Menus, saves and gamepad polish: a plain start opens the main menu (`ba441cf`); a plain
  `--level Learn_10` starts as a first visit so exiting records counters (#122, `3c62162`); save
  names up to 12 characters with accents (#210, `748511d`, `bda9f9d`); saves ordered newest-first
  with working Load and Delete past slot 3 (#199, `a04a74a`, `d63acf3`, `80a71bc`, `ef04dd9`);
  single "Save before abandoning?" Yes/No/Cancel prompt in levels and the Hall (`45bdad5`,
  `48b6e3f`, `e25e455`); butterfly and pause Lum perch on the selected text (`2a16841`, `bf6ed0f`);
  Options in the pause menu with a Graphics page (`95df24d`); gamepad menu navigation and dialogue
  page turns (`65310f7`, `51c32cb`); Hall shows door counts on arrival and carries cage and chapter Lum counters
  across levels (`14525a9`, `29b4de9`, `3e76a8f`); hang watchdog `hangs.txt` (`0ec234e`); parallel ctest per
  test file (`224a29e`)
- Device glyphs and menu Continue (2026-12-07): highlighted control words in all five languages
  render as the active device's glyphs, keyboard keycaps and pad Select for F1 included (#224,
  `e3f8921`..`f66d307`); a localized Continue entry at the top of the main menu loads the newest
  save (#147, `75c4768`); pad A continues Raycap's score screen (`793fb76`)

**Open**, in the order the user set (2026-11-02):

1. The main menu ([formats/menu.md](formats/menu.md)): the language prompt, the main menu and
   New Game -> name -> Jail_10 run from the level's scripts (user confirmed, 2026-11-03). Left: the
   menu's scenery, and the music still missing in a few places (#31).
2. Save games: reading, writing, loading, deleting and autosave are done
   ([formats/saves.md](formats/saves.md)); left: checking saves on the later levels as they become
   playable (#126).
3. The pause menu and F1 Murfy's help (#38): the pause menu itself landed 2026-11-15 (the world
   freezes, the swirl and the selection Lum, the menu's own sounds and five-language strings);
   left is the user's look by eye, and F1 Murfy's help in the pause menu.
4. The Hall of Doors: the way from one level to the next (#39).

Then: cutscenes (#41), all the levels from start to end (#42), and widescreen and high
resolutions with quality-of-life options (#43, and ultrawide later #94).

Vikunja is the source of truth for the open work; the card numbers point to the detail.

## Phase 5: Android

- SDL3 Android project, touch controls overlay (#44)
- Picking the game data folder via Android's storage access framework (#45)
- Performance pass for mobile GPUs (#46)

## Later

- A modern renderer: Vulkan (only: one backend for Windows, Linux and Android; no Direct3D 12),
  keeping OpenGL (3.3 / ES 3.0) for older devices (#47); the desktop Vulkan prototype is in (#180)
- A modern lighting mode that keeps the art direction, and HDR, designed together (#48;
  both change how the lights are used). Step 1 (Vulkan float scene, #191, #192) is in, and so is
  HDR output on Windows (#195, awaiting the user's look); brighter light sources (#193) and modern
  lighting remain
- Gamepads through SDL3 are in (`1c63fe0`, `049c9f5`, `89353b1`, `61c548b`, `5f80321`, `8b42ca1`,
  `65310f7`, `51c32cb`); the pad checks in [TESTING.md](TESTING.md) await the user's look (#101).
  Left: the right button icons (#49)
- Sharper logos (#50): the Ubisoft logo and the tiled Rayman 2 logo look rough in the original;
  upscale them, or use a better texture if the data has one (optional, the user's wish)
- Antialiasing (#51): MSAA 2x/4x/8x with alpha to coverage is in (`e966ee5`, `d2181b8`); SMAA as a
  cheap post-process option and TAA (only if it can be done without ghosting, the user's
  condition) remain
- Smoother cut-out textures (#52): colour-keyed and alpha-tested textures have jagged, "cut out
  with scissors" edges (Globox's eyes); smoothing their edges, as we did for the leaves in 2c.
  The menu's foliage has the same kind of edge (#60)
- Ultrawide (21:9 and beyond, #94)
- An optional modern free camera for the right stick, and handling what the guided camera hides (#22)
- On Linux with AMD Vega cards, black bars sweep over far-away textures (gone up close) (#151)
- Gyro fun: tilting the controller sways the menu butterfly and the pause menu's big Lum (#145)
- Run Rayman 2: Revolution (PS2) on our engine (#158)
- The Globox kids' scene in Learn_10 replays when the level is revisited: the real game does that
  too (an original bug, kept on purpose); an optional fix may come later (#78)
