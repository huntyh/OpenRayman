# Roadmap log

The dated investigation notes from `ROADMAP.md`, kept here so the roadmap stays short. Newest
first. The format docs under `formats/` are the permanent home of the findings themselves.

## 2026-11-25: hold-to-skip, the backend takes the window, rumble and MSAA

- **Cutscene skip** (card 159): holding Enter or the pad's A for 1.5 seconds starts the skip
  ("Hold to skip", the dots filling); a tap still reaches the game (the Jail_10 intro's own
  skip, dialog pages), a fresh press stops a skip, and Pause twice still works (b89c80a). The
  scene's music now ends with the skip: at its end the sound player advances the music by the
  script time skipped minus the time that really passed, segments, repeats, transitions and
  fades included, then starts a theme the scene asked for meanwhile (b89c80a, 0bd6126).
- **Renderer backend 2 and 3** (cards 176, 177): gl_device now owns the SDL window and GL
  context, the drawable viewport and clears, vsync and presentation, the GPU timing queries and
  the top-down RGBA8 readback (18bf9ec), and behind typed texture, vertex buffer, index buffer
  and vertex layout handles it does RGBA8 uploads, sampler state, static and streamed geometry,
  morph subrange updates and array/indexed draws, so main.cc, level_renderer, dialog_renderer
  and loading_screen no longer touch GL textures or buffers directly (b09d302), by Codex. Both
  are pure refactors: the 44 baseline shots render byte-identical and Learn_10's draw counts
  match (217 cached, 631 uncached).
