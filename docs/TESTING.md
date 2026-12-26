# Testing guide

This is for checking a build by hand. Everything with an exact expected number (level counts,
pointer checks, texture and music counts, mesh and triangle counts, one-ear and clipping checks on
every music track) is checked by the automated tests, so this list only has what a person has to
judge: does it look and sound right compared with the real game?

Report a problem by writing down what you did, what you expected and what happened instead (a
screenshot helps).

Use your normal Rayman 2 folder, e.g. `F:\Games\Rayman 2`. OpenRayman only reads from it, it never
writes there.

## Build and automated tests

1. In PowerShell, from the repository folder: `$env:OPENRAYMAN_GAME_DIR = "F:\Games\Rayman 2"`
2. Run `.\build.ps1 -Release` (use `.\build.ps1` for a debug build, which is ~7x slower)
3. Expected: it ends with `100% tests passed` and `Built into build\windows-release\bin`.

Without step 1 the tests still pass, but only check synthetic data. With it, they also read every
level, texture and music file of your installation (about 1 minute in release) and compare a few
decodes against checksums of known-good output (`tests/checksum_tests.cc`). Only checksums and
counts are stored, never game data.

Programs are in `build\windows-release\bin` (or `build\windows-debug\bin` for debug). Open
PowerShell **in the OpenRayman folder** and type the paths as shown below.

## Recording a run of ours

To show the agent exactly what happened in a run (for example Rayman getting out of the map), start the
game with `--trace <file>`:

```powershell
.\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2" --level Jail_20 --trace build\our_run.txt
```

Play as usual, then close the game. The file has Rayman's position, speed, contacts, behaviour, script
variables 21, 27, 35 and 87 (`--trace-vars 21,27,35` before `--trace` picks others) and the keys you held,
every tick, in the same format as `tools/r2live.py` writes for the real game. The two can be compared with
`python tools/trace_compare.py <real log> <our log>`. A later level in the same run starts a new section.

### F12: fast-forward

Hold **F12** while the game runs to play everything 8× faster: scripts, animations, cutscenes,
dialog timers. It's a testing aid for scenes you have to sit through again and again, like the
Jail_20 opening. Sounds still play, just more of them at once. Text boxes that wait for Space still
wait. It does nothing while a menu is open.

### Hold Enter or Y: cutscene skip

Start `.\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2" --level Jail_20`.
During the cell scene, hold **Enter** (or **Y** on a pad). **Hold to skip** appears and its dots
fill; after 1.5 s the picture and sound fade to black, the scene skips, and Rayman should regain
control in the cell with Globox, with the level's own music, not the scene's. Repeat with
`--level Learn_10 --start intro` and check that control returns in the woods. Switch
**Options -> Game -> Cutscene skip** off to disable the prompt.

### When the game freezes

If the game stops responding for more than 3 seconds, it writes a line to `hangs.txt` next to
`openrayman.exe`: which part of the frame it was in, which actor, the level and the tick. It adds
another line if the game recovers. Mention or paste that file when you report a freeze.

### F10: record just the moment something goes wrong

In a download (the zip or the AppImage) the testing keys, Tab among them, are off: start it with
`--dev-tools on`, or with `OPENRAYMAN_DEV_TOOLS=1` in the environment. F10 works there without that
(from the version after 0.1.0), but takes no pictures and stops by itself after a minute.

While the game runs (playing or flying), press **F10** to start a debug recording and **F10** again to
stop it; **Shift+F10** starts one that also saves a small picture every 4 ticks. A red square in the top
right corner (and "RECORDING" in the title) shows it is on. Each recording is a folder
`build\windows-release\bin\recordings\rec_<date>_<time>` with:

- `frames.txt`: every drawn frame: the tick, the game camera's position and direction, then every actor
  (node, hidden/active, flags, state, animation, frame, position);
