The first public release of **Final Fantasy II Recompiled: Easy on the Eyes**: a native PC port of the SNES game, made for comfortable play on LED monitors and plasma/CRT TVs.

### What's in it

- **240 pictures a second** with in-between pictures put together on the graphics card, menus included. Every frame is checked against the game's own picture.
- **Smooth menus:** choosing a character for Equip or Magic glides instead of stepping.
- **The airship view at your screen's full resolution**, from the game's own map art: no more sparkling forests, and smooth take-off and landing.
- **Monitor or TV, one switch:** Monitor (120/240) or TV 60 Hz / TV fill for a plasma or CRT, paced by the TV itself.
- **Soft camera** and **smooth movers:** every start and stop is eased; townspeople, water and mist move evenly.
- **Still softening:** no flash at every start and stop on LED/LCD monitors (Medium by default). See the README for how it works.
- **Dash:** hold X (or L1 / R1) to move twice as fast.
- **Battle speed:** Normal, 2x or 3x, sound included.
- **Random battles:** Normal, Fewer or Rare.
- **A calm screen:** no zoom before battles, no Exit spell flashes, no earthquake shake. Each one can be turned back on.
- **Comfort menu** (Ctrl+M or Select + L), save states with pictures (F11), rewind (F12).

### Please know

It has been played from a new game to Mt. Ordeals, and with later saves up to the Lunar Subterrane, but **not from start to finish yet**. Save often, and report anything odd on the Issues page.

### Download and play (Linux)

You need your own dump of **Final Fantasy II (USA), version 1.1** (CRC32 `23084fcd`). This download contains no ROM; the game asks for yours the first time it starts and checks that it is the right one.

1. Download **FinalFantasyII-EasyOnTheEyes-0.1.0-x86_64.AppImage**.
2. Make it executable: right-click, *Properties*, *Permissions*, tick *Allow executing as program* (or `chmod +x FinalFantasyII-EasyOnTheEyes-0.1.0-x86_64.AppImage`).
3. Double-click it and pick your ROM when asked.

Settings and saves are kept in `~/.local/share/FF2EyeComfort`. On a 60 Hz monitor, set Comfort menu -> Pictures/sec to 60; on a plasma or CRT, set Screen to TV 60 Hz and restart.

The AppImage is built on CachyOS with SDL 3 inside and needs a current Linux (CachyOS, Arch, the latest Fedora) and OpenGL 3.3.

**No Windows build** for this version: it could not be tested. The source code is here, with untested steps for building it on Windows in the README.

### Controls

Ctrl+M or Select + L opens the Comfort menu. Alt+Enter fullscreen, Tab fast forward, Shift+F1..F10 save state, F1..F10 load, F11 save states with pictures, F12 rewind.
