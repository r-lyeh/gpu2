# Nature: plan and progress

The aim: a frame of 320x240 that could be a still from a film. Temperate Europe, woods, meadows, lakes and mountains, in 16 ms on the Intel GPU.

`nature/before.png` is the renderer at the start of the night of 22 December 2026, `nature/after.png` the same day at 11 in the morning.

## Done

| step | what | cost |
|---|---|---|
| Film | HDR to the end in 10 bits, one curve (AgX), bloom, grain, exposure by the hour | no difference seen in the frame time |
| Sky | physical, from one formula; cumulus with volume, ice clouds; coloured haze | about 0.5 ms |
| Trees | 61 recipes (28 plants, 18 for winter and spring, 12 for the forest floor and the water's edge, 3 deer), 3 levels each, inner shade, wind, their own shapes in their shadow | about 2 ms in the glade |
| Shade | canopy maps (from the sun, from above) and light shafts | shafts about 0.5 ms |
| Grass | compute pass, flowers | 2 to 4 ms (was 9) |
| Land | eroded relief, crags, forest floor, scrub | not measured alone |
| Rock | ledges, cracks and hollows near the camera, from a distance field | 1 ms when it fills the view |
| Water | mirrors the last frame's picture; pebbles in streams | about 1 ms |
| Order of drawing | the ground's depth, the plants, the ground's light | saves 2 to 5 ms |

Whole frames (GPU, quality 9, 100% resolution, 23 December in the evening, best and median of 20 with `bench` on a machine in use): glade 5.9 to 7.8 and 7 to 9.5 ms, stream 5.6 and 6.7, meadow 5.0 and 5.6, lake 3.2 and 3.2, cascade 5.4 and 5.9. The forest and the cliff were only measured while the machine was busy (best 8.6 to 11.6 and 7.4). The day before the glade took 8 to 12 at best.

Quality 1 (160x120 inside): 1 to 5 ms.

## Test cameras

`anchor forest`, `glade`, `lake`, `stream`, `falls`, `cliff`, `river`, `meadow`, `vista`, `peak`, `rock`. They are searched for in the terrain, so they move if the terrain or the woods' noise changes. The model's place is searched for too: with the new relief it stands about 250 m from where it was, so old camera coordinates inside Sponza no longer hit it.

## Next

1. One voxel map of the leaves for shade, shafts and the light that goes from leaf to leaf, in place of several fitted formulas.
2. More worlds: the land worn by rain is one region of `assets/world.txt` now (the highland west of the hamlet). Ruins that nature takes back are in since 24 Dec 2026 (a castle, a croft, a stone circle). The old forest and a second world (`assets/lake.txt`) are in as well.
   Since 25 Dec 2026: castles, fire and smoke, a volcano, geysers, caves, an arch in the sea, a third world (moor), and time that runs with weather and seasons. Later that day: ruins, a fire tower, dunes, tides, kelp, light from the lava. Rock pools and life on the bed too. Bigger caves too (halls of 16 m). Next: what is in them (an underground lake, bats), places to walk into, animals and a mill for the farms.
3. The near rock: rock kinds as c2 recipes; `ref` does not know it.
4. Water: a real tube on big waves.
5. Everything in `NATURE-LIST.md`, in its order.
6. `ref`: rocks, water, clouds, mist, wind.

## Bake the plants

    c2 -O3 -Ilibrary library/scene/flora.c2 assets/flora.bin [pictures.ppm [tile_prefix]]      # about a minute on two cores; then tools/pack.py assets/flora.bin packs it (the renderer reads both)