- `rayman.txt`: Rayman and the keys held, every tick (the `--trace` format);
- `sounds.txt`: each actor sound as it starts (node, gain, pan, distance), and every half second each actor still sounding ("sounding" lines: loops started before the recording);
- `floor.txt`: each tick Rayman was on the ground and the floor search let go of it, with his position, the range searched and what an unfiltered search finds there (`OPENRAYMAN_FLOOR_LOG=<file>` writes the same file without a recording);
- `info.txt`: level, the tick it started at, whether pictures are on;
- `tick<n>.bmp` with Shift+F10 (`level2_tick<n>.bmp` after the level changes; the text files get a
  `level <name>` line there, as the ticks start over).

So: play to just before the problem, press F10, let it happen, press F10, and tell the agent the folder
name and what to look for. Keep recordings short (up to 10 MB of text per second at
high frame rates, plus about 3.5 MB of pictures per second with Shift).

## Textures

Start `.\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2"`, then press T for the
texture browser (Left/Right to step, Up/Down to jump, Home/End).

- [ ] The loading screens (the first 35 textures) look like the real game's: correct colours, not
      upside down, not mirrored
- [ ] Transparent textures (e.g. in `effets_speciaux`) show a grey checkerboard where they're see-through
- [ ] Spot check a few hundred others: no garbage, no "ERROR" in the title
- [ ] Resizing the window and F11 fullscreen keep the texture centred and undistorted

## Music

Press M / N for the next / previous track, Space to pause (in the texture browser). Most files are
2–3 second pieces of Rayman 2's adaptive music; longer complete tracks to try: `main title`, `Jail10`.

- [ ] It sounds clean: no hiss, crackle, clicks or chipmunk/slow-motion speed
- [ ] **Left/right check:** with headphones, compare a track against the original game. If
      instruments sit on the wrong side, the channels are swapped
- [ ] `outro1` (the only mono track) plays on both ears

Tip: `ortool music "F:\Games\Rayman 2" H:\r2export\music` exports everything as WAV so you can listen in
any player (about 500 MB). Keep exports like this off the C: drive, and never commit them.

## Folder picker

- [ ] Start without `--game`: it reopens the same folder without asking
- [ ] Press O, pick a folder that is **not** Rayman 2: a clear error, and the old data stays loaded
- [ ] Press O, pick the Rayman 2 folder or its `Data` subfolder: both work

## Levels

Start the engine with `--level Learn_10` (without `--level` it opens the main menu) to see The
Woods of Light from where the game's camera starts.

- [ ] You see the level's scenery with its textures: grass and jungle walls, tree trunks, ferns and
      leaves with see-through edges, the waterfall, soft clouds and mist
- [ ] Textures are not upside down or mirrored compared to the real game (signs, and which side of
      the waterfall things are on, are good checks)
- [ ] PgDn / PgUp step through all 70 levels, Home goes to the first one (Menu). Try a few you
      remember: do they look like the real game's scenery?

Fly-camera controls (press **Tab** to switch between playing and flying; `--camera` starts in fly
mode):

- [ ] W/A/S/D move, holding the right mouse button and moving the mouse looks around
- [ ] Space or E goes up, Ctrl or Q goes down, Shift moves 4x faster, the mouse wheel changes speed
- [ ] B teleports Rayman to the fly camera; R reloads the level; T switches to the texture browser
- [ ] F11 fullscreen and resizing keep the picture undistorted; moving and looking are smooth

## Characters and objects

Near the start of The Woods of Light (`--level Learn_10`; press **F3** to pause animations if
comparing poses):

- [ ] Rayman stands on a ledge near where the view starts, with his red collar at his neck
- [ ] Characters stand upright, with arms, legs and heads attached; sizes and textures look right
- [ ] The shafts of sunlight between the trees look like soft light, not black panels
- [ ] Lums glow yellow and keep facing you as you fly around them

## Seams and texture edges

- [ ] Places where two textures meet show the change of texture, like the real game, but no thin
      bright or dark line along the edge. Compare a few spots with the game
- [ ] The painted jungle walls with sky above them: no thin line running through the sky from the
      top of a wall, and no light crack between the wall's strips. A good spot:
      `--level Learn_10 --camera 17.0,344.4,13.5,137.8,5.2`

