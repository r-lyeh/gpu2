# Nature: the full list

Everything a European landscape can have in it, what we have today, and how each thing earns its place in a frame. The order of work is in `PLAN-NATURE.md`.

All costs marked ~ are guesses for the Intel GPU at 320x240, to be replaced by `bench` readings. Those without a ~ were measured.

## Who decides what is drawn

Three questions, always in this order:

1. **Does the world have it now?** Season, hour, weather, place. Fireflies need a warm June night near a wood's edge. This is world state: the planner never touches it.
2. **Does the game want it?** An on/off flag per element. This is art: the planner never touches it either.
3. **Can anyone see it, and can we pay?** This is the planner's part.

### Can anyone see it: size in pixels

At 60 degrees of view and 240 lines, something `s` metres wide at `d` metres covers about `208 * s / d` pixels. An element is worth drawing from about 1.5 pixels up. That alone gives each one its reach:

| thing | size | reach at 240 lines | at 1080 lines |
|---|---|---|---|
| dew drop | 3 mm | 0.4 m | 1.9 m |
| bee, ladybird | 1 cm | 1.4 m | 6 m |
| mushroom, butterfly | 5 cm | 7 m | 31 m |
| falling leaf | 7 cm | 10 m | 44 m |
| small bird | 25 cm | 35 m | 156 m |
| deer | 1.2 m | 170 m | 750 m |

So nobody has to write "insects only when the camera is close". It follows from the size. A big card at 1080 lines sees them from 4.5 times further, by the same rule. Lights and glints (stars, fireflies, sun on dew) are the exception: they show below one pixel, so they are drawn as a point with the right total light.

### Can we pay: slots

- Each element is a **decorator** with: a size, a cost per item, a flag for "glows", the most items it may have, and where it lives (sky, air, on a plant, on the ground, in the water, on the screen).
- All decorators share one budget in ms, one dial for the planner (`decor`, 0 to 1). At 0 none of them costs anything.
- When the frame is late, the dial raises the 1.5 pixel limit first (to 3, then 6), then cuts the number of items, then stops the elements with the least pixels per ms. When there is time left it goes the other way, below 1.5 pixels if the card can.
- Items fade in and out over half a second, never pop.
- Small things on plants (dew, insects, buds) hang on **sockets**: points that the recipe writes out with the plant (tip of a leaf, heart of a flower, fork of a branch). The library says where they can be, the planner says how many are there now.
- One system for everything small that moves: a compute pass lists the visible items as `grass.comp` does for grass, one indirect draw, one atlas of small pictures baked by recipes. No simulation on the CPU: position is a formula of the time and the item's number, wind included.

An Intel frame might have 0.5 ms for all of it, an RTX 5090 frame 3 ms and 50 times the items.

## The list

State: **yes**, **part**, **no**. Cost: free (under 0.05 ms), low (under 0.3), medium (under 1), high.

### Sky

| element | state | how | reach | cost |
|---|---|---|---|---|
| Sun, dawn and dusk colours | yes | one formula | | |
| Cumulus, ice clouds | yes | volume, half rate | | |
| Overcast, storm clouds, fog from inside a cloud | part (closed grey sky with the rain) | same volume, other shape and cover | all | ~low more |
| Stars | yes | hash of the direction, about 3000 with real brightness spread and colours, twinkle low down; hidden by cloud and by haze | sky | under 0.1 ms for all of the night |
| Milky Way, a galaxy or two | yes | soft band from noise with dark lanes, in the same formula | sky | (same) |
| Moon, phases, earthshine | yes | a lit sphere in the sky at its real place; phase from the day of the month; at night it takes the sun's place as the light, so shadows and shafts come with it | sky | (same) |
| Planets | no | 3 bright steady points on the sun's path | sky | free |
| Shooting stars | yes | one line for 0.5 s, one every few minutes, more on showers' nights | sky | (same) |
| Aurora | no | a few layers of curtains marched at low resolution; rare this far south | sky | ~low |
| Rainbow, halo, sun dogs | part (rainbow with its faint second bow; no halo, no sun dogs) | angle to the point opposite the sun (`bow.glsl`), over the far land too; the spray of a fall has its own | sky | free |
| Lightning | no | a flash in the cloud's light, sometimes a bolt; sound is the game's | sky | free |
| Aircraft trails | no | long thin ice cloud | sky | free |

