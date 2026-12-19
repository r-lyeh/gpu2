# c2: bugs met while writing the library

Checked on 2026-12-22 on Linux x64, first at `94e402c`, again at `5ebece3` and with the copies in `3rd/c2` of 22 December (the second is 1.0.4).

## Open

None known.

## The working copy of 23 December (16:20, `compiler.c`)

- Bakes the plants to the same file, byte for byte, with `-O3` and `-gg`; `-gg` finds nothing.
- The same program: 130 s, against 140 with the build of 21 December.
- `#pragma omp parallel for` on the pictures, and one waste taken out of the recipe: 38 s on two cores. The file is the same, and the older c2 still runs it (on one core).

## Fixed upstream the same night

- A nested function couldn't call a private function of its own module.
- A nested function couldn't call another nested function beside it.
- `f"{wide ? 5125 : 5123}"` needed parentheses; it no longer does.
- An unescaped quote inside `{}` in an f-string gave a misleading error; it now says what to write.

The examples were run again on `5ebece3` and pass. The corner scene baked to the same file, byte for byte, on `f63f80a` (the library has changed since, so the file has too), in 4 s instead of 11.

- An array's `count()` was hidden by a field of the same name in its element type.

With the copy in `3rd/c2` the plants bake to the same file, byte for byte, with no flag, `-g`, `-gg`, `-O2` and `-O3`, and `-gg` finds nothing wrong in the recipes. Time on one Linux core: 72 s with no flag (the build before took the same), 72 s with `-O3`, about 100 s with `-g` and with `-gg`.

The version of 25 December (`C:\prj\compiler.c`), checked with `flora.c2` without flags: byte for byte the same file again, in 69 s where the one before took about 80 s on the same machine.

The version of 25 December, 13:21, bakes the same file as well (58 s with the recipes as they were). The recipes themselves were the slow part: `open()` in `scene/flora.c2` now walks in cells of its grid, bytes become light through a table, and the tiles of `core/material.c2` are made on all cores. The plants take 19 s instead of 58 on two cores; 87 bytes of 49.6 million change, by 2 at most. The scenes corner, fort, ruins and hamlet are the same byte for byte and take 0.6 to 0.7 of the time.

## Seen once, not reproduced

A crash (SIGSEGV) in a method that used a `map(string, int)` field of a zeroed struct. Three small programs with the same shape run correctly, so the cause may have been in the library's own code. Not to be counted as a c2 bug without a repro.