If you find a spot that looks wrong, press **P**: it copies the position as `--level ... --camera ...`
to the clipboard, ready to paste into a report (it also saves a picture and lists both in
`screenshots/captures.txt` beside the program). **F2** switches the edge fix off and on, to see
whether a line comes from it.

## Animations and moving textures

Start at the Globox kids: `--level Learn_10 --camera -67.1,205.8,1.9,321.0,-11.7`

- [ ] Characters and props make small idle movements that loop smoothly: no jerks, no snapping
      back at the end of a loop, no parts flying off
- [ ] F3 pauses and resumes them
- [ ] The mushrooms (e.g. `--level Learn_10 --camera -54.2,178.3,1.5,758.6,-12.4`) stay visible and
      upright from every side as you fly around them, with no flickering where two overlap
- [ ] Flames, sparks and chain links in other levels face you from every side

**Actor states.** Most actors are saved in a placeholder state that the game's scripts replace. Look
at an actor and press **F5** / **F4** to step it through its family's states (hold **Shift** to
change every actor of that family); the title bar shows the node and state. Compare with the game:

- [ ] Lums: `--level Learn_10 --camera -100.0,280.4,-12.6,169.0,-2.1`, state 4 is the yellow Lum
      with wings. Do its wings flap as fast as in the game?
- [ ] The cages' lights blink, and Murfy's wings: do they flap in some state?
- [ ] Mushroom clusters: the other states show 5 mushrooms. Which one matches the game, and do
      they move like the game's (e.g. when Rayman walks by)?
- [ ] Cages: find a state where the cage hangs from its chains
- [ ] Anything that animates wrongly in some state: press P and note the node and state from the title

**Moving textures.**

- [ ] The stream, the waterfall, the foam and the mist in The Woods of Light flow in the same
      direction and at the same speed as in the game (side by side helps: the speed is a guess of
      ours, so say if it's too fast or too slow)
- [ ] Skies with clouds in other levels drift like in the game

## Lighting and fog

Press **L** to switch between the game's lighting and the old plain light, and **F6** / **F7** to make
it darker or brighter (the title bar shows the luminosity; it starts at 0.50).

- [ ] Mushroom cave, `--level Learn_10 --camera -54.2,178.3,1.5,758.6,-12.4`: about as bright as in
      the game, with the blue tint on the left wall
- [ ] Stone doors, `--level Learn_10 --camera 12.4,194.5,-2.7,641.3,4.8`: red glow at their foot,
      darker towards the top
- [ ] Waterfall, `--level Learn_10 --camera -93.7,223.0,2.3,700.0,0.1`: the colours match the game's,
      and the hanging leaves in front of the waterfall cover it and the light ray cleanly (no box
      around them)
- [ ] Which luminosity matches the game best? Note the value from the title bar
- [ ] The stream is about as dark as in the game, and the waterfall see-through with soft edges
      (`--level Learn_10 --camera -92.7,223.0,3.5,345.5,-23.5`)
- [ ] Known difference: the Murfy tablet there lacks the game's red hint (its light is tiny and its
      corners face partly down; open question)
- [ ] Near the waterfall, distant things fade into a teal haze like in the game
- [ ] A soft dark blob lies on the ground under the three Globox kids
      (`--level Learn_10 --camera -67.1,205.8,1.9,321.0,-11.7`). The game leaves theirs off; we
      draw every character's shadow on purpose
- [ ] The open sky shows cyan with slowly drifting clouds, like the game's
      (`--level Learn_10 --camera 26.8,329.3,-6.2,588.7,15.1`)
- [ ] Characters (Lums, mushrooms, the Globox kids) are lit like the scenery around them, not
      black and not glowing

## Phase 3 gameplay checks

Fixes that landed since the last look, each at its own spot:

- [ ] Jumping no longer goes up through ceilings: the bridge under the waterfall,
      `--level Learn_10 --camera 40.8,305.1,-8.3,5.2,14.2`, and the Globox kids' cave roof,
      `--level Learn_10 --camera -66.7,198.4,1.2,279.7,24.1` — jump straight up at each and he
      should land on top of it, not pass through