### Air and weather

| element | state | how | reach | cost |
|---|---|---|---|---|
| Haze with distance | yes | formula | | |
| Light shafts in woods | yes | walk through the canopy map; the grey veil that came with them goes as the sun climbs | 70 m | about 0.5 ms |
| Valley mist, mist on water at dawn | yes | layer by height, density from noise and dampness, in the shafts' pass | 2 km | about 0.2 ms |
| Rain | yes | streaks on 3 cylinders around the camera, stopped by the canopy map; far rain is haze | 15 m, then haze | 0.7 ms with the wet ground |
| Rain's traces: wet ground, puddles, rings, drops on leaves, drips from leaves | part (no drips) | wetness darkens and smooths the ground; puddles where the height map is hollow; drops on the leaves within 9 m | 40 m | in the rain's |
| Snow falling | yes | same as rain, slower, rounder | 20 m, then haze | 0.6 ms with the snow that lies |
| Snow lying | yes | the snow line comes down; on plants by how much they face up | all | (same) |
| Hail | no | rain with other numbers | 10 m | ~low |
| Wind you can see | yes | gusts as waves across a meadow, from one wind map that all plants read | all | free |
| Dust, sand, pollen in the sun | yes | points, only where the shafts are lit | 10 m | ~free |
| Seeds (dandelion, poplar fluff) | no | decorator, drifts with the wind | 8 m | ~free |
| Heat shimmer | no | bend the last picture near the ground | 200 m | ~free |

### Plants

| element | state | how | reach | cost |
|---|---|---|---|---|
| Trees, bushes, ferns | yes | recipes, 3 levels | | |
| Grass, flowers in drifts | yes (4 colours) | compute list | | |
| Flowers with a shape | yes (daisy, buttercup, poppy, bluebell, knapweed; foxgloves at the edge of the woods) | one triangle each at the place of the flat head, petals by formula (`sock.frag`); the foxglove is a recipe | 4 to 12 m | in the dew's |
| Falling leaves | yes | decorator from crowns' sockets, by season and gusts | 10 m | ~free |
| Leaves on the ground, needles, twigs, cones | yes | patches of single leaves from a recipe near, colour far | 17 m | in the trees' |
| Mushrooms | yes (fly agaric, bolete; in autumn or when it is wet) | recipe | 14 m | ~free |
| Moss, lichen, ivy | yes | on bark and fallen trunks in the bark's shader; ivy on one trunk in three | all | ~free |
| Reeds, water lilies | yes | recipes along the edge of lakes and rivers | 60 m | in the trees' |
| Dead wood, stumps, fallen trunks | yes | recipes; a trunk lies across the slope | 90 m | in the trees' |
| Crops, hedges, orchards | no | rows, same system | all | as trees |
| Seasons: spring green, blossom, autumn colours, bare trees | yes | colours by species and day; bare trees and trees in blossom are bakes of their own (`library/scene/flora.c2`) | all | no more than green ones |
| Dew, drops after rain | yes | on grass from its own list, on leaves in the leaf's shader; further out a silver sheen toward the sun | glints 9 to 12 m | 0.3 ms |
| Frost, rime | yes | whitens grass, twigs, leaf edges and ground by how much of the sky they see | all | free |
| Spider webs | yes | one triangle, the threads by formula, seen against the light; between blades, on bushes, by trunks | 5 m | in the dew's |

### Animals

