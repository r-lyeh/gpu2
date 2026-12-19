## Changelog

Newest first.  Proposals marked *(MR)* came from MR.

### Dec/2026

**Fixes**
- 1.0.5: `[[tagged]] union Value { double number; string text; array(Value) list; };`: a union that knows which member it holds, so it can
  own strings and arrays.  Assigning a member frees what it held, reading another one stops with a message, `switch (v) { case text: }`
  goes by member; copied, printed, saved, loaded, hashed and hot reloaded.  LANGUAGE.md, chapter 9.
- 1.0.5: an `array(T)`, `map` or `set` passed by value and grown, freed, assigned, returned or kept by the function crashed (both freed
  it).  It is an error now that says what to write: `array(T) *a`, whose methods work the same now (`a.push(x)`), or `a.copy()`.  A
  `string` or an owning struct passed by value is copied when the function changes it: `s += "!"` changed or freed the caller's.
- 1.0.5: `goto` destroys the locals and runs the `defer`s of the blocks it leaves, and works in a function with a `defer`
  (`__attribute__((cleanup))` too, in C); it leaked them, and with `defer` it was an error.  Into a block, its owning locals start empty.
- 1.0.5: a `switch` on an enum with no `default:` that misses some of its values gets a warning, in `.c2` files.
- 1.0.5: hosts that compile several scripts at once: 20% faster with four threads, 8% with one (17 plugins of an editor, -g, on Linux).  Each
  compile has its own memory for MIR (2 million allocations before, 8 thousand now: threads waited for each other in the C library's
  heap), its pages of code become writable once, not twice for each function (9,700 protection changes before, 100 now), and what
  runs once, the globals' initializers, is generated at -O1.
- 1.0.5: Windows: the machine code of a program that was replaced or deleted stayed in memory.
- 1.0.5: `[[math(fast)]]` is gone: it never did more than warn.
- 1.0.5: WebAssembly, by C: `c2 -C -b --target wasm prog.c2 > prog.c`, then emscripten (`emcc -sMEMORY64=2`).  Signatures have C's true types
  (wasm compares them at each call), `va_list` is a pointer, a float too big for an integer gives what x86 gives.  tests/wasm.py: 175 of
  tests/c2 (emscripten 3.1.6, Node); no coroutines, threads or signals yet.  CI has a job for it (tests/wasm_ci.sh), and one with the
  latest emscripten, which may fail.
- 1.0.5: loops over pointers (`while (n--) *p++ = 0;`, `while (p < e) *p++ = *q++;`) become `memset` and `memmove`, as those over an
  index did: 64 KB copied and cleared in 103 ms, 1119 before, `gcc -O2` 549; short ones aren't slower.  tests/c2/pointer_loops.c.
- 1.0.5: a value, a load too, that only one side of a branch needs is computed there, wherever that is *(MR)*: a loop that
  divides for one item in fifty, 4.8 times faster; minilua 2%.
- 1.0.5: `x < lo ? lo : x` on `float` and `double` is one instruction (`minsd`, `maxsd`; ARM64: `fcsel`), right for NaN and -0:
  clamps 2 to 3 times faster.  A loop's running maximum stays a branch: the instruction made it 3 times slower.
- 1.0.5: a function's local arrays share one register for their addresses (x86-64), and a 32-bit result used as an unsigned
  index isn't extended again: bzip2 1.6% faster (3rd/mir-patches/0016).
- 1.0.5: `make fuzz` writes loops whose counter goes on through an outer loop, loops over pointers, minimums and maximums.
- 1.0.5: the benchmarks measured again (README.md): the 19 take 57.5 s, 0.4 s of them compiling (a new column); `gcc -O2` 53.1 s.
- 1.0.5: a static function called from one place becomes that call's code up to 80 instructions, not 30: smallpt 4% faster, start-up
  2% slower.  Bigger ones gained nothing.  Loops that count down (`i--`) test once every four rounds and keep `i` in 64 bits, as
  those that count up did.  tests/c2/one_instruction.c.
- 1.0.5: `count[x]++` and `a[i] += v` are one x86 instruction, a load is part of the instruction that uses it in more cases, and
  `!(a < b)` on floats is one jump, right for NaN *(MR)*: particles 11% faster.  MIR's combiner took a register read twice for one
  written twice (3rd/mir-patches/0015).
- 1.0.5: rotations are one instruction on ARM64 too (`ror`), and `x >> n | x << (32 - n)` on both.
- 1.0.5: `for (...; i++) if (a[i]) { ... }`: a loop's short end is copied to where its test fails, so such a round is one jump, not two:
  sieve 37% faster (as gcc's -O2 now).  Not an end that reads memory (`p = p->next`: hash2 got slower).  tests/c2/loop_ends.c.
- 1.0.5: `sqrt` is the instruction alone in a program without `<errno.h>`; it was followed by a call of the C library for a NaN,
  for errno, and what lived across it went to memory: smallpt 6% faster, nbody 5%.
- 1.0.5: x86's own instructions: `x << 7 | x >> 25` (by a variable too) is one `rol`, and a branch on `x & 16` one `test`: murmur hash
  26% faster, ChaCha 21%; the benchmarks the same.  MIR has ROL, ROLS, TBEQ, TBNE... for it.  tests/c2/rotate_test.c.
- 1.0.5: two uses of memory already freed, in 1.0.4 too: the last instruction of a block could be written to where the table of operands
  was before it grew (`ir_ssa_out`): rarely, wrong code or a crash in a big function; and one read (`ir_sra`).  Found by
  ASan on minilua; `-DC2_MOVING_TABLES` moves the tables at every call: 774 programs, nothing else.
- 1.0.5: any small function defined before its call (30 instructions, branches too: `isdigit`, a getter) is inlined before c2
  optimizes, not by MIR after it, so it is optimized with the code around it; MIR still inlines tiny ones defined later.  lists 7%
  and hash2 5% faster, the rest the same; compiling 5% slower.
- 1.0.5: jump threading: `ok = a && b; if (ok)`, or an inlined predicate's `return 1`, goes straight to where its answer leads,
  not through the test.  `while (isdigit(*s))` is two compares and branches, as written by hand.  tests/c2/inline_thread.c.
- 1.0.5: MIR's optimizer is off, SSA form and all, for the functions c2's own (`ir_ssa`) did *(MR)*: MIR gets addresses
  whole (`[a + i * 8 + 16]`; it took them apart and needed its SSA form to put them together again), and does what's left:
  registers and machine code.  All of minilua compiled 19% sooner (240 ms, 195).  hash2 19% faster, spectral-norm, lists, matrix 8%, the
  rest the same but fib (10% slower: shorter code, in a place the processor likes less).  Four of the MIR bugs we have
  patches for (0002, 0003, 0007, 0008) were in what's off.  Still MIR's with `-g`, computed gotos and functions of more than 30000 instructions.
- 1.0.5: `/` and `*` by a power of two are shifts in c2's own optimizer too (MIR's did it).  tests/c2/shifts.c.
- 1.0.5: an interpreter's loop (a `switch` in a loop) keeps its own variables in registers: MIR gave them to small loops
  inside a few of its cases, as if every case ran each time; a `switch`'s weight is divided between its cases now
  (3rd/mir-patches/0014).  minilua 12% faster with MIR's own compiler, 2% with c2.
- 1.0.5: constants in addresses and in chains are added up (`p += 2; p[-1]`, `(x - 1) - 1`), and a loop's unrolled rounds
  are simplified together: four loads at fixed distances, one step.  tests/c2/addresses.c.