- [ ] The hidden end-of-level Rayman no longer calls "Hey!": play to the end scene, then look at
      `--level Learn_10 --camera 21.6,115.8,29.6,266.5,-25.8` — he is gone and there is no
      repeating voice
- [ ] Running is smooth near the Globox kids:
      `--level Learn_10 --camera -69.3,207.6,2.0,297.6,-0.4` — in the game camera it should
      not drop to 3 frames per second
- [ ] The big-nosed flier: when it flies up and away, its buzz should stop, like in the game

## Finished-level revisit and dialog colours

- [ ] Start `--game "F:\Games\Rayman 2" --level Learn_10` with no start or save option. After
      the opening, check for 0/5 Lums and 0/2 cages. Collect all five Lums, free both cages, and
      finish the Teensie's exit sequence. In the Hall, the Woods door should show 5/5 and 2/2.
      Press Down to select the Fairy Glade, advance Murfy's pages with Space, then press A to
      enter. On a separate run, re-enter the Woods from the Hall and check that Rayman appears
      through the portal without a flash of his first-visit position.
- [ ] Start again with `--start new` and reach the kids' scene. Compare it with the real game:
      Rayman's letters should look white-ish, the kids' letters yellow with red highlights, and
      Murfy's yellow and red should match. Check the colour across both top and bottom of letters.
- [ ] On a new visit to Learn_10, watch Rayman fall, search for Globox and arrive in the woods.
      Compare the dialogue, music, camera cuts and the hand-over to the original; control should
      return after the scene. Also check the Jail_20 chute and its transition into this scene.

## A gamepad (card #101)

Start `openrayman --game "F:\Games\Rayman 2" --level Learn_10` with a controller plugged in (the
Steam Controller included, through SDL's own driver). Press Tab so the pad goes to the game, then:

- [ ] Walk with the left stick: Rayman should move in the stick's direction and the run speed
      should follow how far it is pushed, with no drift when the stick is left alone
- [ ] Press the bottom face button (A on an Xbox pad, cross on a PlayStation one): jump; the same
      button pressed again in the air should also work if the game allows it
- [ ] Press the right face button (B / circle): shoot. The left one (X / square) recentres the camera
- [ ] The right stick (left / right) and the shoulder buttons turn the camera (like Q and W),
      where the level lets it turn; both shoulders together like Num0; pressing the right stick in
      (RS / R3) snaps the camera straight behind Rayman (like End, or E on keyboard; see [IMPROVEMENTS.md](IMPROVEMENTS.md))
- [ ] Start pauses (like Esc)
- [ ] Select / Back (`View` on Xbox and Steam Deck, `Share`/`Create` on PlayStation, `Minus` on Switch) acts as F1: hold it next to a Murfy stone to call Murfy back, and press/hold it to open the Knowledge of the World screen (our improvement; see [IMPROVEMENTS.md](IMPROVEMENTS.md))
- [ ] Unplug the pad while playing: Rayman stops instead of running on; plug it back in and it
      works again
- [ ] In the menu (plain start or `--level Menu`): the d-pad and stick move the yellow entry, **A**
      confirms (like Enter), and **B** goes back (our improvement over the original pad layout;
      see [IMPROVEMENTS.md](IMPROVEMENTS.md)). During cutscenes and blocking dialogue pages, **A**
      turns the page; **Y** held for 1.5 s skips a cutscene

If nothing happens when Steam is running, Steam Input has taken the controller: close Steam, or
disable Steam Input for this game, and start again. Our log (`SDL_Log`) prints "Gamepad 0: <name>"
when a pad opens.

### Device glyphs (card #224)

Open a Murfy tutorial box (e.g. `--level Learn_10`, first stone, or `--level Learn_10` camera stone),
the Raycap score screen, or the New Game save-name screen:

- [ ] On keyboard, highlighted keys (`A`, `Space`, `Ctrl`/`STRG`, `Z`/`Y`, `Q`, `W`, `NUM 0`,
      `End` + `E`, `J`, `F1`, `Enter`, `Esc`, and the arrows) render as red-gradient keycaps
      matching the neighbouring text height. The `0` key in the camera hint clearly reads as numpad
      `NUM 0`, and `End` shows both `[END]` and `[E]` (both snap the camera behind Rayman).
- [ ] Press any gamepad button or move a stick past the dead zone while a hint is on screen: key
      words and the arrows icon switch immediately to the connected pad's glyphs (Xbox, PlayStation,
      Nintendo Switch by physical position, or Steam Deck; unknown pads use Xbox).
