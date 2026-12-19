# The library: things made by recipes

A recipe is a small [c2](https://github.com/r-lyeh/c2) program that builds an object from numbers and a seed. A scene is a c2 program that places recipes and bakes them into one `.glb`, which gpu2 loads like any other.

    c2 -Ilibrary library/scene/corner.c2 assets/corner.glb        # bake, about 4 s (or all of it: gpu2 --bake)
    c2 -Ilibrary library/scene/corner.c2 assets/low.glb 0.5       # the same scene with less detail
    c2 -Ilibrary library/scene/corner.c2 list                     # every recipe, its presets and values
    gpu2 assets/corner.glb                                        # or the ticket `model assets/corner.glb`

## References

`path:preset#seed{overrides}`, for instance `vegetation/tree:autumn#4{species: 'honey_locust'}`. The preset, the seed and the overrides can be left out. Values out of range are clamped and reported; an unknown preset is an error.

## What a recipe promises

- Metres, y up, the front faces +x, the foot at y = 0.
- The same reference always gives the same object. Random numbers come from keys (`key`, `rnd`, `between`), not from a running sequence, so one more branch doesn't reshuffle the others.
- Detail changes how finely a thing is drawn, not its shape. (Trees below 0.75 drop their thin twigs and draw larger sprays.)
- It names a material by its role (`paint/red`, `bark/pale`, `metal/cast_iron`) and never a colour. `core/material.c2` turns roles into textures, so another look is another table.

## Files

- `core/kit.c2`: vectors, keyed random, the mesh tools (`quad`, `box`, `tube`, `lathe`), the registry of recipes
- `core/material.c2`: the roles and the patterns behind them, made in code
- `core/glb.c2`: placing, and writing the .glb with its PNGs
- `street/`, `nature/`, `vegetation/`, `life/`: the recipes
- `scene/flora.c2`: bakes the terrain's trees, bushes, ferns and what `vegetation/floor.c2` has (dead leaves, trunks, stumps, mushrooms, foxgloves, reeds, lilies) and the deer into `assets/flora.bin`. It draws the sixteen pictures of a plant on all cores (`#pragma omp parallel for`; an older c2 does them one after the other)
- `farm/yard.c2`: walls, fences, a gate, a barn, haycocks; `farm/house.c2`: cottages, a chapel, a stone bridge, a well; `farm/ruin.c2`: a broken keep, pieces of a castle's wall, a roofless croft, rubble, standing stones; `farm/shore.c2`: a jetty, a rowing boat, a rack with nets; `vegetation/oldwood.c2`: the great fallen trunk and the hollow hulk (all part of `flora.bin`; `src/ways.c` says where they stand). `scene/hamlet.c2`, `scene/ruins.c2` and `scene/lake.c2` put the buildings side by side to look at
- `vegetation/shore.c2`: driftwood, shells, starfish, seaweed, marram grass, kelp
- `farm/ruin.c2`: also a ruined church's walls, pillars, fallen blocks
- `castle/fort.c2`: ramparts, towers, a gatehouse, a keep, a hall, timber houses, a fire tower for ships, a lighthouse, a watch tower; `farm/fire.c2`: a camp fire, a brazier; `scene/fort.c2`: all of them in a row, to look at
- `world/north.c2`: the third world, a moor with a volcano and hot springs
- `world/valley.c2`: the world gpu2 starts with, told in the order in which it came about: `c2 -Ilibrary library/world/valley.c2 assets/world.txt`
- `core/dsp.c2`, `sound/`, `scene/sounds.c2`: every sound, made from notes, noise and bubbles: `c2 -O3 -Ilibrary library/scene/sounds.c2 assets/sounds.bin`, `list` for their names, `some/folder/` for a .wav of each. Then `python3 tools/pack.py assets/sounds.bin`
- `scene/corner.c2`: a piece of street with 20 of them
- `LINKS.md`: textures, models, sounds and data by other people, with their licences

The ideas (roles, species as tables of reasons, keyed seeds, presets) come from the Python generators of the `game` project. The code is new.

## Not there yet

- In a baked `.glb`, trees stand still and have a single level of detail. (Those of `flora.bin` move and have three.)
- Recipes are baked ahead; gpu2 doesn't run them itself.
- `core/kit` has `flare` for the foot of a trunk: ribs that go on as roots. `vegetation/tree` takes `lean`, `clear` (a longer trunk), `dead` (the share of its limbs that died) and `stems`.
