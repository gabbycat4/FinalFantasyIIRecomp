# Final Fantasy II Recompiled: Easy on the Eyes

A native PC port of **Final Fantasy II** (SNES, USA; the game known as Final Fantasy
IV in Japan), built with
[SNESRecomp](https://github.com/RetroPortingToolKit/snesrecomp). The game's own
65816 code is recompiled to C and runs natively at the speed of the real console,
with additions made for comfortable play on modern screens:

- **Widescreen, 16:9.** You see more of the world map, towns, castles, caves and
  battles: a third more to the sides, taken from the game's own maps. One switch
  turns it off. See "Widescreen" below.
- **240 pictures a second, put together on the graphics card.** Once per game
  frame the CPU builds the scene as layers (map, water, characters, text), and the
  graphics card places them at in-between positions for every picture. Every frame
  is checked pixel for pixel against the game's own picture; if anything differs,
  that frame shows the game's picture instead.
- **The airship, redrawn for modern screens.** The world below the airship is drawn
  at your screen's full resolution, from the game's own map art. The trees no longer
  sparkle, and taking off into full speed is smooth. See "The world map" below.
- **Menus glide too.** Picking a character for Equip or Magic slides smoothly
  instead of stepping across the screen. See "The menus" below.
- **Monitor or TV, one switch.** *Monitor* (120 or 240 pictures a second) or
  *TV 60 Hz* for a plasma or CRT (the TV's own 60, VSync as the clock, whole-pixel
  scaling, or *TV fill* for a bigger picture).
- **Soft camera.** The camera speeds up and slows down smoothly instead of jumping
  from standing to full speed in one frame, walking or running.
- **Smooth movers.** Townspeople, castle water and the drifting mist of the Misty
  Cave move evenly instead of jumping and holding.
- **Still softening: easy on the eyes on LED/LCD monitors.** The flash at every
  start and stop is gone. See "Still softening" below.
- **Dash.** Hold X (the SNES B button) in towns, dungeons and on the world map to
  move twice as fast. It uses the game's own hovercraft speed, so every step still
  ends on the grid.
- **Battle fast-forward.** Battles can run at 2x or 3x, sound included; towns, maps
  and the main menu stay at normal speed. FF2's battles run in real time, so enemies
  act faster too.
- **Random battles: Normal, Fewer or Rare.** Normal is the original game. Fewer is
  about half as many, Rare about a quarter to a third. Bosses are not affected, and
  it never touches your save.
- **A calm screen.** Before a battle the map fades gently to black instead of
  zooming in and out. The Exit spell no longer flashes the whole map about 20 times
  a second, and Titan's earthquake no longer jerks the screen. Each one can be
  turned back on.
- An in-game **Comfort menu**, save states with pictures, rewind, PS4 and other
  controllers, and the game runs on a second CPU core so the pictures stay
  evenly spaced.

The story, the battles and the numbers are the original game's. Dash, battle speed
and random battles change how it plays only if you use them, and everything above
has a switch in the Comfort menu or can simply be left alone.

> **If you are sensitive to flashing lights:** the calm settings remove the flashes
> listed above, but not every effect in the game has been checked. Spells in battle
> can still flash.

**You need your own ROM.** This download contains no ROM. You need a dump of
*Final Fantasy II (USA), version 1.1* (SHA-256
`414bacc05a18a6137c0de060b4094ab6d1b75105342b0bb36a42e45d945a0e4d`,
CRC32 `23084fcd`). Version 1.0 has different code and is refused. The game checks it
is the right one before it runs.

## Download

Get the latest version from the
[Releases page](https://github.com/gabbycat4/FinalFantasyIIRecomp/releases/latest):

- **Linux:** `FinalFantasyII-EasyOnTheEyes-<version>-x86_64.AppImage`.
  Mark it executable (right-click, *Properties*, *Permissions*, or `chmod +x`),
  then double-click it. It is built on CachyOS with SDL 3 inside, so it needs a
  current system: CachyOS, Arch, the latest Fedora and similar. It needs OpenGL
  3.3 (any graphics card from the last ten years).
- **Windows:** no ready-made version (it could not be tested). You can try to build it
  yourself; see "Building it yourself" below.

The first time, the game asks for your ROM, checks it and remembers it. Settings,
in-game saves and save states are kept in `~/.local/share/FF2EyeComfort`, so
they survive new versions of the AppImage.

## How far it has been played

From a new game to just before Cecil's big moment on Mt. Ordeals, and with later saves
around Toroia, in the airship, on the flight to the moon and in the Lunar Subterrane.
**It has not been played from start to finish yet.** Save often, and please report
anything odd on the Issues page.

## The Comfort menu

Press **Ctrl+M** on the keyboard or **Select + L** on a controller. Up/Down picks a
row, Left/Right (or A) changes it, B or Start closes. Changes are saved at once.

| Row | Choices (**default**) | |
|---|---|---|
| Screen | **Monitor** / TV 60 Hz / TV fill | next start |
| Widescreen | **16:9** / Off | monitor, 120 or 240 pictures; next start |
| Pictures/sec | 60 / 120 / **240** | monitor; next start |
| Whole pixels | Off / **On** | monitor, not in 16:9; next start |
| Camera | Instant / Gentle / **Soft** | |
| Still soften | Off / Light / **Medium** / Strong | monitor |
| Screen shake | **Calm** / Shown | in battle |
| Battle start | **Calm** / Original | the zoom before a battle |
| Map flashes | **Calm** / Original | the Exit spell and others |
| Smooth movers | **On** / Off | |
| Random battles | **Normal** / Fewer / Rare | not bosses |
| Battle speed | **Normal** / 2x / 3x | |
| Dash | **Hold X** / Hold L1 / Hold R1 / Off | X = SNES B |

On a 60 Hz monitor, set **Pictures/sec** to 60. In TV mode the monitor-only rows are
greyed out.

## Widescreen

The SNES shows 256 x 224 pixels. With **Widescreen: 16:9** (the default) this port shows
342 x 224, which fills a 16:9 monitor: 43 more pixels on each side.

**It is not a stretched picture.** The extra land, walls and rooms are the real ones, read from
the map the game keeps in memory:

- **World map, airships and the Lunar Whale:** more land on both sides, up to the horizon. Ships
  and hovercraft you left on the map stay visible to the edge.
- **Towns, castles and caves:** the rest of the map, and the people walking in it. In some houses
  you can see a piece of the next room.
- **Doors and stairs:** the closing curtain covers the whole wide picture.
- **Battles:** the scenery goes on to both sides, enemies slide in from the real edge, and when you
  run, the party runs all the way off the screen. The boxes with names and hit points are stretched
  to the full width.
- **Menus and shops** are stretched to the full width. Text boxes in towns keep their size.

The game itself does not know about it: enemies, distances and rules are unchanged. The middle of
the picture is still checked pixel for pixel against the game's own.

**Black sides remain** on the title screen, in the opening, and on the trip through space.

It needs *Monitor* and 120 or 240 pictures a second. On a TV (plasma / CRT) and with **Widescreen:
Off** the picture keeps the SNES's shape.

## The world map

On the SNES the world map is one huge
picture that the console slides, tilts and zooms (*Mode 7*). This port draws that same
picture, from the game's own map, the way a modern screen can show it.

### On foot and by hovercraft

- **The map glides.** The original moves it once per game frame, 60 times a second. At
  240 pictures a second every one of those steps is spread over four pictures, so the
  land slides under you a quarter of a step at a time.
- **Starting and stopping are gentle.** The view builds up speed over a few frames and
  settles just as softly, whether you walk, dash or take the hovercraft.
- **No more zoom before a battle.** The original zooms the whole map in and out
  several times before every random battle. Here the map stays still and fades to black
  while the battle sound plays.

### In the airship

Flying is where Final Fantasy II shows off the SNES's *Mode 7*: the whole world laid out as one big
picture, tilted toward the horizon. It was also the hardest part of this port to make easy on the
eyes.

**Why it sparkled.** The SNES draws this view with 256 x 224 pixels. From the airship, each of those
pixels covers one and a half to three pixels of the map, so the console picks one and skips the
rest. Move a little and it picks different ones. Water doesn't show it. A forest, where every pixel
is different from its neighbour, turns into a field of flickering dots, and it is at its worst just
as you start and stop.

**What this port does instead:**

- **Every screen pixel is worked out on its own.** The graphics card gets the game's own map, tiles
  and colours, and finds which part of the map lies under each pixel of *your* screen. At four times
  the SNES's size that is sixteen times as many pixels. Nothing is redrawn or invented: the detail
  was always in the game's map, and the SNES had no room to show it.
- **It averages instead of picking.** Each screen pixel is the average of the map it covers, so a
  treetop slides smoothly from one pixel to the next instead of blinking on and off.
- **The horizon is smoothed.** The game tilts the map with a table of zoom values in coarse steps.
  At full resolution those steps would show as uneven bands, so the port follows the smooth curve
  behind them.
- **240 views a second.** The game moves the airship 8 map pixels per frame. The port draws four
  separate views for every game frame, each at its own in-between position.
- **The airship eases in and out.** In the original it goes from standing to full speed in a single
  frame. Here the view speeds up and slows down over about an eighth of a second.
- **Take-off and landing are smooth.** The game tilts the world in 16 big jumps, only 15 times a second,
  which looks like a blur on a modern screen. The port turns them into one continuous climb, with a new
  view for all 240 pictures a second.
- **Things on the map stay on the map.** The hovercraft you left behind keeps its exact spot on the
  ground, and shrinks with distance like the land around it. (The original draws it the same size at
  every distance, so it seems to grow as you fly away.)

**Measured:** on fields recorded from the game, during a slow start, the flicker of each spot on the
map fell to about a tenth: from 13-15 to 1.2-1.4 over forest, and from 16-20 to 1.4-1.9 over
mountains (brightness steps out of 255).

**Still the real game underneath.** The game itself runs unchanged. For every frame the port also
builds the SNES's own 256 x 224 view and checks it pixel for pixel against what the game drew; if
anything differs, that frame shows the game's own picture. In a three-minute flight, all 11,319
airship frames matched.

This view looks finer than the original. To see the original-size picture, start the game with
`FF2_AIR_GPU=0`.

### To the moon

The flight to the moon got the same care: the big ship stays in one piece, the stars
keep their proper size, and take-off follows the game's own height tables as one
steady climb.

## The menus

Menus sound like a small thing, but in Final Fantasy II they *move*. Choose a character
for **Equip** or **Magic** and their portrait slides up to the top while the boxes around
it shrink, grow and slide away.

**What was wrong.** The original moves all of that 60 times a second in whole-pixel
steps. The character at the top doesn't have to move, the middle one moves 2 pixels per
step, and the bottom one 4. In Magic, four things slide at once in different directions,
by up to 7 pixels per step. On an LED monitor your eyes follow the slide while the
picture stands still between steps, so it blurs, and the further down the character, the
worse it gets.

**What this port does:**

- **Every slide runs at the full 240 pictures a second.** Portraits, text and boxes are
  separate layers, and each one glides along its own path.
- **The boxes resize smoothly.** The game redraws the edge of a box 8 pixels further on
  with every step. Here the edge travels there evenly.
- **Nothing else changes.** A menu takes exactly as long to open as it always did, and
  still menus stay completely sharp: the softening described below leaves them alone.

Checked on a recording of the Equip, Magic, Item and Status menus in use: all 2,176 menu
frames matched the game's own picture exactly.

## A 240 Hz monitor or a plasma TV?

Both can look wonderful, but they need **opposite things**, so this port has a mode for
each. Pick it in the Comfort menu (*Screen*), then **restart the game**.

| | **Monitor** (LCD / LED / OLED) | **TV 60 Hz** (plasma / CRT) |
|---|---|---|
| How the screen shows a picture | holds it until the next one arrives | a short burst of light, then dark |
| What your eye sees in motion | the held picture smears | sharp motion |
| So it needs | many pictures: 120 or 240 a second | one picture per refresh, never late |
| In-between pictures | yes, up to three per game frame | no, the game's own 60 |
| Still softening | yes | not needed |
| Who keeps the time | the game (use FreeSync / G-Sync) | the TV itself (VSync) |
| Pixels | 16:9 fills the screen; with Widescreen off, every game pixel the same size | every game pixel the same size |

**Why 240 on a monitor.** The smear is as long as the time each picture is held. At 60
pictures a second that is 17 milliseconds; at 240 it is 4. The same scrolling leaves a
quarter of the blur.

**Why not 240 on a plasma.** The screen only flashes each picture for a moment, so there is
no smear to fix, and its input takes 60 pictures a second anyway. What a plasma does show
mercilessly is bad *timing*: one picture skipped or shown twice is a visible jerk. So in TV
mode the TV is the clock, and the game follows it. On the test TV, 98 of every 100 pictures
arrived within 0.13 milliseconds of the perfect moment.

**What both get:** the soft camera, the smooth townspeople and water, the calm battle start,
dash, battle speed and everything else in the menu.

**TV fill** is TV 60 Hz with a bigger picture: some rows are a pixel taller, with a little
shimmer when the map scrolls.

On an ordinary 60 Hz monitor, choose *Monitor* and set **Pictures/sec** to 60.

**On the PC: no double VSync.** A desktop compositor that also syncs to the
screen (XFCE's, by default) makes every other picture wait two refreshes: the game
stutters at about 40 frames a second. On XFCE: *Settings -> Window Manager Tweaks
-> Compositor*, untick *Enable display compositing*.

**On the TV itself:** use *Game* mode, turn off motion smoothing, and set the
picture size to *Just Scan* / *Screen Fit*. Plasma screens can keep a faint image
of things that never move: take breaks, and turn on the TV's pixel shift if it has
one.

## Still softening (easy on the eyes)

If an LED or LCD monitor gives you a flash, a shimmer or eye strain every time the
screen starts or stops scrolling, this is for you.

**Why it happens.** A CRT or a plasma lights each picture for a moment, then goes
dark. Your eye sees a sharp picture whether the screen is moving or still. An LED
or LCD monitor *holds* each picture until the next one arrives. When the map
scrolls, your eyes follow it smoothly, but the picture stays put for its whole
refresh. So each picture smears a little across your eye, and moving pixel art
looks slightly soft. The moment the camera stops, the smear disappears and the
picture snaps to razor sharp. Your eyes keep switching between soft-while-moving
and sharp-while-still at every step you take, and many people feel that switch as
a flash, or as strain after a long session. Fine, high-contrast patterns show it
most: forests on the world map, brick walls, water.

**The usual fixes attack the moving side**: black frames between pictures
(strobing), backlight flicker, or more pictures per second. They help, but the
jump between moving and still is still there, and strobing brings its own flicker.

**Still softening works from the other side.** It doesn't try to make motion as
sharp as a still picture. It makes the still picture look the way motion already
does:

- **When the camera is still**, the whole picture gets a very light softening.
  Each screen pixel is blended slightly with its eight neighbours, weighted 1-2-1,
  at 40% strength by default.
- **The softening is sized to match the smear.** At 240 pictures a second on a
  1080p screen, walking moves the map about one screen pixel per picture, and the
  monitor holds each picture for 4 ms. That is a smear of about one screen pixel,
  a quarter of a game pixel. The softening reaches exactly one screen pixel, so a
  still picture looks the way a moving one already did. Pixel art stays crisp,
  edges stay clean, and text stays readable.
- **As the camera speeds up, the softening fades out**, and the monitor's own
  motion softness takes over. When the camera slows down, it fades back in. It's
  linked to the soft camera, which speeds up and slows down over about a quarter
  of a second, so the softening rises and falls on that same curve. The sharpness
  never changes suddenly at a start or a stop.

The result: walking, stopping, talking to someone and walking on all look the
same. It's the calm, even look a plasma or CRT gives, on an ordinary LED monitor.

Comfort menu -> **Still soften**: Off / Light (30%) / **Medium (40%, default)** /
Strong (50%). It changes right away, so you can compare while standing in front of
a busy wall. It needs 120 or 240 pictures a second and works best with **Camera:
Soft** (the default). TV mode leaves it off: a plasma or CRT doesn't need it.

First built for the
[Final Fantasy Mystic Quest recomp](https://github.com/gabbycat4/FinalFantasyMysticQuestRecomp).
Menus are left out: they always stay sharp.

## Controls

Keyboard and controllers can be changed in the launcher and in `config.ini`.

| | |
|---|---|
| Ctrl+M / Select + L | Comfort menu |
| Alt+Enter | Fullscreen |
| Tab | Fast forward (hold) |
| Shift+F1 ... Shift+F10 | Save state 1-10 |
| F1 ... F10 | Load state 1-10 |
| F11 | Save states with pictures |
| F12 | Rewind |
| P / Shift+P | Pause (dimmed / plain) |
| PrintScreen | Screenshot |

**A save state also holds the game's own save (the in-game save file) from the
moment it was made.** Loading an old state and then quitting brings that older
save back. Save in the game before you load an old state.

## Troubleshooting

- **Stutter at 240:** turn on your monitor's FreeSync/G-Sync (KDE: *Adaptive
  sync: Always*), close busy programs, or try 120.
- **The flash at starts and stops is still there:** check Camera = Soft and Still
  soften = Medium (both the defaults); try Strong.
- **On a plasma / CRT the game stutters at about 40 frames a second:** a desktop
  compositor is syncing a second time; see "A 240 Hz monitor or a plasma TV?" above.
- **The sound comes out of a PS4 controller:** a wired PS4 controller is also a
  sound card. Pick your speakers in your system's sound settings.
- **The AppImage won't start:** it needs a current Linux (CachyOS, Arch, the
  latest Fedora). If FUSE is missing, run it with `--appimage-extract-and-run`.
- **Wrong ROM:** only the USA version 1.1 is accepted; other dumps are refused before
  the game starts.

## Building it yourself

Only needed if you want to change the code, or if the AppImage does not run on your system.
**The game's code is not in this repository.** Your own ROM is translated on your own
computer, so you need *Final Fantasy II (USA), version 1.1* for this as well.

You need Git, CMake 3.20 or newer, Ninja, a C/C++ compiler (GCC or Clang), Python 3.11 or
newer, Rust 1.85 or newer, and SDL 3. If SDL 3 is missing, the build downloads and builds it.

### Linux

Arch / CachyOS:

```sh
sudo pacman -S --needed git cmake ninja gcc python rust sdl3 freetype2 harfbuzz
git clone --recursive https://github.com/gabbycat4/FinalFantasyIIRecomp.git
cd FinalFantasyIIRecomp
sh tools/regen.sh --rom "/path/to/Final Fantasy II (U) (V1.1).smc"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/FinalFantasyIISNESRecomp "/path/to/Final Fantasy II (U) (V1.1).smc"
```

`--recursive` also downloads the engine and the launcher. If you cloned without it, run
`git submodule update --init --recursive`. `tools/regen.sh` checks your ROM and translates
it; run it again after changing anything in `recomp/`. The program keeps its settings and
saves in its own folder, `build/`.

### Windows (not tested)

**Nobody has built or played this port on Windows yet.** The engine underneath does support
Windows, so this is the route that should work, offered as a starting point. If you get it
running, or get stuck, please open an Issue.

1. Install [MSYS2](https://www.msys2.org/) and open **MSYS2 UCRT64** from the Start menu. The
   engine needs the GCC compiler it provides; Visual Studio's compiler is refused.
2. Install the tools:

   ```sh
   pacman -Syu
   pacman -S --needed git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python,rust,sdl3,freetype,harfbuzz,pkgconf}
   ```
3. Windows has no `setenv` function, which the Comfort menu uses. In `src/ff2_comfort.c`, add
   this below the `#include` lines:

   ```c
   #ifdef _WIN32
   static int setenv(const char *name, const char *value, int overwrite)
   {
       (void)overwrite;
       return _putenv_s(name, value);
   }
   #endif
   ```
4. Then follow the Linux steps from `git clone` on, in the same window. Windows drives are
   written like `/c/Users/you/...` there, and the program is
   `build/FinalFantasyIISNESRecomp.exe`. Start it from the MSYS2 window, so that it finds
   its DLL files.

Expect to solve a problem or two. One known difference: the port keeps its two busiest threads
on separate processor cores on Linux only, so 240 pictures a second may be less even on Windows.

## Tested on

- Ryzen 7 2700 + Radeon RX 6600, 1080p 240 Hz monitor (CachyOS, KDE Wayland)
- Intel i5-4670K + Radeon HD 7800, 1024x768 plasma TV at 60 Hz (CachyOS, XFCE)

## Credits and licences

- [SNESRecomp](https://github.com/RetroPortingToolKit/snesrecomp) (Matthew
  Stanley and the Retro Porting Toolkit team) and
  [recomp-ui](https://github.com/mstan/recomp-ui); their own licences apply (in
  the AppImage under `usr/share/doc`). This port uses a fork of the engine with
  the comfort additions (GPU layers, in-between pictures, the second core, 60 Hz
  TV pacing, the Comfort menu hook, battle fast-forward and its sound).
- This project is licensed under the PolyForm Noncommercial License 1.0.0
  (`LICENSE`): free to use and share; not to be sold.
- *Final Fantasy II* is © Square Enix. This project is not affiliated
  with Square Enix. The download contains no ROM; you need your own copy of the
  game.