- [ ] Press a keyboard key while the same hint is still visible: it switches straight back to
      keyboard keycaps.
- [ ] On a pad, `Enter` (menus, Raycap score screen, save hints) and non-shooting `Space` show
      South (`A`/`Cross`/`B`), while shooting `Space` (e.g. Learn_10 first stone, charge shot,
      keg/plum/sphere throw, shell boost) stays East (`B`/`Circle`/`A`).
- [ ] Multi-input controls show every bound pad input: Move shows left stick + d-pad; `Ctrl`/`Z`
      shows West + LT + RT; `0` (Num0) shows LB + RB. `F1` shows the keycap on keyboard and Select
      (`View`/`Create`/`Minus`) on gamepads; `End` shows `[END][E]` on keyboard and Right Stick
      click (`RS`/`R3`) on gamepads.
- [ ] Check the Learn_10 camera stone (ID 528) on keyboard, Xbox and PlayStation at both 16:9 and
      4:3: wide pad glyph lists wrap or shrink cleanly inside the dialog box with no right-edge
      overflow.
- [ ] Check across languages (Options -> Game -> Language): French AZERTY (`Q`/`W`/`A`/`Z`), German
      QWERTZ (`STRG`/`Y`/`Hoch`/`Runter`/`Eingabe`), Spanish (`Intro`) and Italian (`Spazio`/`Invio`)
      all map cleanly, and redundant button words (`"the [Enter] button"`, `"le bouton [Enter]"`,
      `"Knopf"`) are trimmed.
- [ ] Toggle **Options -> Game -> Button prompts** to **Off** (check all five language labels:
      `Button prompts`, `Icones de boutons`, `Tastensymbole`, `Iconos de botones`,
      `Icone dei tasti`): every hint shows the game's exact shipped text (no glyphs, no word
      trimming, no #224 fixes) on both keyboard and gamepad, and the setting persists in
      `openrayman.cfg`.
- [ ] For headless captures or testing without a physical controller, set
      `OPENRAYMAN_GLYPHS=xbox|playstation|switch|steamdeck|keyboard` (for example
      `$env:OPENRAYMAN_GLYPHS = "playstation"` before running `openrayman.exe --screenshot ...`).
      This overrides the Options toggle so automated/headless captures remain deterministic.

## Controller rumble (#102)

Use a pad with vibration motors and the release build in `build\windows-release\bin`. Start
`openrayman.exe --game "F:\Games\Rayman 2" --level Learn_10 --start new` and switch to playing
with Tab if needed. In **Options -> Game**, leave Rumble On at 50% for the first pass.

- [ ] In the Woods of Light, jump in place with a tap and with the button held. Both landings
      should be quiet. Drop from a tall ledge onto solid ground for a light tap that gets stronger
      with a faster fall.
- [ ] Shoot a cage that is still intact. Feel one medium pulse as it breaks. Collecting yellow or
      red Lums should stay quiet.
- [ ] Load into or start Bast_20 for the pirate fight. A nonfatal hit should feel like a sharp
      jolt (150 ms). Dying, including in the Fairy Glade's deadly water, should give one
      longer, stronger buzz (600 ms). Nearby barrel explosions punch (stronger up close, silent at
      distance); mushroom bounces (Learn_30/31) give a small kick.
- [ ] Press Start or Esc as a long buzz begins. It should stop immediately and stay quiet in
      the menu. Check that loading screens and skipping a cutscene with held Enter or Y are quiet.
