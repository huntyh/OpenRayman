# OpenRayman: preview

OpenRayman is an open source remake of the engine of *Rayman 2: The Great Escape*. It is an
unofficial fan project, not affiliated with or endorsed by Ubisoft.

**You need your own copy of Rayman 2 for PC**, for example the
[GOG version](https://www.gog.com/game/rayman_2_the_great_escape). This package contains no game
files, and OpenRayman never changes your installation or its saves.

## Starting

1. Unpack the whole archive into a folder of your own.
2. Start `openrayman-launcher`. It looks for your game, and asks for its folder if it can't find it.
3. Choose your settings and press Play. `openrayman` starts the game directly.

**Windows:** the programs aren't signed, so Windows may show "Windows protected your PC" the first
time. Choose *More info*, then *Run anyway*, if you got the package from
[our releases page](https://github.com/huntyh/OpenRayman/releases).

**Linux:** the `.AppImage` is everything in one file: make it executable and start it, there's nothing
to unpack. It needs a current distribution (glibc 2.39 or newer, such as Ubuntu 24.04) and a working
OpenGL 3.3 or Vulkan driver.

## Controls

| Key | Action |
| --- | --- |
| Arrows | Move |
| A | Jump, and hold in the air for the helicopter |
| Space | Shoot |
| Shift | Walk |
| Q / W | Turn the camera |
| Ctrl | Camera behind Rayman |
| Hold Enter | Skip a cutscene |
| Esc | Pause menu |
| F11 | Fullscreen |

Gamepads work too, with rumble.

## How far it plays

This is a preview, not the finished game. It has been played from the start through the Woods of
Light, the Fairy Glade, the Marshes of Awakening, the Bayou, the Sanctuary of Water and Ice and the
Menhir Hills. Later levels load, but are mostly untested: expect missing things and places where you
can't go on.

Your saves are OpenRayman's own (`%APPDATA%\OpenRayman\OpenRayman\SaveGame` on Windows,
`~/.local/share/OpenRayman/OpenRayman/SaveGame` on Linux). To keep them beside the program instead,
put an empty file named `portable.txt` next to it (not with the AppImage).

## Found a problem?

In a level, press F10 just before it happens and again after; a red square in the corner shows it is
recording, and it stops by itself after a minute. That saves a folder of text files, numbers only, in
`recordings` beside the program (the AppImage uses `~/.local/share/OpenRayman/OpenRayman`). Keep it
short, and zip the folder to attach it.
Then tell us at [github.com/huntyh/OpenRayman/issues](https://github.com/huntyh/OpenRayman/issues)
which level it was, what you did and what you expected.
Please don't upload any game files.

## License

OpenRayman is free software under the GNU GPL v3 (its file library under the LGPL v3), without any
warranty: see `LICENSE_openrayman`, `LICENSE_libopenrayman` and `THIRD_PARTY_LICENSES.md`. The source
code of every release is at [github.com/huntyh/OpenRayman](https://github.com/huntyh/OpenRayman).
