<!-- Text for the GitHub README / release page. Written Dec 15 2026. Same style as the Mystic Quest README. -->

## For the feature list at the top

- **The airship, redrawn for modern screens.** The world below the airship is drawn by the graphics
  card at your screen's full resolution, not the SNES's 256x224. Forests are made of real treetops
  and mountains keep their ridges all the way to the horizon, from the game's own map art. The trees
  no longer sparkle, and taking off into full speed is smooth. See "The airship view" below.

## The airship view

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