- [ ] Cutscenes: Jail_20's silver Lum from Globox gives a low hum while the Lums swirl around
      Rayman, then one long strong buzz (1.5 s) as the Lum enters him (same pair for Ly's gift in
      Bast_22); Globox knocking into him on the ship's ledge and Learn_10's opening crash into the
      ground each give one short strong jolt.
- [ ] Slides (Jail_20's chute, Ly_10): a light tap about twice a second while Rayman slides on
      the ground, nothing while he is in the air.
- [ ] Purple Lums and barrels: a firm tug when catching a purple Lum, a soft pulse at the bottom
      of each swing, and a tiny tap when catching a barrel thrown straight up.
- [ ] Portals: a soft low swell as a portal starts taking Rayman in (the end of Learn_10, the
      ends of levels), as one lets him out at a level start, and in the Hall of Doors as he jumps
      into a door's swirl and as he comes out of one.
- [ ] Repeat a hit or high drop at 10% and 100%, then turn Rumble Off. Check that Off is quiet
      and that both settings persist after relaunch.

## The main menu (Phase 4)

Start `.\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2"` (a plain start opens
the main menu; `--level Menu` does the same) and compare with the GOG game side by side:

- [ ] Startup splash (card #243): on a plain start (no `--level`, `--save`, `--start`, `--time` or
      viewer flags), `UbiSoft.gf` from `Vignette.cnt` fades in from black (~0.25 s), holds, and fades
      out to black (~2.25 s total) before the menu appears and its music starts. Compare timing and
      framing with the original: 4:3 fills the window edge to edge, widescreen keeps its 4:3 shape
      with black at the sides. Any key, gamepad button or mouse click skips straight to the menu
      without triggering a menu action; `--no-splash` and `OPENRAYMAN_SPLASH=0` turn it off.
- [ ] The language prompt types in letter by letter; English is highlighted. Colours (blue
      entries, yellow cursor entry swaying up and down) and positions look like the game's.
- [ ] Enter on English: the main menu (New Game, Load, Delete, Options, Exit — `Site Rayman2` is
      removed and `"OpenRayman 0.1.0"` sits in the lower right corner). Up/Down move the yellow
      entry; Load and Delete reflect the saves in OpenRayman's own folder (use synthetic slots for
      testing).
- [ ] With at least one save in OpenRayman's save folder, **Continue** appears at the top of the
      main menu (selected by default, butterfly perched on it, six rows evenly spaced at both 4:3
      and widescreen). Confirming it (Enter, pad A, or mouse click) loads the newest save directly,
      just like picking the first entry in Load. Moving past Continue with arrows, pad d-pad/stick,
      or mouse hover still reaches New Game, Load, Delete, Options and Exit; switching language in
      Options updates the label across all five languages (`Continue` / `Continuer` / `Fortsetzen` /
      `Continuar` / `Continua`). With no saves, Continue is absent and the menu is unchanged.