- **Antialiasing** (cards 51, 52, our improvement): the 3D scene renders into MSAA 2x/4x/8x
  colour and depth targets owned by gl_device, resolved before screen objects and the HUD so
  text stays crisp and screenshots read the composited window; opaque colour-keyed cut-outs
  (foliage, Globox's eyes) use alpha to coverage, blended surfaces keep their blending and
  order; Options -> Display -> Antialiasing, default Off for now, `--antialiasing <n>` for
  captures, and Off is byte-identical (e966ee5, by Codex).
- **Controller rumble** (card 102, our extra): hits, deaths, high landings (the landing speed
  regained on solid ground above 22 u/s) and freed cages shake open pads, in one table of
  moment to motors, length and precedence, scaled by the strength option, and pads with
  impulse triggers (Xbox One and later) also get a short trigger kick on hits and deaths;
  menus, pause, loading and a cutscene skip stop it; Options -> Game -> Rumble on/off and
  strength, default on at 50%, five languages, saved in openrayman.cfg (fcfef0c, 6ecaa26,
  by Codex).
- **Jail_20 chute** (card 106): standing on the chute lip, the edge support now sets the
  dynamics slip flag 0x40 and the horizontal outward direction when the ground support is an
  edge or vertex tilted more than 10 degrees, as the exe's 0x43FF20 does, so Rayman's reflex 3
  pushes him over the lip and into the fall instead of stopping and turning back into the
  corner; the tests run both the user's F10 approach and the real game's (run4) line (3ab56f8,
  found and written by Gemini 4 Neon, reviewed by Claude).
- **Script handlers and visibility**: the draw-time visibility pass (0x45C450) runs in normal
  play again, not only fly mode — the cutscene skip commit had limited it, so actors that think
  only in view (0x1000) stayed asleep and the Jail_20 chute's Lum cluster kept its placeholder
  look; the pass now runs on every drawn frame except during a skip, whose ticks refresh
  visibility themselves (f64bea2, found by Codex). Procedure 410 (0x4710C0 case 0x19A) places
  a screen object at a point in the screen pass's own space: like 409 it registers the actor
  in the pass, but its three arguments go straight into the transform in the fixed pass
  camera's space (0x4052C0 at (0,0,5) looking along -Z), mapped to the same place on screen
  with the same 1.5 pass distance; it was the last handler missing on any level's first visit
  (Ly_10, Ly_20, Raycap, Seat_11), and only Fix's always-actor id 7 calls it, the picture
  before a dialog (5b785a6, by the office box's Qwen). A sweep plus first-visit runs of
  Bast_22, Learn_60, Ski_10 and Ski_60 found no missing handlers, now guarded by a test
  (072f0f0, by Codex).

## 2026-11-24: part handlers off the part table, cloud skies as distant skies

- **Script part handlers**: the exe builds part super objects at 3D data +0x90; ours has none,
  and many part handlers did nothing. They now work over the posed channels, cleared on reset:
  show/hide a part (102/103, 1555 and 511 call sites, all levels), part world/local position,
  local scale and -Y direction (210-213), placement and moves, world-space 219 included
  (Plum_00), scripts taking a channel from the animation and giving it back (97-99/216), the
  part copy with parent and channel overrides (158), part transparency (14/16), aim and rotate
  (217/221-223), and zones attached to parts (conditions 11/20, no call sites found); usage
  scanned in all 70 levels, the table in formats/scripts.md (27b0be6). Procedure 231's part
  scale now replaces the animation's scale instead of multiplying it, so the Bast_20 beams are
  the right length (70b9910); when the wake pass resets the ladder (leaving the room and coming
  back), its kept moves and scales and its cached collision are dropped, and its physical-part
  collision (58 triangles) follows the moves and scales, so the extended ladder is where it's
  drawn (b45ed25, card 172).
- **Climbing**: the wall hold's "climbing down onto a floor lets go" now applies only when he
  wasn't already standing, so grabbing a wall from the ground works again (walking into the
  Bast_20 ladder and web no longer lets go at once, card 172); the speed a hold reports is the
  move asked along the wall, its own corrections aside, so behaviour 27's two sideways states
  no longer flicker on the Learn_31 tree's angled faces (70b9910, card 166).
- **Skies** (Visual improvements): the Menu's clouds now rise up the screen as in the game
  instead of turning, and the drift was tuned 2.5x faster, then twice as fast again, with a
  wilder storm (b80d2ea, 9db2420, f16c152, card 170); every level whose sky is a tiling cloud
  texture gets the menu's mapping, clouds by view direction with per-level repeats and drift,
  on 29 levels, painted panoramas, lightning cards and local effects keeping their own, and
  with the switch off all 30 checked levels render identically (995c557, card 174); Jail_10
  and Jail_20 keep their authored skies, their lightning cards drawn to match the authored
  clouds (b80d2ea, 6c59ae8).
- **Cutscene skip** (card 159): during a cutscene, Pause shows a "Skip" prompt in the five
  languages, and a second press within three seconds runs the 60 Hz ticks in muted batches
  until the scene hands control back; every script still runs, so the story bits, positions,
  camera and level request end as if watched (headless Jail_20 and Learn_10 intro checks);
  detection is the procedure 174 locks and the procedure 314 letterbox; Learn_10's Murfy pages
  are confirmed automatically, save prompts and unknown dialogs hand control back; Options ->
  Game -> Cutscene skip, on by default (ee1a41b); Enter opens it too and keeps its own effect,
  so the Jail_10 intro the game skips itself still skips at the first press (13d92fc).
- **Saves** (card 126): the Menu's Delete page works — erasing a slot moves the last occupied
  slot into the gap, as the exe, with its label, completion, file dates and autosave
  preference; the active slot is cleared if erased and follows the save if moved; missing or
  unsafe slots and file errors return failure to the scripts (7641745).
- The loading picture fades out again, in 0.2 s, and a level change clears the Saving Lum's
  countdown, which froze under the loading picture and finished in Jail_10's first frames
  (b80d2ea).
- **Renderer groundwork** (cards 164, 175): the audit of the 274 OpenGL call sites with the
  GL -> thin backend -> Vulkan plan (docs/renderer_backend.md, c69626b), and
  tools/renderer_baseline.py, which renders and hashes 44 reference shots at two resolutions
  with Visual improvements off and on, so each step of the migration renders identically
  (51ecf83).

## 2026-11-23: vines hold where they are; sounds fade far away

- **Vines and hanging**: Rayman hangs 2.34 under overhead vines, as r2live shows, and at that
  height the body sphere no longer meets the wall at the vine's edge, so he slides along it or
  leaves by letting go (0dc7eb3). The wall hold reaches its length only along the held normal, as
  0x43A260 does: it no longer bridges the Learn_31 vine gap, non-climbable faces that stick out
  in front block him, and climbing down onto ground steps him off at the tree bottom (f9ff3c8,
  card 166). Overhanging vines no longer float him: the hold's wall push leaves out faces within
  45 degrees of the held vine, as 0x43A260 does, so only what sticks out blocks, and at a bend
  the held face is tried where he is first, then searched in front and behind, so it no longer
  flips between the bend's two faces and turns him every tick (6abf8f1, card 166). Resting after
  a sideways move, a correction under 0.002 now keeps him exactly where he is, so behaviour 27
  no longer flips its two sideways states for a tenth of a second (4369ae3).
- **Script parts in the pose**: procedures 231 (scale a part) and 219 (move it in its own frame)
  wrote into the exe's per-part table, which we don't have, so they did nothing; the pose now
  keeps them per channel id, the scale staying until set again and the moves adding up — the
  Bast_20 lasers grow their five beams from 0.01 to 6.5 and keep them, the ladder slides its two
  sections 34 x 0.2 (b2cefde, card 172). Procedure 158 copies a posed channel, so the Bast_20
  barrel follows Rayman's channel 14 every tick, launches on the throw, and matches it across
  95 carry ticks headless (c79236e, card 141).
- **Visual improvements**: the Menu's bowl mesh now only says where sky is drawn — each pixel
  picks the clouds by its view ray's azimuth and elevation, the tile repeating ten times per
  turn, and the material's scroll turns the sky about the vertical axis; with the switch off it
  draws exactly as before (same frame hash) (b4ed10f, card 170). On a round trunk the wall hold
  turns Rayman to each new face in one go and shifts him by up to 0.2, as the exe does; with the
  switch on only what is drawn eases into it, the axes over about 0.06 s and the shift as a
  fading offset, the game state unchanged (086c837, card 173).
- **Sound**: an actor the exe stops running when far fades out from three quarters of that
  distance, silent past it (3edfbf6, IMPROVEMENTS) — the Learn_30 dancing Globox kids are no
  longer heard across the lake. Continuous loops play through their seam: the loop-restart
  smoothing now runs only where a loop really has one, and the helicopter's ear spin no longer
  stalls at every turn (3edfbf6).
- **Collision**: actors without a bounding volume of their own take their family's, as the exe
  (0x40BCC0), so sliding under the Learn_31 cave's red Lums he is 0.9 from them, inside their
  pickup radius (8a53775).
- Docs catch-up from the audit; `--save` now takes slots 1..999 to match the menu (eff9a03).

## 2026-11-22: the script target sweep and the saves' slots

- **Scripts**: every handler now takes its "actor:" target the way the exe's per-call flag tables
  (0x4A43E0, 0x4A5460, 0x4A5EE0) say, checked case by case by the helpers and spot-checked (9c52de0,
  94abd11, e76f011; 13 handlers read the target first, three stop taking one their table refuses;
  second round: conditions 57/109/146 and functions 192/197/205-207/284-287/292/303, procedure
  116, and 405/406, which took the Hall of Doors' frame argument for an actor). Procedures
  232-234 take their target before the arguments (9669e59); function 273 (the script-run CD
  check) and condition 126 are read (ca44ec7).
- **Saves**: no limit of three slots; slots go up to 999 in every save handler, with the slot
  labels and dates as the game writes them (353e5e5) — a New Game with three used slots saves
  into slot 4, and the autosave question comes. The loading screen fades in 0.25 s.
- **Far actors** take their first brain step from afar (94abd11, card 149, our change).
- The camera's view and movement rays are one-sided, as 0x45D8F0 -> 0x48EE70 (c41c8c2, card 137).
- Particles: the gathering twinkle (type 0xE) ends when any axis arrives (0c4101a).
- The Save Lum sits back to the left of "Saving...", not on top of it (3129570); the trace now
  logs the animation frame (3D data +0x74), as r2live does (d27f2b7). `ortool brain` with
  `ORTOOL_COVERAGE=1` lists the script handlers we don't have (8e2f1b8); the empty-name guard on
  the name screen is listed in IMPROVEMENTS (#105, 629009f).

## 2026-11-21: particles read, water wake, the barrel's sector

- **Particles**: every kind of the effect spawner (procedure 503) is read with its PC handler and
  how many levels use it (6dbbc6a); kinds 8, 10, 26, 27, 47, 48, 52, 67, 69, 71 and 158 were read
  line by line (bd57a4c), and the pool slot layout found — +0x0C is a per-type field that starts
  as the position (878c57a). The mover's missing falling types, size and fade classes landed
  (37f5993, 0x461120), and kinds 8, 26, 27, 69 and 71 are drawn, with the streak and ribbon draw
  modes (6950036): kind 8 draws flat streaks along its speed (0x30000000), not tall particles
  (76662a1).
- **Water** (#53): a V-shaped wake stays put behind swimmers and opens up, as subtle wave lines
  rather than stretched rings (aba5c79, cce76bd, fa57041); running in shallow water throws a few
  drops and foam with each ripple (66c2a30); and the drops come from the start, denser and
  fainter, with a wavy wake (9e5f206).
- **Bast_20 barrels**: moving actors change sector after their move, as the exe does (7b60a7d,
  #127).
- **Jail_20 chute entry** (#106): Rayman sinks over a lip, and the zone test now matches the exe
  (c58c1e3).
- New Game: Rayman starts with Fix's own health (12/30), not the slot's 15/30 (46ca154, #161);
  the Menu sending the game to the pirate ship always resets (c0bf9b6, #161), and his health is
  logged at every level load while that is diagnosed (61f6709).

## 2026-11-20: the name screen, the chute entry and New Game's state

- **New Game after playing or Abandon**: the menu's inherited story and general state is dropped
  (34d9b2e) and the boot snapshot no longer keeps the inherited story bits (bbd2e04); a New Game
  carries the exe's new-game general block, health 15/30 with the designer values reset
  (7eab3d0).
- **The name screen** (#105): one character is marked by a screen-slot flash (0393b66), and
  Up/Down change only the letter, never select Back (d201edc).
- **Jail_20 chute entry** (#106): the investigation notes (c431d57), and the body is a sphere,
  not a cylinder (4121b2b, IMPROVEMENTS).
- The Jail_20 cell fan (node 30) no longer grows 3.3x when its region wakes (3097f8c, card 160).
- Holding F12 runs the game 8x faster, a testing aid (a5fd360); the format notes explain the
  H:\r2export paths (683c307).
- **Learn_30 and respawns** (36c9ab4, tested by huntyh): the overhead vines hold from the
  ceiling's 0x20 triangles with no floating shadow under Rayman (#134, #154); the oxygen Lum
  pickup gets its sparkles and sounds (#150); the cage and Lum HUD counts come from the world
  controller's variables (#152); a checkpoint respawn keeps the music theme, and deadly water
  rebuilds the sector's activation even in the same sector (#153, #155); the hanging cage
  auto-targets (#157); and the visual improvements got one On/Off switch in Options > Display
  (#146, IMPROVEMENTS).
- Docs housekeeping: the roadmap, README, testing and menu notes match the board (3150ff6).

## 2026-11-18: menus, options, CI, carriers and the renderer

- **Menus**: fullscreen modes, prompts on their own screen, typed names, and mouse and touch
  (b256bdd); Back entries, the real menu sounds, and five-language strings (aa50283, cards 143,
  148); Abandon asks "Save before abandoning?" first, so Quit then only confirms (834dbd2);
  Esc on a sub-page goes back to the main menu, not the Hall of Doors (d44581f).
- **The Options page**: our own, engine-driven, in the game's look (6985334, cards 25 and 61).
- **CI**: builds and tests on Ubuntu and Windows (55e8983, card 144; eda697e the Linux build
  packages).
- **Carriers**: procedures 301, 302 and 304 (a386249, card 141).
- **Renderer**: far fewer draw calls and state changes, same pixels (1684d62, card 55).
- Loading screens find the level's DSB case-insensitively — Linux had none for many levels
  (1068f16); the sound under the picture is paused, not just silent (867fdb3).
- Generated actors start in their creator's sector when it holds the spawn point (35d09a6, card
  127); 0x432EE0's turning local path turns about -Z, starting from the actor's current axes
  (58ead2f, Jail_20).
- The modern renderer is Vulkan only, no Direct3D 12 (393c4cb).

## 2026-11-17: the handler batches

- The remaining missing script commands landed in batches: Learn_30's (56-58, 2, 64/65, 350,
  366, 422/423, 436; functions 68, 208, 256, 303) (5ff02f9), then 152, 153, 296, 357, 502, 513
  with functions 257 and 263 (b8b2969) and 22 more for Learn_31 and Bast_20 (b01e3ee), and the
  rest of the game's missing commands, 33 more (22e0e07).
- Commands used by every level: condition 54, function 313, procedure 135 (2c6843a); checkpoints,
  procedures 140 and 365, for the Learn_30 markers (c8711d2).

## 2026-11-16: loading screens, swimming, the barrel and the ladder

- **Loading screens between levels**: started after the scripts ask for the level (fd0ad9d,
  967ac6c), with the level's own picture while the new level waits under it (57ce79c), sound
  fading with the picture and none when the menu loads a save (1fbc03d), and the Lums coming in
  after the load, their hops starting once shown (6166b5c, 119c9b0).
- **Swimming** (#118): Rayman stays at the river's surface (939df50), can't rise out of the
  water and he turns (0f552b5), surfacing no longer slams him to the river floor (0a11c29), and
  jumping out no longer lands him in water above the surface (78b8f4a).
- **Climbing**: steady upward on ladders and vines, no shrinking (2defe02, cards 129 and 133);
  the Learn_31 ladder's wall contacts carry their material (cc7e963, card 129).
- **Bast_20 barrels** (#127): they hit the floor instead of passing through it (469ef4a), with
  swept spheres for basic-dynamics actors (e984438), and the crossing pinned in the tests with
  no behaviour change (d8d6edb).
- The Learn_30 bouncy mushroom throws Rayman up (18301bb, card 128); the Learn_31 dust creature
  patrols upright (d665995, card 66); deadly water returns Rayman to the checkpoint (e61a16e,
  card 136).
- The Hall of Doors: the portal takes Rayman before the first frame again (15ebb05), and
  answering No to the save prompt no longer costs a black second (a6b0ddf, card 123).
- The HUD's gauge keeps its filled and empty parts to the same screen edge (bca5c9b, card 130,
  and a141848 the follow-up); the Saving Lum shows for 4.5 seconds, its wings a touch closer and
  beating 20% faster (823873b, b857b91).
- Docs: ROADMAP and TESTING follow the board (ad94ccd, 118d491).

## 2026-11-15: the pause menu, real saves, the star well

- **The pause menu** (#38): Esc freezes the world and only the menu runs (8a2a0c7); the HUD's
  level counters wait while paused (314fc5f), the HUD head goes away and the selection Lum shows
  (f5bc014); the swirl draws with the exe's dark background, alpha order and actor colours
  (ea71f43, 6a2d229, 624c9c4); the Lum's face shows and the swirl's centre turns into a
  seamless polar spiral that continues the funnel's own spiral to a soft dark point (0d9340a,
  ae5560b, 6fbb85a); menu.md has when the pause menu's Hall of Doors unlocks and F1's
  close/reopen path (c18a207).
- **Saves** (#24, #40): the scripts write real saves, and autosave is a per-slot choice asked on
  the first save, with the green Lum (62b6aec, ba7f3be); the autosave question replaces the
  first save's success text, and the Saving Lum uses the Lums' own wing animation, "Saving..."
  floating with it, its dots hopping one after another (3b25f74, 29c4dea, 5490bbf, card 40);
  the menu loads slots, function 91 (9609543); with autosave on, quitting from the menu no
  longer saves on its own, so it never stores the Hall portal selected at the last Esc —
  quitting always asks (e5e44da).
- **Sound**: the distance estimate follows the exe (ba7f3be, card 114); immediate theme switches
  fade out over one second (081d026, card 115).
- **Bast_20**: the pirate's barrels fly a flat arc with a fiery trail (5379642, card 121), and
  the fight camera comes back after the side tunnel (191bb8e, card 125).
- **The star well** (#39, #111): the star texture as three layers below the surface (6c0c213),
  the Hall of Doors star lake and waterfall, P saves a screenshot (40d6e84), and scrambled
  tiles with a flat floor and twinkle in Learn_10 (dddb780).
- The Hall of Doors: beams between linked portals, no square around the selection sparkles
  (e96b5d5, card 117), a completed level's portal shows red (ee0b12d, card 119).
- The Lums' halo line is gone (76f348a, card 124, with `OPENRAYMAN_HIDE_TEXTURES`); the camera
  mechanics' eases follow the exe and the floor fitting only with ground contact (b8ffc7d, card
  120); the Bast_20 cutscene end cuts to Rayman, with floor fitting for the fight framing
  (3d8a891, card 63).
- Rayman keeps the ground over crests (368c920) and follows the ground down steps again
  (16560d2), with the F10 floor log and `ortool floor`; Murfy's subtitles wait while paused.
- The gamepad's X recentres the camera as with Ray2Fix, only B shoots (5f80321, card 101).

## 2026-11-14: waking, the gamepad, the camera's obstacle search

- **Waking**: entering a new wake region resets its residents (fdbb169, card 110); the "far"
  flag means actors beyond their own distance don't think, move or animate (12a9ab9, card 110).
- **Gamepad** (#101): SDL3's gamepads feed the game's pad tests (1c63fe0); the right stick
  turns the camera like the shoulders, the right way round (89353b1, 61c548b); and Rayman walks
  with the stick, procedure 346 reading the analog actions (8b42ca1).
- **The game camera**: the exe's obstacle search and transition replace the interim one
  (f24609d, cards 13 and 63); the look-at card's mode 2 keeps the card's own axis, mode 1 the
  camera's up (3a49330, card 98).
- **Learn_10**: the kids' scene replays again on a revisit, as in the game (a0931ed, card 78);
  the opening starts with its cutscene bars already in (f3bfc2e), as on every level that opens
  with a cutscene, Bast_20 included (6619fe0).
- **Bast_20**: the first pirate wakes and fires, one loop stack with the waypoint functions
  115-117 (ee05525, card 112).
- **Tools and notes**: r2live's `--animation-parts` logs the live part transforms of an
  animation's actors, with each part's world matrix and the transform types (f5de563, 2e04e95,
  card 98); `ortool anim` prints each frame's hierarchy links (e48c79f), and `ORTOOL_MATRIX=1`
  the local transforms with a morphs listing (89c8597); `ortool pose` prints each part mesh's
  geometric object address (b90b935); the F10 recordings list the actors still sounding every
  half second (a9be51b, card 95); the keyframe's second quaternion turns the scale's axes
  (5030288, card 98); menu.md explains how the pause menu and F1 run in the game (38903b6,
  card 38); IMPROVEMENTS notes why the original asks for the language every start (aafdd75);
  geometry.md has where the one-sided test's draw mask comes from (08b1b36, card 113).
- The Hall of Doors: arriving, Murfy's tutorial, choosing a door, and leaving for the Fairy
  Glade (e53e4e5, card 39).

## 2026-11-13: animation transitions, the menu, SDL and the Site entry

- **First visits**: Learn_10's opening scene plays on first visits now (e957699, card 23), and the
  state mechanics install at once.
- **Sounds**: an actor falling asleep stops all its voices (c7f34e9, card 110).
- Learn_10's portal well got a finer second star layer drifting on its own (84ddc53, card 111), and
  the pause menu is centred again: centred slots never count as edge HUD (7043b42).
- **Animation**: a transition with byte +0x0C = 1 starts its in-between state where the old
  animation was, in proportion (0x415210); procedure 75's number is a quiet start (0x40E9E0's third
  argument, so sound events up to the start frame stay silent), not "skip the transitions".
  Rayman's standing throw hands over to the running one this way, so starting to move mid-throw no
  longer replays the throw and its sounds (22a2c10, card #87).
- **The menu**: the chosen language is remembered between launches (0b49d29, card #56).
- **SDL** moved from 3.4.12 to 3.4.20 (049c9f5), for native Steam Controller support since 3.4.18
  (card #101, the gamepad itself is still open).

## 2026-11-08: the jail levels' details, slides, screen text and sounds

The work after the 2026-11-07 pass, most of it on 2026-11-08:

- **Jail_10 and Jail_20**: the ship pan's far backdrop (7a76a8d, sector 7 drawn from a slow-moving
  eye), the backdrop only where the game draws sector 7 (9092dbe), the lightning flash (adbfa24),
  objects past the fog's infinite distance not drawn (56dd0db), the background black at level
  start (9a91d40), the cave pan not clipping at wide aspect ratios (218560a), the cell's bars
  (9f6d437) and laser bars, Globox staying visible at the hand-over (fc436b6), the chute's music
  following Rayman's sector (0a944b1), its end camera posing animated channels on demand
  (b5b18f4), and Learn_10 lit after the chute (f34381d).
- **Slides and slopes**: a slide keeps its descent with the second inertia's factors corrected
  (aef0698), procedure 172's turn is a move so walls still push (2267d09), the take-off leaves the
  floor while rising and a slide jump isn't followed down the slope (fb03dc3, 51921a5), and a turn
  keeps the actor's size (2c9700e).
- **Screen text and the HUD**: text placed in the whole viewport with glyphs at 4:3 widths, a
  centred 4:3 area kept at wide sizes, story texts and subtitles keeping their side start, the HUD
  spread across the screen with pictures and counters at 4:3 proportions, Murfy's face and text
  staying with his box, and the slaves counter keeping to its label (fdea15b, 6d7f61a, 3364112,
  cc12031, 32da848, 6e0d777, ad21813).
- **Sounds**: the exe's per-listener sector gate for actor emitters (d117fbd), and actors' own
  distance pair (e6544bd), so Jail_20's chute fans are silent from the cell; the distance curve
  itself is from the exe (ae1c155, 2026-11-07).
- **Start and revisit**: the pirate ship always starts as a new game (2a6401d), the revisit start
  settles until the portal has taken Rayman and does so before the first frame (7e21e2e, 5aeae7d),
  and `--start intro` plays Learn_10's opening scene as a diagnostic (b6721de, card #23).
- **The menu**: the Site entry opens the project page and reads "OpenRayman 0.1.0" (9cd9a55,
  bee041c).
- **Mechanics and particles**: last tick's contacts dropped first (c24796a), a roof sloping across
  the move stopping the body (8dcd0c3), mirrored parts keeping the right side of one-sided faces
  (3e98f2d), the slide dust (2c9700e, kinds 1 and 2), the Jail_20 grate's burst (cf90af7, kind 30)
  and a shot's stars when it hits an actor (1b6b1b6, kinds 99, 46 and 49). Shadows: a slope only
  catches the blob where its plane is near the ground under the actor (79a0956, 2026-11-07), and
  our far backdrop and sky sectors catch none (524f994).

## 2026-11-07: menu and intro, saves, and the exe's order

A big pass of unported exe pieces landed (2026-11-05..07). Menu: the Exit prompt with its choice
colours (Yes quits, procedure 101), the white-to-colour text gradient with the selected entry's
height pulse, the cutscene black bars (procedure 314's world view bounds), the language selection
at run time (procedure 242; saved since 0b49d29), the menu camera's straight moves, and the
butterfly placed at a screen point (procedure 409, reprojected every tick). Intro: the Ubisoft
logo and the tiled Rayman 2 logo (kinds 170/171) as screen objects with smooth edges, the text
boxes' fades, and the logo arc's saved vertex colour sets selected by procedure 393. The animation
morph records are read and blended, and the menu camera's jump cut now applies to Rayman only.

The "SLAVES ON BOARD" counter flash in the intro came from the actor order: when Rayman changes
sector the exe relinks its run order so his sector's actors run first (0x40B290, wake pass
0x40B620); ours now does the same, and only actors the exe has woken think (active/inactive
world, the sector wake lists, [formats/scripts.md](formats/scripts.md)).

Saves: we read the real saves now — the decoder, the registry layout, `--save 1..3`, and
`ortool save` ([formats/saves.md](formats/saves.md)). Saves live in OpenRayman's own folder
(SDL per-user path, `portable.txt` beside the executable, `OPENRAYMAN_SAVE_DIR` overrides);
`ortool mksave` writes test slots, and the tests no longer read the installed saves.

Rendering: only the camera's sector and its +0x24 drawn-with list are drawn, with fog per drawn
sector (virtual sectors depend on the list only), and `--screenshot` draws solid scenery again.
The texture colour keys (+0x2C) and the one-sided materials (flag 0x400 / 0x80000) match the
game. A revisit start runs four ticks before the first frame, so the portal's pull on the third
tick is hidden as in the game, and a teleport moves a dynamic actor at once (its dynamics block
too).

Note: the Globox kids' scene in Learn_10 replays on a revisit in the real game too — an original
bug, kept on purpose; an optional fix may come later.

2026-11-14 (card 78): the user saw no replay on a revisit without `--start new`. Not caused by the
day's wake changes (fdbb169, 12a9ab9, c7f34e9, e957699): `ortool run` at aafdd75 and at 3a49330
give the same output, with a mock save (the scene plays in both) and with the default start (no
scene in both). The default start's interim snapshot (`apply_revisit_state`, since cd95eb5) still
removed node 3 by hand; the replay of 2026-11-07 was seen with `--save 1`, which skips the
snapshot. Node 3 is off the snapshot's list now, so the default revisit replays the scene too, and
`--story-bits 1095` lets node 4 remove the director as the level does.

## 2026-11-04: the hat flip was interpolation across a parent change

Correction to the earlier hat investigations: the real Menu Teensies are nodes 27/28; their hat
is channel 3, object 3 in animation 304. It changes parent from head channel 2 to hand channel 9
at frame 7 and back at 70. Node 29 / animation 316 channel 12 is a Globox child's flag; its morphs
are now read, but do not affect the hat. Own analysis via the Codex helper
(`build/helpers/teensy_hat_report2.md`), re-checked with `ortool pose`, `states`, `mesh` and `anim`.

Fractional frames 6 and 69 blended the next key's local transform in the outgoing parent's space,
briefly inverting the hat. `pose()` now holds the current local key when the next key's parent
differs, switching the transform with the hierarchy. The same parent check guards the loop-seam
glide and the 0x200 blend back to the first key. Other interpolation and easing stay in place.
Synthetic regression tests cover both attachment changes and the loop wrap; visual confirmation
in the menu remains for the user.

## 2026-11-04 (evening): the user's look at the morphs build

Fixed (user): the menu whale's tail fin is smooth, the river condor glides, Murfy hovers
steadily. The butterfly draws now, but stays at the language prompt instead of flying to the
selected entry. The Teensy's hat still flips for one frame, at the start of the tip (as the
Teensy touches it), so the morph on frames 48..49 isn't the whole story: next is reading the real
game's hat object frame by frame. New wishes: remember the chosen language (prompt only on the
first start); the menu font looks different from the game's.

(solved: the hat 104fbf0 (see the two entries below); the butterfly flies to the selected entry
since 04f08e0 and fc033ff; the language is remembered since 0b49d29 (card #56); the menu font came
with #57.)

## 2026-11-04: the Teensy's hat is a morph

(solved: 6f46f47 reads the morphs and blends them; the remaining frame was 104fbf0.)

Codex (read-only, build/helpers/teensy_hat_report.md), re-checked at the morph lookup 0x40DFB0:
the exe shows the plain object choice except where the animation has a morph record for that
channel and frame. Animation 316 has two for the hat (channel 12, frames 48 and 49): object 11
blended towards 16 at 42 percent. We don't read morphs, so we draw plain object 11 there, which
is the flipped hat. The same mechanism is behind the menu's butterfly. Next: read the morph
records, then build the blend (0x443990; vertices between two compatible objects). The object
flags' high byte (0x0800 on the hat's choices) is ignored by this path; the low byte 2/3/5 hides
the object, 0 shows it.

## 2026-11-03: the menu Teensy's hat

(solved: 104fbf0, after the morph and interpolation findings above.)

The flip is at frames 48..49 of animation 316 (50 frames, a plain loop): the hat channel (12)
switches object from 13 (frames 42..47) to 11 (48..49), then 16 (0..5). Its pose is smooth across
the switch (z turn -168, -160, -140; `pose()` with and without our 4-frame loop seam differs by at
most 0.07, and the part matrices reaching the renderer are smooth), and object 11 looks right on
frames 38..41 at a similar angle. So the jump is the data's object swap meeting this pose; the
game must pick another object for those frames or resolve index 11 differently. Ruled out: the
loop wrap (clock 1672 -> 22 ms is continuous), the seam glide, look-at cards (none on the
Teensy), the hierarchy (same on every frame), an out-of-range object slot (6 per channel). Next:
read the real game's part objects on those frames live (r2live --parts with the object per part).
`ORTOOL_EVERY=1` now prints the traced actor every tick with its animation clock and rate.

The whale (node 25): its brain runs every frame here (procedure 341(4) is lifted, IMPROVEMENTS),
its position and animation clock advance evenly every tick, so the slow tail fin is in how that
channel is posed or drawn, not in the scripts. Not found yet.

## 2026-11-02 (late night): the cutscene bars, round two

(solved: 7ca62c3, procedure 314 sets the world view's bounds; cards #4 and #16 are closed, the
option to turn the bars off is card #5.)

DeepSeek (read-only, build/helpers/black_bars_report2.md), checked by us: no exe code reads the
camera actor's custom bit 30 or its var6 (every 0x20000000 test is on render objects or particle
kinds; var6 is an owner token the camera controllers compare among themselves, 65000 = a scene
owns the camera). The engine's letterbox is procedures 313 (size in percent, display record
0x5004D4 +0x30/+0x34) and 314 (bands per 1000, +0x48..+0x54): 0x420660 shrinks the viewport
(+0x38..+0x44) and paints the margins with the driver's black-polygon call. The Menu's node 3
animates 314 for its own effect; `ortool brain Learn_10` has no call to 313..317, so the Learn_10
bars come from elsewhere. Cheapest next step: add the record's fields to `r2live.py --camera` and
watch them during the kids' scene; if they stay put, read the kind-120 rectangles (0x4E0F20) and
the screen sprites (0x4E1638). The report's Learn_10 line numbers for 314 were wrong (they are
the Menu's).

## 2026-11-02 (late night): the user's checks

- The slippery slope (Ly_10) feels like the game's (user); Codex measured 10.3 u/s² down the
  fall line in the recording and 10.7 in ours; the slow first step onto the slide is the game's
  too. The two contact details that still differ are in formats/dynamics.md.
- The faint crosshair lines around Rayman are gone (user): his shadow's edge texels were
  stretched along his axes outside the blob (1ff8529).
- The arrival pan works (user): starting without `--start new` no longer leaves the camera
  behind a wall. The kids' cave loop is fixed (5f5545e).
- The end scene: "Stop!" plays once and the occasional vibration couldn't be reproduced (user).
- Procedure 502 (0x47F560) only sets a byte (0x500FAC) that pauses some actors' frames
  (0x40A5C0, 0x44B2E0); it is not the black bars.
- Performance (moved from the roadmap): about 960 draw calls a frame for 6,500 triangles (fine on
  a desktop, too many for phones: batch them), and a script spike of up to 6 ms once a second.
  In the Globox kids' scene (debug build) the scripts took 14 ms a frame with about 90 actors
  thinking; `ORTOOL_COST=1 ortool run` ranks the actors by script time (the camera, node 5,
  about a fifth, the rest spread out), so the interpreter itself is the cost. The release build
  plays the same scene at about 740 fps (scripts 0.1 ms a frame, user).

## 2026-11-02 (night): dialogs, HUD, scenes

- Dialog colours confirmed (user: "look amazing", no aliasing): the glyphs' vertex colours are
  signed 16-bit, divided by 256 (0x431400) and doubled and clamped by the material conversion
  (0x42D520); we had divided by 255, which made Rayman's white lines blue (Codex). The font list
  has 882 objects: blue at /O 0, red 200, yellow 400, white 800.
- Health bar works (user); Rayman starts Learn_10 below his maximum on a new game, as in the game
  (he collects red Lums on the prison ship). Found by DeepSeek in node 44's macro 2 (kinds 50/120).
- The first cage's burst (kinds 5, 9, 45) looks right (user). The game's Lum also waits 500 ms
  after bit 840; the burst hides the wait.
- Revisit start looks finished (user): no Lums, Teensies, final cage or kids' scene, HUD 5/5 and
  2/2. The save findings are in [formats/saves.md](formats/saves.md).
- The twin Rayman after the kids' scene is gone (user): procedures 84/85 switch the scene's
  stand-in (node 41) on and off.
- End scene: the loop seam overshoot is fixed (parts pulling apart once per loop); the user still
  sees the Teensies vibrate now and then. Dialog cues after an event are read at once (0x475680),
  so the Teensies appear with the camera cut (user confirmed).
- Black bars slide in from the top and bottom as a scene starts (user). DeepSeek: no script draws
  them; the camera actor's custom bit 30 marks the scene's length.
- In the kids' cave, running towards the camera made it circle round to Rayman's back as long as
  he moved (`--camera -67.6,206.3,3.1,-74.8,-10.5`). Cause: our interim obstacle search started
  with a clear view and parked the camera on his path; procedure 499 then held it above him.
  Fixed (5f5545e, Codex); the user says it feels a lot better. Rodeo_10: the camera stays on top
  of a narrow hole Rayman drops into.

## 2026-11-02 (evening): the user's retests

- Ceilings hold (user retested): the bridge, the ears and the Globox kids' cave roof. Standing on
  actors moves to Done.
- Dialogs: the text still lands somewhere far off in the world; placement and font stay open.
- Arrival pan: started without `--start new`, the camera begins behind a wall, out of bounds,
  and can't get through to Rayman.
- Next machine: the Fermi laptop (Quadro 2000M) on Linux with the AUR 390xx driver.

(solved: the arrival pan 64e46d6 later that day; the text's placement with the game's own glyphs
on 2026-11-02 (3c0bc41) and its projection on 2026-11-07 (a2dc462). Its exact size and padding
are still open, card #2.)

## 2026-11-02 (afternoon): standing on actors, and a profiler

- Rayman stands on actors (GPT-6.1 Sol's job, reviewed): the Learn_10 trapdoor (node 66) holds
  him at Z -10.824 as in the recorded game and slides away once the Lum is collected; moving
  supports carry their riders. It cost frame rate (user: 160 fps to 80-100 in the debug build):
  every colliding actor re-posed every actor each tick. Cached and limited to the few actors with
  surfaces, it is back to its old cost (user: 130 fps in the same place).
- The user found the release build far smoother (about 275 fps, held at the monitor's 280 Hz by
  vsync). A profiler now shows where frames go (F8, `OPENRAYMAN_PROFILE=<file.csv>`), and vsync
  is a setting (F9, `--vsync on|strict|off`, "on" adaptive where the driver allows) with an
  optional cap (`--fps-limit`). Frame times are measured in nanoseconds now: whole milliseconds
  made each frame 3 or 4 ms at 280 fps, an uneven step.
- First numbers, Learn_10 start, vsync off, release: about 550 fps (1.8 ms a frame). Drawing on
  the CPU takes 1.1 ms for about 960 draw calls of only 6,500 triangles; the GPU needs 0.35 ms;
  the scripts 0.2 ms on average but up to 6 ms in one frame a second. In the debug build the
  scripts take 12 of 18 ms. On the user's machine (5800X3D, RTX 3090) the release build runs
  at about 840 fps with vsync off.
- The condor's bobbing is parked (user: fine as it is); the first-visit checks are closed: node 71's
  short walk is right, and the condor stays on every visit in the game too.

## 2026-11-02 (midday): the sound mix, and what the user confirmed

- Confirmed in play by the user: shot homing; the Globox kids' theme; the big-nosed flier falls
  silent when it puts itself away; the tunnel after the Globox kids no longer lets Rayman clip
  through; the 3 fps drop near the Globox kids is gone (the camera's
  obstacle search no longer runs at a distance, segment casts use the collision grid); the
  bridge ceiling stops Rayman. The mix "way better" after the measured levels below.
- First-visit checks closed (user): node 71's short walk is right, it is Rayman stepping forward
  after the cage over the trapdoor breaks, before Murfy explains the Lum. The river condor is
  there on every visit in the game too (also coming back from the Hall of Doors), so it should
  not leave; only its flight is wrong: ours bobs with each wing flap, the game's glides smoothly.
- Lum pickups were silent: stopping every voice of a hidden actor (for the flier) also cut the
  Lum's pickup sound, played in the frame it hides. Now only looping voices stop.
- Themes decode on a loader thread with a segment cache: decoding under the mixer's lock stalled
  the audio when the kids' scene asked for its theme. (A first version dropped every theme on any
  stop event, so no music played; fixed the same hour.)
- `tools/r2audio.py` measures the sound output (Windows loopback, every 50 ms), alone or as
  r2record's `audio` topic. Against run5 (music only) and run6 (a run through the woods), game
  volume options at maximum: our music was 6.4 dB too loud (now 0.48, within 0.8 dB), and
  Rayman's take-off, landing roll, ricochet and splash peak 6-12 dB under their samples in the
  game (effects now 0.38). Ours had peaked at -0.1 dBFS over the same route, the game at -6.9.
- Who asks for Learn_10's themes: a sector list (the woods' theme, at the hand-over), node 45 the
  level director (the intro's theme at level start, the Teensie theme when the last cage breaks),
  node 39 a Globox kid (the kids' theme), node 41 (bank 239's theme 30 s later).

## 2026-11-02 (morning): shot homing, third try

- GPT-6.1 Sol (task with the right shoot key, Space, and the user's test spot at the last cage)
  wrote functions 113 (target search: custom bit mask, cone, three-weight score, the current
  sector and its +0x24 neighbours, sectors followed live by box) and 154 (collision-zone centre).
  `ORTOOL_PLACE=24.8,125,24.25,270@240 ORTOOL_SHOTS=1 ortool run ... Learn_10 410 53 Space:300-305`:
  a shot fired 23 degrees off turns towards cage node 53 at launch and hits it at tick 352; with
  nothing ahead it flies straight. Pinned in the tests. Reviewed and reproduced here.

## 2026-11-02 (early): music plays; homing's second try came back empty

The two entries below were logged as "(night)" too: these notes ran past midnight, so they
are filed here as "(early)".

- Two GPT-6.1 Terra jobs. Music: a theme player in `sound_player` (segments, repeat points,
  restart, tail, stop), built and tested, but its own runs logged no music: nothing asked for a
  theme. The asker turned out to be the sectors (0x412880: a sector's list of sounds for walking
  in, from a given sector or any). Learn_10's only entry plays 9:5 entering the woods' sector from
  the intro's, which the hand-over does; the engine now follows Rayman's sector and plays these
  lists. The user heard the music in game; the segment log matches the run4 recording to 0.02 s.
- Homing (functions 113/154): no code landed. The job found the cage's sector (12) and the zone
  centre helper 0x476880, but could not make Rayman shoot in its ortool trace, so it had nothing
  to test against (`formats/generated.md`).

## 2026-11-02 (early): the Globox kids' scene plays (user)

- The Globox kids' cutscene plays with Rayman talking and the same animations as the game (the
  dialog text isn't there yet).
- Murfy's text shows (the stand-in font), placed in the world; text placement is not right yet.
- A long "380:380:..." line floated over the river (from `--camera -3.6,6.1,1.6,294.1,-11.8`,
  where a Ly head used to be): a scene director's cue string; text without letters is no longer
  drawn.
- "Hey!" from the hidden end-scene Rayman is gone; the cave spot runs smoothly (no 3 fps).
- The bridge: Rayman no longer passes, but his ears did; the ceiling test now uses the top of
  his ears (2.2) instead of his body (1.8).
- The big-nosed flier puts itself away after checking Rayman but kept buzzing: removed or hidden
  actors now fall silent.
- The river condor (`--camera -65.1,289.0,-18.7,-28.6,-15.6`) snaps upwards a little on each wing
  flap before settling.
- Music still doesn't play.
- Breaking the last cage plays the end-of-level Teensie scene through to the end; Rayman is a
  bit buggy in it, but it works.
- Rayman's pupils still show a little when he closes his eyes (blinks).
- The font, later: smooth (antialiased) edges instead of the old PC aliasing, and fix the
  original's placement slips (the big "Yahoo!" when all of a level's Lums are collected and the
  menu's "overwrite save" text run off the screen).

## 2026-11-01 (evening): fixes and dialogs

- Ceilings stop jumps (800c6c2): `world_collision::ceiling_at` stops a move up where the head
  would pass a downward-facing surface — the bridge and the Globox kids' cave roof. Awaiting the
  user's test at both spots.
- The hidden end-of-level Rayman (`--camera 21.6,115.8,29.6,266.5,-25.8`) no longer calls
  "Hey!": actors put away with custom bit 14 (0x2000) skip their animation step as in the exe
  (0x40A5C0).
- Dialogs run: function 158, procedures 430/243 wired, the string table from Fix (6facc6f).
  Jail_10's first narration line returns events 10, 11, 3 at the same reveal positions as the
  recorded game, about 90 ms later. Drawing the text and procedure 393 are still open; the
  Globox kids' scene doesn't start its dialog.
- Homing (functions 113 and 154) investigated, notes in `formats/generated.md`; implementation
  in progress.

(solved: ceilings 2026-11-02 (user), homing 8a9160d, drawing the text 3c0bc41, procedure 393
fdb94e2.)

## 2026-11-01 (late): text overlay and homing, first tries

(solved: the game's glyphs and their placement 3c0bc41, colours cd95eb5; homing 8a9160d. The exact
size and padding are still open, card #2.)

- The dialog text is drawn by a stand-in overlay (SDL's debug font) until the game's glyphs are
  decoded. At `--level Jail_10 --time 10` nothing shows yet: the narration line is there (55
  letters revealed) but flagged as world text at (60, 200, 17), which look like screen
  coordinates, so procedure 443's "screen/world" reading is likely wrong. A scene director's cue
  string (id 20016, `/E105:/E100:...`, timing events only) is also listed as text; the game
  never shows those. Next: function 158's placement branches and which text actors are visible.
- The Jail_10 screenshots show the camera already panning over the sea from its scripts.
- Homing: a first implementation didn't hit the cage and was removed; the exe's search walks
  per-sector actor lists our engine doesn't keep. Findings in `formats/generated.md`.
- Procedure 393 (reached every tick on a first visit since function 158 runs) sets fields on an
  object attached to the calling actor; caller and meaning still unknown.

## 2026-11-01: a recorded playthrough (`tools/r2record.py`)

The user recorded a new game from the menu through the pirate ship (Jail_10, Jail_20), Learn_10
and into the Hall of Doors (Mapmonde): `H:\r2export\live\run3\`. Everything but the level split
worked first time (Jail_20 into Learn_10 keeps Rayman's super object; fixed). What it showed:

- Music is scripted per moment. Learn_10 opens with theme 12 of bank 9 (event 0x90009), its
  segments 1..3 repeated on a countdown; at the hand-over (the frame story bit 1091 is set) a
  script asks for event 0x90008, theme 5 (30 segments, `FO02.apm`...), and on the way to the Globox
  kids' cave event 0x9000A, theme 13. Segments last 2.3..4.8 s and follow on the frame one ends.
- The intro narration's text boxes: each line returns event 10 as it starts showing, 11 at its
  end, then 3, and the box goes; `texts.txt` has the strings with their control codes
  (`/o200:` highlights, `/p<ms>:` pauses, `/D<n>:` reveal speed).
- The story bits match the earlier log exactly.
- `run4` repeats the run with Learn_10 as its own level (L4): Murfy's talks, the Globox kids'
  scene, the Teensies' cage and the end scene. In Learn_10 the recorder's "actor N" is node N+2:
  text boxes come from nodes 38 (the intro), 42 (Murfy), 3 (the kids' director), 46, 47, 68.
  The user also noted the shots home in on cages (function 113, still missing).

## 2026-11-01: the tutorial chain works (user)

- The tutorial cage breaks, its Lum breaks out and flies its little loops as in the game, and
  collecting it opens the trapdoor.
- The field of view matches: the game's is 51.6 degrees vertical, which the game camera uses
  (0.9 rad); the fly camera keeps 60.
- The hand no longer snaps back when shooting while hovering.
- The Lum collect effect exists (it came with the shot's bounce sparkles) and Lums play their
  pickup sound; the user checks whether the game shows any other effect.
- 3 fps at `--camera -69.3,207.6,2.0,297.6,-0.4`: the camera's obstacle search ran with the
  game camera dragged far from Rayman by the fly camera, so every cast and sweep spanned the level.
  It now skips cameras more than 20 units from their target, and segment casts use the collision
  grid (155 ms to 6 ms a frame). `OPENRAYMAN_FRAMES=1` logs frame times.
- With `--story-bits 1095` the Globox kids cheer from the start: their own script picks that
  state for bit 1095 (the silver shot, much later in the game). The user logs a real
  playthrough's story bits with `r2live.py --story-only` to see which bits a first visit has.
- New finds: Rayman jumps up through ceilings (the bridge near the waterfall, the Globox kids'
  cave roof); the Globox kids start in the wrong state; a "Hey!" voice repeats where the debug
  Rayman was; the flier's buzz goes on after it vanishes.

## 2026-10-31: the shot

(solved: hitting actors 9f56191, homing 8a9160d.)

Rayman's shot is a generated actor (`formats/generated.md`): function 66 copies its template,
it flies on the fast mechanics, fades after 1.5 s and frees its slot. In today: the shot
leaves Rayman's hand at the animation's marker (368ce8f), the rank countdown, the bounce
sparkles and the story bits for its look (27fdca6), the pool sweep (6706e5f), the fade
animation playing (097275e; the opacity byte is part of the animation object choice, 6865906)
and the shot's additive sprite taking no fog (3ba745c); the animated part pivot interpolation
itself is corrected in b62c5fc. The charged shot exists in the scripts (holding the key,
var19 up to 2000 ms, particles 69/71) but only once story bit 1143 is set, later in the game.
What is missing: hitting actors (procedure 22's touch query finds nobody yet) and homing
(function 113).

## 2026-10-31: the first visit plays

- Murfy's freeze at the stone is gone: since the first-visit start runs (node 38's intro ended at
  the hand-over, the CD checks answered), Murfy appears, whispers, waits on his (still invisible)
  dialog until Space, then waves and leaves (user).
- The tutorial cage hangs from its chain and says "help!"; breaking it frees its Lum (user). The
  trapdoor under it has no collision yet (standing on actors is missing).
- Without `--camera` the game starts on Rayman through the game camera (user).
- Ly_10's slippery slope: Rayman slides down instead of backwards; the acceleration is still off
  (user).
- The big-nosed flier leaving Rayman to sit by the camera is the original game's behaviour too;
  ours keeps buzzing there and its loop seam is harsh (user).

## 2026-10-30: the game camera, fourth look (user)

The waterfall is passable (virtual sectors have no collision), strafing goes in every
direction with no drift (each actor thinks then moves, 0x412230), and the hover camera works
like the game's, tilting down to show where he lands (function 310 returns the offset point).
Q/W turning fixed: the exe swings the camera round in pi/8 steps (0x485760 -> 0x4855D0)
instead of cutting across to the point 90 degrees round — holding Q or W passes procedure 497
a reference axis 90 degrees from the current one every frame, and the solve's "swing round"
keeps the camera on its circle. Camera collision (0x434660, a sliding 0.35 sphere) added.
The hand snapping back after shooting while strafing also happens in the original game (user
confirmed; live state and part-position capture with `r2live.py --parts`). Optional smoothing
can be considered later.

Earlier looks that shaped this: first look (2026-10-29) — too slow, Rayman outran it, Ctrl
didn't lock it to his back, it crashed into him when he ran towards it, and near the stone
Murfy appeared and both froze (the tutorial cutscene starts but waits on something missing).
Second look — the camera followed properly and the portal spin's direction and animation were
right; still left at the time: holding Rayman at the swirl's centre while it spins,
Ctrl-strafing backward moving in one fixed world direction, the arrival pan, a possible
field-of-view difference (Rayman looked smaller in OpenRayman), missing long-idle animations
(the "basketball" one). Third look (2026-10-29) — portal hold and strafing fixed; left at the
time: clipping through walls, Q/W turning glitching and zooming onto his face, the hover view
looking off in another direction, a little backward drift per strafe, and the waterfall at
`--level Learn_10 --camera 46.7,314.9,-2.4,120.0,-3.8` having collision.

## 2026-10-30: ledge grab and climb

Done and committed (df7669c grab, b1ad3c2 climb, dc434cf contacts): Rayman grabs ledges and
hangs (his front probe sphere touching a grabbable top, seen live with `r2live.py --zones`);
grabbing only while falling works (user confirmed). He climbs up onto the ledge by the climb
animation's own motion (frame vectors, dynamics flag 0x1, base +0x54; procedures 297/298).
Procedure 218 (0x46AB20) is the hang state machine, called every frame while hanging. Also:
between the stone pillars he holds on lined up with them and stops at the joining wall (node
34's trigger, procedures 136/81, 44e7152), to be checked.

## 2026-10-30: the portal hop

The portal actors (nodes 72, 77) give Rayman a launch of (0, -10, 6) in his own axes; in the
game he hops straight up and drops onto the grass under the portal (user), ours hopped off to
the side and the speed lingered ~10 ticks. Fixed with procedures 67/68, wall contacts and
inertia the right way round — the arrival portal now drops him under it as in the game
(landing within 5 cm), to be checked. The portal also draws sparks from Rayman into itself
when he is near (particle kind 175), to be checked.

## 2026-10-30: water

Water is a contact of its own (slot 4, report bit 0x40), and jumping into shallow water no
longer makes him swim (functions 166..168, 175..177, 198, 199: the scripts' depth cast).
Splashes and ripples (particle kinds 7, 39, 60, 62) done. Swimming itself still needs
procedures 232-234, 237, 245, 258, 302.

## 2026-10-30: camera follow and obstacle avoidance

An interim obstacle search: when the target is hidden, pick a reachable candidate with a
clear view, kept across ticks so the camera can go around a corner (`formats/camera.md` has
the full notes and the user's 2026-10-30 corridor and corner recordings). The user is happy
with the camera for now; the original's candidate scoring and transition modes remain to be
validated.

## 2026-10-30: slippery slopes

(solved: 43b8ab5 makes Rayman slide downhill and the user confirmed the feel on 2026-11-02; the
2% acceleration difference is still open, card #1.)

Slippery slopes slide Rayman uphill instead of down — likely a sign in the slope direction
(contact normal, function 190, or the slide procedure; user: `--level Ly_10 --camera
-4776.4,-8543.0,-8238.9,-122.6,-43.9`). The rerun of task_slope_projection.md starts from
Rayman's resolver 0x437E60.

## 2026-10-29: starts and story bits

Story bit 1133 (actor 6's bit array, variable 42) was first read as "Learn_10 is being revisited
from the hub" — a 2026-11-01 recording showed the bit is set when Rayman jumps into the exit
gate, i.e. when the level is **finished** ([formats/scripts.md](formats/scripts.md) has the
story bit table). The practical consequence noted here is unchanged: the scripts then remove
the Teensies, the chain and Murfy's tutorial (node 62 and others), as the real game does (user
confirmed). Our default start is a half-revisit: only
story bit 1133 is set, so the trapdoor opens and the Teensies leave, but the hanging cage
(node 67) is still there, asleep (brain-off bit in the data; its wake-up chain: trigger node
82 -> counter node 83 -> clear bit 17). A real revisit has the cage broken. Next: a
first-visit start (no 1133; skip or stand in for the intro cutscene) so the tutorial chain
(cage, Murfy's Lum tutorial, Lum, trapdoor) can be tested; reading real saves' story bits is
Phase 4.

## 2026-10-29: movement and walls

Walking, turning and walls feel right (user, 2026-10-28). Jumping: procedures 177..180 set
the imposed speed, and a script speed replaces the axes it names instead of adding to them,
so a jump overrides gravity and leaves the ground. Animations play at the state's rate (state
+0x29 into 3D data +0xE0, scaled by procedure 89) instead of the animation's own speed, which
is what made idle, blinking and shooting run too fast — Rayman's idles are 23 fps, not 30.
Walls push only where they cross the body's height, which fixed the invisible wall at the
cave exit (`--level Learn_10 --camera -31.0,291.2,-24.4,-178.0,-20.1`, user confirmed).

## 2026-10-28: the BNM sound research

The format work for 3d is done: `formats/sound.md` has the bank layout (validated on all 405
banks), the event/resource ids and types, the `.snd` slot fix-up, and how the scripts and
animations reach a sound. Two findings shape the implementation:

- an **event** is what the data names (`(bank << 16) | index`); event type 1 plays its
  resource, **event type 2 stops** the voices that a given event started (1472 of the 11880
  level `.snd` pairs are stops — the ambient loops get switched off this way)
- a **type-11 resource is a music theme**: an ordered list of external `.apm` segments, 147
  of them in 85 banks, referenced by 1425 `.snd` pairs across 58 levels. The adaptive
  sequencing is therefore not a separate format — the playlist is the theme record.

What to build, in order: (1) ✅ the `bnm_bank` reader in `libopenrayman` (validated against
all 405 banks; `ortool bank` / `ortool sound`), still missing an `snd_file` reader for the
`(event id, slot address)` pairs; (2) `game`: a sound module holding the loaded banks,
resolving a slot to an event, expanding groups, queueing play/stop requests, wired to the
animation player (event type 0, currently skipped) and script node type 30 plus procedures
115/117/118/119; (3) `src/audio`: an SDL mixer for the 16-bit mono 22050 PCM samples and the
external `.apm` pieces, honouring the static volume (resource `+0x14`) and the event's pitch
variation (`+0x0C`, `0x10000 ± v`); (4) adaptive music: play a theme's segments in order
from `+0x1C`, then the `+0x28` tail, `silence.apm` as a fade-out — which segment to move to,
and when, is the open question (see the `SXD_DIST_*` options in `Snd_Cpa.ini`).