- 1.0.5: the loops of a software renderer (a texture's noise, a ray through a cloud) against gcc -O2: 36% and 55% slower before;
  on Windows (MinGW's gcc) now 18% faster and 8% slower, on Linux 32% and 22% slower.  minilua is 19% faster, smallpt 11%, matrix 8%
  slower, the rest within 3%.  What did it:
  - `x >= 0 && y >= 0 && x < N`: a branch whose answer a later one of the chain asks again goes straight to the end *(MR)*.
  - `floor`, `ceil`, `trunc` and their `f` ones are one instruction (x86-64 with SSE4.1, asked at run time, and ARM64); the
    library is called with `-g`, so that its name is in a call stack.  tests/c2/round_insn.c.
  - Float and double constants on x86-64 are read from memory where they're used, not kept in registers for the whole
    function.  tests/c2/fp_constants.c.
  - In MIR: splitting a register's life is counted in executions (3rd/mir-patches/0019), a float used between calls isn't
    joined with one that lives across them (which would be in memory), loops start at a multiple of 16 bytes.
- 1.0.5: as wasm, `div()` and `ldiv()` trapped ("function signature mismatch").  tests/c2/struct_div.c.
- `-DNO_MIR` (c2 without its JIT) builds again.  `__C2C__` is `105` (1.0.5).
- 1.0.4: `#pragma omp parallel for` runs a loop on all cores *(MR)*, in C and C², always on: no flag (`-fopenmp` and
  `#include <omp.h>` are accepted, and change nothing; `_OPENMP` isn't defined).  Clauses: `private`, `firstprivate`,
  `lastprivate`, `reduction` (`+ - * & | ^ && || min max`; globals too), `num_threads`, `if`; `schedule`, `shared`,
  `default`, `collapse`... are accepted.  `critical` and `atomic` too.  C²'s own loops as well: `for (int i : 0..n)`,
  `for (auto x : xs)`, `for (auto *e : map)`.  A `throw` in the body stops the loop and goes on after it.  A loop it can't
  split (a `return` or `break` out of it...) runs as before, on one thread; `c2 -v` says why.  Same with `-g`, `-gg`, `-C`;
  on two cores spectral-norm, with its pragmas on, takes 0.23 s, not 0.44; starting a loop takes 3 microseconds.
  One thread with `-det`, `-i` and in the sandbox.  `OMP_NUM_THREADS` is obeyed.  tests/c2/omp.c, omp_more.c, omp_c2.c2.
- 1.0.4: the optimizer works on SSA form *(MR)* (`ir_ssa`; -O2, not with `-g`, `-C` or `-i`): values found again, constants
  and branches known, loads after stores, stores no one reads, code out of loops and into the branch that uses it, all in
  one place instead of six passes.  A little faster for now (particles 7%, nbody, lists and minilua 2%, most the same):
  it's the ground for the next ones (IDEAS.md).  Compiling takes 4% longer.  tests/c2/ssa.c.
- 1.0.4: arrays in loops *(MR)*: an element that isn't 1, 2, 4 or 8 bytes is walked by a pointer, not found by a
  multiplication each time (strength reduction, `ir_reduce`): `p[i].x` of 12 bytes 1.5 times faster, of 56, 1.3; `a[y * w + x]`
  and `G[y][x - 1]` computed as 64 bits, without a sign extension each round: 1.4; what doesn't change in a small loop (a row's
  address, `n - 1`) held in a register while there are some.  And a global array's `A[i]` is one memory operand again: MIR
  gave up on it (3rd/mir-patches/0011): 1.3; nbody 11% faster.  tests/c2/index_loops.c.
- 1.0.4: a test that a loop can't change (`if (flag)`, `if (mode == 2)`) is asked once, before it, and the loop made twice
  (`ir_unswitch`, *(MR)*; innermost loops of up to 60 instructions): a loop with a mode 1.7 times faster; one that clears or
  copies by a flag is a `memset` and a `memmove`.  Compiling takes what it took.  tests/c2/unswitch.c.
- 1.0.4: the result of a comparison (`n += x > t`, and `if (x > t) s += x;` without its branch) no longer waits for the
  register's old value (x86-64: 3rd/mir-patches/0012): 1.5 and 1.8 times faster.  On data a branch can guess, the
  branchless sum is still up to 2 times slower than the branch (it was 4), and up to 7 times faster when it can't.
- 1.0.4: printf is stb_sprintf 2.0's (Jeff Roberts; its new repository, 3rd/README.md).  The digits are glibc's now, ties
  to even: of 6 million random values 247000 printed differently, now 6, where glibc is the wrong one (`%g` of 1.015625 is
  1.01562, not 1.01563).  Faster: `%f` 2 times, `%.17g` 3, `%s` 2.  Wide text (`%ls`, `%lc`) is UTF-8 whatever the locale (it
  needed `setlocale`, and printed nothing without it).  Fixed: `%hhd` of 300 is 44, not 300.  Changed: `%p` prints `0x1234`, not 16
  digits, and `(nullptr)`; a null string `(null)`, not `null`.  tests/c2/printf_exact.c.
- smallpt.c2 uses `#pragma omp parallel for`, as the original does, not threads of its own: the same image.
- Benchmarks: measured again, all 19: 0.87x of the best of four gcc times (0.85x before).  `__C2C__` is `104` (1.0.4).
- 1.0.4: constant expressions in static initializers, enums and array sizes had no types (all 64 bits, signed): `static unsigned x =
  (0u - 1) / 2;` was 0, `-1 > 0u` false, `(float)0.1` not rounded, `static double d = 18446744073709551615ull;` -1.  They're
  computed in C's types now, as at run time.  And a constant 64-bit integer to `float` is rounded once.  In all versions until
  now; found by the fuzzer, then checked on 24000 random initializers against gcc.  tests/c2/const_types.c, int_to_float.c.
- The fuzzer takes 0 and -0 as the same: gcc makes `0 - (double)x` -0.
- 1.0.4: wrong code at -O2 for a call that takes a struct by value on the stack and returns another, when registers are short:
  the callee read the wrong bytes (MIR moved an alloca over the argument: 3rd/mir-patches/0001).  In all versions until now;
  found by the fuzzer.  tests/c2/struct_arg_alloca.c.
- 1.0.4: with `-g`, the compiler could crash on a call with a struct by value after a test of a constant (`if (11 ? f(s) : x)`):
  MIR lost the order of its instructions (3rd/mir-patches/0006).  Found by the fuzzer.  tests/c2/struct_arg_block.c.
- Tests: `NAME.skip-macos-x64` (`-linux-arm64`...) skips a test on one system and processor: algo-c/fft on Intel Macs, whose
  `sin()` differs from Linux's in the last bit, and so the sign of a zero *(MR)*.
- 1.0.4: Windows: a function with more than a page of locals (4 KB), or a variable-length array, could crash when nothing had
  used that much stack before: Windows grows a stack one page at a time, and MIR's code jumped over it.  Each page is
  touched now, as C compilers do (3rd/mir-patches/0005).  Seen on the CI, in tests/c2/vla_exits.c.  tests/c2/big_frames.c.
- 1.0.4: ARM64: a call with more than 4095 bytes of arguments by value was an internal error with `-g` ("fatal failure in
  matching insn", 3rd/mir-patches/0010).  Seen on macOS *(MR)*.
- 1.0.4: macOS: system headers (`<pthread.h>`, `<sys/mman.h>`...) are found in the SDK of Xcode or of its command line tools,
  the one `xcode-select` chose, or `$SDKROOT`: macOS has no /usr/include *(MR)*.  What C² has its own version of
  (`<unistd.h>`, `<sys/stat.h>`) stays C²'s.  And a warning when building c2 is gone.
- 1.0.4: the compiler crashed on, or never finished, some loops in a `switch` case that can't be reached (the fuzzer again;
  3rd/mir-patches/0008).
- 1.0.4: Linux on ARM64 is tested: under an emulator, and by the CI, which now runs on five systems *(MR)*: Linux and macOS on
  x64 and ARM64, Windows on x64; and the fuzzer in each: 100 programs a push, ten minutes a week.
- `make clean` is `make tidy` *(MR)*.  `make bench` and the README's table: gcc -O3 too *(MR)*.
- 1.0.4: `(unsigned short)c` and `(unsigned)c`, c of a smaller signed type, kept the sign: -31 stayed -31 in a wider
  integer, not 65505 (in every mode, and so in all versions until now; also without a cast: `unsigned u = c;
  long long x = u;`).  Found by the new fuzzer, as the next.  tests/c2/conversions.c: the 512 ways through three types.
- 1.0.4: the compiler could crash on a loop that is never entered (`for (i = 0; i < n; i++)` with n known to be 0): MIR freed a
  variable's value still in use.  Fixed in 3rd/mir-gen.c; 3rd/mir-patches/0007.  tests/c2/unreachable_loop.c.
- 1.0.4: two reads outside a buffer in the compiler, seen with AddressSanitizer: before a declaration made for an
  `[[allocator(...)]]`, and in `c2 -C`.  Neither was seen to do harm.
- 1.0.4: `make fuzz` writes its own programs *(MR)*, `tests/fuzzgen.py`: loops, conditions, structs by value,
  mixed types, recursion, `switch`, `goto`..., with no undefined behavior, run in eight ways against the C compiler,
  several at once; what differs is cut down to a few lines.  `--time 3600`: for an hour.  Csmith's and YARPGen's: as before.
- Benchmarks: measured again, all 19; bench.py's tables are right-aligned *(MR)*.
- 1.0.4: speed: three optimizations *(MR)*, x86-64 and arm64, not with `-i`, `-C` or (the first two) `-g`:
  loops that fill or copy an array are a `memset` or `memmove` from 64 bytes on (`ir_blockloops`; a copy onto its
  own source further on stays a loop), `if (x > t) s += x;` has no branch (`ir_nobranch`: 2.5 times faster when it can't
  be guessed), and `/` and `%` by a constant are a multiplication and a shift (`ir_divconst`, 32 bits; `%` by a
  power of two at 64 too: 3 times faster).  sieve 3.49 to 2.71 s, particles 2.40 to 2.33; the rest as they were.
  An `if` whose result makes an address stays a branch: without its guess heapsort took 3 times longer.
  tests/c2/fill_loops.c, branchless.c, div_constants.c.
- 1.0.4: what the tests of `rcc` and `tcc` found, fixed *(MR)*:
  - `__attribute__((cleanup(f)))`, `((constructor))` and `((destructor))` do what they say; `packed`, `aligned`, `alias`,
    `mode`, `vector_size`, `ifunc` and `musttail`, still ignored, are a warning in the program's own files;
  - a variable-length array gives its stack back at `break`, `continue` and `goto` (a loop with one grew the stack);
  - a call through `int (*f)()` passes what it's given (it was an internal error);
  - preprocessor: `##` in a macro without parameters, `#pragma push_macro` / `pop_macro` (`_Pragma`, `__pragma` too),
    `defined` made by a macro, an apostrophe in text `#if 0` skips;
  - new errors: a parameter's name twice (a macro's too), `static` with `extern`, two `default` in a `_Generic`;
    `static_assert`'s is on its own line; `setjmp` / `longjmp`: a warning that says what to expect.
  tests/c2/gnu_attributes.c, vla_exits.c, unprototyped.c, macro_corners.c.
- 1.0.4: Windows, `-i`: a host calling a script's function with a `float` or `double` among its first four
  arguments gave it garbage (MIR's shim kept the integer registers only) *(MR)*.  A check in tests/c2-reload; a
  patch for upstream (3rd/mir-patches/0004).
- Tests: a REPL session has four times the time limit (each line compiles; Windows, `-g`), and tcc/106_versym
  is skipped on Windows (pthread.h).
- 1.0.4: more tests, from Dmitry Stogov's repositories *(MR)*: `tests/rcc`, `tests/tcc` (TinyCC's) and `tests/cpp` (the
  preprocessor: rcc's, TinyCC's, Paul Mensonides') from github.com/dstogov/rcc, 301 of 440 run; `minilua` and
  `bzip2` in tests/benchmarks from github.com/dstogov/c-benchmarks (0.88x and 0.81x of gcc's best).  Each folder has its
  license and credits, each test not run a `NAME.skip` saying why.  Left there: gzip, oggenc, gcc (GPL,
  67 MB with their input) and rcc's vector tests (GNU C's `vector_size`).  What they found: docs/IDEAS.md.
- 1.0.4: `<signal.h>` has POSIX's signals on Linux and macOS (`SIGBUS`, `SIGPIPE`, `SIGCHLD`...), `<stdio.h>` `fdopen` (bzip2).
- 1.0.4: `smallpt.c2`, a port of Kevin Beason's path tracer *(MR)*: operators, methods, threads for OpenMP;
  the C++ version's picture, byte for byte.  It asked for the next four.
- 1.0.4: speed: structs by value *(MR)*.  `a + b * k` on a struct of three doubles was two calls, each copying
  its structs through the stack.  A small function that takes or returns a struct is now part of its caller
  (`ir_inline_leaf`: MIR stops inlining once the caller has grown by half), a struct whose address goes
  nowhere has a register for each field (`ir_sra`, `ir_forward`), and a `?:` or a condition on floats is one
  branch (`ir_fuse`).  smallpt 3.0 times faster in C (16.9 to 5.6 s; 0.79x of gcc -O2), 1.5 in C²
  (tests/benchmarks/smallpt.c, a 17th benchmark).  tests/c2/struct_values.c2.
- 1.0.4: stack: struct temporaries not in use at the same time share their place (`ir_share_slots`), with
  `-g` too: a call of smallpt's radiance() took 4.3 KB (5.1 with `-g`), now 0.4 (1.6).  1200 deep, `c2 -g`
  ran out on Windows *(MR)*.
- 1.0.4: threads have 8 MB of stack on every OS (macOS gave them 512 KB), and a stack overflow on one is
  reported, with its call stack: it ended the program in silence.  tests/c2/thread_stack.c2,
  tests/c2-debug/thread_overflow.c2.
- 1.0.4: MIR took the two results of one call (a 16-byte struct's), once copied, for one value: `p.x - p.y` was
  `p.y - p.x`.  Found by the new passes' fuzzing; fixed in 3rd/mir-gen.c, with a patch and a test for
  upstream (3rd/mir-patches/0002), which has it still.  tests/c2/two_results.c2.
- 1.0.4: a struct of up to 64 bytes goes on the stack for a call by moves, not `memcpy` (x86-64: it was 16).
- 1.0.4: `c2 -gg`, the rest *(MR)*: a NULL pointer read or written through is named (`game.c2:9: 'target' is NULL`),
  then crashes as before (SIGSEGV: `C2_guard` sees the same), a NULL function pointer called too; and in .c
  files, a signed overflow (`+ - *`, `++`, `-x`) and a shift by a negative count, or by all the bits or more,
  stop.  Not in .c2 files, nor with `-det`: there integers wrap and counts are taken mod 32 or 64, by
  definition.  tests/c2-debug/null.c2, null_call.c, overflow.c, shift.c; tests/c2/safe_rules.c2, safe_rules_c.c.
  tests/qcc/example-pi.c overflows by design: skipped in that mode.
- 1.0.4: `-g` (and `-gg`) faster: loops 1.2 to 2.3 times (array 10.4 to 4.4 s, matrix 21.3 to 13.8, heapsort 8.4
  to 6.3).  A local lived in memory, where a crash report or a debugger finds it, so each `s += a[i]` waited
  for the last one's store; now it has a register too (`ir_dbg_regs`: a read is the register, a write both, and
  after a call, which may have changed it there, it's read again), its slot is in the debug frame (one address
  for all), a bare `{` has no hook of its own, and MIR's -O2 is used (its dead-store pass dropped the frame's
  stores: they are tagged, as volatile ones are).  Not for the runtime's functions, nor one over 2500
  instructions, which stay at -O1 (MIR_func's max_opt, a C² field): compiling with `-g` takes what it took.
- 1.0.4: MIR moved an instruction from after a loop to before it, ahead of a value it needs (its loop-invariant
  pass took the users of an invariant without asking whether they're in the loop): fixed in 3rd/mir-gen.c,
  with a patch and a test for upstream (3rd/mir-patches/0003), which has it still.  Found with `-g`; no
  program without it was seen to break.
- 1.0.4: `volatile`: a read whose value isn't used (`(void)*reg;`) is kept too (MIR's dead-code passes ask).
- 1.0.4: `a.count()`, `a.push(x)`... of an `array(P)`, map or set are the container's even when P has a field of
  that name (it was "called object of type 'int *' is not a function").  tests/c2/container_field_names.c2.
- 1.0.4: `c2 -gg` (`C2_set_debug(c2, 2)`) *(MR)*: `-g`, and indexes checked: `a[i]` past an `array(T)`'s count, or
  past a C array whose length its type says, stops with the line, the index, the length and the call stack
  (`game.c2:4: index 2, but 'bag' has 2 items`).  Not a plain pointer (its length isn't known); `&a[n]` and a
  struct's last `T tail[1]` are let be.  0 to 25% over `-g`.  The whole test suite passes with it (`--modes
  safe`); tests/c2-debug/index.c2, index_c.c, tests/c2/safe_index.c2.
- Benchmarks: gcc | gcc -O1 | gcc -O2 | C² | gcc / C² *(MR)* (bench.py, make bench, cbench.bat: cl's /O1 too),
  and the README's section moved between Platforms and Tests.
- 1.0.4: nested functions: one called from another beside or around it (`int b(int x) { return a(x) * 2; }`
  after `a`), as they are in scope there (it was an implicit declaration, then a link error); and in an
  imported module, one calls the module's private functions (it was refused as if from outside).  They are
  compiled after their enclosing function, and now keep its scope and module.  tests/c2/nested_scope.c2.
- 1.0.4: f-strings: a `?:` needs no parentheses (`f"{wide ? 5125 : 5123}"`, `{n == 1 ? 10 : 20:04d}`): its ':'
  was taken for the format's.  A string's quotes not written `\"` inside `{ }` end the f-string: the error
  says so.  tests/c2/fstring_cond.c2, c2-errors/fstring_quote.c2.
- 1.0.4: speed *(MR)*: floating-point constants in a loop are made once, before it (`ir_fp_consts`: a machine
  has no float immediates, so each `x * 0.01` loaded its address, then it; the outermost loop without
  calls, as many as leave registers for its code): particles 2.80 to 2.16 s.  Counted loops unrolled four
  times test once per four rounds (`ir_counted`: near = n - 3c; the rounds left run as before): over plain
  loops, `a[i] = a[i] * k + c` 47% faster, a maximum 37%, a byte copy 25%.  Neither for `c2 -C` (the C
  compiler's own).  tests/c2/unroll_counted.c.
- 1.0.4: breakpoints cost the same however many are set *(MR)*: every line was compared with each of them;
  now a bit per line (modulo 4096) says which lines may have one.  A loop of small statements, none hit:
  20 breakpoints 200 ms to 55 ms, as with one (18 ms with -g and no hook, 13 ms without -g).
- 1.0.4: `<uchar.h>`'s conversions (`mbrtoc16`, `c32rtomb`...) are C²'s own: they were the C library's, and
  macOS's has none of them (`cannot resolve external symbol 'c32rtomb'`, on CI).  The narrow side is UTF-8
  on every OS, whatever the locale (glibc's followed `setlocale`).  tests/c2/uchar.c: halves, unfinished
  characters, bad UTF-8, the same as glibc's in a UTF-8 locale.
- 1.0.4: a `c2_rt.c` written on one OS (`c2 -b`) compiles on another: its text is macros made strings, so
  `errno`, `stderr` and `ETIMEDOUT` had become the writing machine's (`__errno_location()`, 110).
- 1.0.4: threads *(MR)*: `<threads.h>` and a real `_Thread_local`, both missing (the header was left out;
  `_Thread_local` was one copy shared by every thread).  `thrd_*`, `mtx_*` (a mutex is recursive on its own;
  a timed lock polls), `cnd_*`, `tss_*` (destructors when a thread ends), `call_once`: the host's, over
  pthreads or Win32 (declared by hand, no `<windows.h>`), the same text in the `c2 -C` runtime.  A thread
  runs the program's JIT code; `-i` (MIR's interpreter) says threads need the JIT, and `-lazy` generates the
  whole program first when it starts threads (MIR's lazy generator is one thread's).  `_Thread_local`
  (`thread_local`, `__thread`): each thread's copy is made at its first use from the variable, which keeps
  the first value; a function that uses one asks the host for this thread's copy once, at its entry
  (`__c2_tlv`, a table by address: MIR has no thread-local storage).  The runtime: each thread its own
  allocator stack (`allocator_push` on one thread isn't another's malloc; one thread: malloc reads no
  thread-local), the allocators' counters and slots under a lock from the first `thrd_create`, try/throw and
  coroutines per thread in `-C` too (they were in c2 already).  A look-ahead past a declaration could make
  the next one's `_Thread_local` (or `inline`) its own: the lexer's snapshots keep them now.
  tests/c2/threads.c (the same output as gcc's), threads_rt.c2.
- 1.0.4: atomics *(MR)*: `_Atomic` (a qualifier, `_Atomic int n`, and a type, `_Atomic(int *)`) and
  `<stdatomic.h>`, both of which were missing (`_Atomic` didn't parse; the header was left out).  An
  atomic object's loads, stores, `++`/`--` and `op=` are calls of `__c2_atomic`, the host's (c2_rt's for
  -C), which does them with the C compiler's atomics (`__atomic_*`, MSVC's `_Interlocked*`): `+= -= &= |=
  ^=` and `++`/`--` of integers and pointers are one fetch_op, the rest (`*=`, `<<=`, floats) a
  compare-exchange loop.  The header: the `atomic_*` types, `atomic_load`/`store`/`exchange`/
  `fetch_add`... (and `_explicit`), `atomic_compare_exchange_strong`/`weak`, `atomic_flag`, fences.
  Every order is seq_cst; objects of 1, 2, 4 or 8 bytes (an `_Atomic` struct's members are plain); a
  register local stays plain (no other thread sees it).  Error messages print `volatile` and `_Atomic`
  (a volatile type printed as `const`).  tests/c2/atomic.c, the same output as gcc's.
- Benchmarks: a plain `gcc` column (no -O2) beside `gcc -O2` *(MR)*: C² | gcc | gcc -O2 | gcc / C², where
  the ratio takes the better gcc time (tests/bench.py: the fastest `--cc` compiler; make bench adds `cc`,
  cbench.bat `cl`, which also finds cl and clang-cl again: it tested for them with `>/dev/null`).
- 1.0.4: `volatile` works *(MR)*.  It was ignored, as a word (the lexer dropped it), so its reads and
  writes were ordinary ones: `*p + *p` through a `volatile int *p` read once, at -O2 by MIR's optimizer
  (always) and now by C²'s too, and a spin on a flag set by a signal handler or another thread could
  read a stale value.  Now a qualifier, beside `const` (a type level's `cq`: 1 const, 2 volatile), through
  pointers (`int * volatile`), typedefs, casts, members of a volatile struct; its loads and stores are
  marked in C²'s IR (no common subexpression, not moved out of a loop, a read kept unread), each with a
  MIR nonalias tag of its own (`i32:(p)::__c2v7`), and MIR's GVN no longer takes memory with different
  aliases for one expression (a C² change to mir-gen.c, beside mem_expr_eq's own); c2 -C writes them as
  `volatile`.  Left (done since, above): MIR's dead-code pass may still drop a volatile read whose value isn't used
  (`(void)*reg;`).  tests/c2/volatile.c (shape: two reads, the flag read each time round; a signal
  handler's flag).
- The README checked against what c2 does *(MR)*: inheritance in "What C² adds" and the comparison
  table (virtual functions still not); `u"..."` / `U"..."` moved to supported (they came with the new
  suites); `<uchar.h>` built in (`char16_t`, `char32_t`, C23's `char8_t`, the C library's `mbrtoc16`...
  declared; it was listed but empty: `char16_t` was undeclared), tests/c2/uchar.c; GNU's `?:`, case
  ranges, `__INCLUDE_LEVEL__`... listed; `_Thread_local`: one copy shared by every thread (it said
  "scripts are single-threaded", no longer so); threads in Limitations; a hello world's 16 ms is 11.
- `__C2C__` is `103` (1.0.3).
- The two MIR changes made ready for upstream *(MR)*: 3rd/mir-patches/, patches on MIR's master with a
  test each (the scanner's subnormal constants: mir-tests/scan-number-test.c; FSQRT/DSQRT:
  c-tests/mir/sqrt.mir), and the square roots on MIR's other three targets too (ppc64 `fsqrts`/`fsqrt`,
  riscv64 `fsqrt.s`/`.d`, s390x `sqebr`/`sqdbr`: encodings checked against llvm-mc) and in its mir2c.
- MIR updated to its Dec/2026 version (61e3b7e, from Oct/2026's dc2c763): 57 commits, among them our
  two patches, now upstream (the Windows lazy-generation stub, Apple's `va_start`), another Windows lazy
  fix (blocks entered by falling through), aarch64 branches more than 1 MB away, and fixes for ppc64,
  riscv64 and s390x.  Its new text scanner refused subnormal float constants ("numeric constant out of
  range" for `9.9999461e-41f`, c2 -T on tests/c2/mathf.c2): patched to refuse only an overflow (a pull
  request to send: 3rd/PR.md).  Every suite in every mode passes; the benchmarks are unchanged.  MIR's `ret a, a`
  (c2's IR passes keep from making one) doesn't reproduce in a small program on either version, so the
  guards stay.  The ASan reports "in MIR's interpreter" (`eval`, `interp_arr_varg`) aren't MIR's: the
  interpreter runs the program's own code, and that is runtime/heap.c2's `heap_owner` reading the word
  in front of a C library block (p[-1], to tell its own blocks from libc's), as designed; under the JIT
  ASan doesn't see the program's loads.  Both MIR versions report the same.
- Runtime paths in c2 -C's output: `__FILE__LINE__` and a stale array's report wrote the
  runtime's folder (`/tmp/rb/runtime/serial.c2:925`), so tests/cross_check's refs differed on every other
  machine; now `runtime/serial.c2:925`.
- A UTF-8 BOM (EF BB BF, as editors on Windows write) at the start of a .c / .c2 / header file was an
  error ("unexpected character"): now skipped, in every file the preprocessor reads (one anywhere else is
  still an error, as in other compilers).  tests/c2/bom.c2 and its header inc/bom.h start with one.
- Linux CI (ubuntu-26.04's gcc) refused c2.h: seven thread-locals were declared twice (`static C2_TLS int
  dbg_on;` above, again where they're used: "redefinition of 'dbg_on'"; older gccs, clang and MSVC took
  it as C's tentative definitions).  Each is declared once now (tgt_win, c_lines_on, sandbox_on, dbg_on,
  unit_text_lo/hi, running_on, hostfn_on).
- A program compiled on one thread and run on another lost its call stack (found by Replay², which
  compiles a world's systems on worker threads).  The scripts reached three of the host's thread-locals,
  `__c2_dbg_top`, `__c2_dbg_hook` and `__c2_throwing`, through addresses bound at link time: the compiling
  thread's.  Run on thread B, the frames went into thread A's slot (C2_backtrace on B: empty), B's hook
  was never heard, a throw on B didn't unwind (A's flag was read), and once A had ended
  (`C2_thread_end()`, or it exited) every call wrote into freed memory.  Now: under C2_set_debug a function
  asks `__c2_tls()` for the running thread's slots once, at its entry (-g: ~20% slower on a call-only
  recursion); after a call that may throw, a script reads `__c2_throwing_any` (how many threads have a
  throw going: one load and a branch, as before) and only when it isn't 0 asks `__c2_throwing_now()`
  for its own thread's (a fib that may throw: 0.50 to 0.62 s, the slow path's call costing registers;
  fetching the slot at each entry instead: 0.76 s).  The -C runtime has the same names.
  c2-reload's threads: a debug program compiled on a thread that then ends, run here: its call stack,
  a throw that leaves at once, the hook (3 checks, failing before; 389 in all).  ASan clean but for
  reports in MIR's interpreter (`interp_arr_varg`, `eval`: there before).

**The language**
- Inheritance *(MR)*: a struct whose first member is a struct named `super` inherits it.  What the
  struct hasn't itself it takes from its super: fields (`s.balance` is `s.super.balance`), methods
  (`s.deposit(1)` is `Account_deposit(&s.super, 1)`, found as T_f, overloaded or a private struct's) and
  designators (`{.owner = "ana"}`), down a chain of supers (Square, Rect, Shape).  The struct's own come
  first (a member, or a `Savings_kind` of its own hides Account's; `s.super.kind()` reaches it).
  `Savings("ana", 100, 0.05)` already filled super's fields first (an initializer's braces left out),
  and a `Savings *` already passed for an `Account *`.  Only a first member, only in .c2 files: elsewhere
  `super` is an ordinary name.  LANGUAGE.md, "Inheriting a struct: `super`"; tests/c2/inherit.c2,
  c2-errors' super_not_first and super_no_member.  (`super` rather than `class`: it reads as what it is,
  the part this struct extends, as in Java, Python or JS, and `class` is a C++ keyword, so a .h2 using it
  couldn't be read by C++.)
- A method taking its struct by value, called through a pointer: `p.len()` with `Vec *p` and
  `float Vec_len(Vec v)` is `Vec_len(*p)` (an error before: "cannot convert"), as `v.grow()` already
  passed `&v` to `Vec_grow(Vec *)`.  Through `->`, `const` pointers and a `super` too.  tests/c2/inherit.c2.
- 1.0.3, step 3 (the code): three more IR passes *(MR)*.  (1) Common subexpressions in a block
  (`ir_cse`): an instruction computing what an earlier one in the block did (same operands, none
  written since; a load, no store or call since) gives its uses to the earlier one's temporary
  (`ext32 k` twice in matrix's loop, one).  A `ret`'s values are left alone: MIR's `ret a, a` (a
  function returning two values, both the same register) gave wrong results (tests/c2/tuples.c2 found
  it; copy propagation keeps from making one too).  (2) Dead code (`ir_dce`): computations nobody reads,
  branches to where the code goes anyway.  (3) A loop's int counter kept 64-bit (`ir_widen`): in an
  innermost loop, a counter only stepped by a constant, widened to index and compared is replaced
  there by a 64-bit one, set before the loop (`for (k < n) ... a[k]`: no `ext32 k` each time round;
  as C compilers do, k's overflow undefined).  Not when k is read after the loop, used otherwise, or
  compared with what the loop changes; nor in outer loops (their counter held through the inner loop:
  matrix 50% slower).  matrix 3.70 to 2.93 s (0.72x of gcc -O2 to 0.85x); the 16 benchmarks 0.83x.
  tests/c2/widen.c2: each guard turned off fails it.  The pass for repeated stale checks
  (`__c2_cread_`) was looked at again and left: a container's check sits behind its null test (`a ?
  check : 0`), so a second one isn't reached only through the first, and telling that apart needs
  facts along paths (a is not null here) the IR doesn't keep; and indexing has none.
- Two more IR passes, at -O2 (c2's default) and up.  (1) Small innermost loops unrolled (`ir_unroll`):
  a body of up to 12 instructions without calls runs four times per jump back, each copy but the last
  leaving the loop when its condition fails, as `[[unroll(4)]]` does (sieve 3.78 to 3.17 s, 0.49x of
  gcc -O2 to 0.59x).  (2) A recursive function's call to itself compiled into it (`ir_inline_self`):
  after c2's own accumulator (`return fib(n - 2) + fib(n - 1)` was already a loop around one call), the
  call left becomes the function's code, three levels deep for one call, one level for two (fib 1.54 to
  1.04 s, 0.35x of gcc -O2 to 0.52x; gcc copies recursion the same way).  Small functions only (40
  instructions), scalars in and out, nothing kept in the frame, not under -g.  tests/c2/unroll_auto.c2,
  selfinline.c2 (ack, gcd, binomials, a void, a double, a pointer walk: as gcc's; each pass turned
  off fails its shape).  A new shape line, `f over N instructions`.
- c2 -C's output says to build it with `-O3` (gcc, clang) or `/O2` (MSVC), and so do the README and the
  book: measured on the 16 benchmarks, its C built with gcc -O2 runs at 0.84x of gcc on the original
  source, about c2's JIT; heapsort 2x slower at -O2 (its goto-shaped branches).  Built with -O3: 0.97x
  of gcc -O2 (heapsort, hash2, matrix ahead of it).  tests/cross_check's refs written again (the new line).
- `sqrt` and `sqrtf` as one instruction: MIR had no square root, so each was a call, with every
  floating point register saved around it.  A C² addition to MIR: `dsqrt` and `fsqrt` (x86-64
  `sqrtsd` / `sqrtss`, aarch64 `fsqrt`; the interpreter: the C library's), and c2 uses them for a call
  to the C library's sqrt (also under [[math(...)]]), on x86-64 and aarch64, but for c2 -C.  Exact, as
  the library's; a negative argument (a NaN out) still calls it, for errno, as gcc does.  nbody 4.19 to
  2.73 s (0.55x of gcc -O2 to 0.83x); the 16 benchmarks 0.85x to 0.86x.  tests/c2/sqrt_insn.c2 (zeros,
  subnormals, infinity, EDOM; every mode); a new shape line, `f has at least N op`.  3rd/PR.md: the MIR
  patch, to send once the other targets have it.  `c2 -O`'s help: the level is C²'s passes' too.
- Common subexpressions and globals: a global's address is computed once in a block (not across a call:
  kept in a register through one, it cost nbody 10%), and a store into one global keeps what was loaded
  from another, whatever the index (distinct objects, as C compilers know): nbody's `mass[j]`, three
  loads, is one (4.17 to 4.08 s).  A store into the same global, or through a pointer, still reloads.
  tests/c2/cse_globals.c2.  Tried and dropped: keeping a global's address in a register through a loop
  (sieve 7% and nbody 11% slower: MIR's code was shorter, `lea` + store instead of `movabs` + add +
  store, but slower, and nbody's sqrt call then saves and restores them).

**Tests**
- The CI on macOS (Apple Silicon: the new `fsqrt` ran there, its results right): tests/c2/sqrt_insn.c2
  expects `EDOM` after `sqrt(-1)` only where the C library sets errno (macOS's doesn't: its
  `math_errhandling` is exceptions only); skipped there, lacc's variadic-macro (`puts()` returns another
  count) and algo-c's cfint (macOS's `tan()` differs in the last bit).  Linux and Windows: all passed.
- Windows' run of the new suites *(MR)*: `<alloca.h>` is built in (Windows has none; alloca is c2's
  own); `NAME.skip-MODE` (any mode, test.py: `.skip-debug`, `.skip-interp`); skipped there: qcc's
  example-fibo under `-g` (a billion calls), lacc's variadic-macro on Windows (MSVC's `puts` returns 0,
  glibc's the count), algo-c's fft on Windows (MSVC's `sin`/`cos`: a `-0.000`).
- Four more C suites, and lacc's whole *(MR)*: `tests/8cc` (rui314/8cc's tests, each a `testmain()` with
  its own checks), `tests/qcc` (maekawatoshiki/qcc's tests and examples), `tests/picoc` (jpoirier/picoc's
  tests that are C), `tests/algo-c` (okumuralab/algo-c: Okumura's algorithms book, 120 programs), and
  lacc's c99/, c11/, extensions/, linker/ and the c89 ones left out before (266 in all).  The files are
  theirs, unedited; what GCC printed and returned on Linux is each one's `.expect` / `.expectrc`, and a
  `NAME.skip` says why one isn't run (`.skip-windows`, `.skip-macos`: another C library's `rand()`,
  `long`'s size).  test.py: `NAME.skip-interp`, for a third-party test past the interpreter's patience.
  What they found, fixed:
  - a program's other file with main in it (`c2 test.c testmain.c`): "no main function" (a file of the
    program's functions are compiled when used, and main never is);
  - `_Bool b = (bool)127;` as a global was 127, `bool h = 0.5;` 0: a _Bool constant is 0 or 1;
  - a union initializer switching member (`{.f = 2.5, .i = 3}`, `{42, .v.f = 2.71}`): the other
    member's bytes stayed; they start from zero now, as in GCC;
  - `union { int : 3; char c; }` was 4 bytes: an unnamed bit-field in a union takes its bits only, and
    no alignment (SysV, GCC: 1);
  - printf's `%.*Lg`, `%.20Lf` (a precision past 15: the system's printf, for exact digits) passed the
    `L` on: the system's read an 80-bit long double that c2 never passed (nan, garbage);
  - `#import "x.h"` in a C file: GCC's, an #include once (it was an error: "#import needs a .c2 file");
  - u"..." and U"..." strings, u'x' and U'x' characters (C11's char16_t, char32_t): undeclared `u`;
    `"ab" u8"c"` concatenated; `u8 ## "abc"` pasted;
  - `int x = {{3}};` (more braces around a scalar, GCC's: warned) and `static int s = {3};` in a
    function: "expression expected";
  - an unknown escape (`"\ "`) in a C file: a warning and the character, as GCC, Clang and MSVC do (an
    error still in .c2);
  - `void main()` exits with 0 (it was what main left in a register);
  - GCC's `c ?: b`, `case 1 ... 5:`, `__INCLUDE_LEVEL__`, `__BASE_FILE__`, `__TIMESTAMP__`,
    `__signed__`, `__const`; `fileno` in <stdio.h>; <float.h>'s `FLT_ROUNDS`, `*_MAX_10_EXP`,
    `*_MIN_10_EXP`, `*_DECIMAL_DIG`, `*_HAS_SUBNORM`.

**Packages**
- Package topics renamed: `c2-stable` is `c2-package`, `c2-dev` is `c2-package-dev` (the folders stay
  `stable/` and `dev/`).  A package's repository needs the new topic in its *About* settings to be found
  by `c2 pkg dir` and installed by `c2 pkg add` / `#import "https://..."`.
- Package folders renamed *(MR)*: `stable/` is `pkg/`, `dev/` is `pkg/dev/` (next to c2, or under
  `$C2_PKG_DIR`): `#import "pkg/vec2"`, `#import "pkg/dev/noise"`.  So `dev` can't be a package's name
  (`c2 pkg add someone/dev` and `c2 pkg new dev` say so, in any case).  Packages installed before stay in
  the old folders, unseen: `c2 pkg add` them again (or move stable/* into pkg/, dev/* into pkg/dev/).
  tests/pkg_local.py: the new folders, `dev` refused (32 checks).

**Tour**
- `28_inheritance.c2` *(MR)*: a `super` chain (Square, Rect, Shape), a method of its own hiding its
  super's, one reached through `super`, a `Square *` passed as a `Shape *`.  It sits after
  27_methods; the demos from 28 on move up by one (`renumber_tour.bat`; 72_generics is the last), and
  the references to them follow (the docs', the demos', tests/cross_check's DEMOS and refs, which are
  regenerated too: the new IR passes changed what -C writes).  Two old pointers, "demo 58" and "demo 43",
  now name 63_embedding.c and 48_reflection.
- The demos lose their `demo_` prefix: `tour/01_no_includes.c2` ... `tour/71_generics.c2` (`make tour`,
  Make.bat, tour/README.md and tour/sort.py glob `NN_*`; the docs' and the demos' own references
  follow).  tests/cross_check/'s list and refs had gone stale with an earlier renumbering
  (`demo_45_serialization`, `demo_64_units`: no such files): now 01, 09, 36, 48, 67, refs written again.

**The language**
- 1.0.3, step 3 (the code): the IR's second pass, copy propagation *(MR)*.  c2 computes into a temporary
  and copies it on (`adds _t12, val, _t11; mov val, _t12`), or copies into one to use it at once (`mov
  _t13, k; adds _t14, _t13, 1`); when the temporary is written once and read once in the function and
  the two are next to each other, the copy goes (`adds val, val, _t11`; `k++` is `adds k, k, 1`).  A
  loop's `-S` is much shorter (matrix's inner loop 13 to 10 instructions; `for (k < n) s += k`, 3); the
  machine code barely changes (MIR's register allocator already joined most of those), so it's for
  reading `-S` and for the passes after it.  tests/c2/copyprop.c2: copies that must stay (an old value
  read twice, a swap, values made two ways); shape lines in licm.c2 retuned to the shorter loops.
- 1.0.3, step 3 (the code): our own IR *(MR)*.  A function's code is no longer sent to MIR as it's made:
  it's kept (`IrIns`: an instruction's code and operands, a label, text mode's `local`s), and goes out
  at the function's end (`ir_flush`), the same for MIR's API and its text, so passes can run over the
  whole function in between.  Its first: loop-invariant code motion (`ir_licm`).  A loop is found from
  the shape c2 gives it (a label, the last branch back to it, nothing outside jumping in); what it
  computes the same way each time round and is worth a register (a load, a multiply, a division, a
  conversion, floating point, and the widenings and addresses those need) goes before it, once.  A
  load or a division only on the way every time round takes (before the loop's first branch: they may
  trap); a load only when the loop stores nothing and calls nothing, and never from a global (c2
  ignores `volatile`: a loop waiting on a flag must read it each time).  Only a temporary written once
  in the function moves.  matrix 4.45 to 3.70 s (0.57x of gcc -O2 to 0.72x), heapsort 6.78 to 5.70 s
  (now ahead of gcc); the 16 benchmarks 0.79x to 0.82x.  Tried first and dropped: moving every
  invariant (each global's address too): nbody 15% slower, its seven arrays' addresses held in
  registers.  -O0 runs no pass.  tests/c2/licm.c2: a case for each guard (a store, a call, a test
  before the load, a goto in, a global, a value made two ways), each turned off fails it; new shape
  lines, `f's inner loop under N instructions` and `... has at least N instructions`.
- 1.0.3, step 3 (the code), more *(MR)*: a `while`'s condition keeps its containers' reads the same
  way as a `for`'s (the top's read reused at the bottom when the body can't have changed it; one set
  of helpers, `loop_memo_*`, for both).  A for-each over a container checks it for staleness once:
  its count, read just after, no longer checks again (`sum_each` 56 to 44 MIR instructions, one
  `__c2_cread_`; shape_basics.c2 says so).  A recursion turned into a loop with an accumulator
  (`return f(n - 1) + n`) no longer adds the accumulator's identity first (`0 + n`: an `add 0` in
  fib's loop; fib 1.64 to 1.54 s).  Tried and dropped, as measured: loading a global's address once
  per function (sieve 4% faster, nbody 13% slower: seven arrays held in registers the whole
  function), and `inline` functions called with MIR's `inline` call (inlined up to 200 instructions,
  not 50: slower, 1.53 to 1.90 s on a call-heavy loop).  loop_memo.c2: two `while` cases.
- 1.0.3, step 3 (the code) *(MR)*: a for's condition that reads a container (`i < a.count()`) reads it
  once, at the top: the copy at the bottom reuses that when the body and the increment can't have
  changed it.  What the body's code does is watched as it's made (`emit_watched`, both back ends): a
  call, a store to memory other than the container's own elements (`a[i] = x` is fine), a write to the
  variable, a label a `goto` or an enclosing switch's `case` may come in by: any of these, and the
  bottom reads it again, as before.  Not when the condition has `&&`, `||` or `?:` (the top may not
  have read it).  The stale check and the header's count left the loop: `sum` over an `array(int)` 53
  to 36 MIR instructions, its loop 167 to 124 ms (a plain `int *` loop: 101).  tests/c2/loop_memo.c2:
  each way the count may change, or the top be skipped, checked by its result or (a `goto` in, which a
  result can't show) by a new shape line, `f calls g at least N times`; each guard turned off fails it.
  Fixed on the way: a .c2 file whose first code is a runtime macro (`array(int) xs;` after `#import`)
  crashed the compiler when it started from the runtime's snapshot (the token before it: none); a
  `goto` past a block's start warned about the compiler's own hidden names (`__c2_recv23`).
- 1.0.3, step 3 begun (the code) *(MR)*: a container's method that only reads it (`a.count()`, `pop`,
  `last`: its runtime macro neither takes `&(a)` nor assigns `a`) no longer puts the container in memory:
  the variable stays in a register, and the call reads a copy.  Before, any `name.method(` in a function
  put `name` in memory (a struct's method may take its address), so a loop `for (i < a.count())` read `a`
  from memory each time and MIR could keep nothing in registers: `sum` over an `array(int)` 64 to 53
  MIR instructions, no `alloca` (shape_basics.c2 keeps it: `sum has at most 0 alloca`, a new shape
  line); a loop's time 184 to 167 ms (a plain `int *` loop: 107).  Fixed on the way: `let (a, s) = f()`
  moving an array or string into its names took their addresses in generated text the address scan
  never saw (it worked because `.count()` happened to put them in memory).
- Tests of the code's shape *(MR)*: a test file's `// shape:` lines say what its code must look like,
  checked once against `c2 -S` (MIR): `fib under 20 instructions`, `sum calls __c2_cread_ at most 2 times`,
  `sum doesn't call __c2_cread_`; a change that makes code bigger or slower fails a test instead of a
  timeout later (runtime_2611's `main` was once 59,594 instructions: now 2,721, kept under 3,300).
  tests/c2/shape_basics.c2: recursion, a loop over an array and its stale-container checks, a for-each,
  strings made in a loop, a defer with early returns.
- The self-test at build time *(MR)*: what MIR needs is in its two files, at the top (3rd/mir.c,
  3rd/mir-gen.c), whatever the build line says: NDEBUG (its internal checks trip on valid code), gcc's
  tree-sra off (`#pragma GCC optimize`: gcc's SRA passes made 497 changes in mir.c, none with it), and a
  signed char (`#error` with what to add otherwise, -fsigned-char).  So the run-time self-test no
  longer runs before each process's first compile, nor at each start of `c2`: `c2 --self-test`,
  `C2_self_test()` and the tests run it.  The build line needs no -fno-tree-sra.  Hello world 63M to
  59M instructions, 16 ms to 11 ms.
- 1.0.3, threads *(MR)*: several threads may compile at once, each its own instances, and a program
  compiled on one may run on another.  The compiler's state is each thread's: what's small is
  thread-local (`C2_TLS`: `_Thread_local`, MSVC's `__declspec(thread)`); what's big (the parser's
  structs, the tables, the throw graph: ~7 MB) is made at a thread's first `C2_new` or compile, through a
  thread-local pointer (so a host's other threads pay nothing).  The runtime's snapshot is each
  thread's too.  What runs scripts is each thread's (try/throw, coroutines, the debug frames, exit
  codes).  Once a process: the self-test (the others wait for it).  Fixed for it: `localtime` and
  `strtok` (shared buffers) in the compiler.  New: `C2_thread_end()`, a thread's memory given back
  (~35 MB after compiling scripts with the runtime).  Checked with ThreadSanitizer; the cost on one
  thread: ~1% more instructions, no measurable time.  Tests: tests/c2-reload's threads section (5
  threads compiling and running, the runtime whole and on demand, programs run on another thread than
  their compile's, C2_thread_end): 68 checks.
- 1.0.3, step 4 *(MR)*, the parse: a deferred function's body (most of the runtime: a module's
  functions, a header's static and inline ones, the [[weak]] ones) is skipped in the text, by its
  braces (strings, character constants, 1'000's digit separator, # line markers kept up), instead of
  reading each of its tokens to find its end; anything unusual (an unended string) reads them as
  before, with the same errors.  And with the runtime on demand (the `c2` tool, `C2_runtime(c2, 2)`),
  a [[weak]] default (`malloc`, `calloc`, `strdup`, `__on_oom`...) is compiled only when the program
  uses it, with what it reaches (the heap's machinery, for hello world); a host's default keeps them
  all (its `C2_get(c2, "free")`).  Hello world 85M to 63M instructions (-26%); a host's 6 compiles
  0.96G to 0.91G.  The test suite: 416 s to 378 s.
- 1.0.3, names *(MR)*: the cost of names, measured and cut.  The lexer's words (keywords, the ones read
  and ignored, the preprocessor's markers) are one table by hash: an identifier is one look, a keyword
  one compare (it was ~15: the ignored ones' list, the markers one by one, then the keywords); an
  attribute's word is compared from its first letter before strncmp (~40 calls each before).  The
  compiler's 120 name copies, `snprintf(dst, n, "%s", src)`, are a plain copy (str_copy: the same
  result, no formatting); a module's private names are built by hand.  A host's 6 compiles: 1.06G to
  0.96G instructions (-9%); `c2` hello world 96M to 85M (-12%).  What's left of names: ~6% (compares
  ~3%, the other formats ~3%).
- 1.0.3, step 4 *(MR)*: the runtime's snapshot.  A .c2 compile with the whole runtime (a host's: the
  default there) preprocesses the built-in prelude, libm and the runtime apart from the program, as
  text, pre-scans that, and keeps the state there (macros, files, modules, the lexer's, the pre-scan's
  names, overloads and throw graph) in memory of its own, which no compile frees or changes.  Later
  compiles in the process with the same key (the runtime's folder, the main file's, the flags, -D, -I,
  the prelude: what that part depends on) start from a copy and preprocess and pre-scan only the
  program: a host's later compiles take ~27% fewer instructions (6 compiles of two small scripts:
  1.45G to 1.06G; 24-31 ms to 17-21 ms each).  Parsing still reads the runtime (what its declarations
  mean depends on the program: weak functions replaced, hooks).  One snapshot a process; a new key
  replaces it.  Tests: `--modes snap` (`c2 --twice`, hidden: another instance compiles first, as a
  host's, then the program from the snapshot), all suites pass.
- 1.0.3, step 4 *(MR)*: the runtime on demand.  The `c2` tool reads runtime.c2's map, reflect, hash,
  intern, doc and serial only when the program uses them: its own files (not the system's) name
  something they export (read from their `[[export]]`s and `#export`s, once a process), or the compiler
  needs one (a struct or enum in an f-string, `e.name()`, `x.reflect()`).  A file read after the runtime
  naming one, or the compiler's need, starts the compile again with it; an error while some were left
  out compiles once more with all of them, and only that compile's messages show (a warning: once).  So
  every program compiles as before: a hello world takes 96M instructions instead of 220M, 16 ms instead
  of 46 ms.  Hosts keep the whole runtime by default (what they ask after the compile, `C2_reflected`,
  `C2_eval`, isn't known before it); `C2_runtime(c2, 2)` asks for this.  The REPL keeps it all too.
  Fixed on the way: serial.c2 used hash.c2's `value_equal` without importing it.  Test: runtime_lazy.c2.
- Fixed: a program with more than 8 allocators of its own (`arena_allocator`, `allocator_new`) had slots 8
  and up call the wrong slot, or crash: the slots' functions are named in octal (`heap_t10`, slot 8) and
  called their slot as the decimal number.  Test: all 63 slots, each one's blocks its own.
- 1.0.3, step 4 begun *(MR)*: a .c2 program without allocators of its own no longer compiles the 63
  functions behind them (runtime/heap.c2 takes their addresses only when `allocator_new` first runs; a
  host's allocator, `C2_set_allocator`, gets slot 1 directly): a hello world takes 12% fewer instructions
  (250M to 220M).  Measured on the way: of those 220M, the runtime is ~190M (`-noruntime`: 28M), and
  runtime/serial.c2 alone ~55M.  Tried and dropped: keeping the token a lookahead read for the next read
  (a third of them were reused; no gain).
- Faster compiles *(MR)*: the compile's memory comes from 1 MB chunks, bumped through and kept for the next
  compile, instead of one C-library malloc per allocation (big blocks, 64 KB and up, still are): a hello
  world takes 14% fewer instructions (289M to 250M), `huge.c` (40,000 functions) 2.6 s to 2.3 s, with the
  same peak memory.  Freeing a block gives it back when it's the newest (growing a table in place).
- 1.0.3, step 2 begun *(MR)*: a tuple's list, `return (1, "ok");`, is read as the tuple's values, member by
  member (nested lists too), instead of its `(` `)` being turned into `{` `}` in the source text itself.
  The compiler no longer writes into the program's text.  More values than members: `too many values for a
  tuple of 2 ((int, string))`.
- 1.0.3, the rebuild, step 1 begun *(MR)*: the compile's state moves into one struct, `cs`, cleared at
  the start of each compile.  First the lexer's: the token, the position, the attributes read, the
  module stack (45 variables; their resets in `reset_compiler_state` gone).  Then the preprocessor's,
  `prep` (36: macros, files, `#if`s, `#pragma pack`), and the back end's, `bk` (20: the MIR context and
  module, the function being built, registers' and labels' counts, `goto` labels), and the symbols', `sym`
  (42: the tables' counts and hashes, scopes, the function being compiled, VLAs), and the parser's, `prs`
  (116: declaration specifiers, loops and switches, defers, tail calls, generics, overloads, temporaries,
  the throw graph...), and the modules', `mods` (12: aliases, private names' hash, module allocators).
  What lives for the process is `proc`: the token cache, the interned file names, the big per-function
  buffers, the throw graph's keys, the crash table, the self-test.  Step 1 done: 279 variables in six
  per-compile structs and 22 in `proc`.  Nothing else changes.
- Fixed: macOS didn't build (`<ucontext.h>` wants `_XOPEN_SOURCE` there): the crash's address comes from
  `<signal.h>`'s `ucontext_t` on macOS, as before.
- A crash says where, without `-g` too *(MR)*: `script crashed (SIGSEGV, a bad memory access) in sum (defined at
  game.c2:12), or in a small function inlined into it` (the crash's address, matched against the code of
  the last compile); `c2` always installs its crash handler now (it was `-g` only, so a crash without it
  was silent on Windows).  A crash while c2 itself compiles says so, and where: `c2 crashed (...) while
  compiling game.c2, near util.h:40: a bug in c2; please report it`.  And `void __on_crash(const char *func,
  const char *file, int line)`: a program defining it gets the call instead of the report (then the crash
  goes on).  With `-g`, the line and the call stack, as before.  `tests/c2/crash_hook.c`.
- Allocators *(MR)*: runtime/heap.c2.  An `allocator` is one plain C function (`a(NULL, n)` malloc,
  `a(p, n)` realloc, `a(p, 0)` free; `opts`: the alignment and `ALLOC_FLAG_UNCLEAR`; sizes from the top
  are queries: `ALLOC_NAME`, `ALLOC_USED`, `ALLOC_SIZE`, `ALLOC_THREAD_STATS`...).  The program's
  `malloc`, `calloc`, `realloc`, `free`, `strdup` (so its strings, arrays and maps) use the one on top
  of `allocator_push`/`allocator_pop`; at the bottom `heap`, the C library's malloc untouched.  A block
  of any other allocator carries a word in front (a random number of the run, a slot, a generation), so
  `free` gives it back to its allocator whatever is on top.  `arena_allocator(buf, size, name)` and
  `arena_reset`; `allocator_new(fn, state, name)` for your own (it only mallocs and frees: C² zeroes,
  aligns, reallocs and counts).  A program's own `malloc` still replaces C²'s (`[[weak]]`).  Book:
  chapter 12, *Allocators*.
- A container's own allocator *(MR)*: `map(string, Hero) heroes [[allocator(level)]]`.  What it holds
  goes there too: storing a value copies it into the container's allocator (`heroes["ada"] = ada`: the
  name and the items as well), so one `arena_reset` frees a whole level; its keys and index too.  A
  local's gets its block at once, a global's when it first grows (its allocator read then, so it may be
  set later in `main`).  A module's: `#import "physics" [[allocator(phys_mem)]]` (a file of the program
  too): everything the module allocates while the program is inside it.  Without `NDEBUG`, a container
  used after its arena was reset stops with where and which.  `__on_oom(a, size)` (`[[weak]]`: replace
  it to reset an arena; the allocation is tried once more) and `debug_allocator(a)` (each block with its
  call stack under `-g`, the unfreed ones reported at exit).
- Tour: allocators in three demos, `demo_44_allocators.c2` (the stack, arenas, the queries),
  `demo_45_allocator_scopes.c2` (a container's and a module's), `demo_46_custom_allocators.c2` (your own,
  `debug_allocator`, `__on_oom`, `tlsf_allocator`); the demos after them renumbered (67 demos).
- An allocator's methods: `a.alloc(n)`, `a.realloc(p, n)`, `a.free(p)`, `a.name()`, `a.used()`,
  `a.size(p)`, `a.stats()`, `a.context()`, `a.reset()`: the queries without their casts, the one function
  unchanged for C and other languages.  For that, a function pointer typedef'd `T` gets methods as a
  struct does: `x.f()` calls `T_f(x)` (or `T_f(&x)` when it takes a `T *`).  A function named as a
  module (`heap`, and module heap) takes the method when the module has no such function: `heap.name()`.
- A string's own allocator: `string title [[allocator(a)]]` (its text in a block of a's, short or
  not, and again after each `title = ...`).  A local container with one, emptied (`xs = NULL` after its
  arena's reset), gets a block of its allocator's again.  The stale-container message names the
  container for method calls too (`heroes used after its arena (level) was reset`).
- `tlsf_allocator(pool, size, name)` and `tlsf_add_pool` *(MR)*: `#import "runtime/tlsf"`, zloc (3rd/zloc.h,
  github.com/peterigz/zloc) behind the allocator signature.  To compile zloc as it is: a C header a module
  includes sees the module's own macros (`#define ZLOC_IMPLEMENTATION`), and `[[export]]` on a prototype
  exports its definition.
- `C2_set_allocator(c2, a)` *(MR)*: a host's own allocator at the bottom of its programs' allocator stack.
- Recursion into a loop, with an accumulator *(MR)*: in an integer function, `return X + f(args);` (or
  `X * f(args)`), `f` the function itself, keeps `acc += X`, gives the parameters `args` and jumps to the
  start; every other `return v` returns `acc + v`.  Integer `+` and `*` wrap, so the regrouping changes
  no bits.  A sum or a factorial becomes a plain loop (a million deep: no stack), fib one call of two:
  `fib(38)` 0.42 s to 0.26 s (gcc -O2: 0.11).  `tests/c2/recursion_accumulator.c`.
- A container member from a value *(MR)*: `Hero("Ada", {42})` and `Hero h = {"Ada", {1, 2, 3}}` give
  `items` those items (they crashed: the 42 was taken for the array's pointer); `{}` an empty one, and a
  plain number is an error ("array(int) is not made from a number (int): {item, ...} lists an array's
  items").
- From feedback (compiling stb_image and CUI):
  - a variable named `hr`, `fp` or another of MIR's reserved names ("MIR: redefining a reserved name");
  - two functions of a header, each with its own `enum { B = ... }`: "redefinition of enumerator 'B'"
    (a function's enumerators now end with it);
  - no fixed limit on a program's functions, globals, typedefs, structs, enums and enumerators, static
    names or items (was 2,048 to 16,384 each): the tables grow in blocks that never move (the
    compiler keeps pointers into them).  Struct tags are hashed and only a block's own hidden at its
    end: 40,000 structs compile in 0.2 s (were quadratic, 6 s).  The limits left (per function: 2,048
    locals, 128 defers...) say what and where: "more than 2048 local variables and parameters in 'f'";
  - "function too large" (redgpu.c): a function's registers (65,536) and labels (16,384) grow as it needs
    too; its register names are hashed wider and `c2 -C` caches them (a 20,000-branch function: 2.9 s to
    2.3 s);
  - `<mntent.h>` (and other glibc headers using `__FILE`) and C²'s `FILE`: one type now;
  - `<emmintrin.h>`, `<xmmintrin.h>`, `<immintrin.h>`: a clear error (SSE intrinsics aren't there:
    stb_image takes `#define STBI_NO_SIMD`).
- `<windows.h>` itself *(MR)*: `_M_AMD64` / `_M_X64` (or `_M_ARM64`) are predefined, as MSVC does
  (`<winnt.h>`: "Must define a target architecture"); and inside the SDK's headers (any header found in
  the system's folders, and its own "x.h" files) `long` is 32-bit, as the DLLs behind them were built,
  so `DWORD`, `LONG` and their structs (`SYSTEM_INFO`, `FILETIME`...) lay out as Windows has them.  The
  program's own `long` stays 64-bit.  A 32-bit integer passed through `...` on Windows is widened, so a
  `DWORD` printed with `%lu` (read as `%llu`) prints right.  c2.h's own few Windows declarations (`Sleep`,
  `VirtualProtect`, the console's...) say `DWORD` as 32 bits when c2 compiles c2.h itself (`c2 c2.c`:
  "conflicting types for parameter 1 of 'Sleep'").
- Fixed: `a ? x : b ? y : c ? ...` chains took 2^n time and memory: each `?:` parsed its arms twice
  (once to learn the result's type), nested ones too.  redgpu.c's 90-deep `REDGPU_PRINT_PROCEDURE_ID`
  went past 32 GB; it compiles in a second now.  `tests/c2/cond_chain.c`.
- .c2: a struct of one member takes a value without braces *(MR)*: `struct Apple { int g; } a = 120;`,
  `Meters m = 3;`, nested too (`Rope r = 7.5;` with `Rope { Meters len; }`).  A value of the struct's
  own type is still a copy.  `tests/c2/one_member_init.c2`.
- Recursion into a loop, more shapes *(MR)*: `return c ? a : b;` is taken as two returns (so
  `return n == 0 ? 0 : n + sum(n - 1);` and `return b == 0 ? a : gcd(b, a % b);` loop); the call first
  (`return sum(n - 1) + n;`, `f(n - 1) - n`); and `&`, `|`, `^` besides `+` and `*`.
  `tests/c2/recursion_accumulator2.c` (a million deep, in every mode).
- A self-test before the first compile *(MR)*: a small program compiled by c2 and by the C compiler that
  built it, run both ways (about 1 ms, once per process).  When they differ, c2 says its build is
  broken and how to build MIR (`-fsigned-char`, `-fno-tree-sra` under gcc), and every compile fails with
  that, instead of programs going wrong later.  `-DC2_NO_SELF_TEST` leaves it out.
  It's silent when it passes.  c2 runs it at every start *(MR)*: a badly built c2 says so and stops (not
  even `-h` or the REPL).  `c2 --self-test` prints what both builds computed (exit 1 on a failure),
  `C2_self_test()` from the API, and the tests run it (so Windows/MSVC CI checks it too).
- `#import "x" [[allocator(a)]]`: x's global initializers run with `a` too *(MR)*, after the importer's
  globals (so `a` is set by then), or when x is first entered before that (an importer's initializer
  calling it).  A `throw` out of x was already fine (its `defer`s run): now tested.
- Fixed: under `-g`, a global initializer declaring a variable (`int *grid = ({ int *g = ...; g; });`)
  crashed at start-up: its line stores went to another function's debug frame.
- A container read after its arena was reset stops too *(MR)*, naming it (`xs read after its arena (level)
  was reset`): `count()`, a `for` loop's start and a map lookup without `NDEBUG`, and each `xs[i]` under
  `-g`.  They cost a load and a branch until an arena is first reset (`__c2_arena_resets`).  A stale one
  whose scope ends frees nothing (its memory went with the arena): before, a map's crashed there.
- Faster *(MR)*: in a program that throws, each call's way out (destroying the live locals, running the
  defers) is made once per set of them and shared, not repeated after every call: tests/c2/runtime_2611.c2's
  main went from 59,594 MIR instructions to 10,624, and from ~10 s (Windows) / 12.9 s (`-g`) to under a
  second: its debug run timed out.  Then the ways out are chained: one piece per local (destroy it, jump
  to the way out of the ones below), so a new local adds one piece, not a copy of all the others: 4,467.
- Fixed *(MR)*: `#include <windows.h>` stopped at servprov.h's `#pragma comment(lib, "uuid.lib")` (a static
  library of GUIDs, with no DLL to load).  A library a system header names that doesn't load is skipped now;
  a symbol the program uses from it is still reported (`cannot resolve external symbol`).  In your own files
  the pragma is still an error when the library doesn't load.
- `__alignof` (MSVC) and `__alignof__` (GCC) are `alignof` *(MR)*: winioctl.h uses the first.  On Windows,
  `__assume(x)` and `__noop(...)` are accepted and do nothing.
- On Windows, MSVC's intrinsics are functions C² has *(MR)*: `#include <windows.h>` failed with `cannot resolve
  external symbol '_InterlockedExchangeAdd'` (winnt.h's inline functions use them, and they have no DLL).  The
  `_Interlocked*` family (8, 16, 32, 64 bits, pointers, bit tests), `_BitScanForward`/`Reverse`, `_bittest*`,
  the fences, `__stosb`/`__movsb`, `_umul128`/`_mul128`/`__umulh`/`__mulh`, the 128-bit shifts, `__popcnt*`,
  `__readgs*` (`NtCurrentTeb`) and `__rdtsc`.
- An `inline` function definition (not `extern`, not `static`) is compiled when it's called *(MR)*, as a static
  one in a header already was (C99: an inline definition is no external one).  winnt.h has thousands
  (`FORCEINLINE`): they were all compiled, and the intrinsics they call (`_ReadWriteBarrier`...) had to exist
  for any program including <windows.h>.  Faster, too.  `_ReadWriteBarrier`, `_ReadBarrier`, `_WriteBarrier`
  are there, doing nothing (a call is a barrier already).
- `__C2C__` is `102` (1.0.2).
- README's "What C² adds" and the quick reference brought up to date *(MR)*: generic functions, tuples, taking
  a struct apart, allocators, packages, `<windows.h>`; QUICKREF has a "Generics, tuples" section (its
  example run by c2-book, as the others) and `c2 pkg`, `[[allocator(a)]]`; QUICKREF.png made again.
- README: the comparison with C and C++ has generics, tuples, taking a struct apart, allocators and
  packages; the benchmark table measured again (gcc 13.3, a 2-core machine): 0.78x (was 0.76x), fib
  0.20x to 0.32x, binary-trees 0.97x to 1.18x.
- Windows: a warning for an SDK type declared by hand with `long` *(MR)*: `typedef unsigned long DWORD;` makes
  `MONITORINFO` 48 bytes, not MSVC's 40 (long is 64-bit in C², 32-bit in MSVC).  `DWORD is 32 bits on
  Windows, but long is 64-bit in C²: write unsigned int (or uint32_t), or #include <windows.h>`; for
  `DWORD`, `LONG`, `ULONG`, `BOOL`, `HRESULT`, `COLORREF`, their pointers (`LPDWORD`...) and a few more.
  Any other `long` is left alone.
- `allocator_size(heap, p)` knows a C library block's size too *(MR)* (`malloc_usable_size`, `_msize`,
  `malloc_size`; 0 where the C library can't say): it was 0 for any block but heap's aligned ones.  The
  allocators' other two leftovers are decided (docs/IDEAS.md): per-thread stacks wait for C² threads, and
  the block's two words stay.
- `sizeof T` without parentheses (a type) says what's wrong *(MR)*: `sizeof of a type needs parentheses:
  sizeof(MONITORINFO)`, instead of `undeclared identifier 'MONITORINFO'`.  (C wants them for a type; an
  expression's `sizeof x` stays as it is.)
- Every unresolved symbol in one error *(MR)*: `cannot resolve 2 external symbols: 'a', 'b'` (up to 64),
  instead of the first one alone.
- `c2 pkg add` and `#import "https://github.com/..."` work when GitHub's API doesn't answer *(MR)*: it allows 60
  requests an hour per address without `$GITHUB_TOKEN`, and CI machines share theirs (macOS's CI failed
  tour/demo_70_packages.c2 so).  The tarball comes alone then, from codeload (no such limit), into dev/, with a
  warning.  The CI jobs pass their `GITHUB_TOKEN`.
- A `for` with an empty body in c2.h made clang warn (`-Wempty-body`).
- Faster compiles *(MR)*: the prescan's call graph (which functions may throw) looked each callee up in a
  list of every function: now a hash.  runtime_2611.c2 compiles and runs in 0.25 s (0.4 s with `-g`); in
  all, 10% fewer instructions.
- `make test`'s pass rate is rounded down *(MR)*: 3376/3377 is 99%, 100% only when every test passed.
- Tuples *(MR)*, in .c2: `(int, string) parse(const char *s) { return (atoi(s), "ok"); }`.  A tuple type is
  a struct C² declares, one per list of types (`(int count, float mean)`: named values); `(a, b)` makes one
  where one's wanted (a return, an initializer, an assignment, an argument; nested ones too); `r.0`, `r.1`
  (`.N` after a tuple) or the names read it; `let (a, b) =` takes it apart; `((int, string)){1, "a"}` is
  its literal anywhere.  Elsewhere `(a, b)` stays C's comma operator.  An `[[export]]`ed function takes and
  returns named structs instead (the error suggests one).  The book's "Tuples", tour/demo_69_tuples.c2.
- Generic functions *(MR)*, in .c2: `bool heavier(T *a, S *b) { return a.grams() > b.grams(); }`: parameters
  using capital letters no type is named.  Each call works out T, S... from its arguments and gets a version
  for them, compiled once at the end of the unit (`heavier__Apple_Apple`, plain C in `-C` output); numbers
  meet at their common type (`add(1, 2.5)`: double).  A version that doesn't fit: an error at the generic's
  line, naming the version and the call.  A module's generic sees its private names.  The book's "Generic
  functions", tour/demo_71_generics.c2.
- Package topics and folders renamed *(MR)*: `c2-ext-stable` is `c2-stable`, into `stable/`; `c2-ext-experimental`
  is `c2-dev`, into `dev/`.  `#import "stable/vec2"`, `#import "dev/noise"`.  (Packages in `ext/` and `lab/`:
  `c2 pkg add` them again.)
- `#import "https://github.com/user/repo[@ref]"` installs a missing package again *(MR)*, as `c2 pkg add`
  would (another version installed: replaced), saying so on stderr; no `c2.lock`.  Failing, the error names
  the `c2 pkg add` to run.
- Fixed *(MR)*: `c2 pkg add` from a folder reached through a link or junction (`C:\prj\c2` ->
  `C:\prj\compiler.c`) failed: `tar` won't unpack through one.  It unpacks into the folder's real path.
- `c2 pkg add main.c2` *(MR)*: every package the program `#import`s by URL, at the ref each names, for a
  fresh clone or CI; through the program's own modules (`#import "util"`) and each package's main file
  (its dependencies).
- A compile writes no files *(MR)*: `#import "https://github.com/user/repo"` no longer installs a missing
  package or writes `c2.lock`.  It uses what `c2 pkg add` installed; missing, or installed at another ref,
  it's an error naming the `c2 pkg add` to run.  Pinning is `@commit` in the `#import`.  `--offline`
  is gone (nothing to fetch).
- Taking a struct apart *(MR)*, in .c2: `let (n, msg) = parse("42");` names its members in order (two names
  at least: C23's `auto (x) = v;` and C's `(x) = v;` keep their meaning; `_` skips one, names left off skip
  the rest); what a member owns (a string, an array) is moved into its variable,
  the rest freed with the hidden temporary.  `(n, msg) = ...;` into existing variables; a list on the
  right is read whole first: `(a, b) = (b, a)` swaps.  The book's "Taking a struct apart", and
  tour/demo_68_destructuring.c2.
- The book's `allocator_new` example prints what C² counted (`mine.stats()`), not its own count of the
  function's calls: one more malloc and free when a block lands at a page's start (Windows, `-g`).
- Fixed: an allocation whose block landed at a page's start (it gets a bigger pad, so `free` can read its
  word) failed in a full arena instead of calling `__on_oom` and trying again.  It depended on where the
  arena's buffer was, so a test passed or failed with the length of the runtime folder's path.
- A compile running out of stack stops with an error, not a crash *(MR)*: `out of stack: a compile here had
  N KB (...)`, from the parser's recursion (a deeply nested expression, or a small thread stack: Windows'
  1 MB with an unoptimized build).  It keeps 192 KB in reserve (`-DC2_STACK_RESERVE=bytes`); no check
  up front, so a host's 1 MB thread compiles what fits in it.  The self-test, out of stack, isn't a bad
  build.
- Fixed: a one-member struct's array from a string (`Tag t = "tag";`, `char name[8]`) left the rest of
  the array as the stack had it, not zeros.
- Fixed *(MR)*: a c2.exe built with a plain `cl c2.c 3rd\mir.c 3rd\mir-gen.c` (Windows' 1 MB stack, not
  Make.bat's `/STACK:8388608`) quit in silence on its first compile with the runtime (the REPL at once):
  c2 needs ~8 MB of stack.  Now, given less, c2.exe runs itself on a thread of its own with 8 MB.
- Faster compiles after the first in a process: each file's tokens are kept (the runtime, system headers),
  and a file read again with the same text is copied instead of tokenized: ~10% off each compile (a
  trivial .c2 program: ~40 → ~36 ms in a host compiling one after another).  Shared by C2 instances.
- Fixed *(MR)*: `c2 -C` stopped at a header only another OS has (`#include <X11/Xlib.h>` on Windows): a
  header missing here, not one of c2's, is taken as the other OS's, and the C is written for this OS only,
  with a note.
- Fixed: `x & (n | 1)` took `n`'s address (so `n` lived in memory, and a tail call there stayed a call).
- `c2 pkg`, a package manager *(MR)*, after v3's: packages are GitHub repositories with the topic
  `c2-ext-stable` (installed into `ext/`) or `c2-ext-experimental` (`lab/`).  `c2 pkg dir` lists them;
  `add|del|syn user/repo[@ref]`, `*` or `@list.txt` install (a tarball of the commit: no git needed),
  remove (only what it installed: a `.c2pkg` file says so) and update.  `download()` underneath: WinINet
  on Windows, `curl` or `wget` elsewhere; `file://` too (mirrors, tests).  And `#import
  "https://github.com/user/repo[@ref]"` installs it while compiling, saying so, and pins the commit in
  `c2.lock` next to the program; `--offline` fetches nothing.  `tests/pkg_local.py`: all of it on a
  GitHub made of files.  (`C2_set_fetch(c2, fn, user)`: an embedding host's own way to resolve them.)
  `c2 pkg new name`: a package to publish (`name.c2`, a demo, a test, a README).  The guide:
  `docs/PACKAGES.md`.
- `#pragma pack(N)`, `pack(push, N)`, `pack(pop)`, `pack()` and MSVC's `__pragma(pack(...))` *(MR)*: struct
  members are aligned to at most N, as gcc and MSVC lay them out (it was ignored: the Windows SDK's
  `IMAGE_DOS_HEADER` and friends were the wrong size).  `tests/c2/pragma_pack.c`.
- Checked against the real Windows SDK and MSVC headers *(MR)*: `<windows.h>` (lean) now compiles, and 23 of
  its structs have MSVC's sizes (`SYSTEM_INFO` 48, `WIN32_FIND_DATAA` 320, `IMAGE_NT_HEADERS64` 264...).
  For it: `__int64` / `__int32` / `__int16` / `__int8`, `__ptr64` and friends on Windows; `&((T *)0)->m`
  in constant expressions (`FIELD_OFFSET` in a `C_ASSERT`; `tests/c2/offsetof_old.c`); a struct member of
  an incomplete type is an error (it divided by zero).  And `c2 c2.c` itself gets through every header
  (c2.h uses `<windows.h>` there, with `_dup`, `_strdup`, `_wfopen`, `_findfirst`... declared by C²'s
  own); what it still lacks is `setjmp` / `longjmp`, which C² doesn't have.
- Fixed: `((char *)&d)[i]` said "cannot take the address of this expression" (the `)` after `&d` was
  taken for one around `d`, and `[i]` for indexing it: d stayed in a register).  stb_sprintf has it.
  `tests/c2/addr_cast_index.c`.
- Fixed: `(const Opnd[]){R(1), v.op}`: an item of the element's struct type was counted as one member
  with the braces left out, so the array came out too short ("too many initializers").
  `tests/c2/compound_literal_items.c`.
- Fixed: on Windows (where `va_list` is a `char *`), `va_start(ap, x)` warned "'ap' is used uninitialized".
- Fixed: a `.c2` file starting with `array(int) xs;` (or another runtime macro) took it for its own name;
  a module imported with `[[allocator(a)]]` read its leave-the-module code from freed memory at a
  function's second return (`tour/demo_45` failed, depending on the build).
- Fixed (macOS): `free` read the 8 bytes before every block to tell C²'s from the C library's; macOS's
  small blocks have no header, so one at the start of a page could read an unmapped one (`tests/c2/rt_map.c2`
  under `-g` crashed in CI).  A block at a page's start is now never C²'s, and nothing is read for it.
- The quick reference is an image in the README: `docs/QUICKREF.png` (16 colours, 170 KB; as a GIF,
  210 KB), made by `python docs/quickref.py` from QUICKREF.md; it replaces QUICKREF.pdf.
- `char` is signed on every target, said so *(MR)*: it always was (`CHAR_MIN` -128, no
  `__CHAR_UNSIGNED__`, `c2 -C` writes `int8_t`, so the same even under `gcc -funsigned-char`); now the
  book (chapter 2) and the README say it, and `tests/c2/char_signed.c` keeps it.
- The tour renumbered: swizzles is demo 31, next to the struct demos (64 demos).
- Swizzles *(MR)*: a struct of 2 to 4 numbers of one type, each named by one letter (`vec3 { float x, y,
  z; }`), reads `v.zyx`, `v.xxxx`, `v.xy` (a new vector of the matching type: the struct itself, or one
  with the same first letters, `vec4.xyz` a `vec3`) and writes `v.xy = w`, `v.xyz *= 2`, `v.yz = 0`.
  The letters are the struct's own (`Color { r, g, b, a }`: `c.bgr`); `x y z w` also answer to `r g b a`
  and `u v s t` (`.uv` is `.xy`).  At compile time.  Book chapter 10, `tour/demo_31_swizzles.c2`.
- Literate programs *(MR)*: `c2 tutorial.md` (or `.txt`) compiles the file's ```` ```c ```` and
  ```` ```c2 ```` blocks as one program, in order, its messages naming the file's lines (```` ```c2
  skip ````: not that one; `// file: NAME` blocks: files shown).  `c2 --each tutorial.md` runs each
  block that has a ```` ```text ```` block after it and compares what it prints (```` ```c2 cont ````:
  with the one before; file blocks written where the programs find them); `-x c2` / `-x c`: the
  language of ```` ```c ```` blocks.  `c2 --each -x c2 docs/QUICKREF.md`: 9 of 9.  Several blocks with a
  `main()` all run, as a program's several `main()`s do.
- `#include "x.h"` after a `#line` is looked for next to the file itself, as C compilers do, not next
  to the name the `#line` gave.
- `c2 --stats` counts lines by where they come from *(MR)*: local (the program's `.c` files, its modules),
  library (`"x.h"` headers), system (`<x.h>` and C²'s runtime), and the total; each with its files and
  its lines of code.  Functions are counted the same way.
- C moved into a `.c2` file keeps its own names *(MR)*: a declaration of a name that the runtime's
  macros (`eval`, `let`, `global`, `test`...) or the always-included headers (`div`, `time`, `printf`,
  `FILE`...) use makes it the program's from there on, as long as the program hadn't used theirs.  The
  runtime's types and functions (`string`, `string_len`) can't be: "'string' is C²'s, a type of
  runtime/string.c2: name yours differently, or use a .c file" (it was an error inside the runtime).
  382 of the 387 C test programs now run the same as `.c2` (375 before); the other 5: trigraphs,
  `int f()` meaning `int f(void)` and array parameter sizes, a type named `string`.
- A label in a statement expression inside a call's arguments: "duplicate label" in `.c2` files (the
  arguments are looked at twice, for overloads).
- `<windows.h>`'s architecture macros (`_AMD64_`, `_ARM64_`) are predefined: SDK headers such as
  `<winnt.h>` work included first ("No Target Architecture").
- Swizzles: `u v s t` instead of GLSL's `s t p q` (`.uv` is `.xy`).
- `#line N "C:\\x\\y.c"` reads the name as the string it is (`C:\x\y.c`): on Windows `c2 --each` gave
  some examples' functions the wrong file, so their methods weren't found (2 of the book's, in CI).
- `c2 --each` and literate files read a Markdown file checked out with `\r\n` as with `\n`: a block
  written to a file (`// file: embed_me.txt`) kept its `\r`s on Windows.
- `make test`: `NAME.skip-macos` (`-windows`, `-linux`) skips a test, or a whole host suite
  (`tests/c2-abi/abi.skip-macos`), on that system only: on macOS for now c2m's two variadic-struct
  tests and c2-abi (structs of floats between host and script).  The c2-abi and c2-reload hosts say
  where they were when they crash.
- macOS: `C2_guard` contains a stack overflow after an earlier guarded crash (it died with SIGILL): a
  `siglongjmp` out of the alternate signal stack left macOS thinking the thread was still on it; the
  handler now returns into the jump instead.
- macOS: `<sys/stat.h>` is c2's own, on Apple's layout (64-bit inodes on Apple silicon): the SDK's
  picks its `struct stat` by compiler macros, and `S_ISDIR(st.st_mode)` read the wrong field.
  `__arm64__` is predefined on Apple silicon, as Apple's compilers do.  `make test` builds its
  hosts without gcc's `-fno-tree-sra` on macOS (clang has none).
- macOS: c2.h's names for kinds of file (`PF_LOCAL`...) clashed with `<sys/socket.h>`'s macros: now
  `FK_LOCAL`...; clang's warnings on `cur_file` checks gone.
- `c2 --stats-code` and `--stats-data` list the code and the data *(MR)* (`--stats` stays the summary;
  `C2_stats_code(c2)`, `C2_stats_data(c2)` for a host): each function compiled, with its file:line, its
  prototype as C writes it (`util.c:4  static int twice(int v)`, `static` when it is) and its MIR
  instructions; each global, with its file:line (its definition's, not an `extern`'s), its declaration
  (`double table[100]`), its size, and whether it is initialized or zeroed.  Local, library and system
  ones apart, in the order their files were read; what c2 made itself (reflection thunks, string
  literals) counted, not listed.
- A program in several files *(MR)*: `c2 main.c2 util.c more.c2 [--] args`, `#import "util.c"`, and
  `C2_add_file(c2, "util.c")` for a host.  Each file is a translation unit of its own, as with a C
  compiler and a linker: its `static` functions and globals and its types are its own, its other
  functions and globals the program's (two non-static definitions of one name: an error).  A `.c` file
  stays C (`int f()` unprototyped), a `.c2` one is C²; a C main file can't have `.c2` files.  Book
  chapter 3, `tests/c2/several_files.c2`.
- A function compiled later (a module's, at its first call) kept the parameter names of a later
  prototype without them (`int f(int);` after its definition): "undeclared identifier".
- CI (.github/workflows/ci.yml): the tests on Windows, macOS and Linux at each push; weekly every mode,
  Csmith and the benchmarks.  The book and the quick reference are also checked through `c2 --each`.
- `c2 --stats` reports the run too *(MR)*: memory (allocations, frees, peak bytes and blocks, what is
  left unfreed), files (opened, left open, bytes read and written), the console, sockets (opened, left
  open, bytes received and sent), `main()` calls and their time, the total time and the exit code, also
  `exit()`'s.  `C2_set_stats(c2, 1)` for a host.
- Plain C in a `.c2` file, as a C compiler takes it *(MR)*: `char s[] = {"text"}` (in `.c` files too: it
  gave a 1-byte array), a prototype without parameter names (`int puts(const char *);`), a pointer to an
  array of unknown size (`char (*p)[] = &"text";`).  375 of the 387 C test programs, renamed to `.c2`,
  run the same; the README lists what the other 12 meet.
- `c2 -C` writes three translations *(MR)*: Windows', macOS' (under `#elif defined(__APPLE__)`, with
  BSD's errno and locale values) and Linux's, so one file builds on all three; `--target macos`.
- `countof(T.fields())` is a constant *(MR)*: an array's size, an enum, `static_assert` (the fields
  reflection lists, `[[skip]]` ones left out).
- c2 compiles `c2 -C`'s output *(MR)*: a global declared `extern` with a union not yet defined, its
  address taken, then defined with a value ("internal: unknown MIR item"); `#line` naming one file
  thousands of times ("too many included files"); the compiler's own numbered names (`_str0`,
  `__c2_ginit0`) taken by the program; `c2_rt()` known to the JIT.  Every tour demo's translation, run
  by c2, prints what the demo does.
- The REPL's files where the system keeps such things *(MR)*: the prelude in `~/.config/c2/prelude.c2`
  (`$XDG_CONFIG_HOME/c2/`, `%APPDATA%\c2\` on Windows), the history in `~/.local/state/c2/history`
  (`$XDG_STATE_HOME/c2/`).  `~/.prelude.c2` and `~/.c2_history` are still read when the new ones aren't
  there.
- `c2 -C -b` *(MR)*: the translation with its runtime in the same file, so `cc game.c -lm` (or `cl
  game.c`) builds it, on Windows or Linux.  The runtime's `c2_rt()` is static there: several such files
  (with `-prefix`) still link together.  `c2 -b` alone and `c2 -C` alone are as before.  The test suite's
  C mode builds that way now.
- `c2 -C`: a C library function the translation links directly (`sin`, `uname`, `MoveFileExA`) is
  declared a function, not a `char[]`: such output failed to link at `-O0` in a position-independent
  build (gcc's default).
- `c2 -C` for both OSes: a translation for the other OS uses what that OS's c2 finds in its own C library
  (Windows' cross translation linked `MoveFileExA` through c2_rt; found by `tests/cross_check`) *(MR)*;
  and a header only this system has (`<sys/utsname.h>`) makes the output this OS's only (with an
  `#error` for the other), with a note, instead of failing.
- `c2 -C` output builds on Windows and on Linux *(MR)*: it holds both translations, each under its `#if
  defined(_WIN32)`, so one file goes to either compiler (the OS's `#ifdef`s in the program and the
  runtime, `wchar_t`, `va_list`, errno's and signals' values, how structs pass, `long` in printf's
  formats).  `--target windows` / `--target linux` writes one; a system header only one OS has stops a
  translation for the other with a message.
- A unit's body may have `if`s and several `return`s and still be a constant *(MR)*: `[[suffix]] int
  pct(int n) { if (n < 0) return 0; if (n > 100) return 100; return n; }`, `char a[150pct]`.
- Start-up *(MR)*: ~30% fewer instructions for a hello world (277M to 195M; ~35 ms on Linux, 1.0.0 ~42 ms): the preprocessor makes each
  token with one allocation and finds `<<=` without trying every operator; tokens without `[[...]]`
  before them skip the attributes' bookkeeping; a new compile clears only the registers and labels the
  last one used (10 MB were cleared each time).
- `bench.py` counts CPU cycles on Windows (`QueryProcessCycleTime`), as `perf` counts instructions on
  Linux: a second table, steadier than seconds *(MR)*.
- `tests/cross_check/`: c2 -C's translations for the other OS compared with that OS's own (refs written
  on Linux, checked on Windows; `--update` rewrites them) *(MR)*.
- Tests: `utf8_paths` (UTF-8 file and folder names through fopen, mkdir, chdir, getcwd, rename, unlink,
  rmdir; `stat()` and `S_ISDIR`), `units_branches`.
- `c ? name : "none"`, a string and a `char *` in one `?:`, was "incompatible operand types": the string
  gives its text (a `char *`), as it does when passed to `printf("%s")`; with a string wanted (`string s
  = c ? name : "x";`) both become strings, as before *(MR)*.
- `T.reflect()` and `x.reflect()` (`p->reflect()`), the same as `reflect(T)` *(MR)*: `for (auto f :
  Hero.reflect())`.
- Reflection, the rest *(MR)*: in a loop over fields, an `if` on `f.name == "hp"`, `f.type ==
  reflect(int)`, `f.type.name == "vec2"` (and `!=`) also keeps only the branch that applies, so
  `member(x, f)` can be used as that type there.
- Units, the rest *(MR)*: a struct whose fields are numbers, and a unit that returns one, is a
  compile-time constant at file scope: `const meters MARATHON = 42.195km;` is static data, not code that
  runs at start-up.
- Glyphs back to front *(MR)*: `for (string g : s.glyphs().reversed())`, of a string, a `char *` or an
  array of them.  `[[unroll]]` on a for-each (over an array of known length) works too.
- Windows *(MR)*: file names are UTF-8 there as elsewhere: `fopen`, `freopen`, `remove`, `rename`,
  `mkdir`, `rmdir`, `chdir`, `unlink`, `access`, `getcwd` and `stat` go through the wide-character
  calls.  `<sys/stat.h>` is POSIX's on Windows too: `struct stat`, `stat()`, `fstat()`, `S_ISDIR()`...
- README: the benchmark table measured again (Dec/2026, gcc 13.3, a 2-core machine): 0.76x.
- `c2 -b` (or `--bootstrap`) prints c2_rt.c, the C runtime that `c2 -C` output is compiled with *(MR)*;
  it was `-Crt` (still accepted).
- Start-up *(MR)*: keywords and module names are found through hash tables: ~9% fewer instructions for
  a hello world.
- Reflection, simpler *(MR)*: `T.fields()` and `x.fields()` list a struct's fields (`[[skip]]` ones left
  out, an anonymous member's included) as `c2member` records: `f.name`, `f.type`, `f.offset`, and from a
  value `f.value` (an `any`); `x.find("pos.x")` as before.  Examples use `auto`: `for (auto f :
  Hero.fields())`.  A loop over fields whose body uses `member(x, f)` (or `x.member(f)`) is written out
  once per field at compile time: there `member(x, f)` is x's field itself, of its own type, and an `if`
  on `f.type.kind`, `f.type.size` or `f.offset` keeps only the branch that applies.  `[[inline]]` on such a
  loop says so (optional).  `foreach_field(T, X)` stays.
- `[[free]]`, the short name of `[[destructor]]` *(MR)* (as `[[tail]]` is `[[musttail]]`'s); the
  book, the tour and the quick reference use the short ones.
- Fixed: C23's empty initializer on a scalar or a pointer, `int x = {};`, `int *p = {};` (local, global,
  static), was "expression expected".
- Fixed: a `for` didn't free what its header owned when the loop ended: the array of `for (x : f())`
  leaked, and a second such loop in the function freed its own array before using it (a crash); `for
  (string s = ...; ...)` leaked s.
- Fixed: `reflect()` in a global initializer saw empty tables (`[null 0]`): the tables' own
  initializers now run first.  And `typeof(T.f())`, `(T.f())`: an expression, not a type or a cast.
- Units *(MR)*: `[[suffix]]` on a function of one number makes it a unit, `10km` is `km(10)`, `1.5h`,
  `64KiB`.  With a struct per unit and only the operators that make sense, `3m + 2s` is a compile
  error.  A unit is pure, strictly (writing a global or calling an impure function: an error); an integer
  literal picks the overload with an integer parameter; C's suffixes (`10ul`, `1.5f`) stay C's.  A unit
  whose body is one `return` of arithmetic is a constant, evaluated at compile time: `char buf[4KiB]`,
  `case 8KiB:`, `enum { PAGE = 4KiB }`.  A unit declared with only an integer parameter refuses a
  fraction (`1.5pages`: an error, not 1).
- `runtime/units` *(MR)*: ready-made units, one struct per quantity (meters, meters2, kilograms,
  seconds, mps, kelvin) with their operators (`meters / seconds` is `mps`), plus angles, `pct` and the
  sizes in bytes (`KB`...`PB`, `KiB`...`PiB`, fractions too: `0.5GiB`).  `#import "runtime/units"` (not part of the default runtime).  tour/demo_64_units.c2.
- `x.f()` also finds a plain function of the program's own whose first parameter takes `x` *(MR)*: with
  `vec2 add(vec2 a, vec2 b)`, `v1.add(v2)` is `add(v1, v2)`, without a `vec2_add` wrapper (`T_f` and
  overloads still come first, `any_f` last).  The library's functions are left out: `"hi".strlen()`
  stays an error.  This reverses the old rule that a plain function is never a method.
- `f(x)` with no function `f` calls `x`'s method `T_f` *(MR)*: `print(1)` is `int_print(1)`, so
  `print(1, 2.f, "hi", vec2(1, 2) ...)` calls each argument's own `T_print`.  With none for `x`'s type,
  the error names the ones there are.
- `a.countof()` is `countof(a)` *(MR)* (on a pointer, an error, as `countof` is).

**The c2 tool**
- `c2.h` is the whole compiler, as stb's libraries are *(MR)*: its API first, and the implementation where
  one file of the program defines `C2_IMPLEMENTATION` before including it (the others get the
  declarations alone).  `c2.c` is now only the `c2` tool, the command line and the REPL, on top of it
  (`-DC2_NO_MAIN` still gives the library alone).  Builds are unchanged: `cc c2.c 3rd/mir.c ...`.
- Fixed: ARM64 (Apple silicon, ARM64 Linux) passed and returned structs by value as x86-64 does, so
  structs of floats or doubles (`{float x, y, z, w}`, `{double a, b, c}`) and mixed ones
  (`{int i; double d}`) between the host and scripts came out wrong, or crashed.  Now as AAPCS64 says:
  an HFA (1-4 floats, or 1-4 doubles) in as many FP registers, both ways; any other struct of up to
  16 bytes in integer registers; larger ones by reference, returned through x8.  c2-abi and c2m's
  `hfa-vararg-host` run on macOS again (CI; not yet tried on ARM64 Linux).
- Fixed: on Apple silicon, `va_arg` in a script's variadic function read the named arguments passed on
  the stack (past the 8 registers) before the variadic ones: MIR's `va_start` left them out (a local
  change in 3rd/mir-gen-aarch64.c).  c2m's `va-struct-args` runs on macOS again.
- Tests: `NAME.files` names a test's other files (`c2 NAME.c a.c`): c2m's `issue211`, a program in
  two files, runs again.
- Fixed: on Windows, a stack overflow in `C2_guard` could end the host (CI: `0xC0000005`) instead of
  coming back as an error: the exception had no stack left to be handled on.  C2_guard now asks for
  64 KB of room first (`SetThreadStackGuarantee`), as macOS and Linux have their signal stack.
- Fixed: `#pragma once` compared a header's path as written, so one reached two ways
  (`../../vkfast.h` and `../../extra/x/../../../vkfast.h`, or a symlink) was included twice *(MR)*:
  "redefinition of enumerator".  It now compares the resolved path (realpath; Windows: `_fullpath`,
  case and slashes folded).
- The REPL edits lines as bash does *(MR)*: arrows, Home/End, Delete, Ctrl-A/E/B/F/P/N, Alt-B/F and
  Ctrl-arrows by word, Ctrl-K/U/W/Alt-D kill and Ctrl-Y yank, Ctrl-T, Ctrl-L, Ctrl-C drops the input,
  Ctrl-D quits on an empty line; any other escape sequence (F5, ...) is read whole and dropped, not
  echoed as garbage.  The history persists in `~/.c2_history`.  Pipes and `TERM=dumb`: plain lines, as
  before.  tests/repl_tty.py drives it through a pseudo-terminal (with the c2 suite, not on Windows).
- The REPL `#import`s `~/.prelude.c2` (`%USERPROFILE%\.prelude.c2`) at the start, after the runtime, when
  there is one *(MR)*: debug printers and helpers always at hand; `c2 --no-prelude` leaves it out.
- `c2 -v` / `--verbose`, `C2_set_verbose()` *(MR)*: an error shows its source line and the chain of
  `#include`s to it ("included from main.c:3"); a header not found lists every folder it was looked for in.
- Fixed: an error in a header was reported at the including file's line 1 when the lexer had looked
  ahead past the header's end (`prescan_whole_reads`): the look-ahead now keeps the file name too.
- Windows: `<windows.h>`, `<shellscalingapi.h>` and the rest of the SDK's headers are found from any
  prompt *(MR)*, not only a VS developer prompt: without `INCLUDE`, c2 looks where the newest Windows SDK
  (`Windows Kits\10\Include\<version>\um, shared, winrt, ucrt`) and the newest MSVC (`Microsoft Visual
  Studio\<year>\<edition>\VC\Tools\MSVC\<version>\include`) install.  MSVC's `<vadefs.h>` is C²'s own
  (its `va_list` clashed with C²'s).
- `#include "x.h"` not next to the includer nor in the `-I` folders is looked for as `<x.h>`, as C
  compilers do *(MR)* (the Windows SDK's `shtypes.h` includes `"rpc.h"` from another folder); so is
  `__has_include("x.h")`.
- Functions take up to 127 parameters and calls up to 127 arguments, as C11 promises *(MR)* (it stopped at
  32: `too many parameters`); parameters and signatures grow as needed.  The interpreter (`-i`) passes at
  most 64 arguments in a call (MIR's limit): past that, an error instead of a crash.  `c2 -C` writes
  prototypes of any length (they were cut at 1 KB).
- `c2 -det` starts about 20 ms sooner *(MR)* (33 to 12 ms for an empty program here): runtime/libm.c2's
  147 functions are compiled only when the program uses them (`sin(1) + pow(2, .5)`: 20 of them).
- `tests/fuzz.py` and `make fuzz` *(MR)*: differential testing with [Csmith](https://github.com/csmith-project/csmith)
  or [YARPGen](https://github.com/intel/yarpgen): random programs run by c2's JIT, interpreter and `c2 -C`,
  compared with the C compiler's output (skipped when `cc -O0` and `-O2` disagree: undefined behavior);
  differences are kept in `tests/fuzz-failures/`.
- `make bench` counts instructions too *(MR)*, where `perf` works (Linux): a second table, steadier than
  seconds on a busy machine (`--counts off` / `--counts perf`), and columns in bench_results.csv.
- The quick reference *(MR)*: docs/QUICKREF.md (source; its examples run in the `c2-book` suite) and
  docs/QUICKREF.pdf, all of C² on one A4 page (`python docs/quickref.py` remakes the .html and .pdf).
- tests/test.py: `c2 -i: skipped` in a test's first lines leaves the interpreter mode out, as
  `c2 -C: skipped` does the C mode (both looked at the first 6 lines; now 8).
- `c2 --stats` and `C2_stats(c2)` *(MR)*: a report of the compile: its time (preprocessing, parsing,
  linking), lines (its own, from headers and modules), macros, functions (its own, from headers, from
  modules, those left out unused), MIR instructions, data sizes, imports and the program's own symbols.
- `C2_set_arena` *(MR)*: any number of instances at once (it was 8: each now gets its `malloc` and company
  made for it, with its arena built in), and `C2_arena_stats(c2, &used, &peak, &mapped, &frozen)`.
- Macros take any number of parameters *(MR)* (it stopped at 64: `too many macro parameters`).
- `__C2C__` is the compiler's version *(MR)*: `100` for 1.0.0 (it was 1).  The tour's demo_03 prints it
  and `__C2__`; demo_54 is now `demo_54_weak_functions`.
- `c2` without a file is a REPL *(MR)*, as python's or lua's: a declaration stays, a statement runs
  once, an expression without a `;` shows its value (`.print()`).  Open brackets, a `for (...)`
  waiting for its body or a trailing operator continue on the next line.  Each input recompiles the
  session and reloads it, globals keeping their values (each initializer runs once); declaring a name
  again replaces the earlier declaration in its place (a struct's values move to its new fields).  A
  mistake or a crash costs only that line; `exit` or Ctrl-D ends it.  `c2 -h` shows the usage.
  Tests: `tests/c2/NAME.repl` is typed at the prompt.

**C² language (.c2 files)**
- Ranges counting down start at their first end and never reach the second *(MR)*, as C's loops do: `n..0`
  is n down to 1 (`for (i = n; i > 0; i--)`, it was n-1 down to 0) and `10..0..-3` is 10 7 4 1.  An
  array's indices backwards: `reversed(0..n)`.  An unsigned counter stops at the second end.
- `a..=b` *(MR)* includes its second end, either way, stepped and reversed too: `0..=10`, `10..=0`,
  `0..=10..5`.  It stops by a flag, not by going one past, so `0..=255` works in a `u8` and `3..=0` in an
  unsigned.
- `s.pos()`, `posi()`, `rpos()`, `rposi()` *(MR)*: `find()`'s position plus 1, so 0 means not found and
  `if (long at = s.pos("x"))` is true even for a find at the start.
- `[[complete]]` on a function *(MR)*: every call gives every argument (by position or by name); one left
  to its default is an error.
- `name.weak(...)` *(MR)* calls a `[[weak]]` default: from its replacement, or the default itself when
  nothing replaced it.  It was `name.super(...)`, now an error that says so.
- Glyphs *(MR)*: `for (string g : s.glyphs())` walks what a reader takes for one character (an accent,
  a skin tone, a flag, a family emoji: Unicode 15.1's extended grapheme clusters, from its own tables,
  checked against Perl's `\X` on 70,000 random strings); `s.glyphs()` elsewhere is an `array(string)`.
  The tables (5 KB) are read only by a program that uses them: start-up is unchanged.
- `x.reversed()` *(MR)* is `reversed(x)` in a for-each, and text walks back by its UTF-8 characters
  (`u32`) too, not only its bytes.  `a.reverse()` turns an `array(T)` around in place (the elements move:
  nothing copied or destroyed) and `s.reverse()` a `string`, by characters.
- `a.front()` and `a.back()` *(MR)*, C++'s names for `first()` and `last()`, on an `array(T)` (where they
  can be assigned: `a.back() += 5`) and a `string`.
- A cast to a function pointer type picks an overload *(MR)*: `((void (*)(vec2 *))load)(&v)`.
- Unit tests *(MR)*: `#import "runtime/unittest"`, then `suite("name")`, `test(cond)`, `test(cond, "fmt",
  ...)` and `test_eq(got, expected)` in any `main()`s.  A `.` or `F` per check, a count per suite with
  its failures under it (`test_eq` shows both values: numbers compare as numbers, one type's values
  field by field, others by text), a failed `assert()` in the code tested counted too, the total at the
  end, and when any failed, the exit code is the first failure's line (at most 255 on Linux and macOS).
  With `-g`, a failure inside a helper lists the calls that led there.  Book chapter 16; tour demo_62.
- `#import "dir/name.c2"`, with the extension, is the module `dir/name` (it was looked for as a library,
  and on Windows `LoadLibrary` of the `.c2` file showed a system error box).  A library that fails to
  load (a 32-bit DLL, a file that isn't one) no longer shows that box: `#import` and a script's
  `dlopen` just fail.
- Fix: `printf("%.17g", 0.1 + 0.2)` gave `0.30000000000000005`: past 15 digits, `%e`/`%f`/`%g` are the C
  library's (exact) instead of stb_sprintf's.
- Local variables are destroyed where their block ends *(MR)*: a local of a type with a `[[destructor]]`
  is freed on every way out of its block (its end, `break`, `continue`, `return`), newest first and in
  one order with `defer`s.  `return x` and `({ ... x; })` hand `x` out instead.  A destructor empties
  its value, so an explicit `x.free()` is still fine, and an all-zero value isn't destroyed again.
  `goto` and `throw` past a block don't destroy its variables.  Copying a named value whose type has a
  destructor and no `[[copy]]` (`buf b = a;`) is now an error: two variables would free one buffer.
  The containers' `push`/`insert`/`set`, map keys and the generated `T_copy` move what they store.
- `array(T)`, `map` and `set` locals are freed where their block ends too *(MR)*.  Being pointers,
  storing one in a member, a global or another container variable moves it (the local is left empty),
  assigning to one frees its old contents, and starting one as another's alias (`array(int) a =
  h.bag;`) is an error: `h.bag.copy()` or `array(int) *a = &h.bag`.  A plain `int *p = a` only looks.
- Overloading by the whole signature *(MR)*: functions with the same first parameter can share a name
  when the rest differ (`say(text)`, `say(fmt, ...)`, `say(int code, text = "error")`, `say(void)`).
  Every argument takes part, named ones too: an exact type beats a promotion, which beats a conversion; a
  pointer never fits an integer; on a tie the one without `...` and with fewer defaults wins; else an
  error names both.  Such a set's symbols spell all their parameters (`say__str__va`); sets whose
  receivers all differ keep `int_show` and pick by the receiver as before.
- `s.append("hp %d", hp)` formats and `s.append("100%")` doesn't: `append` is two overloads, and
  `appendf` is gone.  The length form is `append_n(p, len)`.
- Method calls unroll too *(MR)*: `a.push(1, 2, 3 ...)`, `s.append("x", "y" ... )`, `b.add(1, 2 ... 10)` make one
  call per argument before the `...`, on one receiver evaluated once (it was an error).
- C functions named differently on POSIX and Windows answer to both names on both *(MR)*: `mkdir` /
  `_mkdir`, `getcwd` / `_getcwd`, `strcasecmp` / `_stricmp`, `popen` / `_popen`, `setenv` / `_putenv_s`,
  `realpath` / `_fullpath`, `strtok_r` / `strtok_s`, `localtime_r` / `localtime_s`, `sleep` / `Sleep` and
  more (book, chapter 1).  Each OS's own name is called directly; the other's is a small wrapper, compiled
  only when used.  C files get them through `<unistd.h>`, `<strings.h>`, `<direct.h>` or `<io.h>` when
  the system lacks that header (on Windows, always: MSVC's own don't parse).  `c2 -C` output reaches them
  too.  The wrappers are linked by name, so a host's `C2_add_symbol` and the sandbox still override both
  spellings, and a program declaring one with its own parameter names gets no warning.
- Start-up: a module's functions (the runtime's) are compiled only when the program uses them: a hello
  world starts in ~60 ms instead of ~200, and the test suites run in about half the time.  Functions the
  host fetches by name for reloads and `C2_reflected` are kept; `C2_get` of one the script doesn't use is
  NULL.  Also: a long `main()` under `-g` no longer runs out of registers (64K, was 16K).  Only a unit's
  own text is deferred: the generated `T_free`/`T_copy` were read after their text was freed (garbage
  errors in `serial.c2` on Windows), and so were error messages' source lines.
- `eval()` reads expressions *(MR)*: `eval("max_hp(hero) - hero.hp")`, `eval("hero.hp > 40 && hero.cls ==
  MAGE")`, `eval("hero.hp = hero.hp * 2")`: numbers, text, paths into globals, calls, arithmetic (`+`
  joins text), comparisons (enums by name, structs field by field), `! && ||`, and `global = value` at
  the top.  Still no compiler involved: it works in every build, `c2 -C` included.  demo_46 shows it.
- `[[name("...")]]` on an enumerator *(MR)*: `FullAuto [[name("Full Auto")]]` is called "Full Auto" by
  `name()`, `text()`, `T.value()`, f-strings and saved files.  (`[[name("a \"b\"")]]` reads escapes now.)
  The tour's demo_22 shows it.
- `for (x : reversed(e))` *(MR)*: e back to front, as part of the loop (no copy): ranges from their last
  value (`reversed(0..10..4)`: 8 4 0), arrays and `array(T)` from the end, maps and sets newest first
  (`keys()`, `values()` too), text by its bytes.
- Fix: `for (P p : items)` with `P` owning memory (a `string` inside) freed each item's memory at the end of
  every iteration (since locals free themselves): a for-each's variable is a borrowed copy, never freed.
- `let` is `auto` in .c2 files *(MR)*: `let n = 1;`, `let *p = &v;`, `for (let x : items)` (the runtime's
  `#define let auto`).
- Reflection of an opaque struct (`FILE`) gives a size of 0 instead of an error.
- Fix: a script's `atexit(fn)` crashed at exit, `fn` being code the host had already released (c2
  releases the program after `main`).  Each program's handlers now run, newest first, as it is released
  (after `main`, at a reload, at `C2_delete`), and on `exit()`.
- Tour *(MR)*: demo_59 (a hot reload, `[[persist]]` globals carrying over), demo_60 (the sandbox) and
  demo_61 (`c2 -C`, a program as plain C).
- An overloaded name as a function pointer *(MR)*: `void (*f)(vec2 *) = load;` (or `&load`, an argument
  of that type, a `return`) picks the overload of that type; none of that type is an error listing them.
- Map and set keys that own memory *(MR)*: a struct key with a `string` or an `array(T)` inside and no
  `[[operator==]]` / `T_hash` of its own is compared and hashed field by field (it was an error asking
  for both), so equal keys match wherever their text lives, and `x.hash()` agrees.  New in the runtime:
  `value_equal(reflect(T), &a, &b)`, `value_hash`'s partner.
- Calls picked by the type they make *(MR)*: where a value's type is known (an initializer, an assignment,
  a `return`, an argument, both branches of `?:`), `make(...)` with no `make` of its own calls
  `T_make(...)`: `vec3 v = make("{1,2,3}"); quat q = make("{0,0,0,1}");`, no macros.  With no type to go
  by (`auto v = make(...)`) it is an error listing the `T_make` there are.
- An overload set whose receivers differ falls back to matching every argument when none takes the first
  one's type as is (`vec3_make(4, 5, 6)` with `vec3_make(float, float, float)`).
- Maps combine as sets do *(MR)*: `A + B` (the right one's value where both have a key), `A & B` and
  `A - B` (the left one's), `A ^ B`, and `+=`, `&=`, `-=`, `^=` in place; each walks the smaller map.
- Tour: demo_31 says that passing a value only lends it, demo_48 that a throw with no `try` aborts, and
  the sets and maps demos show their algebra.
- `assert(cond, fmt, ...)` *(MR)*: the message is printf's (`assert(n < 2, "seen at %d", n)`), its
  arguments evaluated only when the assert fails.
- The integer rules of `-det` are the language's own *(MR)*: in C², an integer division by zero crashes
  everywhere, `INT_MIN / -1` is `INT_MIN` (and `% -1` is 0), and a float converted to an integer
  saturates (NaN gives 0), on every machine and back end, without `-det`.  `-det` still gives them to .c
  files, and gives every program runtime/libm.c2's math functions.
- `x.f()` no longer falls back to a plain function `f` *(MR)*: it calls `T_f` for a `T` (`int_f`,
  `double_f`, `str_f` for a `char *`, `Vec_f`: the names overloads use), an overload by receiver, or
  `any_f`.  `int twice(int)` no longer makes `21.twice()`; `int int_twice(int)` does.
- `name.super(args)` reaches the `[[weak]]` default a replacement replaced *(MR)*, instead of `_name()`:
  `void on_oom(size_t n) { log(n); on_oom.super(n); }`.  On a function that replaces nothing it is an
  error.
- Tour *(MR)*: the two method demos are one (demo_27_methods), demo_29 is `destructors`, the runtime
  demos no longer call `.free()`, demo_47 clamps the name to 4 characters; the files from 28 on moved
  down one.

### Nov/2026

**C² language (.c2 files)**
- `__C2__` now says a file is C² (.c2 or .h2), with the language's version, 202611; `__C2C__` (1) says
  the compiler is c2.c, for C files too.  `__C2_EXT__` is gone *(MR)*.
- Attributes *(MR)*: `[[tail]]` is `[[musttail]]`; `const N = 100;` (in .c2, `const` without a type) is `constexpr auto` (it replaces `[[const]] int N`); `[[const]]` is now `[[unsequenced]]`, gcc's `const`, for functions *(MR)*;
  `[[rename("hp")]]` is now `[[name("hp")]]`; attributes may follow a declarator
  (`int f(void) [[nodiscard]] {...}`, `int s = 0 [[persist]];`, `int hp [[clamp(0, 100)]];`); `[[weak]]`
  makes a function a default that a definition without it replaces; `_name()` calls the default (as
  `super`), and the replacement's own name means itself.
- Syntax *(MR)*: `int(3.9)`-style casts for non-struct types; `if (auto *x = get())` and
  `if (int n = f(); n > 3)`; `T x = c ? a : b` converts both branches to `T` (`string s = c ? "a" :
  f"b {n}"` works, and a `string` from a variable is copied); a trailing comma in calls and parameter
  lists; `auto *p = &v`; `array(T) a, b;` declares two arrays (not an array and a `T`);
  `f(a, b, c ... x, y)` calls `f` once per argument before the `...`, with the ones after it, which
  are evaluated only once, before the first call.
- Structs that own things *(MR)*: an `array(T)`, `map` or `set` member is owned too: the
  generated `T_free` frees it (its elements through their destructors) and `T_copy` copies it, so
  `hero.free()` frees `hero.bag`.  The compiler no longer leaks the text of `[[name("...")]]` and
  `[[deprecated("...")]]`.
- `C2_guard(c2, fn, ud)` *(MR, from Replay's feedback)*: host code calling scripts survives their
  crashes (bad memory access, division by zero, stack overflow, illegal instruction, `abort()`): the call
  returns the error with the script call stack, and the program is set aside (`C2_faulted`) until a
  compile succeeds.  POSIX: handlers on an alternate stack and `siglongjmp`; Windows x64: a vectored
  handler putting back the context captured on entry.  `C2_crash_handler` and the guard now keep the
  host's own signal handlers (put back after, called for crashes outside a guard).
- A debugger API *(MR)*: `C2_set_hook` (line, call, return and breakpoint events), `C2_breakpoint`,
  `C2_depth`, `C2_frame`, `C2_local`, `C2_local_text`, `C2_local_set`: pause a `-g` script, read and change
  its variables, as Lua's debug hooks.
- `C2_list_functions` / `C2_functions` *(from Replay's feedback)*: a program's functions with their
  prototypes and a call thunk each, from the host, `.c` files included.  `C2_diagnostics`: the messages
  as records `{file, line, column, severity, message}`.
- `c2` offers its own API (`C2_new`, `C2_compile`, `C2_get`, `C2_guard`...) to the programs it runs, so a
  host program can be tried with `c2 host.c` (tour/demo_59_embedding.c); messages of compiles a program
  makes aren't echoed by `c2` (the program shows them).  `#include "/an/absolute/path.h"` works.  A
  `[[weak]]` default keeps its own parameter names when its replacement renames them (it failed to compile).
  `c2.h` includes `<stddef.h>` (`size_t`).
- `C2_set_arena(c2, 1, max_bytes)` and `C2_arena_used(c2)` *(MR, from Replay's feedback)*: the
  programs' `malloc` & co. (the runtime's containers included) from an arena the instance owns, capped,
  kept across reloads, frozen after a crash `C2_guard` caught.
- runtime/debug *(MR)*: `debugging()` (a debugger attached), `breakpoint()` (stops in it, nothing
  without one), `assert(cond)` / `assert(cond, "why")` (a macro, as C's: it reports the condition's text
  and the caller's line, and with `-DNDEBUG` doesn't evaluate it), `asserting()` (whether it does: an
  `assert(enabled |= 1)` that runs or not), and the `[[weak]]` hooks `__on_breakpoint()` /
  `__on_assert(message, location)`.
  `__FILE__LINE__` is `"file:line"`; as a default value, the caller's.
- From Replay's feedback: `c2 -C` output no longer depends on `-fno-strict-aliasing` (memory is accessed
  through `may_alias` types; gcc and clang at `-O2` give the JIT's output on the whole tour, and the c
  test mode builds with `-O1 -fstrict-aliasing`, which catches it at -O1's cost; a run at `-O2` also
  found stb_sprintf printing `INT_MIN` wrong when built so: patched, see 3rd/README.md); `a[-1]` on an `array(T)` is its last element (it read the hidden
  header); an overload's name (`int_show` for `show(int)`) clashing with a function of the user's own is
  an error that says so, not a bare "redefinition".
- Libraries (`#import "SDL3"`, `#pragma comment(lib)`) are also looked for next to the importing file and
  next to `c2`; when none loads, the message lists the names and folders tried.
- Tour: demo 07 converts enums to strings and back *(MR)*; demo 43, the words the containers share
  (`count()`, `has()`, `find()`, `copy()`, `clear()`, `free()`, `for`), and the demos after it move up one
  *(MR)*.  tests/c2-reload does 100 reloads per mode, with 500 s (Windows took over 240).
- Tour *(MR)*: numbered `demo_01_...` to `demo_57_...` in teaching order (`tour/sort.py` renumbers
  after adding one); the FFI demo from plain C is a `.c` file; `make tour` / `make.bat tour` go back with
  `b` and quit with `q`.  The benchmark table shows the faster time of each row in bold (`tests/bench.py`
  prints it so).
- README: the comparison is now *C, C² and C++*, with FFI, and what C++ has that C² doesn't (templates,
  inheritance, lambdas, references, typed exceptions, threads).
- Containers *(MR)*: `a.copy()` copies each element (a `string` through its `[[copy]]`: it was a
  shallow copy before, so freeing both freed the strings twice); `a.find(v)` (index or -1) and
  `a.has(v)`, comparing as map keys do; `a.first()`, `a.capacity()`, `a.data()`, `a.begin()`/`a.end()`;
  `m.copy()` and `s.copy()` for maps and sets.
- Hashing *(MR)*: `x.hash()` on every value (runtime/hash, part of the runtime): numbers, enums,
  pointers, `char *` by text, structs field by field (not `[[skip]]` ones), arrays, maps and sets in any
  order; a `T_hash` replaces it.  kit.hash.h's `hash32`/`hash64`, `unhash32`/`unhash64`, plus
  `memhash(p, n)` and `strhash(s)`.  `runtime/set.c2` imports the map module (sets live there).
- `printf` and its family *(MR)*: stb_sprintf (3rd/stb_sprintf.h) by default, so output is the same
  on every platform (`%p` without `0x`, `%'d` with thousands separators); `-DC2_NO_STB_SPRINTF` builds
  with the system's.  Wide `%ls`/`%lc` still go to the system's; `%Lf` is `%f` (C²'s long double is a
  double).  `c2 -Crt` output uses it when `stb_sprintf.h` is on the include path.
- `eval("puts(\"hi\")")` reaches all of C²'s built-in C library once a program calls `eval`, not only
  the functions the program itself calls.
- Several `main()`s *(MR)*: all run, the imported modules' first, then the program's own files';
  each group sorted by file path, then as written; each gets what it takes of `(argc, argv, env)`; the
  first that returns non-zero ends the program with that result, else the last one's result is the
  program's.
- Strings *(MR)*: `string()`, `string("text")`, `string(NULL)`, `string(f"...")`, `string(s)` and
  `string("fmt %d", n)` (the old `string(p, len)` is `string_n(p, len)`); a `string` passes as a
  `const char *` in a call's arguments (`puts(f"hp {hp}")`), and is an error elsewhere (`.data()`);
  `split(delims, max_separators = 0)`, `lines()`, `array(string).join(sep)`, `match`/`matchi`
  (kit.string.h's wildcards), `find`/`findi`/`rfind`/`rfindi`, `count(c)`.
- Arrays destroy the elements that leave them (`free`, `clear`, `erase`, `resize`): an
  `array(string)`'s `free()` frees its strings (they leaked).
- `try(fn)`, `try(fn, arg)` and `try(fn, a, b)` *(MR)*.  Overloads on a function pointer's
  signature work now (the receiver key spells its parameters).
- `runtime/debug.c2`: `stacktrace(num, skip = 0)` *(MR)*, the `-g` call stack as text.
- The runtime includes saving/loading and documents (runtime/serial, runtime/doc) *(MR)*, and
  starts in about a third of the time: the c2 tool generates each function at its first call (`-eager`:
  all before `main`), and the compiler's name tables (registers, private names, typedefs, enumerators,
  keywords) are hashed.  A program with the whole runtime starts in ~90 ms here (it was ~65 ms with
  less of it, ~280 ms with serial).
- `eval()` reaches the C library functions a program uses (`eval("puts(\"hello\")")` said "no such
  function"); a deprecated function's warning no longer repeats from generated code.
- `#import "SDL3"` *(MR)*: when there is no module by that name, the library (SDL3.dll,
  libSDL3.so / .so.0, libSDL3.dylib / .0.dylib), from the system's path, then here; `#import "a;b;c"` tries
  each name in order, and the first that loads wins.  A library imported so whose name has SDL in it
  takes over the C functions it has (`memset` is `SDL_memset`), except `rand`/`srand` (SDL's differ) and
  the memory functions (`malloc`, `calloc`, `realloc`, `free`, `strdup`: one allocator for all memory).
- C and C²: `alloca` (and `_alloca`, `__builtin_alloca`) on every platform; `__FUNCSIG__` and
  `__FUNCTION__`; "';' expected" and the like are reported on the line that misses it, not on the next
  token's *(MR)*; on Windows, c2 switches the console to UTF-8 (chcp 65001) *(MR)*.
- README: the whole benchmark table, and a C² / C / C++ feature table *(MR)*.
- The runtime comes without asking *(MR)*: a `.c2` program has `#import "runtime"` (strings,
  arrays, maps, sets, coroutines, try/throw, reflection) when the runtime is there to find; writing it is
  still fine.  `-noruntime`, and `C2_runtime(c2, 0)` for a host, leave it out.  So `string`, `array`,
  `map` and `set` are taken names in .c2 (a function called `set` no longer compiles).
- A library's own headers *(MR)*: `#include <SDL3/SDL.h>` reads SDL's headers, as a C compiler
  would: a `<header>` that isn't the C standard's is looked for in `-I`, then `CPATH` / `C_INCLUDE_PATH`
  (`INCLUDE` on Windows), then the system's folders; not found is an error (it was ignored with a note).
  The standard's headers stay C²'s own, from any `-I`; one C² lacks is left out quietly (`<setjmp.h>` now
  gives `jmp_buf`, and Windows' `<process.h>` `_beginthreadex`).  `tour/demo_57_ffi_sdl3.c2`.  On the
  way, what real headers need:
  - identifiers up to 127 characters (longer than 31 were cut, and two that shared 31 clashed); bigger
    tables (functions, typedefs, structs, enumerators, globals) and hashed lookups for macros, globals,
    functions and the prescan's names; members grown as needed;
  - a header's `static` functions compiled only when used, and its `extern` variables imported only when
    used (Xlib's `_Xdebug`, curses' `acs_map`);
  - `__has_attribute(x)` and friends after macro expansion (glibc's `__glibc_has_attribute`);
  - `sizeof` and `typeof` of an expression at file scope (`sizeof(((T *)0)->field)` in
    `SDL_COMPILE_TIME_ASSERT`);
  - a struct defined twice the same way (C23; two headers each defining `struct timespec`);
  - GCC's type macros (`__SIZE_TYPE__`...), as glibc's headers use them.
  Checked with SDL3's headers (Linux and Windows settings) and glibc's, zlib, Xlib, cairo, curses,
  libpng, expat, fontconfig.
- Fixes found by having the runtime everywhere: overloads were missed once a program had 256 function
  names (the runtime has more), and two modules' private functions of one name were taken for overloads;
  a variable now hides a module alias of its name (`#import g = "..."` broke a `g.name` inside the
  runtime); a prototyped overload defined further down no longer became an import; call-by-name tables
  skip functions taking `int v[3]`.
- `tests/benchmarks`: the unused `#include <unistd.h>` is gone (Windows has none).
- `tests/verify.py` is now `tests/test.py` *(MR)* (`make test` and `tests/test.bat` call it).
- The `sandbox_byname` test asks for `strnlen` (in glibc, macOS's libc and ucrtbase.dll alike, and not in
  C²'s table) instead of `getpid`, which Windows only has as `_getpid`: it failed there.
- Map and set keys that own memory *(MR)*: a key type with `[[operator==]]` and `T_hash(T *)`
  compares and hashes through them, and the map keeps its own copy of each key (the type's `[[copy]]`,
  freed with its destructor).  `string` has `string_hash`, so `map(string, V)` and `set(string)` compare
  keys by their text: long keys no longer duplicate, and a key's temporary no longer dangles.  Missing
  `T_hash` is a compile error (and a key type with a destructor needs both).  Saving and loading use
  them too (`c2type.keyops`, new), and hot reload moves such maps entry by entry.
- `[]` on maps and sets, `+=` / `-=` on sets *(MR)*: `ages["bo"] += 7` is `ages.at("bo")`,
  `seen[k]` is `seen.has(k)`, `seen += k` adds `k` once, `seen -= k` removes it (fine when missing).  In
  .c2, `m[i]` is now always by key (a loop walks the entries); C keeps `m[i]` as the i-th entry.
  Set theory between two sets (`A + B`, `A - B`, `A ^ B` and their `=` forms) is in IDEAS, not done.
- `string s = "text";` and `s = "text";` own the string the constructor made: a long text was freed
  twice before (the temporary was destroyed after the variable took it).
- One loop for everything *(MR)*: `for (T x : things)`.  Ranges `a..b`,
  half-open both ways (`0..n` is 0 to n-1, `n..0` n-1 down to 0), with a signed constant step as a third
  part (`0..n..2`, `n..0..-2`); two variable ends need a step (the direction is never guessed at run
  time).  Text: `char` walks bytes, `u32` UTF-8 characters (`string`, `char [N]`, `const char *`).
  Arrays, `array(T)`, maps, sets: `T x` a copy that owns nothing, `T *x` (or `auto *x`) in place, `const
  T *x` to read; a map's entries, `m.keys()`, `m.values()`; a set's keys.  `reflect(T)` walks a type's
  fields, and a type with `bool T_next(T *it, X *out)` walks itself.  `0..10` lexes as a range in .c2.
  Tour demo 40; the demos after it move up one.
- Reflection and saving, one API: `x.verb(args)` *(MR)*.  `any` is a value and its type
  (`c2ref` before); a parameter of type `any` takes any value (the compiler passes its type and
  address), and `x.f()` on a value with no `f` of its own calls `any_f(x)`, so the runtime's `any_*`
  functions are methods of every value.  Renamed: `dump(x)` → `x.print()` (`x.print(stderr)`),
  `value_text` → `x.text()`, `to_json5(x)` / `to_xml(x)` → `x.json5()` / `x.xml()`, `save_json5(path, x)`
  / `save_xml` → `x.save(path)` (XML for a `.xml` path), `load_json5(path, x, &errors)` / `load_xml` →
  `x.load(path, &errors)`, `from_json5(text, x)` / `from_xml` → `x.parse(text)` (XML when it starts
  with `<`), `reflected(path)` → `global(path)`, `reflected_in(x, path)` → `x.find(path)`,
  `ref_text(r)` / `ref_set(r, text)` → `r.text()` / `r.set(text)`, `reflect_globals()` /
  `reflect_functions()` → `globals()` / `functions()` (the old two remain), `invoke` → `eval`;
  documents: `doc.open(path)` / `doc.parse(text)` (by extension, by first character), `d.real()` →
  `d.number()`.  Loading's messages name the type (`Hero.bag[1].count: ...`).
- `T.f(...)` calls `T_f(...)`, a function that belongs to the type (`doc.open(path)`), also where a
  module of the same name is imported.
- Functions by name *(MR)*: `eval("heal(hero, 20)", &result, &errors)` (runtime/serial) calls
  one of the program's functions from text: arguments by position or by name, defaults for the
  missing ones, globals (or their parts) passed as themselves or by address, other values read as
  loading reads them; `hero.hit(30)` calls `Hero_hit(&hero, 30)`.  `reflect_functions()` lists them
  (`c2func`: name, result, parameters with their names, types and whether optional, and a `call`).
- `foreach_field(T, X)` *(MR)*: a compile-time loop, `X(name)` once per field of `T` (as
  reflection sees them), each expansion compiled where it stands.
- `[[pure]]` checked: a pure function that writes a global or calls one that isn't pure (C's math and
  string functions are; `string`'s getters are marked `[[pure]]`) gets a warning.
- Fixed: `&s.f` on a small struct local (`Vec a; memcmp(&a.x, ...)`) was "cannot take the address":
  its members lived in registers.  `typeof(x.bits)` of a bit-field is its type (so `h.lvl.print()` works).
  A program with more than 2048 MIR items (big ones under `-g`) failed with "too many items": 16384
  now, found by hash.
- `[[pure]]` *(MR)*: C23's `[[reproducible]]` under a shorter name (gcc's `pure`): a call only
  computes its result, so throwing the result away is warned about; `[[reproducible]]` and
  `[[unsequenced]]` (gcc's `const`) do the same.
- An attribute C² doesn't know, in a `.c2` file, is a warning (`unknown attribute [[nodiscrad]],
  ignored`): a typo used to do nothing without a word.  Namespaced ones (`[[gnu::cold]]`) stay quiet.
  `__has_c_attribute` knows C²'s own attributes.
- The book has a chapter on attributes (18): all of them in one table, `[[pure]]`, and `[[persist]]`.
- By name *(MR)*: `reflected("hero.pos.x")` finds a global's part by path (`hero/bag[2]`,
  `scores[Ada]`, through pointers to structs): a `c2ref` with its type and address.  `reflected_in(x,
  path)` starts from any value, `reflect_globals()` lists the globals (a module's private ones and
  `[[skip]]` ones left out), `ref_text(r)` shows one, `ref_set(r, "250")` sets one from text.  The host
  has `C2_reflected(c2, path)`.
- What a field accepts *(MR)*: `[[clamp(min, max)]]` on numbers (and lists of them), `[[clamp(N)]]`
  on text (at most N characters, UTF-8; first named `[[range]]` and `[[maxlen]]`), `[[comment("...")]]`.  Loading and `ref_set` keep the
  nearest end of a range, or cut the text, and report it; saves write comments as `//` (JSON5) and
  `<!-- -->` (XML).  On the wrong kind of field they are errors.  `c2field` gains `comment`, `min`,
  `max`, `maxlen`, and `C2_CLAMP` in its flags.
- Reflection tables and enum names no longer carry over from one compile to the next in the same
  process (a host compiling several scripts, or reloading one, got stale tables).
- Tour demo 45, a console; hooks and SDL3 move to 46-48.
- Loading, and XML *(MR)*: `load_json5(path, x)` / `from_json5(text, x)` read a value back through
  its reflection table; `to_xml`, `save_xml`, `load_xml`, `from_xml` do the same in XML.  Fields match
  by name (or `[[rename]]`); a missing one keeps its value, an unknown one is ignored; owned values are
  rebuilt and the old ones freed; what doesn't fit is reported with its path
  (`hero.bag[1].count: an integer expected, not text`) and the rest still loads.
- Documents *(MR)*: `runtime/doc` parses JSON5 and XML into one tree of nodes, read by path
  (`d.integer("/window/width", 1280)`, `d.text("/button/@id")`, `d.count("levels")`), with a default
  for a missing value; a document that doesn't parse says where and why.  The parsers are rewritten
  from Kit's kit.data (JSON5 by Dominik Madarasz and r-lyeh, XML by Tor Andersson, public domain),
  fixed to return errors instead of stopping, to decode escapes, to read `1e5` as a float, to stop at
  the end of an unterminated string, to check that closing tags match, and to limit nesting.
- `runtime/serial` and `runtime/doc` are imported on their own (`#import "runtime/serial"`): in
  `#import "runtime"` they tripled the time every script took to compile.  `string_truncate(s, n)`.
- A C header included by a module (`<stdarg.h>`) declares its names for everyone, as in C: `va_list`
  was private to the first module that included it.
- Tour demos 43 (saving and loading) and 44 (documents); hooks and SDL3 move to 45-47.
- Saving, part C *(MR)*: `to_json5(x)` and `save_json5(path, x)` (new `runtime/serial`) write any
  value as JSON5 through its reflection table: structs as objects, arrays and `array(T)` as lists, enums
  by name, maps with text or enum keys as objects (others as `[key, value]` pairs), floats with the
  fewest digits that read back the same, `NaN`/`Infinity`.  `[[rename("health")]]` saves a field under
  another name; `[[skip]]` fields, pointers (but `char *`) and unions are left out.  The file is
  written to `path.tmp` and then renamed over `path`: whole, or not at all.  Tour demo 43 (hooks and
  SDL3 move to 44-46).
- `dump`, `to_json5` and `save_json5` free the copy they make (a named value with owned members was
  copied and leaked).  `typeof(Vec(1, 2))` is the type of that value.  A module's private function can
  be declared before it is defined.
- An enum's tag is a type name, as a struct's or a union's: `Dir d;` for `enum Dir d;` *(MR)*.
- Container methods *(MR)*: `a.push(x)`, `a.count()`, `ages.set("ana", 31)`, `ages.at("bo") += 7`,
  `seen.add(3)`, `x.free()`: the runtime's array, map and set macros, called as methods (on locals,
  members, parameters).  In .c2 a function-like macro right after `.` or `->` isn't expanded, so
  `.set(` is the method even though `set(K)` is a macro.  `array_foreach` / `map_foreach` iterators
  are plain element pointers.
- Reflection, part A *(MR)*: `reflect(T)` / `reflect(expr)` gives a `const c2type *` the compiler
  builds (name, kind, size, fields with exact offsets and bit-fields, enum names and values, element
  types, the `[[destructor]]` and `[[copy]]`); `string`, `array(T)`, `map(K, V)` and `set(K)` are kinds
  of their own.  `each_member`, `enum_name`, `dump(x)`, and f-strings print a whole struct, and an
  enum by name (`{e:d}` for its number).  `[[skip]]` on a field leaves it out of `each_member`, `dump`
  and saves; on a struct, union, enum or typedef, reflection knows nothing about the type.  `c2.h`
  declares the tables for hosts.  New `runtime/reflect`, tour demo 42 (hooks and SDL3 move to 43-45).
- `{"text"}` in a brace initializer builds a `string` member through its constructor, and in .c2 an
  array can be initialized from another of the same type (`int b[3] = a;`).
- `string_delete` is now `string_free` (`s.free()`) and `co_destroy` is `co_free` (`c.free()`), like every
  other deallocator *(MR)*.
- The runtime's folder is `runtime/` (was `rt/`) *(MR)*: `#import "runtime"` brings in all of it
  (`runtime/runtime.c2`), `#import "runtime/string"` one module.  `c2 -Cruntime` is another name for
  `c2 -Crt`.
- `#import g = "module"` names a module *(MR)*, in place of `#import "module" as g` (now an
  error that says so): the name first, like C++'s `namespace g = ...`.
- Folder modules *(MR)*: `#import "x"` takes `x.c2`, then `x/x.c2`, then `x/index.c2`.
- A constructor function converts *(MR)*: `string s = "hi";`, `f("hi")` for `f(string)` and
  `return "hi";` call `string("hi")`, as the constructor's first parameter takes a `char *` and the
  others have defaults.
- The tour in a new order *(MR)*: modules and scoped macros right after the preprocessor,
  overloading and arguments with the other function features, struct names and `.` on pointers next
  to methods; renumbered 01-44, each demo using only what the earlier ones showed.
- The book follows the tour's order: headers and modules in chapter 3, overloading with the other
  function features, struct names and `.` on pointers in the Methods chapter, the runtime (strings,
  containers, coroutines, try/throw) before debugging and C libraries, hooks with debugging.  Its
  string examples use `string s = "hello"`.
- Commutative operators *(MR)*: `2 * v`, `1 + v` and `3 == v` use the `v * 2` / `v + 1` / `v == 3`
  function; `[[noncommutative]]` (or `[[nocommutative]]`) on it says no.
- try/throw: only calls that may lead to a `throw()` are followed by a check (a whole-program call graph);
  the try demo went from a check after every call to three.
- Structs that own things *(MR)*: a struct with `string` (or other `[[destructor]]`) members gets
  `T_free` and `T_copy` member by member, nested structs and arrays included.
- `string` *(MR)*: `a < b` (so `> <= >=`, and sorting), `"x" + s`, `s += 'c'`.  Operator lookup no
  longer lets a `char` match a `char *` parameter, or the reverse.
- Copies *(MR)*: `[[copy]] T T_copy(const T *)`; storing or returning a named `T` copies it, so
  `string b = a;` gives `b` its own buffer.  Containers (`array_push`, `map_set`) move what they store.
- try/throw now unwind *(MR)*: every call returns through its `defer`s and destroys its temporaries;
  a flag checked after each call (only in programs that throw) replaced the coroutine pool, so `try` costs
  a call, works in `c2 -C` output and needs no minicoro.  `try`/`throw` moved to `runtime/try`.
- Destructors and temporaries *(MR)*: `[[destructor]] void T_free(T *)`; a call's `T` result is
  destroyed at the end of its statement unless it is stored, assigned or returned.
- f-strings *(MR)*: `f"{name}: {hp:.1f} hp"` makes a `string`, with the conversion picked by type.
- `T(x)` with `x` a temporary `T` is `x` (`string(f"...")`).  A typedef's name is a constructor too: `Vec3(1, 2, 3)`.
- Overloading by receiver: `load(vec2 *)` / `load(vec3 *)`, picked by the first argument, `<receiver>_<name>`
  symbols *(MR)*.  `x.f()` also finds `T_f()` for a typedef'd anonymous struct.
- Operators on structs *(MR)*: `[[operator+]] vec3 vec3_add(vec3, vec3);` for
  `+ - * / % == < <= > >= [] += -= *= /= %=` and unary `-` (`!=` from `==`, the other comparisons from
  `<`); operator functions may have defaulted extra parameters; `string` has `==` and `+=`.
- Hot reload *(MR)*: `[[persist]]` globals keep their values, `__on_reload()` runs after a reload.
- Review fixes *(MR)*: exact array lengths only for `.c2`/`.h2` declarations (plain `.h` keep C's
  meaning); a changed default is an error; a warning when parameter names change between declarations,
  when a `goto` skips a zeroed declaration, and when a member hides a method; `[[musttail]]`; clearer
  errors for `21.f()`, defaults using later parameters and pointers to `v[3]`.
- Constructors: `vec3(1, 2, 3)`, `vec3(z: 9)`, and `vec3 vec3(...)` as a type's own *(MR)*.
- Modules: `#import "dir/name"`, `[[export]]`, everything else private; `runtime/` is now made of modules *(MR)*.
- Type aliases `i8`..`i64`, `int8`..`int64`, `u8`..`u64`, `uint8`..`uint64`, `f32`/`flt32`, `f64`/`flt64` *(MR)*.
- `f()` means `f(void)`, as in C23 and C++ *(MR)*.
- Swift-style named arguments: `box(h: 3)`, the same as `box(.h = 3)` *(MR)*.
- `[[indeterminate]]` (C++26) and its alias `[[unclear]]`: a local that is not zeroed *(MR)*.
- `defer` and `countof` as keywords; `x.f()` on a struct `T` first looks for `T_f()`.
- `21.twice()` is a method call on an `int`; `21.0.twice()` and `21.f.twice()` on floats *(MR)*.
- File-scoped macros: `.h2` headers keep their macros, except what they `#export`.
- Optional parameters that use the earlier ones, defaults on function pointers, named arguments.
- Method calls `x.f(a)`, `p.x` on pointers, struct names as type names, exact array lengths `v[3]`.
- Zeroed locals, the common headers always included, 8-character constants, nested functions.
- Self tail calls run in constant stack (a warning says when they can't).
- Hooks: `__on_enter` / `__on_leave` for profilers and call stacks.

**C and its extensions (.c and .c2)**
- `[[math(precise)]]`, `[[math(libc)]]`, `[[math(fast)]]` on a function *(MR)*: which `sin`, `pow`...
  its calls reach, with or without `-det`: runtime/libm.c2's (included when a file asks for it), the C
  library's (`__c2_libc_sin`, even under `-det`), or faster ones (none yet: a warning, and the C
  library's).  runtime/libm.c2's functions are `__libm_sin`...; `-det` adds the standard names as
  `[[weak]]` wrappers.
- A global array of numbers with a constant initializer is data now, not code run before `main`
  (`-det` compiles 20 ms faster: libm's tables).
- `c2 -det` / `C2_set_deterministic(c2, 1)` *(MR, from Replay's feedback)*: the same results on
  every machine, for lockstep and replays.  An integer division by 0 crashes on ARM too (its divide gives
  0), `INT_MIN / -1` is `INT_MIN` and `INT_MIN % -1` is 0 (x86 crashed), and a float converted to an
  integer is the same out of range (NaN 0, else the nearest end; x86 gave `INT64_MIN`).  Defines
  `__C2_DETERMINISTIC__`.  No measurable cost on the benchmarks.
- runtime/libm.c2 *(MR)*: C²'s own math functions, which `-det` includes in every program (.c too):
  exp, exp2, expm1, log, log2, log10, log1p, pow, sin, cos, tan (Payne-Hanek for any argument), atan,
  atan2, asin, acos, the hyperbolics and their inverses, cbrt, hypot, erf, erfc, tgamma, lgamma, and the
  float versions.  Only `+ - * /` and `sqrt`, each rounded once, so the same bits on every machine;
  measured under 0.52 ulp for most, under 0.81 for the rest but tgamma of a negative (1.8).  Each is
  `[[weak]]`: a program's own `sin` replaces it.  `tests/c2/libm_det.c` checks a hash of thousands of
  results, the same on every platform and mode; tests/libm/ has the generators and the accuracy checks.
- `c2 -C`: a function or global named as the C library's (libm.c2's `sin`), or with a reserved name
  (`__dev_t`, `_X`), is renamed in the output (`c2_u_sin`), after the system headers: the C compiler
  took our `sin` for its builtin (gcc used glibc's), and lacc's `__dev_t` clashed with glibc's.
- Coroutines: a guard page under each stack (overflowing it is a crash report, not a corrupted heap),
  and 8 MB stacks for interpreted programs (MIR's interpreter uses kilobytes a call: `c2 -i` crashed
  on rt_coro.c2's deep recursion).
- A function's parameters stayed visible after its body: a later `typedef int x;` was hidden by an
  earlier parameter `x` (lacc's declarator-abstract.c failed with -det).  `C2_diagnostics` freed a file's
  text with the wrong allocator (a crash after some errors).
- A constant shift is folded as it runs: the count mod 32 for an `int` (`1 << 40` was 0 folded, 256 at
  run time).  A constant float converted to an integer out of range folds as `-det` says, everywhere.
- No fused multiply-add anywhere: `c2 -C` output and its runtime say so to the C compiler (ARM's gcc
  fuses by default), and so does c2 for stb_sprintf, so `printf` prints the same digits on ARM.
- `[[unroll]]` and `[[unroll(N)]]` before a `for`, `while` or `do` *(MR)*: the body is compiled N
  times in a row, with the condition tested between the copies, so one jump back per N iterations (a
  sum over an array: 25% faster with 4).  Plain `[[unroll]]` makes one copy per iteration for a loop
  counting between constants (up to 64), 4 otherwise.  A label, `static` or nested function in the
  body is an error, and the copies' warnings are said once.
- Tour and book: `[[unclear]]` (shorter) instead of `[[indeterminate]]` *(MR)*;
  `demo_43_dlsym_sdl3.c2` and `demo_44_ffi_sdl3.c2`, named by what they show *(MR)*.
- GNU labels as values: `&&label` and `goto *p`, also in `static void *tab[] = {&&a, &&b}` (threaded
  interpreters).  In `c2 -C` output they need GCC or Clang.
- Statement expressions: a label before the last statement (`done: r; })`) keeps `r` as the value;
  `({ ... s; }).x` and `(struct P){1, 2}.y` take postfix operators.
- Incomplete arrays: `extern int a[];` sized later in the file, and tentative `int a[];` (one element).
- GNU zero-length arrays (`char data[0]`), a stray `;` in a struct, `HUGE_VALL`.
- `-T` text mode: NaN and infinity in float data.  `c2 -C`: structs passed to `...` (printf of a struct
  of doubles) follow the ABI.
- The c2m suite passes: the tests meant to be rejected count as passing when C² rejects them, and the
  19 it can't run (c2m's own builtins and the like) are skipped, each with a `.skip` file saying why.
- `char a[] = ("wat");`: a string literal in parentheses initializes an array.
- `c ? NULL : p` has `p`'s type (`NULL` is a null pointer constant), as C requires.
- `__builtin_*_overflow`; `__has_builtin`, `__has_attribute`, `__has_c_attribute` in `#if`.
- Same results on every platform *(MR)*: `%ld` works on Windows too (fixed while compiling),
  gcc's bit-field layout everywhere with `#pragma ms_struct` for MSVC's, structs through `...` to C.
- `[[nodiscard]]` and `[[deprecated("why")]]` warn; the other standard attributes are ignored *(MR)*.
- `defer` (TS 25755) as `_Defer`, `_Countof` (C2y), GNU statement expressions `({ ... })` *(MR)*.
- K&R function definitions, `L"..."` / `L'x'` / `wchar_t` and `<wchar.h>`, `_Pragma`, digraphs, trigraphs.
- C23: `#embed`, `__has_include`, `__has_embed`, `#warning`, `#elifdef`, `__VA_OPT__`, digit separators,
  `bool`/`true`/`false`, enums with a fixed type, `typeof`, `auto`, `constexpr`, `u8'x'`.
- Uninitialized locals in `.c` follow C, with a warning when read before being set.

**Runtime (runtime/)**
- runtime/intern: `intern(s, len = SIZE_MAX)` gives one pointer per distinct text (equal texts compare
  with `==`); `intern(&str)` / `str.intern()` for a `string` (an overload); `intern_count()`,
  `intern_free()` (kit.stable.h's `stable`, `stable_len`, `stable_nuke`).
- `e.name()` on an enum value (`"EAST"`, NULL for no name); `t.first()` / `t.last()` on a string (0 when
  empty); `m.reserve(n)` / `s.reserve(n)` on maps and sets.
- printf prints infinities and NaNs as C does (`inf`, `nan`; stb_sprintf wrote `Inf`, `NaN`), and a NaN
  without its sign, the same on x86 (which makes -nan) and ARM.
- Enums by name, both ways, as the enum's own functions *(MR)*: `Dir.name(EAST)` ("EAST"),
  `Dir.value("EAST")` (a `Dir`; `-1` as a `Dir` when no enumerator has the name, or
  `Dir.value("UP", NORTH)`), `Dir.count()`.  `T.f(...)` on an enum with no `T_f` of its own is
  `enum_f(reflect(T), ...)` (runtime/reflect: `enum_name`, `enum_value`, `enum_count`); a program's own
  `Dir Dir_value(const char *)` wins.  `strhash(s, len = 0)` *(MR)*: with a length, the hash of the text's first `len` bytes at
  most (never past its end).
- try/throw *(MR)*: `try(fn, arg)` returns 0 or the code of a `throw(code)` below it; coroutines
  from a pool underneath.
- `string` *(MR)*: the constructor `string("hi")` (was `string_from`), `a + b`, `a - b` (removes every
  occurrence), `s[-1]`, `+=`/`-=`/`==` with another string, `remove`, `string_fmt`, `appendv`.
- Coroutines *(MR)*: `runtime/coro` on minicoro (`3rd/minicoro.h`): `co_create`, `co_resume`, `co_yield`,
  `co_status`, `co_destroy`; 1 MB stacks; hot reloads are refused while one is suspended.
- `map(K, V)` and `set(K)` in `runtime/map.c2` (part of `#import "runtime"`): dense entries plus a hash index.
- `string`: small-string optimized, 23 bytes inline *(MR: SSO design)*, plus `append`,
  `appendf`, `copy`, `equal`, `clear`, `reserve`, `string()`.
- `array(T)`: a plain `T *` with a hidden header *(MR: based on min.c)*.

**Embedding and tools**
- Hot reload: a persisted map or set whose key or value type changed moves entry by entry.
  `C2_safe_reload(c2, 1)` (off by default) makes the script's functions count themselves in and out,
  and refuses a compile while any runs (a script calling the host, which compiles, would return into
  released code).
- Every `tests/` suite has its LICENSE: ours (c2, c2-abi, c2-debug, c2-errors, c2-reload) are
  public domain (the Unlicense); c2m and benchmarks are MIR's (MIT), as lacc's and andrewchambers_c's
  were already theirs.
- Hot reload, a `[[persist]]` struct whose type changed *(MR)*: it moves field by field, through
  the reflection tables of both programs (when they import the runtime): fields match by name (or
  `[[rename]]`), numbers convert and meet a new `[[clamp]]`, an enum keeps its value's name, arrays keep
  their items (an `array(T)` is rebuilt when `T` changed), strings and containers move, function pointers
  inside move to the new functions; what can't move starts again with a warning naming it
  (`'hero.tag' starts again: its type changed from 'int' to 'string'`), dropped fields are freed.  It
  also catches a struct whose fields changed but whose size didn't (before, it was copied byte for byte).
- Sandboxed `exit()`, `_Exit()`, `quick_exit()` and `abort()` *(MR)* don't end the host: the
  script leaves every function, running their defers and passing any `try`, and the host's call returns;
  `C2_exited(c2, &code)` tells it (and clears it), `C2_run_main` returns exit's code.  `atexit()` is refused.
- `C2_sandbox(c2, on)` and `c2 -sandbox` *(MR)*, off by default: a sandboxed script's `remove`,
  `unlink`, `rename`, `fopen` for writing, `system`, `popen`, `exec*`, `dlopen`, `dlsym`,
  `MoveFileExA`... fail when called (-1, NULL or 0, errno `EPERM`; the runtime's saves return false), and
  nothing else is looked up by name in the C library or the OS (`'getpid' isn't available in the
  sandbox`, at compile time).  The host's symbols and the libraries it loaded still work.  A guard
  against mistakes, not a security boundary.
- `c2 -C -prefix ui_` *(MR)*: what the output defines is renamed `ui_...` (`ui_init`, `ui_main`,
  no C `main`), so several scripts compiled ahead of time link into one program.  The c2-abi suite
  links two, both with the runtime's string.
- Ahead of time without `c2_rt.c` *(MR)*: c2.c defines `c2_rt()`, so `c2 -C` output links with C²
  built as a library (`C2_NO_MAIN`), the way a game that embeds C² already has it, and gets the same C
  library, coroutines and try/throw as the JIT.  `c2 -Crt` stays, for programs without C² in them.
  The c2-abi suite builds and runs one such program.
- `make release` *(MR)*: optimized, no debug symbols (Windows `/DNDEBUG /MT /O2`); plain `make` builds
  with debug symbols (Windows `/DNDEBUG /Zi`, Linux/macOS `-O2 -g`).  `clang` combines with either, in any
  order.  The Makefile rebuilds `./c2` when switching.
- `c2-book`: `make test` runs every example of `docs/LANGUAGE.md` and compares its output with the book's
  *(MR)*.
- Call stacks show which frames resumed a crashed coroutine.
- `-T` (MIR text): `float` globals with an initializer are written `1.5f`, as MIR's reader wants; six lacc
  tests failed on it ("data operand is not of data type").
- Crash reports show each frame's variables *(MR)*: `hit(e = NULL, dmg = 5) at game.c2:5`, and the
  locals in scope below it.  `-g` keeps variables in memory for that (about twice as slow on call-heavy
  code, as `-O1` alone was 20%).  `verify.py` turns off Windows Error Reporting for its runs, so crashing
  tests exit at once.
- Windows: `C2_crash_handler` also installs a vectored exception handler, since an access violation in JIT
  code never reaches the C runtime's `SIGSEGV` (it can't walk frames without unwind data) *(MR)*.
- `-g` compiles at most at `-O1`: `-O2` dropped stores to the call stack's frames, so a crash in a small
  function showed garbage *(MR)*.  New suite `c2-debug` (an `abort()`, a null pointer, a crash in
  a coroutine, each checked against the call stack expected), and `make test` runs the other tests with
  `-g` too (mode `debug`).
- `verify.py` writes the book's examples with `\n` line ends on Windows too (`#embed` saw `\r\n`).
- `math.h`: the remaining `float` variants (`sinhf`, `lgammaf`, `lrintf`, `fmaf`...) and `fpclassify`.
- Debugging *(MR)*: `c2 -g` / `C2_set_debug` keep a script call stack, `C2_backtrace()` returns it and
  `C2_crash_handler(1)` prints it on a crash; `c2 -C` writes `#line` directives, so C debuggers step
  through the `.c2` source.
- `demo_embed.c` is now `example.c` (`make example`), rewritten *(MR)*: host symbols without a signature (`C2_add_symbol`) and with one
  (`C2_declare`, `C2_add_function`, `C2_add_variable`), a script that disagrees with the host, hot reload
  with `[[persist]]` and `__on_reload`.  A `.c2` script declaring a host function with other parameters is
  now an error (it became an overload that could never link).
- `#pragma comment(lib, "SDL3")`: a script binds a C library itself, as LuaJIT's `ffi.load` *(MR)*.
- `demos/` is now `tour/` (suite `c2-tour`, `make tour` runs it all) *(MR)*: new demos for C23, the C23
  preprocessor, qualified and aliased module names, and SDL3 by `dlsym` or by header + library; it replaces
  `demo_tour.c2`, `demo_module.c2` and `demo_sdl3.c2`, in teaching order: related demos sit together (constructors then destructors; string,
  its operators, f-strings; coroutines then try/throw).  A test whose first lines say `make test: skipped` is.
- `make test` runs our suites first (c2, c2-errors, c2-tour, c2-book, c2-abi, c2-reload), then c2m, lacc, andrewchambers_c.
- Typed host symbols: `C2_declare`, `C2_add_function`, `C2_add_variable` *(MR)*.
- `extern int (*fp)(int);` got its own storage instead of the host's variable (the parameter list reset `extern`).
- Hot reload contract in `c2.h`; `C2_keep_previous`, `C2_get_previous`, `C2_release_previous`;
  `tests/c2-reload/` (a host harness, in every mode).
- `C2_get` of a global without an initializer returned a wrong address.
- Lazy generation never worked on Windows: MIR's stub for a function's first call wrote its addresses
  10 bytes off (over its own instructions) and called the generator with a misaligned stack.  Fixed in
  `3rd/mir-x86_64.c` (marked `C²:`), the first changes to the vendored MIR.
- `CMakeLists.txt` moved to `docs/` (`cmake -S docs -B .build-cmake`); `make.bat` builds with `/O2`.
- Folders: MIR's sources in `3rd/` (was `mir/`); our own suites are `c2-*`: `tests/c2-errors/` (was `tests/c2/errors/`),
  `tests/c2-abi/`, `tests/c2-reload/`, and `demos/` runs as `c2-demos`.  `make test` / `make bench` stop early without `c2`.
- Less stack while compiling: argument lists of calls live on the heap (a `/Od` Windows build overflowed
  its 1 MB stack on nested `({ })`); `make.bat` gives `c2.exe` an 8 MB stack, as on Linux.
- Tests for compile errors and warnings: `NAME.expecterr` (`tests/c2-errors/`).
- Renamed to C²: `c2.c` / `c2.h` and the `C2_` API.
- `C2_load` / `C2_unload`: bind a header and a dynamic library, no extension needed.
- `C2_compile` returns the error text; tests run per suite (`make test c2`); `make tour`, `make demo`.
- Demos: `demo_tour.c2` (every feature), `demo_sdl3.c2` (an SDL3 window), `demo_embed.c` (the host side).

**Docs**
- `docs/LANGUAGE.md` *(MR)*: the C² language as a book, in teaching order, with every example run for
  its output; the README keeps a summary.
- `demos/`: one `demo_NN_<feature>.c2` per C² feature, a few lines each, numbered in reading order (each adds
  one idea to the earlier ones); `make test` runs them (suite `c2-demos`) *(MR)*.
- `IDEAS.md` sorted by value for effort; designs for reflection (with Kit's API), operator attributes
  (`[[operator+]]`) and modules (`#import`).
