# OpenRayman launcher

Windows and Linux desktop builds with the engine also produce `openrayman-launcher` in the
same bin directory. The regular engine executable can still be started directly.

On first start the launcher checks `--game <folder>`, its own directory and parent, the engine's
remembered game folder and (on Windows) the GOG installation registry entry. If none contains
Rayman 2, the native folder picker opens. Select either the installation or its Data folder.
Game folder lets you change this later.

The menu font and background picture are read at runtime from the player's own copy of Rayman 2.
The launcher ships no game artwork. A dark background and SDL debug text provide a fallback.
Use arrows and Enter/Escape, a mouse, or a controller's d-pad/left stick and A/B buttons.
Click the left half of a setting to decrease it, or the right half to increase it.

Sound, Display, Graphics and Game use the engine's options and store them in the same
`openrayman.cfg`. Exclusive fullscreen offers the display's available modes. Renderer choice
is available in Vulkan builds. HDR can be configured ahead of starting Vulkan. Autosave is
specific to an individual save slot and is configured inside the game.

Updates checks GitHub's latest release in the background by default. Turn it off on the Updates
page; that preference is stored in `launcher.cfg` beside `openrayman.cfg`. A newer release can be
opened in a browser there, or by clicking the line that tells of it. The launcher never downloads or installs a release. Linux uses libcurl.so.4
at runtime if installed.

For headless layout checks:

```powershell
.\openrayman-launcher.exe --game "F:\Games\Rayman 2" --screenshot menu.bmp --page graphics --language 0 --window-size 1280x720
```

Page names are main, sound, display, graphics, game, folder and updates. Language numbers follow
the engine (0 English, 1 French, 2 Spanish, 3 Italian, 4 German). Screenshot mode renders through
SDL's software renderer without opening a window, saving settings or checking for updates.
