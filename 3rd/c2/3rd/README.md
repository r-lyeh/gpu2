Third-party code compiled into C².

minicoro by Eduardo Bart (minicoro.h, v0.2.0): https://github.com/edubart/minicoro, public domain or
MIT No Attribution (see its end).  Coroutines for rt/coro.c2; c2.c includes it with MINICORO_IMPL.

stb_sprintf by Jeff Roberts (stb_sprintf.h, v2.00): https://github.com/nothings/stb_sprintf,
public domain or MIT (see its end), vendored at commit 6fec4c3 (Dec/2026).  The printf family of
programs; c2.c includes it with STB_SPRINTF_IMPLEMENTATION and STB_SPRINTF_STATIC, unless
C2_NO_STB_SPRINTF is defined.  One local change, marked `C²:`: a NaN prints without its sign (x86
makes -nan, ARM nan).

MIR by Vladimir Makarov, MIT license (see LICENSE): https://github.com/vnmakarov/mir

Vendored at commit 61e3b7e1dfdf2126877f08585eb39cb7a295c931 (Dec/2026): only the files C²
compiles (mir.c and mir-gen.c, plus the headers and per-target files they #include).  c2mir,
the tools and the tests are left out.  To update, copy the same files from a newer checkout.

Local changes, marked `C²:` / `c2:` in the code: mir.c and mir-gen.c start with build guards (NDEBUG,
gcc's no-tree-sra, a signed char); mir.c's scanner refuses only an overflowing constant, not a subnormal
one (`9.9999461e-41f`; upstream since Dec/2026 refused it); and square roots, `fsqrt` / `dsqrt` (mir.h,
mir.c, mir-interp.c, and every target's patterns; c2 emits them on x86-64 and aarch64, where they've run).
mir-gen.c's loop-invariant pass moves only the loop's own instructions, its value numbering tells a call's two
results apart once copied, and leaves `r = phi (r)` and `r = ext (r)` alone, mir-gen-x86_64.c passes a struct of up to 64 bytes by moves, not memcpy, and touches each page of a stack that grows on
Windows, mir-gen-aarch64.c takes more than 4095 bytes of arguments, mir-x86_64.c's interpreter
shim keeps floating point arguments on Windows, and its dead-code passes keep
volatile accesses.  As patches for upstream, with tests (not the volatile one): mir-patches/ (see PR.md).  Keep them when updating unless upstream has
the fix.  (The Windows lazy-generation stub and Apple's `va_start`, ours before, are upstream now.)  All of them, and what was sent upstream: PR.md.
