# Where OpenRayman differs from the game on purpose

OpenRayman aims to play like Rayman 2, but where the original shows a limit of 1999 hardware or a
glitch, we may do better. Every such change is listed here, so it's always clear what is the game
and what is ours. When reporting a difference from the game, check this list first.

Options -> Graphics -> **Visual improvements** turns off every graphical change in the table under
"Visual improvements" below in one go. A few other changes have their own switch in Options (cutscene
skip, rumble, button prompts). The rest are fixes and conveniences that stay on: menu and save additions such as
Continue, and pad controls such as A on the score screen.

## Graphics

### Display and rendering

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Antialiasing and cut-out edges (#51, #52) | Geometry and hard cut-outs (such as Globox's eyes) show stair-step edges. | Options -> Graphics -> Antialiasing offers Off, 2x (default), 4x and 8x MSAA, saved in `openrayman.cfg`. With MSAA active, filtered alpha controls sample coverage for cut-outs; blended materials keep their draw order, and HUD/text draw after resolve. Override at startup with `--antialiasing 0\|2\|4\|8`. | 4 |
| Renderer choice (#180) | Direct3D or Glide of its time. | Builds with `OPENRAYMAN_VULKAN=ON` offer Options -> Graphics -> Renderer: OpenGL (default) or Vulkan, saved in `openrayman.cfg` and applied on restart. `--renderer gl\|vulkan` and `OPENRAYMAN_RENDERER` override it. Falls back to OpenGL if Vulkan cannot start. | 4 |
| Colour depth | 16-bit textures (`GLI_Mode ... x 16` in `ubi.ini`): banding and blocky gradients. | Full 24/32-bit colour from the files (user, 2026-11-02). | 2a |
| Texture filtering | Plain bilinear. | Anisotropic filtering where the GPU supports it. | 2c |
| Texture edges | Non-tiling textures sample past their edge, leaving a thin line (e.g. the warp swirl; user, 2026-11-07). | Non-tiling textures clamp to their edge texels. F2 toggles it. | 2a |
| Soft-edged effects | The Voodoo renderer (`GliVd1vf.dll`) alpha-tests cut-outs at 192/255, making soft edges hard and pixelated. | Effect textures marked `_aaa` blend with their own alpha. | 3c |
| See-through leaves | Hard, jagged cut-out edges. | Soft edges: colour bled into transparent texels, solid core drawn first, back-to-front per triangle. | 2c |
| Character shadows | At most 10, and only for actors whose scripts enable them (the Globox kids have none). | Every actor with a shadow gets one. | 2c |
| Sky | Jumps when the camera moves up and down (visible when Rayman jumps). | Stays put. | 2c |
| Screen-object edges | The intro's Ubisoft logo (256x64 cut-out stretched across the screen) has staircase edges. | Blended, with sharp alpha jumps redrawn about one pixel wide (shader `u_sharpen`); soft gradients stay unchanged (user, 2026-11-06). | 3 |
| Tiled title picture | Kinds 170/171 (the intro's Rayman 2 logo) are placed in percent of the viewport and drawn as 18 separate 32x32 quads, showing joins and stretching on wide screens. | Centred in a 4:3 area, joined into one 192x96 image, enlarged 8x (Catmull-Rom) with a ~1 px sharpened cut-out edge, and drawn at 0.6 of the game's size about the same centre (user, 2026-11-06). | 3 |
| Screen text and HUD at wide window sizes | Text (0x419A30), screen slots (0x4660B0), text boxes (0x460A10) and HUD pictures/gauges (0x460600, 0x460670) stretch across the whole viewport. | Edge HUD (gauges, Rayman's face/health, Lum and cage icons/counters) stays near its screen edges at 4:3 proportions (user, 2026-11-08). Everything else (story text, boxes, portraits, menus, titles, intro counters) sits as one centred 4:3 block (`x' = 320 + (x - 320) * area/640`), like Ray2Fix (user, 2026-11-13). Full-width covers and cutscene bars stay full width; 4:3 is unchanged ([formats/text.md](formats/text.md)). | 3 |
| Wide screens in the Jail_10 intro | 4:3 only; the community widescreen patch clips through rock as the camera pans out of the cave (user, 2026-11-07). | Native wide aspect ratios with no gap during the cave pan (exact cause not traced; likely near plane or sector draw list). | 3 |
| Loading screens | Shows the level's DSB vignette (or a random `VigLoadMisc` picture; Hall of Doors uses `Rayman.gf`) with a loading bar, cut in and out. | Fades the level's own picture in over 0.5 s (general ones only if a level has none; Water/Whale pick between their two), holds 2 s while the next level loads and settles under it, then fades out in 0.2 s. Sound fades out, pauses under the picture, and fades back in; Saving Lum ends with its level. Black bands are cropped and the art scales to fit without cropping art; three yellow Lums hop in the bottom right once loaded. Skipped on startup and when loading a save from the main menu. `--loading-screens off` or Options -> Graphics -> Loading screens disables them; `OPENRAYMAN_LOADING_PREVIEW=<picture>` previews one (user, 2026-11-16, 2026-11-21). | 4 |
| Short fade on Load, Continue and picture-less level changes (#239) | Cuts straight to the next level when no loading picture is shown. | Level changes that skip the loading picture (Load, Continue, `--loading-screens off`, or levels without a vignette) fade out to black over 0.2 s (with audio), load the next level while covered, and fade in over 0.3 s, matching the cutscene-skip fade (user, 2026-12-12). | 4 |
| Bars of a level's opening cutscene | Slide in over ~0.5 s at level start (Learn_10 new game, Bast_20; world actor var60 grows to 195). | Already in place on frame 1 when requested in a level's first two seconds (`bars_in_place` in `src/main.cc`; user, 2026-11-14). | 4 |
| The Menu's Teensy rock | The big green rock under the left Teensy has its texture smeared into long streaks. | Renders with the level's normal texture coordinates (user, 2026-11-04; original bug not traced). | 4 |

### Visual improvements

Options -> Graphics -> **Visual improvements** toggles the items in this table, plus on Vulkan the
float scene with tone-mapped glows (bright additive glows get a soft shoulder instead of clipping;
`OPENRAYMAN_HDR=0`/`1` overrides it). Defaults to On and is saved in `openrayman.cfg`.
`OPENRAYMAN_VISUAL_IMPROVEMENTS=0`/`1` overrides the saved setting at startup; individual
environment overrides below still apply.

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Actors with their own distance limit (Lums, the Globox kids, cages) (#245) | Fade out and vanish a few dozen units away (standard +0x2A/+0x2B, 0x41EE90), so far-off Lums such as those in Learn_30's vortexes can't be seen. | Stay drawn as long as their sector is drawn, and keep playing their animation there (silently, without its own motion), so the Learn_30 kids dance from afar instead of standing frozen; their scripts and movement still pause past the limit as in the game. One that was moving when it paused (Ski_10's piranha, mid-jump) is hidden instead, so it doesn't hang frozen in the air, and so is one its own limit has held since the level loaded, which never ran and still shows its saved pose (Ski_10's far piranhas in the air); such far Lums and kids show once they have run. | 2026-12-18, animation and mid-move 2026-12-20, never ran 2026-12-21 |
| Smooth motion at high refresh rates (#214) | Logic and rendering both step at 60 Hz, so 120/144/240 Hz monitors show 60 Hz stepping. | Simulation stays at 60 Hz while drawn actor placements (including generated actors and shadows), animation frames (including continuous loops across their final frame wrap `(N - 1, N) -> 0` and per-channel local seam closure after a wrap) and the game camera interpolate between ticks (linear position/scale, quaternion slerp). Live memory, scripts, physics, collision and F10/`--trace` stay exact 60 Hz. Teleports (>4 units/tick), new/reused actors, loads, camera cuts, skips, fly mode and `--screenshot` snap cleanly; F3 holds the last drawn state. `OPENRAYMAN_SMOOTH_MOTION=0`/`1` overrides. | 4 |
| Menu cloud sky (#170, #174) | The menu's sky is a tiled cloud mesh. | View ray azimuth/elevation places the menu's tiled clouds, rising up the screen as in the game (user, 2026-11-24). Levels keep their authored skies (the 29-level remap turned panning clouds into a swirl and was reverted; user, 2026-12-05). See [sky survey](formats/geometry.md#pc-sky-and-backdrop-survey-card-174). | 4 |
| Learn_10 portal well and Hall of Doors star lake (#39, #111, #206) | One flat star field (`foret_fondetoiles_txy`) scrolls across the surface. | Drawn as three parallax layers (2, 8 and 25 units deep) with scrambled tiles so repeats don't show, plus twinkling stars. In the Hall of Doors, the bowl acts as a window onto flat star planes below it (geometry/collision unchanged) with slow ripples and a twinkling overlay. `OPENRAYMAN_WELL=0` restores original, `OPENRAYMAN_WELL_DEPTH=<factor>` scales depth, `OPENRAYMAN_STAR_FLOOR=0` follows the mesh, `OPENRAYMAN_TWINKLE=0` disables twinkle, `OPENRAYMAN_LAKE=0` stills the lake (`=2` ripples Learn_10's well). | 4 |
| Hall of Doors waterfall | The river below the fall (`eau_morf`) is UV-mapped in a V that appears to flow towards the fall (original bug). | In the Hall only, UVs radiate outward in rings from the fall's foot (`eau_bouillon`), so water spreads away from the fall. `OPENRAYMAN_FALLS=0` restores original (user, 2026-11-15). | 4 |
| Pause swirl centre | The pause funnel's UVs pinch at the narrow tip. | Near the axis, the funnel's 8-repeat spiral is computed per pixel and cross-faded in with extra twist, fading to a soft dark point. `OPENRAYMAN_SWIRL_CENTRE=0` restores original. | 4 |
| Jail_10 and Jail_20 far backdrop | The mountains/valley behind the ship (Jail_10 sector 7) and chute fall (Jail_20 sector 0) are nearby geometry. | 3D skybox pass with 0.1x camera translation (Jail_10 anchored at 90 s camera; Jail_20 at chute exit 393.2, 321.3, 275.9) and 0.02x sky parallax. Jail_10 also slows cloud drift (0.07x) and adds horizon haze (0.3 over lowest 12 deg); lightning cards stay at the real camera. Drawn only when the sector is in the draw list. `OPENRAYMAN_BACKDROP=0` disables; `OPENRAYMAN_BACKDROP_PARALLAX`, `OPENRAYMAN_SKY_PARALLAX`, `OPENRAYMAN_SKY_STRETCH`, `OPENRAYMAN_SKY_DRIFT`, `OPENRAYMAN_SKY_HAZE` tune it. | 4 |
| Jail_10 cloud flashes | White cloud-pattern cards can look inverted with rectangular edges. | Brightens the existing sky with a soft 20% UV-edge falloff; animation timing unchanged. `OPENRAYMAN_LIGHTNING_CLASSIC=1` restores original blend. | 3 |
| Running and wading in shallow water (#53) | Only flat circular ripples (kind 7, every 0.2 s); drops (kind 60) and foam (kind 62) only on landing. | Landing still makes the round ring (first 0.4 s; user, 2026-11-25). While swimming faster than 1.5 u/s, ripples become V-shaped wake lines (every 0.65 units, +/-20 deg, fading over ~1.6 s) plus 3 drops and 4 foam specks (Fix materials `+0x6231BC` and `+0x623318`). Wading spawns spreading foot rings every 0.9 units without extra drops (user, 2026-11-28). | 4 |
| Splash rings without a landing marker | Kind 7 holds its first ring back after a pause over 1 s unless kind 39 marked a landing. Actors that splash with kind 7 + kind 60 but never kind 39 (Bast_20's jumping piranhas and others) lose their landing ring, since their flight takes ~1.6 s. | A kind-7 ring held back on the water track is emitted when kind 60 confirms a splash on the same tick; two splashes under a second apart are no longer mistaken for a swimming wake (Bast_20 node 32 and 55 other splash sites; user, 2026-12-07). | 4 |
| One-time oxygen Lum pickup | Refills oxygen with two sounds (only reusable Lums sparkle). | Also emits one kind-9 burst (Fix material `05/01 +0x624A4C`). Source: own analysis of Learn_30 nodes 57 and 58 with `ortool brain`. | 4 |
| Arcs on Ly's cage (Bast_22, #220) | One still lightning bolt (node 30 state 2) until Ly is freed. | Reuses the level's machine arc (node 22, animation 329) on three timers: one base arc (~2.8 s, scale 0.13, 2x speed) and two small outward shell arcs (~1.9 s and ~2.3 s, scale 0.045, 3.5x speed), randomized and removed when Ly is freed (user, 2026-12-03, 2026-12-04). | 4 |
| Marsh forest backdrops and the water's end (#250) | Ski_10, Ski_60, Chase_10 and Chase_22 put flat forest pictures (`textures_background\fd_marais01..03_aaa`, three stacked panels per card, white with the picture in alpha) just past the play area, over the duckweed water, which ends in straight edges in the open: the card floats over water that stops in a square, with nothing below. | With Visual improvements, the cards leave the world and are drawn first, as far scenery, then the depth is cleared so the water and trees always draw over them: no picture floats over the water. Each card is drawn three times, one slice of its alpha each (the faint tree masses, the middle, the bright sunlit core; together the original), from a point that follows the camera only 55%, 30% and 10% about a spot 40 units in front of the card on the camera's side, and stands 60, 140 and 300 units further back, the card widened to match but not raised: a wide, low band of far woods whose core barely moves while the trees in front of it slide. Near the card's plane it fades out, as its side flips there. Tried first and dropped (user, 2026-12-21): copies pushed back as real geometry (they filled the sky from below and cut through trees) and a parallax inside the card (seams, and still a window floating over the water). The duckweed water's outer outline (not the holes round islands) runs on outward for 400 units, 0.2 below the real water and mapped flat in world space, until the level's fog takes it. `OPENRAYMAN_MARSH_LAYERS=0` turns both off (user, 2026-12-21). | 2026-12-21 |
| Green liquid and swamp water | Morbid green liquid (`mor_likidnzwtxy_anu` in Bast_20/22, Morb_00) is still; swamp water (`eau_eau_txy_aaa`) only scrolls; Ski_10's duckweed water (`marais_lentille02_txy` with see-through `lentille+trsp03_tx` patches on top) only scrolls. | Slowly drifts and sloshes with a large ripple and faint pulsing glow (on top of swamp water's scroll). `OPENRAYMAN_LIQUID=0` disables (user, 2026-12-04, 2026-12-06). Ski_10's duckweed water bends gently (0.25 strength, no drift) with a world-space phase, so its many differently mapped pieces and both layers move together without seams, and its fixed lily pads don't look stuck (user, 2026-12-07, 2026-12-12). | 4 |
| Green mist over the green liquid | Bast_22 sector 1 and Bast_20 sector 20 use dark blue fog (20 to 100 units). | Murky green fog (8 to 75 units, light close haze) blended over 8 units around the room's box so there is no hard line. `OPENRAYMAN_MIST=0` disables (user, 2026-12-04). | 4 |
| Pirates' lanterns (#221) | Plain lit mesh (`pirates_lampe01`); yellow holes only as bright as local lights. | Holes glow evenly in flame colour with a gentle flicker, plus a breathing yellow Lum halo (~3 units wide, within 40 units of Rayman) centred on each lantern (grouped by touching boxes when sharing one scenery object; user, 2026-12-06). `OPENRAYMAN_LANTERNS=0` disables (user, 2026-12-04). | 4 |
| Bast_20's floating torch flames | Two wall torches (nodes 22 and 23) float 0.6 and 0.51 units above their holders (original too; user, 2026-12-04). | Drawn lowered onto the holders' tops. | 4 |
| Tower lasers' light | Each laser spawns a hard-edged flat floor strip (animation 259); nothing else is lit. | Each beam (animation 260) acts as a blue line light (6-unit falloff, up to 8 nearest beams) lighting scenery and actors; floor strip stays as a soft reflection. `OPENRAYMAN_SOFT_BEAMS=0` disables (user, 2026-12-04). | 4 |
| Black squares on near-black keyed textures | A few black-keyed textures have off-black backgrounds (5..6/255) with no exact black pixel, so exact keying (0x42C370) leaves black squares (Bast_20 pirate torso/earrings; original too; user, 2026-12-04). | On level load, black-keyed textures with no exact black pixel key near-black pixels (all channels <= 8), plus explicit exceptions in `apply_loose_color_key` (Learn_30 `machines_cheminee_nz` chimney hat; user, 2026-12-06). `OPENRAYMAN_LOOSE_KEYS=0` disables. | 4 |
| Tar lakes under the falls (Learn_60, Learn_30) | The fall is a flat card (`mine_petrole02`) turning to the camera; the splat where it lands scrolls the same stream picture (user, 2026-12-06). | The fall stays the game's card. The splat becomes dark tar with soft, uneven ripple rings (wobbling, drifting, varying in strength) spreading from the nearer fall's foot (every 1.6 units, 1.2 u/s, fading by 9 units). A 3D column for the fall was tried and dropped (user, 2026-12-07). Drawing only. `OPENRAYMAN_TAR=0` disables. | 4 |
| Cutscene stand-in before the cut (Jail_20 chute end) | Director places and shows a Rayman stand-in 1-2 ticks before the camera cuts, showing two Raymans briefly (original too; user, 2026-12-06). | An actor appearing away from its previous tick's spot is hidden for that tick; if camera custom bits change meanwhile, the frame holds (up to 6 ticks) until the camera cuts (`stand_in_hold_tick` in `src/main.cc`). Generated actors are exempt: each of Rayman's shots starts at his hand, far from where its pool slot's last shot ended (user, 2026-12-07). | 4 |
| Learn_31's piranha between jumps | After jumping, node 18 sinks to z 3.18 (half inside the riverbed) for ~0.8 s (original too; user, 2026-12-06). | Drawn no lower than 1 unit below the water surface (`world_collision::water_at`), bobbing 0.12 units; collision/bites keep the script position (`floating_fishes` in `src/main.cc`). | 4 |
| Learn_30's bellows gap when compressed | Channel 0 (top plate, slanted underside) moves less than channel 2's pleats (open top, one-sided backface culling `0x4DDC07FF`), opening a 0.12–0.54 unit gap at compression that lets the background show through the hollow interior (authored data flaw, verified against `Rayman2.exe`; user, 2026-12-07). | Drawing-only Z-scale lift (`improved_channel_scales` in `game/src/pose_improvements.cc`) on Learn_30 animations 360 and 361 keeps channel 2's top rim tucked slightly inside the top plate's underside throughout the cycle; collision and scripts stay unchanged ([formats/animation.md](formats/animation.md)). | 4 |
| Climbing round a trunk (#173) | Holding a wall, Rayman snaps to each flat face of a round trunk and shifts up to 0.2 (0x4394A0; Learn_31 tree). | Drawn Rayman eases into each turn over ~0.06 s with a fading offset; game state is unchanged. | 3c |

### Animation and camera

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Looping animations and state changes (#97, #100) | Loops whose last pose differs from frame 0 (swinging cages) and slight state-change jumps (Jail_20 wake-up, anim 310 to 311) snap. | After a loop wraps or a state change within 0.25 units of the last drawn pose, up to 4 frames (at most a quarter of the animation) blend out from the prior pose in actor space. Bigger changes snap as intended; nothing blends ahead of the end ([formats/animation.md](formats/animation.md)). | 3b |
| Cameras riding an animation part | Function 210 reads whole animation frames, so cameras tied to a slow animation stutter (Jail_20 chute camera on anim 354). | Poses the part at the fractional frame (`elapsed ms * rate`) so the camera moves every tick; held last frames stay whole. | 3c |

## Menus and saves

Abandoning a loaded game asks one question, "Save before abandoning?", with Yes (save, then
abandon), No (abandon without saving) and Cancel (back to the menu; Escape is Cancel; user,
2026-12-06). The same question replaces "Abandon the current game?" in the Hall of Doors' Esc menu
(Menu level, var55 5), autosave or not. Without a save slot it asks "Abandon the current game?"
(Yes/No). Abandoning clears the active slot and the Menu script's "game in progress" flag (var40),
so quitting from the main menu asks only "Quit?". The save choice stays explicit even with autosave
enabled (user, 2026-11-18).

In the main menu's script-driven sub-pages, Escape (and right-click, Android Back, and our Back
row) follows Backspace to the parent page instead of returning to the Hall of Doors when a save is
active. Escape on the main menu still leaves it as before (user, 2026-11-18).

OpenRayman saves live in its per-user folder rather than the game installation's `Data/SaveGame`.
A `portable.txt` next to the executable selects a local `SaveGame` folder; `OPENRAYMAN_SAVE_DIR`
overrides both.

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Main-menu and pause Options (#25, #61) | Scripted display, sound and control pages configure the original engine. | Engine-owned page in the game's font, colours, butterfly and sounds (available from main menu and pause). Sound: live music/effects gains. Display: fullscreen, display mode, Vsync, FPS limit. Graphics: antialiasing, renderer (Vulkan builds), loading screens, visual improvements. Game: language, active slot's autosave, cutscene skip, rumble, rumble strength, button prompts. Saved in `openrayman.cfg` beside the save slots; CLI flags override startup values. Cards #5/#43 have reserved locations without controls yet ([formats/menu.md](formats/menu.md)). | 4 |
| Display choices and menu spacing | Fullscreen on/off and original display modes. | Windowed, desktop Borderless, or Exclusive with resolution/refresh picker, saved in `openrayman.cfg` (hidden on Android). Options start at size 20 and shrink long rows individually to leave room for the butterfly. | 4 |
| Custom menu translations and language switching | Five shipped string tables and first-start language prompt. | All custom labels, hints and prompts share one five-language table; language changes apply immediately and persist. Missing `ç` is composed from `C` and `,` at runtime. | 4 |
| Language preference | Procedure 242 writes to the original ini, but story bit 1006 isn't persisted so the prompt shows every start. | Stored in `language.txt` in OpenRayman's save folder; a valid choice sets bit 1006 at startup. | 4 |
| Optional autosave (#40) | Asks whether to save on arrival in the Hall of Doors (and before quitting). | After the first new-game save, asks "Enable autosave?" (default No). Yes explains the green Saving Lum and saves automatically on Hall arrival (`autosave_SlotN.txt` per slot; `--autosave on/off` sets it for `--save` or slot 1). Quitting still asks. | 4 |
| Save names (#210) | Three letters or digits chosen with arrows. | Up to 12 characters including accents, spaces, hyphens and apostrophes, via keyboard, gamepad letter grid or SDL system keyboard. | 4 |
| Keyboard save names (#74) | Three letters or digits chosen with arrows. | Added direct typing and Backspace to the three-cell picker (superseded by #210). | 4 |
| Save dates on Load and Delete | Day/month and time only (`21/11 23:49`, 0x410DB0). | Saves from an earlier year include the year (`03/05/25 18:12`); this year's match the game (user, 2026-11-21). | 4 |
| Delete list pages (#199) | With 6, 11, ... saves, Delete offers a trailing page past the end of the list that fails to delete. | Trailing empty page is not offered; out-of-range positions show no name ([formats/saves.md](formats/saves.md)). | 4 |
| Every save on the Delete list | Starts at the second-newest save so the active save can't be deleted. | Lists every save newest-first like Load, with the newest in yellow (`/o400:`); deleting the active save clears it (user, 2026-11-28; [formats/saves.md](formats/saves.md)). | 4 |
| No "game loaded" message | After Load, shows "game loaded successfully" and waits for Enter. | Skipped; game starts at once (user, 2026-11-25; [formats/saves.md](formats/saves.md)). | 4 |
| A save that can't be loaded | Enter on "can't be loaded" is read again on the same tick and starts New Game; English says "The gale can't be Saved/Loaded/Deleted" (strings 390..392). | Enter counts once, returning to the main menu; text reads "game" (user, 2026-11-30; [formats/menu.md](formats/menu.md)). | 4 |
| Back entries (#143) | Several script pages can only be left with Esc. | Save-slot, name, Load and Delete pages add a localized Back row that feeds Esc to the scripts. | 4 |
| Menu confirmations (#142) | Overwrite, delete and quit questions wrap at the bottom. | Centred Yes/No screen (No selected initially, Esc = No) that passes the answer back to the scripts. | 4 |
| Mouse and touch menus (#143) | Keyboard/gamepad navigation only. | Hover selects, click/tap activates, value rows use left/right halves, right-click goes back, wheel scrolls, Android Back acts as Esc. | 4 |
| "Site Rayman2" menu entry | Listed in main and pause menus; procedure 369 pointed to the dead `http://www.rayman2.com/` (NOPped in the shipped exe). | Entry removed and rows below shifted up (script indices unchanged); `"OpenRayman 0.1.0"` sits in the lower right (user, 2026-11-30). Procedure 369 opens `https://github.com/huntyh/OpenRayman` (`SDL_OpenURL`). | 4 |
| Main-menu "Continue" (#147) | Main menu starts on New Game; resuming a save requires opening Load and picking the top entry. | When at least one save exists in OpenRayman's save folder, a localized "Continue" entry sits at the top of the main menu (above New Game, selected by default) and immediately loads the newest save. With no save, the menu is unchanged. | 4 |
| Hall of Doors portal on mid-level and Hall saves (#238) | Only pressing Esc in the Hall of Doors writes the selected door (`global.var67`); Hall arrival saves (node 89) leave `var67` unchanged, and mid-level saving didn't exist. | Saving mid-level in any level reached from the Hall of Doors (Pause → Abandon → Save) stores that level's Hall portal in `global.var67` and records the level in `slot.txt`, and saves made in the Hall itself (node 89 arrival/autosave as well as Esc) store the door Rayman came through or stands at. Load and Continue then open the Hall at that portal, while pre-Hall saves (`Jail_10`, `Jail_20`, first-visit `Learn_10`) keep loading `Jail_10` ([formats/saves.md](formats/saves.md)). | 4 |
| Pad in menus | B confirms, A goes back, d-pad does nothing in menus. | A confirms, B goes back, d-pad moves like the stick; in cutscenes and blocking dialogue pages (not Murfy hints during play), A turns the page. Buttons held across menu open/close are ignored until released (user, 2026-11-25; [formats/input.md](formats/input.md)). | 4 |
| F1 Knowledge of the World (#38) | Behaviour 11 waits only for Esc and an unbound action (`+0xEF4`), so pressing/holding F1 to close re-enters behaviour 12 if still down when behaviour 1 runs; page browsing reads keyboard-only arrow actions 2..5. | Behaviour 11 waits for the closing F1 press to be released (like Esc), gamepad d-pad/left stick browse pages via actions 2..5, and mouse hover ignores text blocks while clicking the page arrows or scrolling the wheel flips pages ([formats/menu.md](formats/menu.md)). | 4 |
| Bonus race with a controller | The bonus level's race (Bonux, node 8 macro 0) speeds Rayman up on alternate presses of actions 25 and 26: keyboard Left/Right or pad buttons 10/11 (B/A) only, so wiggling the stick or the d-pad does nothing. | The d-pad and the left stick left/right also press actions 25/26 in Bonux (user, 2026-12-20); keyboard arrows and B/A still work. | 4 |

## Scripts and engine

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Ski_10's side-tunnel zombie chickens (#235, #246) | Nodes 33 and 34 share the zombie-chicken model (`0d/01 +0x9AE0`) with river nodes 25–27, launch upward out of the ground in behaviour 1 (local speed Z 1.4 and 2.0), and never switch to behaviour 2, drifting upward until their camera distance limit (26) pauses and hides them (original script bug). | Once node 33 or 34 rises 2.5 units clear of the floor underneath it, `install_gameplay_fixes` switches its normal intelligence to behaviour 2 (the chase behaviour node 26 uses), so it swoops down the tunnel toward Rayman. Because behaviour 2 omits behaviour 1's `condition_66` hit rule (`0d/01 +0x9C90`), a shot collision event on either chasing tunnel chicken switches it back to behaviour 1 right before normal rules run so the original hit rule plays its death animation/effect and stops it, making both shootable. River nodes 25, 26 and 27 and the camera distance limit stay unchanged ([formats/scripts.md](formats/scripts.md#actor-distance-limits-and-the-ski_10-chickens-card-235)). | 4 |
| A continues on the score screen | Raycap's "press Enter to continue" takes only B on a pad (button 10 in the data). | A continues too; B still works (`feed_pad`, user, 2026-12-07). | 4 |
| Cutscene skip (#159) | Only individual scripts offer skips. | Hold Enter or pad Y for 1.5 s during a cutscene (or Pause twice); taps still reach the game. Runs 60 Hz ticks in muted batches behind a fade to black (0.2 s out, 0.3 s in) and starts the next scene's music at once (user, 2026-11-25, 2026-12-03). Options -> Game -> Cutscene skip defaults to On (`openrayman.cfg`). | 4 |
| Brain rate | Scripts can throttle an actor to think every Nth frame (3D data `+0xFE`, procedure 341). | Every actor thinks every frame (`honour_brain_period` restores throttling); "every N frames" checks keep the game's pace. Enemies re-aim slightly sooner; kept on purpose unless it blocks a level (user, 2026-12-02). | 3b |
| First look of far actors (#149) | Actors with custom bit `0x80000` don't think beyond Manhattan distance `+0x33` (0x40A7C0), keeping placeholder states from afar (Bast_20 tunnel Lums). | Takes one initial brain step once awake and in view so its real look shows from afar, then obeys the distance gate (re-armed on world reset). `OPENRAYMAN_FIRST_LOOK=0` restores the game's rule. | 3 |
| Slow frames | Not known yet. | At most 4 ticks per drawn frame, slowing down instead of freezing if the machine falls behind. | 3b |
| Particles | At most 150 at a time, including 35 secondary slots. | Room for 2000, with the secondary limit applied to flag-word emitters. | 3b |
| Random numbers | Pre-made table read in turn. | Uniform PRNG. | 3c |
| Ticks and frame rate | 60 ticks per second. | 60 ticks per second; drawing runs at any frame rate, smoothed between ticks. | 3b |

Not changed yet, candidates for later: the every-2/4/8/16-frames checks in scripts (keywords 2 to 5)
are kept as the game has them, since changing their timing could change gameplay.

## Controller

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| Gamepad rumble (#102) | The PC game has no rumble. | Pulses on hits, deaths, high landings (>22 u/s on solid ground), freed cages (not Lums: user, 2026-12-01), mushroom bounces and explosions (distance-scaled, full within 3 units, silent at 27), Bast_20's opening drop thud, purple Lum catch and swing bottom, barrel catch (state 152; user, 2026-12-06), sliding (twice a second), level portals and Hall of Doors swirls, and user-picked cutscene cues (Jail_20 silver Lum swirl/absorb, Globox ledge bump, Learn_10 crash, Bast_22 Ly's gift). Impulse-trigger pads get a short trigger kick on hits and deaths. Options -> Game -> Rumble and Strength (default On, 50%, `openrayman.cfg`). Silenced in menus, pause, loading and skips ([TESTING.md](TESTING.md)). | 4 |
| Select calls Murfy and opens Knowledge (F1) | Actions 22 and 23 only test keyboard `F1`; a gamepad has no button to call Murfy back at a stone or open the Knowledge of the World screen. | Gamepad Back / Select (`View` on Xbox and Steam Deck, `Share`/`Create` on PlayStation, `Minus` on Switch; `SDL_GAMEPAD_BUTTON_BACK`) drives actions 22 and 23 via an extra button, supporting holds just like `F1` (`pad_map` / `feed_pad`, user, 2026-12-07; [formats/input.md](formats/input.md)). | 4 |
| Camera reset behind Rayman on gamepad (`End`, #224) | Actions 19 and 120 only test keyboard `End` (camera actor macro 3, `0d/00 +0x1D9FC`, which snaps the camera straight behind Rayman on a 1 s cooldown); a gamepad has no button for it. | Right Stick click (`RS`/`R3`, `SDL_GAMEPAD_BUTTON_RIGHT_STICK`, reassigned from redundant action 12 which still has West, LT, RT and Left Stick click) drives actions 19 and 120 (`input::camera_reset_button = 41`, `pad_map` / `feed_pad`). | 4 |
| Second keyboard key for camera reset (`End`, #224) | Actions 19 and 120 only test `End`, which many compact keyboards omit (`Num1` is bound to shooting). | `E` (DirectInput `0x12`, unused by all 138 input actions and play hotkeys, adjacent to `Q`/`W` and `A`/`Z`) also triggers actions 19 and 120 alongside `End` (`input_state::set_extra_key`). | 4 |
| Device glyphs (#224) | Tutorial, hint and menu strings name keyboard keys literally (`A`, `Space`, `Ctrl`, `Z`, `Q`, `W`, `0`, `End`, `J`, `F1`, `Enter`, `Esc`, arrows) regardless of input device, and German string 390 omits the colon in `/O400Enter`. | Tracks the last-used input device (keyboard key vs. gamepad button or stick past the dead zone) and replaces highlighted key words and `/o800:p` in all five languages (including French AZERTY and German QWERTZ keys) with Kenney Input Prompts (CC0) glyphs in the game's `/o200:` red-button gradient, refreshing immediately on device switch. On keyboard, keys render as uniform keycaps (`A`, `Space`, `Ctrl`, `Enter`, `F1`, `NUM 0`, `End` + `E`, arrows, etc.). On gamepads (Xbox, PlayStation, positional Nintendo Switch, Steam Deck), `Enter` and non-shooting `Space` (confirm/dialogue/skip/score screen) map to South (`A`/`Cross`/`B`), shooting `Space` stays East (`B`/`Circle`/`A`), `F1` maps to Select (`View`/`Create`/`Minus`; user, 2026-12-07), `End` maps to Right Stick click (`RS`/`R3`), and multi-input controls show every bound pad input (Move = stick + d-pad, `Ctrl`/`Z` = west + triggers, `0` = LB + RB). Redundant words like `"the ... button"` / `"le bouton"` / `"botón"` / `"Knopf"` around replaced glyphs are trimmed, German string 390's missing colon is fixed, and dialog layout re-wraps lines using real glyph widths (shrinking overflowing lines in place if wrapping would exceed the box's line limit). **Options -> Game -> Button prompts** (default On, saved in `openrayman.cfg`, all five languages) turns all glyphs, trimming and #224 text fixes off so the game's shipped texts display verbatim; `OPENRAYMAN_GLYPHS=xbox\|playstation\|switch\|steamdeck\|keyboard` still forces a glyph set for captures ([TESTING.md](TESTING.md)). | 4 |

## Sound

| What | The game | OpenRayman | Since |
| --- | --- | --- | --- |
| 3D sound | Sound DLL turns distance into volume and panning (0x40A0A0, not traced further). | Uses the exe's distance curve (0x459C90/0x459D30, `Snd_Cpa.ini` saturation 8, fade 30, held at 77 beyond 30; `ae1c155`); panning from listener angle is ours ([formats/sound.md](formats/sound.md)). | 3d |
| Far actors' sounds | Actors without their own distance pair stay at 77/127 beyond 30 units (Learn_30 Globox kids heard across the lake; user, 2026-11-23). | Actors halted when far (custom bits `0x4C0000`, Manhattan distance >= `+0x33`) with no own pair fade out from 3/4 of that distance to silent (`sound_placement` in `src/main.cc`). | 4 |
| Sound loops | Loop points from the sample's decoder DLL. | Whole samples loop when the (tentative) `+0x30` flag is set; some seam clicks remain. | 3d |
| Music themes | Sequences segments and transitions per theme. | Same player driven by sector entry lists and scripts; first 12 segments of Learn_10 switch within 0.02 s of the recorded game (`OPENRAYMAN_MUSIC_LOG=1` logs each). | 3d |

## While the engine is unfinished

These aren't improvements, they keep things working until the missing parts exist, and go away as
those arrive:

- Screen objects without a selected saved vertex colour set still use a white ambient stand-in;
  the separate pass's full light handling has not been reconstructed. Those with saved colours use
  the saved sum without that stand-in, as needed by the intro logo, whose own light is switched off.
- Script handlers that aren't written yet do nothing and read as 0; `ortool run` lists them.
- A reference to an actor that isn't set (or has no brain) reads as nobody, and a distance to
  nobody as very far, instead of stopping the actor's scripts.
- Actors other than Rayman have no dynamics: a speed the scripts set moves them straight on, with
  no gravity or collision (right for flying actors such as the fireflies).
- The game's camera runs while playing; while flying (Tab), its actor is put where the viewer's
  camera is every tick, so scripts that work around the camera do so around the view. A look-at
  point that jumps more than 10 units in a frame cuts the view there. The game view uses the
  0.9-radian vertical field of view measured in Learn_10; other scenes and display configurations
  still need checking. The obstacle search skips cameras more than 20 units from their target so a
  far fly camera does not slow the viewer down; segment casts try only triangles in the collision
  grid cells under the segment ([formats/camera.md](formats/camera.md)).
- Input: the keyboard and gamepads work through SDL3 (the Steam Controller's touchpads and gyro
  are unmapped); cheat codes (typed key sequences) don't fire. Tab switches the keyboard between
  the viewer's fly camera and the game.
- Procedure 503 kinds with no caller in the 70-level scan may have no implementation. See
  [particle kinds](formats/particle_kinds.md).
- Messages to the engine and the scripts' fog override (procedures 42..47) are read but have no
  effect yet.
- Physics is partial ([formats/dynamics.md](formats/dynamics.md)): an actor is a small disc that
  finds the floor straight below it, not the game's collision spheres. Walls stop its body sphere
  (`4121b2b`), the radius of its first kind-1 zone (Rayman's 0.8 to 0.9); ceilings stop a jump
  where the top of his head (2.2 above his feet) would pass a downward-facing surface.

Where this came from (#40): user-requested OpenRayman addition, 2026-11-15. The save prompt paths
were independently traced at executable addresses 0x47D830, 0x47D730, 0x4702A0 and in Menu node 6 /
Mapmonde node 89 bytecode; see [formats/saves.md](formats/saves.md). The green Lum sprite and wings
are read from `Textures.cnt` at runtime. No game assets or executable code are stored in the
repository.
