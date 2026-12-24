# Final Fantasy II: Widescreen, Easy on the Eyes

**The Super Nintendo's Final Fantasy II, rebuilt as a native Linux program for people whose eyes notice everything.**

Cecil's story from 1991 (the game known as Final Fantasy IV in Japan), now in widescreen, gliding at 240 pictures a second. The airship flies over forests that no longer sparkle, the camera starts and stops softly, and battles begin without the map lurching at you.

It started with one question: *why does this game hurt my eyes?* The answer is a chain of small things: whole-pixel jumps, sudden stops, uneven timing, hard flashes. Each one was measured in the running game first, then fixed. This page shows how.

**Linux only, released as an AppImage. You need your own copy of the game (ROM).**

| | |
|---|---|
| **240** | pictures a second, from a game that draws 60 |
| **16:9** | world map, airships, towns, caves and battles, with more world instead of a stretched picture |
| **1/10** | of the flicker that was left in the forests under the airship |
| **22,444 : 0** | pictures compared with the game's own in one test flight and battle session, and how many were wrong |
| **60 out of 60** | on a plasma TV: in the last test every one of 3,639 pictures came exactly on time |
| **0** | changes to the story, the enemies or the music. Dash, Battle speed and Random battles change how it plays, and only if you use them |

**Jump to:** [Features](#features) · [Download and play](#download-and-play) · [Monitor or TV?](#monitor-or-tv) · [What computer you need](#what-computer-you-need) · [How the tricks work](#how-the-tricks-work) · [Troubleshooting](#troubleshooting) · [Building it yourself](#building-it-yourself)

---

## Features

Everything in these tables is a row in the **Comfort menu**: press **Ctrl+M**, or **Select + L** on a controller. Don't like something? Turn it off. Changes are saved at once.

### Easy on the eyes

| Row | Choices (**default**) | What it does |
|---|---|---|
| **Pictures/sec** | 60 / 120 / **240** | Four even pictures per game step instead of one picture held for four refreshes. *Next start.* |
| **Camera** | Instant / Gentle / **Soft** | The map picks up speed and slows down softly. |
| **Still soften** | Off / Light / **Medium** / Strong | For monitors. No sudden snap to razor sharpness when the picture stops. |
| **Smooth movers** | **On** / Off | Townspeople, castle water and the mist of the Misty Cave glide instead of hopping. |
| **Battle start** | **Calm** / Original | The map fades to black instead of zooming in and out before every battle. |
| **Map flashes** | **Calm** / Original | No flashing map from the Exit spell, and no red flash on floors that hurt you. |
| **Screen shake** | **Calm** / Shown | Titan's earthquake no longer jerks the battle from side to side. |

### Widescreen *(new)*

| Row | Choices (**default**) | What it does |
|---|---|---|
| **Widescreen** | **16:9** / Off | More of the maps and battles at the sides. Menus and shops fill the screen. *Next start.* |
| **Whole pixels** | Off / **On** | For the original shape: every game pixel exactly the same size, with black borders. Has no effect in 16:9. *Next start.* |

### Gameplay

| Row | Choices (**default**) | What it does |
|---|---|---|
| **Dash** | **Hold X** / Hold L1 / Hold R1 / Off | Walk twice as fast in towns, dungeons and on the world map, always in whole steps on the grid. X is the SNES B button. |
| **Battle speed** | **Normal** / 2x / 3x | Battles run faster, sound included. They run in real time, so the enemies are faster too. |
| **Random battles** | **Normal** / Fewer / Rare | On the world map about one battle every 26, 51 or 85 steps. Bosses are never touched. |

### And also

The airship view at your screen's full resolution, menus that glide, save states with pictures, rewind, PS4 and other controllers, and a TV mode for plasma and tube TVs ([below](#monitor-or-tv)).

> **If you are sensitive to flashing lights:** the calm settings remove the flashes listed above, but not every effect in the game has been checked. Spells in battle can still flash.

---

## Download and play

1. Download the `.AppImage` from the [Releases](../../releases/latest) page.
2. Make it executable: right-click it, open **Properties → Permissions**, and tick **Allow executing as program**. Or run `chmod +x` on the file in a terminal.
3. Double-click it. When asked, choose your own ROM of **Final Fantasy II (USA), version 1.1**. The game checks that it's the right one and remembers it.

**Which ROM?** The USA release, version 1.1, SHA-256 `414bacc05a18a6137c0de060b4094ab6d1b75105342b0bb36a42e45d945a0e4d` (CRC32 `23084fcd`). Version 1.0 has different code and is refused before the game starts.

| Key | What it does |
|---|---|
| **Ctrl+M** / **Select + L** | Comfort menu |
| **Alt+Enter** | Fullscreen |
| **Shift+F1 … F10** | Save state 1–10 |
| **F1 … F10** | Load state 1–10 |
| **F11** | Save states with pictures |
| **F12** | Rewind |
| **Tab** (hold) | Fast forward |
| **P** / **Shift+P** | Pause (dimmed / plain) |
| **PrintScreen** | Screenshot |

Keys and buttons can be changed in the launcher and in `config.ini`.

Settings, in-game saves and save states are kept in `~/.local/share/FF2EyeComfort`, so they survive updates.

> **Careful with old save states.** A save state also holds the game's own save file from that moment. Load an old state and quit, and the older save is back. So save inside the game before you load an old state.

**How far has it been played?** From a new game to just before Cecil's big moment on Mt. Ordeals, and with later saves around the world, underground, in every airship, on the moon and in its caves. **Not from start to finish yet.** Save often, and please report anything odd on the Issues page.

---

## Monitor or TV?

One row decides: **Screen**. Change it, then restart the game.

| Screen | What it does | For |
|---|---|---|
| **Monitor** | 120 or 240 pictures a second, widescreen, still softening | An LCD, LED or OLED monitor, best at 120 Hz or more |
| **TV 60 Hz** | 60 pictures a second paced by the TV itself, whole-pixel scaling, the original shape | A plasma TV, a tube TV, or any 60 Hz screen |
| **TV fill** | The same, but bigger, with a little shimmer while scrolling | A TV where you'd rather have the size |

On a 60 Hz *monitor*, you can also keep Screen on Monitor and set **Pictures/sec** to 60. Widescreen needs 120 or 240.

**Why a plasma or tube TV wants 60, not 240.** These screens light each picture for a moment, then go dark, so motion stays sharp to your eye. A monitor holds each picture until the next one comes, and your eye smears it. The 240 pictures a second are there to fight *that*. A TV doesn't have the problem. What it needs is perfect timing: never a picture skipped, never one shown twice.

**On the PC:** switch off a desktop compositor that also waits for the screen, or the game stutters at about 40 pictures a second. On XFCE that's *Window Manager Tweaks → Compositor → Enable display compositing*.

**On the TV:** use *Game* mode, turn motion smoothing off, and set the picture size to *Just Scan* or *Screen Fit*. Plasma screens can keep a faint image of things that never move, so take breaks.

---

## What computer you need

| | 240 Hz monitor, widescreen | Plasma TV, 60 Hz |
|---|---|---|
| **Processor** | AMD Ryzen 7 2700 | Intel Core i5-4670K (2013) |
| **Graphics card** | AMD Radeon RX 6600 | AMD Radeon HD 7800 |
| **Screen** | 1920 × 1080 at 240 Hz | 1024 × 768 at 60 Hz |
| **System** | CachyOS, KDE Plasma, Wayland | CachyOS, XFCE, X11 |

These two computers are what was really tested. Anything similar or newer should be fine, but that's my guess. If you try something else, I'd love to hear how it went.

**About the Linux version.** The AppImage uses your system's basic library, **glibc 2.43 or newer**. Up-to-date Arch, CachyOS and Fedora 44 have that; many others don't yet. To see yours, run `ldd --version`. You also need OpenGL 3.3, which any graphics card of the last ten years has.

**Windows:** there is no build, because I couldn't test one. There are [untested steps](#windows-not-tested) for building it.

---

## How the tricks work

The game's own Super Nintendo code was recompiled to C with [SNESRecomp](https://github.com/RetroPortingToolKit/snesrecomp), so it runs as a PC program rather than in an ordinary emulator. It still thinks it's on a Super Nintendo: 60 steps a second, one picture each. The port looks at how every one of those pictures is built, and **makes a better one from the same parts.** The game itself never notices.

**In this section:** [240 pictures](#240-pictures-out-of-60) · [The airship](#the-airship-every-pixel-worked-out) · [Still softening](#still-softening-blurring-the-picture-so-it-looks-sharper) · [Soft camera](#soft-camera-a-map-with-weight) · [Smooth movers](#smooth-movers-learning-the-rhythm) · [Menus](#menus-that-glide) · [Widescreen](#widescreen-looking-over-the-edge) · [Calm screen](#a-calm-screen) · [Dash, battle speed, random battles](#dash-battle-speed-and-random-battles) · [TV mode](#tv-mode-the-tv-is-the-clock)

### 240 pictures out of 60

Walking scrolls the map exactly **1 pixel per game step**. A 240 Hz monitor shows each of those pictures four times, and then the whole map jumps. Eyes that follow the map see that as judder and smear.

**Taking the picture apart.** A Super Nintendo picture is made of layers: map, water, text, and up to 128 little sprites. Once per step, a second processor core rebuilds each layer as its own picture, a bit larger than the screen. The graphics card then stacks them up four times, each time slid along by another quarter of the way.

**No blur from the sliding.** The picture is put together at four times its size. So a quarter of a game pixel is exactly one pixel of that bigger picture, and every pixel stays a clean square while it moves.

**Trust, but check.** The Super Nintendo's own picture is still made for every step, and the rebuilt layers are compared with it **pixel for pixel** before you see them. If anything is different, that one step shows the game's picture instead. In one test run of six and a half minutes, 22,444 pictures were compared: not one was wrong.

This check does more than keep the picture honest. It makes bold ideas safe to try, because a mistake can't stay hidden. Most of what follows was found or proven with it.

**The price** is a little delay: one game step (17 milliseconds) because the game runs ahead on the other core, and up to one more for the pictures in between.

### The airship: every pixel worked out

Flying is where Final Fantasy II shows off the Super Nintendo's *Mode 7*: the whole world as one big picture, tilted toward the horizon. It was the hardest part of the game to look at, and it's the part I'm most excited about.

**Why it sparkled.** From the air, one pixel of the old picture covers one and a half to three pixels of the map. The console picks one of them and skips the rest. Move a little and it picks others. Water doesn't show it. A forest, where every pixel differs from its neighbour, turns into a field of flickering dots.

![The game picks one map pixel, the port averages all of them, and the flicker falls to a tenth](docs/images/airship-forest.svg)

**What the port does.** The graphics card gets the game's own map, tiles and colours, and works out which piece of the map lies under **each pixel of your screen**. Then it takes the average of that piece. A treetop slides from one pixel into the next instead of blinking on and off. Nothing is redrawn or invented: the detail was always in the game's map, and the console had no room to show it.

**A horizon without steps.** The game tilts the map with a table of zoom values, and that table goes in steps of 4. At full resolution you'd see them as uneven bands. So the port follows the smooth curve behind the table.

**Take-off and landing** are 16 jumps in the original, one every four steps. Here they're one climb:

![The game climbs in sixteen jumps, the port in one smooth curve](docs/images/airship-takeoff.svg)

**The airship has weight.** In the original it goes from standing to 8 map pixels per step at once. Here the view speeds up and slows down over about an eighth of a second.

**Things on the map stay on the map.** The hovercraft you left behind keeps its exact spot, and shrinks with distance like the land around it. The original draws it the same size everywhere, so it seems to *grow* as you fly away.

### Still softening: blurring the picture so it looks sharper

This is the strangest trick here, and the one you'll miss most when it's off.

On an LCD or OLED monitor, every picture stays lit until the next one arrives. While your eyes follow a moving map, each held picture smears a tiny bit across your retina. Even at 240 Hz a scrolling map looks *slightly* soft. The moment you stop walking, the smear is gone and the picture snaps to razor sharp. That snap happens every time you stop, hundreds of times an hour, and sensitive eyes read it as a small flash. Fine patterns show it most: forests on the world map, brick walls, water.

The usual cures work on the moving side: black pictures in between, a flickering backlight, more pictures per second. This one goes the other way: **it softens the still picture to match the moving one.**

![Softening fades out while walking and comes back after stopping](docs/images/still-softening.svg)

- The softening is a very light 3 × 3 blur, mixed in at **40 %** (*Medium*). *Light* is 30 %, *Strong* 50 %.
- **It's sized to match the smear.** At 240 pictures a second, walking moves the map by about one screen pixel per picture. The softening reaches exactly one screen pixel. Pixel art stays crisp, and text stays easy to read.
- **It's tied to the speed of the map.** At walking speed it's gone, because your eyes are already doing the job. Together with the soft camera it fades in and out over about a quarter of a second, and never switches.

Walking, stopping, talking to someone and walking on all look the same. It was first made for [Final Fantasy Mystic Quest](https://github.com/gabbycat4/FinalFantasyMysticQuestWidescreenEasyOnTheEyes). Menus always stay sharp, and TV mode leaves it off: a plasma or tube TV has almost no smear to match.

### Soft camera: a map with weight

The game's camera has no weight. One step it stands still, the next it moves at full speed. With Dash, that's a jolt twice as big.

Here the map on screen follows the real one like something with a little mass:

![The game's camera jumps to full speed, the soft camera ramps up and down](docs/images/soft-camera.svg)

- **Walking** takes 16 steps to reach full speed, a quarter of a second, and trails the real position by about 8 pixels.
- **Dashing** gets there in 10 steps, with the speed changing by 0.2 pixels per step instead of 2 at once.
- **Braking is planned.** On every step it works out how fast it may still be to stop in time.
- **It hides its own edges.** The layers are 16 pixels bigger than the screen on every side, so the trailing map never shows a gap.

Only the picture trails. The party's real position, walls, doors and battles are exactly where they always were.

### Smooth movers: learning the rhythm

Not everything moves every step. A townsperson takes a little hop every few steps. The mist in the Misty Cave drifts one pixel every 8. Against a map that glides, all of that looks like ticking.

The port **watches each mover and learns its rhythm**. Has something made the same move twice at the same distance in time? Then the next one is spread evenly until the one after it. One pixel every 8 steps becomes a slow, steady drift. People trail by a small hop at most, and your own hero is never delayed.

### Menus that glide

Menus sound like a small thing, but in Final Fantasy II they *move*. Choose someone for **Equip** or **Magic**, and their portrait slides to the top while the boxes around it grow, shrink and slide away.

They all have to arrive at the same time, so the lower a character stands, the faster the slide: 0, 2 or 4 pixels per step in *Equip*, and up to 7 in *Magic*, with four things going in different directions at once. On a monitor that smears.

So every portrait, text and box is a layer that glides along its own path, 240 times a second. The game redraws the edge of a growing box 8 pixels further on with every step, and here the edge travels there evenly. A menu still takes exactly as long to open as it always did.

### Widescreen: looking over the edge

The lazy way to widescreen is to stretch the picture. This one shows **342 game pixels across instead of 256**, and the extra ones are real map. Only menus, shops and the boxes in battle are stretched, because there is nothing more to show in them.

**Towns, castles and caves.** The whole map lies in the game's memory, ready to be read. The port takes the tiles for the two sides straight from there.

![The original picture shows 256 pixels of the map in memory, the 16:9 picture 342, with people at the sides](docs/images/widescreen-town.svg)

But a map alone isn't a world.

- **People.** The game draws each townsperson as four little squares, and leaves out every square that falls outside its own picture. So people were cut in half at the old edge. They do keep walking out there, though. The port reads the game's list of people, and draws the missing squares exactly the way the game would. That was checked against more than 30,000 recorded squares before it was switched on.
- **Doors.** While one closes, the next map can already be in memory with the old one still on screen. So the port only believes the memory when it matches the middle of the picture. Otherwise it stays with the last map that did.
- **The curtain.** At doors and stairs the picture breaks into blocks while a frame closes over it. Now the frame closes over the whole wide picture, blocks included.

**Battles** have no wide picture, the plan said. Then we measured them. Most backgrounds are wallpaper: a pattern that repeats every 8, 16, 48 or 56 pixels, so it simply goes on. The few that don't repeat are continued with their own trees, rocks and columns. One of them, the grassland with the lake, had its paths cut off. Mirrored, they meet again.

And the actors had to learn how big the stage is now. When you ran away, the heroes disappeared in the middle of the field:

![In the game a hero vanishes before the old edge, the port lets him run off the wide picture](docs/images/battle-run.svg)

Enemies sliding in at the start come from the real edge too.

**The Lunar Whale** flies so high that it finds a mistake in the original. The game keeps a square piece of the world ready for the camera, 1024 pixels wide. From the Whale you see farther than that, and where the piece ends it starts again from the other side. Look at the top right corner while flying: that's land from somewhere else entirely, and it was there in 1991.

![The view from the Lunar Whale is wider than the piece of the world the game keeps ready](docs/images/widescreen-whale.svg)

The port takes the missing corners from the map of the whole world, which is also in memory. The ordinary airship needed the same help at its top corners. We compared 10.8 million points of its wide view with the world map: 14,268 were wrong before, and none now. The Whale's corner is right in the original shape too.

**The Whale that came apart.** A parked Whale is 16 little sprites. While landing, each was placed on its own spot of the map, and there was only room for 11. The last five stayed behind, and for a moment the ship split in half. Now a parked ship is one thing.

**What still has black sides:** the title screen, the opening, and the trip through space.

### A calm screen

| The effect | What the game does | What you see now |
|---|---|---|
| **Battle start** | Zooms the whole map in and out several times | It stands still and fades to black, while the sound plays |
| **Exit spell** | Flips the whole map between dark and white about 20 times a second | The picture stays calm |
| **Floors that hurt you** | Turn the whole room red for 8 of every 16 steps | The room keeps its colours, and you still get hurt |
| **Titan** | Jerks the battle from side to side | The background stands still |

Nothing is skipped and nothing gets shorter. With a row on *Original* the effect is back.

### Dash, battle speed and random battles

**Dash.** Walking twice as fast is easy. Walking twice as fast *without ever leaving the grid* is not. The game already knows how: its own hovercraft moves 2 pixels per step. So Dash simply lends the hovercraft's speed to your feet, from one tile to the next.

**Battle speed.** At 2x or 3x, two or three game steps are played for every one you see, with the sound sped up to match. It starts and ends with the battle.

**Random battles.** The game decides about battles with a table of chances for every place. The port lowers those numbers while the game is loading, after checking that they're the ones it expects. Your ROM file is never touched, a place with no battles stays that way, and nothing is written to your save.

### TV mode: the TV is the clock

A Super Nintendo makes 60.1 pictures a second, a TV shows 60.0. The difference sounds like nothing, but every ten seconds or so it costs you a picture, and you see a hitch. In TV mode **the TV sets the pace**, and the game follows by running a tiny bit slower.

In the last test on the plasma, 3,639 pictures were shown. Every single one stayed for exactly one refresh, and 98 of every 100 came between 16.51 and 16.83 milliseconds after the one before. The perfect number is 16.67.

### Want even more detail?

The changes to the engine (layers on the graphics card, pictures in between, the airship view, second core, TV timing) are public, in [this fork of SNESRecomp](https://github.com/gabbycat4/snesrecomp/tree/eye-comfort). [`notes.txt`](notes.txt) is the diary of this port, with every measurement, wrong turn and fix. The figures on this page are drawn by [`docs/readme_figures.py`](docs/readme_figures.py). The curves come from the port's own formulas and from recordings of the game, and the picture of the town is a sketch.

---

## Troubleshooting

- **It stutters at 240:** turn on your monitor's FreeSync or G-Sync (KDE: *Adaptive sync: Always*), close busy programs, or try 120.
- **The flash at starts and stops is still there:** check that Camera is *Soft* and Still soften is *Medium*, then try *Strong*.
- **It stutters on a TV:** a desktop compositor is probably waiting for the screen a second time. See [Monitor or TV?](#monitor-or-tv)
- **Black bars at the sides:** Widescreen needs Screen on *Monitor* and Pictures/sec at 120 or 240. The title screen, the opening and the trip through space always have them.
- **The sound comes out of the controller:** a wired PS4 controller is also a sound card. Pick your speakers in your system's sound settings.
- **The AppImage won't start:** see [About the Linux version](#what-computer-you-need). If FUSE is missing, run it with `--appimage-extract-and-run`.
- **Wrong ROM:** only the USA version 1.1 is accepted.

---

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

---

## Legal

You must own *Final Fantasy II*. No ROM is included here or in the download.

*Final Fantasy* is a trademark of Square Enix. This is an unofficial fan project, not affiliated with or endorsed by Square Enix or Nintendo.

This project is licensed under the PolyForm Noncommercial License 1.0.0 ([`LICENSE`](LICENSE)): free to use and share, not to be sold.

## Credits

- [SNESRecomp](https://github.com/RetroPortingToolKit/snesrecomp), by Matthew Stanley and the Retro Porting Toolkit team: the recompiler and engine this is built on.
- [recomp-ui](https://github.com/mstan/recomp-ui): the launcher.
- Their own licences apply, and are in the AppImage under `usr/share/doc`.
- Easy-on-the-Eyes work by gabbycat4, with Claude (Anthropic).
