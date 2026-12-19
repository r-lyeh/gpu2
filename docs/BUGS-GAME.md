# game: bugs met while reading its generators

Checked on 2026-12-22 by running a copy of `tools/render/library`; nothing was changed in the `game` project. Only 30 of its Python files were copied, so this is not a review of the whole library.

## 1. A tree changes shape with the level of detail

`vegetation/tree/bare/_grow.py` draws all its choices from one running `rng`, and the number of draws depends on `b.lod` (branching levels, twig cards, twigs). From the first difference on, every later branch is another branch. Size of `street:old#3`, in cm, with its triangles:

| lod | x | y | z | triangles |
|---|---|---|---|---|
| low | 798 | 1281 | 1211 | 1,368 |
| mid | 1244 | 1050 | 1198 | 7,714 |
| high | 1153 | 831 | 1276 | 132,664 |

Swapping levels on such a tree would show as a jump, and its shadow would move. Every preset of `bare/small` and `bare/street` does this.

Fix: give each branch its own generator, seeded from its parent's key and its index, and draw the shape before looking at `b.lod`. `library/vegetation/tree.c2` in gpu2 works that way.

## 2. `lathe()` around y comes out inside out

`Builder.lathe` with `axis='y'`, which is the default. The same closed cylinder has a signed volume of +6.18 around x and z, and -6.18 around y: its triangles face inwards. `(u, v)` is `(0, 2)` there, which is left-handed. `(2, 0)` fixes it.

It doesn't show in a two-sided renderer. It does with back-face culling, or if the winding gives the normals.

## 3. `sweep(caps=True)` turns one end cap the wrong way

Both ends use the same vertex order, so one of the two faces inwards. Fix: reverse the fan for one of the rings.

## 4. `merge()` and `flattened()` lose things without saying so

- `Builder.merge(other)` copies triangles and parts, but not `other`'s lights, anchors or media.
- `Asset.flattened()` merges the parts' triangles and lights, but not their media: a part with smoke loses it.

If that is on purpose, a line in the docstring would do.

## 5. `Asset.bounds()` ignores the parts

An asset with a hydrant as a part 5 m away reports a box of 1 cm, the size of its own geometry. An asset made only of parts reports a single point at the origin.

## Worth a look

- `texture()` and `decal()` cache their images by reference and parameters, not by the generator's code: after editing a generator, the old image is still used until `_cache` is deleted.
- The seed includes the preset's name (`path:preset#seed`), so `tree:young#12` and `tree:mature#12` are different trees and not one tree at two ages. Fine if intended.
- Unused variables, perhaps left from an edit: `Wn` and `DI` in `building/facade/front.py`; `a`, `c` and `y_mid` in `building/house/detached.py`; `full` in `core.py`'s `lathe`.