| element | state | how | reach | cost |
|---|---|---|---|---|
| Fireflies | yes | glowing points with the real blink; no lamp each, only a soft glow on the grass | 60 m | ~free |
| Butterflies, dragonflies | yes | 2 to 4 triangles, wings by formula; some fly, some sit on flowers; dragonflies stand and dart along the water's edge | 7 to 20 m | ~free |
| Bees, flies, ladybirds, ants | part (bees) | on the flowers of the grass's list, now and then a turn around them | 2 m | ~free |
| Gnats dancing in the sun | yes | clouds of 40 points by the water and at the woods' edge, under a low sun | 24 m | ~free |
| Moths around lamps | no | same as butterflies, around a light | 7 m | free |
| Birds: flock in the sky, a buzzard circling, ducks on the lake | yes (the ducks are flat pictures by formula, seen from the side) | few triangles, flapping by formula | 35 to 200 m | ~free |
| Bats at dusk | yes | as birds, nervous path | 35 m | free |
| Fish: rings on the water, a shadow, a jump | part (rings) | rings in the water's normal | 90 m | free |
| Frogs, snails, lizards | no | small recipes on sockets | 7 m | free |
| Deer, sheep, foxes, squirrels | part (roe deer) | recipe `life/deer`; they graze, walk, look up and trot off (`fl__deer`) | 130 m | free |

### Water

| element | state | how | reach | cost |
|---|---|---|---|---|
| Lakes, sea waves, foam at the shore, reflections | yes | | | |
| Rivers, streams | yes (three; no fork, no slow wide river) | a course on the map, cut into the ground, water that runs along it, rafts of foam that drift on from the falls | all | about 0.4 ms at the falls, nothing measurable at the stream |
| Waterfalls, rapids | yes (falls of 1 to 2 m, and one of about 65 m in steps: `anchor cliff`) | the river's own strip, down the cliff as it is; spray and veils from 56 small sprites a fall | all | a whole frame at its foot: 3.7 ms |
| Foam round rocks and along the shore by distance; waves that turn to the shore and break | yes | distance field of the shore and of the rocks | 60 m | 0.6 ms when it fills the view |
| Moving light on the bottom | yes | one moving pattern where it is shallow | 45 m | not measured alone (the lake's frame: 8.5 ms) |
| Floating leaves, wet stones at the edge | no | decorator; wetness near the water line | 10 m | ~free |
| Ice on lakes | yes | the water's own shader: clear ice with cracks, snow blown over it, from the shore outward; rivers freeze from their banks | all | no more than the water |
| Under water | no | fog and tint, light from above | | ~low |

### Ground and rock

| element | state | how | reach | cost |
|---|---|---|---|---|
| Hills, crags, forest floor, scrub | yes | | | |
| Boulders | yes | recipe and scattering | | |
| Rock with overhangs, cracks and hollows | yes | distance field near the camera | 43 m | 1 ms when it fills the view |
| Pebbles, scree, gravel | yes | worked out in the ground's and the water's pixels, near the camera only | 20 m | not seen in the frame time |
| Paths, tracks, footprints, mud | part (paths) | painted into the ground's cache along a noise's middle line; no grass grows there | all | free |
| Caves | no | only with the distance field | | ? |
| Cliffs by the sea, dunes, beach shells | no | relief recipes, decorator | | ? |

### On the lens

| element | state | cost |
|---|---|---|
| Bloom, grain, vignette, exposure | yes | |
| Blur of near and far | yes (`lens.frag`) | ~low |
| Drops on the lens, sun flare | no; taste, so off by default | ~free |

## Order

Most picture for least time comes first.

1. ~~Night sky~~: done.
2. ~~Mist~~: done.
3. ~~The system for small things~~, with leaves, fireflies, butterflies, pollen and birds: done.
4. ~~Rain, wet ground, snow falling and lying~~: done.
5. ~~Seasons~~: done.
6. **Sockets**: the grass has them (dew, insects, webs: done). The webs on bushes and trunks are placed by the crown's size (`src/flora.c`), not by points of the recipe; buds and fruit would need those.
7. ~~Rivers~~: two of them, and ice.
8. ~~Forest floor, shaped flowers, reeds, a high waterfall, rainbow, ducks~~: done.
9. Aurora, lightning, animals that walk.