- [ ] Enter on New Game, type a name and confirm: Jail_10 loads and the intro starts ("A planet of
      anguish and pain..."). The save it writes goes to OpenRayman's own folder, so the GOG save
      folder stays untouched.
- [ ] Esc / Backspace go back a screen.
- [ ] Loading screens (ours, [IMPROVEMENTS.md](IMPROVEMENTS.md)): every level change fades the
      level's picture in over half a second, holds it two seconds with three yellow Lums hopping in
      the bottom right, then fades into the new level. Entering the Hall of Doors shows the wide
      picture with Rayman, Ly and Clark; the pictures keep their shape, wide ones fill the width
      without black bands above and below. Rayman is already in place when the picture fades out
      (no new-game spot first), and nothing moves until it does. Each level shows its own picture
      (the Woods of Light: the forest). The music fades out with the old level, is silent under
      the picture and fades in with the new one. Loading a saved game from the main menu goes
      straight to the Hall, without a picture.

### Engine menu additions (Menu2)

Use an isolated OpenRayman save root for these checks (PowerShell):

```powershell
$env:APPDATA = "$PWD\build\menu2-appdata"
$env:OPENRAYMAN_SAVE_DIR = "$PWD\build\menu2-saves"
& .\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2"
```

- [ ] Options > Display: switch Windowed / Borderless / Exclusive, choose a resolution
      and refresh in Exclusive, restart and check persistence. Borderless fills the desktop.
      Check all Options pages at 1280x720 and 960x720: no cursor overlaps Language or values.
      Check this: Windows refused Exclusive switching on one machine so far (DISP_CHANGE_FAILED);
      make sure the toggle works on yours. A failed edit restores the prior mode.
- [ ] In New Game type `olé-01 d'ray`. Expect `OLé-01 D'RAY`, with no thirteenth
      character. Backspace deletes and Enter confirms. With a pad, move using the
      d-pad and stick, use A to pick a glyph or switch to Accents, use B to delete
      or leave an empty draft, and press Start to confirm. On devices with an SDL
      system keyboard, check that it opens for the name and that committed accents
      reach the draft. Check the full name, completion and timestamp in main-menu
      Load and Delete and in pause-menu Load, at 4:3 and 16:9.
- [ ] Use an existing synthetic name: the overwrite question occupies its own centred
      screen, initially No. Esc preserves the slot; Yes overwrites it. Check Delete/Exit
      questions and Learn_10 > Esc > Abandon > Esc. Hold an arrow through confirmation:
      the submitted answer must stay fixed. Cursor stays clear of Yes/No.
- [ ] Hover and click entries on main, Options and pause pages and prompts. Hover sound
      plays only when selection changes. Disabled rows, headings and gaps do nothing.
      Click the two halves of a value, right click to go back, scroll both ways. Touch taps
      select/confirm; dragging/cancelling and additional fingers do not activate entries.


### Menu round 3 review (cards #143, #148)

- [ ] In Load and Delete, select Back with Up/Down, then Enter. Hover/click and
      tap it too: the butterfly should land on it and it should return just like
      Esc. In the New Game editor, type a name and activate the grid's Back key.
      The main menu should return without creating a save. Repeat with an empty draft.
- [ ] Compare stock navigation with Options, the autosave question and the new
      Back rows: the move and confirm/back clacks should sound the same, once
      per action. Listen in the desktop session (capture mode suppresses audio).
- [ ] Options > Game > Language: press Enter or Left/Right. Labels should change
      immediately; back out twice and the main menu should use the same language.
      Restart and verify it persists. Repeat for all five languages. Français
      should have a visible cedilla and Español a tilde; no accented letters
      should disappear in the translated prompts.
- [ ] At 1280x720 and 960x720, check the larger Options rows, cursor clearance,
      the camera flight into/out of Options, and the two-line typed-name hint
      with a red Enter. All should fit. Android touch/keyboard still needs a
      device check.

The agent's screenshots for this review were made with a small capture script that isn't in the
repository. To check by hand, create valid synthetic slots in a separate folder:

```powershell
$env:APPDATA = Join-Path $PWD 'build\menu3-review-appdata'
$env:OPENRAYMAN_SAVE_DIR = Join-Path $PWD 'build\menu3-review-saves'
$env:OPENRAYMAN_GAME_DIR = 'F:\Games\Rayman 2'
& .\build\windows-release\bin\ortool.exe mksave Learn_10 1
& .\build\windows-release\bin\ortool.exe mksave Learn_10 2
& .\build\windows-release\bin\openrayman.exe --game "F:\Games\Rayman 2"
```

Two slots let you check multi-slot Load and Delete lists.

## Known limitations

Don't report these as bugs, they're the next steps:

- Some actors are invisible on purpose (triggers, waypoints)
- The original's "Yahoo!" text for all Lums can still run off the screen (board #6).

Tip: compare with the real game at the same spot.

## Mock save slots

- [ ] Set `OPENRAYMAN_GAME_DIR` to the game folder and run `ortool mksave Learn_10 1`.
- [ ] Run `openrayman --game "<folder>" --level Learn_10 --save 1`. Check for the finished Woods of Light: 5/5 Lums, 2/2 cages, and no tutorial double.
- [ ] Run `ortool save 1` to inspect the generated slot. Saves use the OpenRayman per-user folder, or `OPENRAYMAN_SAVE_DIR` when set.
