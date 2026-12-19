# C²

c2.h is a single-header embeddable compiler with a JIT, which compiles both C and the C² language too.

c2.h lets you load dynamic libraries and run C scripts: compile them, call them, reload them
while running, and keep going if one crashes. Most of C89, C95, C99 and C11, and much of C23
and C2y is supported (`#embed`, `constexpr`, `typeof`, `auto`, `[[attributes]]`, `countof`, `defer`...).

For files named `.c2`, c2.h adds a newer language, **C²**, which is a superset of C that stays
much closer to C than C++ does, while adding methods, strings, containers, reflection, serialization,
test suites, units and more.

A C² program is still a C program: the same types, memory layout, calling convention and libraries,
so the two mix freely.

## C² first look

```c skip
struct vec2 { float x, y; };
struct Hero { string name; int hp; vec2 pos; };              // struct names are types

void Hero_hit(Hero *h, int damage = 10) { h.hp -= damage; }  // a method, a default argument

int main() {
    Hero hero = {"Ada", 100};                      // locals start zeroed
    hero.hit(damage: 25);                          // named arguments
    puts(f"{hero.name} has {hero.hp} hp");         // f-strings

    hero.print();                                  // reflection: any value prints...
    hero.save("hero.json5");                       // ...and saves (JSON5, or XML for .xml)
}

// $ ./c2 hero.c2
// Ada has 75 hp
// Hero { name = "Ada", hp = 75, pos = vec2 { x = 0, y = 0 } }
```

C libraries need no bindings, and no `#if`s per platform. With SDL3 installed:

```c skip
#include <SDL3/SDL.h>  // C² reads C headers as a C compiler would...
#import "SDL3"         // ...and loads the library: SDL3.dll, libSDL3.dylib or libSDL3.so

int main() {
    SDL_ShowSimpleMessageBox(0, "C²", "Hello from a C library, no bindings", NULL);
}
```

The whole C² language is specified in **[LANGUAGE.md](LANGUAGE.md)**,
on one page in **[QUICKREF.md](QUICKREF.md)**, one feature per file in [tour/](../tour/).

## Quickstart

```
make                      # build c2 (Windows, Linux, macOS)
c2                        # a REPL: declarations stay, statements run, an expression shows its value
c2 hero.c2                # compile, JIT and run main()
c2 -C -b hero.c2 > hero.c # or translate to C, one file for any C compiler: cc -O3 hero.c -lm
```

## How C² works

Design began with an old need: a stb-style C library that compiles C scripts on the
fly, mainly for game scripting; that is able to parse a large part of C, includes a preprocessor, 
is fast and small, and leaves code generation to a separate engine, so the compiler itself stays
free of platform details. TinyCC came closest, but it wasn't quite that.

So C² is a C89..C2y front end (preprocessor, parser, type checker) that keeps each function in its own
small IR, optimizes it there, and hands it to MIR, Vladimir Makarov's code generator, which JIT-compiles it.

``` mermaid
flowchart TD
    A["C / C² source"] --> B["Preprocessor, parser<br/>and semantic analysis"]
    B --> G["C²'s own IR, per function optimizer"]
    G --> C["MIR intermediate representation<br/>MIR's optimizer and register allocator"]
    C --> D["JIT<br/>native code, generated as functions are first called"]
    C --> E["Interpreter<br/>where generating code isn't allowed"]
    C --> F["C output (c2 -C)<br/>any C compiler, on Windows, macOS or Linux"]
```

One front end, several ways to run: the JIT, MIR's interpreter (`c2 -i`), or C for another compiler
(consoles, WebAssembly, a release build with the platform's optimizer, a debugger on the `.c2` lines).

## What C² adds

The guiding principle: syntax that improves the ergonomics of C, not a second paradigm competing with it.

Most of C² removes repetition rather than adding concepts:

- The common headers always there (no `#include <stdio.h>`).
- Macros that stay in their header.
- Modules, private by default.
- Default and named function arguments.
- Struct names as types, and `.` on pointers.
- Struct methods as plain functions named `T_f`, so no vtables and no hidden costs.
- Struct constructors as calls, and operators as attributed functions.
- Struct destructors and copies (`[[free]]`, `[[copy]]`), and other operators (`[]`, `++`, ...).
- Struct inheritance without a second object model: a first member `super` lends its fields and methods.
- Struct swizzles (`v.zyx`).
- Generic functions: `bool heavier(T *a, S *b)`, a version per set of argument types, plain C underneath.
- Tuples, `(int, string) parse(const char *s)`, and taking a struct apart: `auto (n, msg) = parse("42");`.
- For-each over everything `for (x : things)`, with half-open ranges `for (int i : 0..10..2)`.
- Each function compiled only when a program uses it, and the runtime's parts too: a hello world starts in about 11 ms (Linux).
- The same results everywhere: the printf family is stb_sprintf's, so output is identical on every platform,
  and `char` is signed on every target.
- POSIX and Windows spellings of the OS functions work on both systems; `long` is 64-bit on Windows too.
- Bit-fields follow one layout, and multi-character constants (`'ab'`) one value.
- `-det` makes math functions, division by zero and float-to-int conversion deterministic across machines.
- C libraries from their own dll+headers, no bindings (`#include <SDL3/SDL.h>` + `#import "SDL3"`), `<windows.h>` included.
- Packages from GitHub: `#import "https://github.com/user/repo"` or `c2 pkg add`.
- Call stacks for scripts (`c2 -g`), and literate programs (`c2 tutorial.md`).
- A runtime written in C² itself: `string`, f-strings, `array(T)`, `map(K, V)`, `set(K)`, reflection,
  JSON5/XML serialization, coroutines, `try`/`throw`, `eval()`, test suites, units (`10km`, `64KiB`),
  and allocators: arenas and your own, per string, container or module (`[[allocator(myalloc)]]`).

## Embedding C²

Build MIR's `3rd/mir.c` and `3rd/mir-gen.c` with the program below. 

Read the [complete example](../example.c) or the [**EMBEDDING.md**](EMBEDDING.md) guide for full details.

```c skip
#include <stdio.h>
#define C2_IMPLEMENTATION                            /* in one file of the program: the compiler too */
#include "c2.h"
typedef struct { float x, y, z; } Vec3;
Vec3 vec3_add(Vec3 a, Vec3 b) { return (Vec3){a.x + b.x, a.y + b.y, a.z + b.z}; }   /* a host function */
int score;                                           /* a host variable */

int main() {
  float dt = 1 / 60.f;
  C2 *c2 = C2_new();
  C2_declare(c2, "typedef struct { float x, y, z; } Vec3;");          /* types every script sees */
  C2_add_function(c2, "Vec3 vec3_add(Vec3 a, Vec3 b);", (void *)vec3_add);   /* scripts just call it */
  C2_add_variable(c2, "int score;", &score);                              /* ...and use score */
  const char *err = C2_compile_file(c2, "game.c");  /* "" on success, else the errors */
  if (*err) puts(err);
  Vec3 (*update)(float) = (Vec3 (*)(float))C2_get(c2, "update");
  update(dt);
  C2_compile_file(c2, "game.c");                      /* hot reload; on error the old code stays */
  C2_load(c2, "sdl.h", "SDL2");                       /* bind a C library: header + SDL2.dll/.so/.dylib */
  C2_delete(c2);
}
```

## More C²

<details><summary><b>Quick reference</b></summary><br/>

[![C² on one page: QUICKREF.md, every example tested](QUICKREF.png)](QUICKREF.md)

</details>

<details><summary><b>Comparing C, C² and C++</b></summary><br/>

C² sits between the two: C's model (plain structs, pointers, no hidden calls but the ones you declare)
with a handful of C++'s and newer languages' conveniences, and a runtime.  This table is meant to be
honest both ways: what C² adds to C, and what C++ has that C² doesn't.

| Feature | C | C² | C++ |
|---|---|---|---|
| **Types and generic code** | | | |
| `_Generic` selection | ✔️11 | ✔️ | ❌ (overloading) |
| templates / generics | ❌ | ✔️ generic functions: `T`, `S`... worked out at each call, a version per set of types (no generic structs; containers are built in) | ✔️98, concepts 20 |
| `auto`, `constexpr` variables, `nullptr`, `typeof` | ✔️23 | ✔️ (and `const N = 100;`) | ✔️11 (`decltype`) |
| `constexpr` / `consteval` functions | ❌ | ❌ | ✔️11 / 20 |
| references (`int &r`) | ❌ | ≈ `.` on a pointer reads as one (`p.x`, `p.f()`), and `x.f()` passes `&x` | ✔️98 |
| move semantics | ❌ | partly: a stored container moves, `pop()` moves out, `let (a, b) = f()` moves members out | ✔️11 |
| `long double`, `_Complex`, `_BitInt` | ✔️ | ❌ (`long double` is `double`) | ✔️ (`std::complex`) |
| `_Atomic`, `stdatomic.h` | ✔️11 | ✔️ (seq_cst, objects of up to 8 bytes) | ✔️11 (`std::atomic`) |
| struct names as types (no `typedef`) | ❌ | ✔️ | ✔️98 |
| tuples, `(int, string) f()`, `r.0` | ❌ | ✔️ (structs underneath; named too, `(int n, string msg)`) | ✔️11 (`std::tuple`; `std::pair` 98) |
| taking a struct apart, `let (a, b) = f();` | ❌ | ✔️ (and `(a, b) = (b, a)`) | ✔️17 (structured bindings) |
| enums with a fixed type, `enum Dir : u8` | ✔️23 | ✔️ (and the name as a type) | ✔️11 (`enum class` scoped) |
| binary literals, digit separators `1'000` | ✔️23 | ✔️ | ✔️14 |
| multi-character constants, `'SAVEGAME'` | implementation-defined | ✔️ up to 8, in source order | implementation-defined |
| designated initializers `{.x = 1}` | ✔️99 | ✔️ | ✔️20 (in order only) |
| RTTI, `dynamic_cast` | ❌ | `reflect(T)` instead | ✔️98 |
| smart pointers (`unique_ptr`, `shared_ptr`) | ❌ | ❌ (owners with `[[free]]`) | ✔️11 |
| **Functions** | | | |
| default arguments, `f(int x = 1)` | ❌ | ✔️ | ✔️98 |
| named arguments, `f(y: 2)`, `f(.y = 2)` | ❌ | ✔️ | ❌ (designated initializers 20) |
| overloading | ❌ (`_Generic`) | ✔️ by all the arguments, and by the type wanted (`vec3 v = make(...)`) | ✔️98 by the arguments |
| one call per argument, `f(a, b ... x)` | ❌ | ✔️ | ❌ (fold expressions 17) |
| nested functions | ❌ (GNU) | ✔️ (no captures) | ❌ |
| lambdas, closures | ❌ | ❌ | ✔️11 |
| guaranteed tail calls, `[[musttail]]` | ❌ | ✔️ self calls | ❌ (clang's `[[musttail]]`) |
| `[[weak]]` defaults with a call to the default (`name.weak()`) | ❌ (compiler extensions) | ✔️ | ❌ |
| variadic functions | ✔️ (`...`, `va_list`) | ✔️ | ✔️ (and variadic templates 11) |
| several `main()`s (module initialization) | ❌ | ✔️ | ❌ (static constructors) |
| **Objects** | | | |
| methods, `x.f()` | ❌ | ✔️ (any `T_f(T *)`, on any value) | ✔️98 (members only) |
| constructors, destructors, copies | ❌ | ✔️ (temporaries destroyed; a value kept in a variable is freed by you, or by its owner) | ✔️98 (RAII: every scope exit) |
| operators on structs, `[[operator+]]` | ❌ | ✔️ | ✔️98 (more of them, and `=`) |
| swizzles, `v.zyx`, `v.xy = w` | ❌ | ✔️ (structs of 2 to 4 one-letter numbers) | ❌ |
| inheritance | ❌ | ✔️ a first member `Base super`: its fields and methods, down a chain; a `Derived *` passes as a `Base *` (no multiple inheritance) | ✔️98 |
| virtual functions, interfaces | ❌ | ❌ (function pointers) | ✔️98 |
| access control (`private:`), namespaces | ❌ | modules: private by default, `#import g = ...` | ✔️98 |
| modules | ❌ (headers) | ✔️ `#import`, `[[export]]` | ✔️20 (little used yet) |
| macros scoped to their header | ❌ | ✔️ (`.h2`, `#export`) | ❌ |
| **Control flow** | | | |
| for-each and ranges, `for (int i : 0..10)` | ❌ | ✔️ | ✔️11 (no range syntax; `std::views::iota` 20) |
| `if (auto *x = get())`, `if (int n = f(); n > 3)` | ❌ | ✔️ | ✔️98 / 17 |
| `defer` | ✔️2y (TS) | ✔️ | ❌ (RAII) |
| exceptions / try-throw | ❌ (`setjmp`) | ✔️ `try(fn)` / `throw(code)`: an int, no typed catch | ✔️98 typed, with unwinding |
| coroutines | ❌ | ✔️ stackful (minicoro) | ✔️20 stackless |
| statement expressions `({ })` | ❌ (GNU) | ✔️ | ❌ (GNU) |
| **Library and data** | | | |
| strings, arrays, maps, sets | ❌ | ✔️ built in, a plain pointer each | ✔️98 STL, far larger (algorithms, iterators) |
| allocators: arenas, per container, per module | ❌ (`malloc` only) | ✔️ one C function each; `[[allocator(a)]]` on a container, string or `#import`; stale use stops | ✔️98 (a template parameter), `std::pmr` 17 |
| f-strings, `f"hp {hp}"` | ❌ | ✔️ | ❌ (`std::format` 20) |
| reflection | ❌ | ✔️ every type, at run time | ❌ (C++26, compile time) |
| save/load JSON5 and XML, `x.save(path)` | ❌ | ✔️ | ❌ |
| `x.hash()` on any value | ❌ | ✔️ | ❌ (`std::hash` per type) |
| threads, thread-locals | ✔️11 (`threads.h`, `_Thread_local`) | ✔️ (the same) | ✔️11 |
| a loop on every core, `#pragma omp parallel for` | ❌ (OpenMP, a flag) | ✔️ always on | ❌ (OpenMP; `std::execution::par` 17) |
| the same `printf` output on every platform | ❌ (each C library's) | ✔️ (stb_sprintf) | ❌ |
| call stacks at run time, `stacktrace()` | ❌ | ✔️ (with `-g`) | ✔️23 (`std::stacktrace`) |
| run code from text, `eval("heal(hero, 20)")` | ❌ | ✔️ | ❌ |
| **Language details** | | | |
| `[[attributes]]` | ✔️23 | ✔️ (more of them, and after declarators) | ✔️11 |
| `countof`, `#embed`, `__VA_OPT__` | ✔️2y / 23 / 23 | ✔️ | ❌ / ❌ (26) / ✔️20 |
| `int(3.9)` casts | ❌ | ✔️ | ✔️98 |
| zeroed locals | ❌ | ✔️ (`[[unclear]]` to opt out) | ❌ |
| trailing comma in calls, `f(a, b,)` | ❌ | ✔️ | ❌ |
| **C libraries (FFI)** | | | |
| use a C library from its header | ✔️ (compile, then link) | ✔️ (`#include` + `#import "SDL3"`, in a script, no link step) | ✔️ (compile, then link) |
| load a library by name from source, `#pragma comment(lib)` | MSVC only | ✔️ every platform | MSVC only |
| `dlopen` / `dlsym` | POSIX (`LoadLibrary` on Windows) | ✔️ on Windows too | POSIX |
| **Tools** | | | |
| native executables, debuggers, sanitizers | ✔️ | through `c2 -C` and a C compiler | ✔️ |
| JIT, hot reload keeping state (`[[persist]]`), embedding as scripts | ❌ | ✔️ | ❌ |
| a host API: compile and call scripts from C (`c2.h`) | ❌ (libtcc) | ✔️ | ❌ |
| a guard for scripts, `C2_sandbox` (not a security boundary) | ❌ | ✔️ | ❌ |
| hooks at every function's entry, `__on_enter` | ❌ (`-finstrument-functions`) | ✔️ | ❌ (the same flag) |
| C output, `c2 -C` | — | ✔️ (for any C compiler) | ❌ |
| a library's headers, `#include <SDL3/SDL.h>` | ✔️ | ✔️ | ✔️ |
| packages, `#import "https://github.com/user/repo"` | ❌ | ✔️ `c2 pkg` (GitHub repositories) | ❌ (vcpkg, Conan: not part of the language) |
| maturity: compilers, books, ecosystem | decades | one compiler, young | decades |

A number is the standard that brought it (98: C++98, 11: C11 or C++11, 23: C23, 2y: the next C).

</details>

<details><summary><b>Coverage</b></summary><br/>

C² compiles most of C89, C95, C99, C11, and a few C23/C2Y features; listed as follows.

### Supported C
- C89: types: `char`, `short`, `int`, `long` (signed and unsigned), `float`, `double`, `void`, `enum`, pointers, function pointers, multi-dimensional arrays
- C89: `struct` / `union`: by value, nested, bit-fields; `typedef`; `const`, `volatile`; `static`, `extern`, `register`
- C89: every operator, with C precedence; `if`, `switch` (jump tables when dense), `for`, `while`, `do`, `break`, `continue`, `goto`, `return`; variadic functions; static locals; recursion
- C89: multi-character constants, up to 4 characters, packed in source order on every target: `'12'` == 0x3132, `'1234'` == 0x31323334
- C89: trigraphs (`??=` is `#`...) in `.c` files; `.c2` files follow C23, which removed them
- C89: K&R function definitions (`int max(a, b) int a, b; { ... }`; undeclared parameters are `int`)
- C89: wide literals `L"..."` / `L'x'` and `wchar_t` (as in the host C library: 32-bit elsewhere, 16-bit
  UTF-16 on Windows); `wchar.h`: the `wcs*` / `wmem*` string functions and `wcstod`/`wcstoll`/`wcstoull`
- C89: implicit `int` (`static x;`) and implicit function declarations (they return `int`: wrong for anything returning a pointer, `long` or `double`, so include the header)
- C89: preprocessor: `_Pragma("...")` (C99) and digraphs `<: :> <% %> %: %:%:` (C95); `#define` (object- and function-like, `#`, `##`), `#undef`, `#if` / `#ifdef` / `#ifndef` /
  `#elif` / `#else` / `#endif` with `defined()`, `#include` (`"file"` next to the includer, then `-I`
  dirs, then as `<file>`; `<file>`: the C standard's headers are C²'s own, any other is read from `-I`, `CPATH` /
  `C_INCLUDE_PATH` (`INCLUDE` on Windows) and the system's folders (on Windows without `INCLUDE`, the
  newest Windows SDK's and MSVC's, where they install), so a library's real header works:
  `<SDL3/SDL.h>`, `<zlib.h>`; its `static inline` functions are compiled only when called), `#error`, `#line`, `#pragma` (`once`; others ignored), `__FILE__`, `__LINE__`, `__DATE__`, `__TIME__`
- C89: headers, built in and mapped directly onto the host C runtime: `assert ctype errno float limits locale math signal stdarg stddef stdio stdlib string time`, and the multibyte functions (`mblen mbtowc wctomb mbstowcs wcstombs`).  `malloc`/`free` are the host's own, so memory passes freely between host and scripts.
- C99: `long long`, `_Bool` (`stdbool.h`), `inline`, `restrict`, `//` comments, `__func__`
- C99: declarations anywhere, including in `for (int i = 0; ...)`
- C99: designated initializers, compound literals, flexible array members
- C99: variable-length arrays (outermost dimension); hex floats; `\u` / `\U` escapes in strings (UTF-8)
- C99: variadic macros (`__VA_ARGS__`)
- C99: headers: `stdbool stdint inttypes`; `snprintf`, `isnan`/`isinf`/`isfinite`/`fpclassify` and the `math.h` float variants (`sinhf`, `lrintf`, `fmaf`...)
- C11: `_Static_assert`, `_Generic`, `_Alignof`, `_Noreturn` (`stdnoreturn.h`), `stdalign.h`
- C11: `_Alignas` on struct members (accepted on variables, but ignored there)
- C11: anonymous `struct` / `union` members; `u8"..."` strings
- C11: `u"..."` / `U"..."` strings and `u'x'` / `U'x'` characters (16-bit, 32-bit), `uchar.h` (`char16_t`, `char32_t`, and C23's `char8_t`; its conversions are C²'s own, UTF-8 on every OS)
- C11: `threads.h` (threads, mutexes, condition variables, `tss_*`, `call_once`: pthreads or Win32 underneath) and `_Thread_local` (each thread's own copy, from the first value); the runtime is safe on several threads (each its own allocator stack and try/throw; the allocators' counters locked once a second thread starts). Not in `-i`, which interprets on one thread
- OpenMP: `#pragma omp parallel for`, no flag needed (`private`, `firstprivate`, `lastprivate`, `reduction`, `num_threads`, `if`; the scheduling is C²'s own), `critical`, `atomic`; every other `#pragma omp` is ignored, the code running on one thread. No `omp_...()` functions, and `_OPENMP` isn't defined
- C89: `volatile`: every read and write made, in order
- C23: preprocessor: `#embed` (with `limit`, `prefix`, `suffix`, `if_empty`), `__has_include()`, `__has_embed()`, `#warning`
- C23: digit separators (`1'000'000`), binary literals (`0b101`)
- C23: `bool` / `true` / `false` as keywords; `#elifdef` / `#elifndef`; `__VA_OPT__`
- C23: enums with a fixed underlying type (`enum E : unsigned char`), and enums with values beyond `int` (their type is the first of `unsigned`, `long long` that fits them all)
- C23: `constexpr` (an integer one is a named constant, usable in array sizes and `case` labels); `[[attributes]]`: `[[nodiscard]]` (warns when a call's result is thrown away) and `[[deprecated("why")]]` (warns at each call) work; the others are accepted and ignored, since C² has no warnings for them to silence; several can share one list, as C23 allows: `[[export, operator+=]]`; `alignas` / `alignof` / `thread_local` as keywords
- C23: `typeof` / `typeof_unqual` (also `__typeof__`), `auto x = expr;` type inference, `u8'x'` character literals (`unsigned char`)
- C23: `nullptr`, `static_assert` (message optional), empty initializers (`= {}`), unnamed parameters in definitions, labels before declarations
- C2y: `_Countof(array)` (`countof` with `<stdcountof.h>`): the element count of an array (a pointer is an error; a variable-length array's is computed at run time)
- defer TS (ISO/IEC TS 25755): `_Defer stmt;` (`defer` with `<stddefer.h>`) runs `stmt` when its block is left (closing brace, `return`, `break`, `continue`), latest first; the return value is taken before.  Not supported in functions with `goto`/labels; no jumps out of a deferred statement.
- GNU: statement expressions `({ int t = f(); t * t; })`, the value of the last expression statement;
  `c ?: b`; case ranges (`case 1 ... 5:`); `__INCLUDE_LEVEL__`, `__BASE_FILE__`, `__TIMESTAMP__`;
  `__signed__`, `__const`, `__volatile`; `<alloca.h>`; `#import` (an `#include` done once)
- GNU/clang: `__builtin_add_overflow` / `_sub_` / `_mul_` (exact result, `1` if it doesn't fit the result's type); in `#if`, `__has_builtin`, `__has_attribute`, `__has_c_attribute` (what C² supports), `__has_feature` / `__has_extension` (0)

### Missing from standard C
- C89: `long double` as its own type (it is `double`; `1.0L` is a `double`)
- C89: `setjmp.h`: `setjmp` / `longjmp`
- C89: `locale.h`: only `setlocale` and the `LC_*` constants (no `localeconv`)
- C95: wide character I/O and classification (`wprintf`, `fgetws`, `wctype.h`...); `printf("%ls")` works
- C99: `_Complex` / `_Imaginary`; headers `complex.h fenv.h tgmath.h wctype.h`
- C99: pointers to variable-length arrays (`int (*p)[n]`); only the outermost dimension may be variable
- C99: non-ASCII identifiers (UCNs or UTF-8 in names)
- C11: `aligned_alloc`
- C11: an `_Atomic` struct or union (its members are plain); memory orders weaker than seq_cst (taken as seq_cst)
- C23: `_BitInt`; taking the address of an integer `constexpr`
- C23: `u8"..."` is an array of `char`, not of `char8_t` (`u8'x'` is `unsigned char`, as C23 says)

### Differences from standard C
- Reading a local before setting it warns in `.c` files (`'var' is used uninitialized`).
- Multi-character constants pack their characters deterministically, in source order: `'12' == 0x3132`, `'1234' == 0x31323334`.
- Self tail calls (`return f(...);` inside `f`) become loops, so tail recursion of any depth runs in
  constant stack.  When that can't be done (a local's address is taken, a variable-length array is in
  scope, `...`, struct parameters or results) the call stays recursive and a warning says why.  With
  hooks (below) every call stays a call.  `[[tail]] return f(...);` turns that warning into an error.
- `long` is 64-bit on every platform, Windows included.  On Windows, literal formats given to the
  `printf` / `scanf` families are fixed while compiling (`%ld` becomes `%lld`), so `%ld` works everywhere.
  Inside the Windows SDK's headers (and any other found in the system's folders) `long` is 32-bit, as
  the DLLs behind them were built: `DWORD`, `LONG` and the structs made of them match Windows'.
  Declared by hand instead (`typedef unsigned long DWORD;`), they'd be 64-bit: c2 warns, naming the
  32-bit type to write.
- Bit-fields use gcc's layout on every platform.  After `#pragma ms_struct on` (as in gcc and clang),
  structs get MSVC's layout, for sharing them with MSVC-built code; headers mounted with `C2_load` get it
  automatically on Windows.
- Structs passed through `...` to C functions (`printf("%g", s)`) follow the platform ABI.
- The `printf` family (`printf fprintf sprintf snprintf` and their `v` forms) is
  [stb_sprintf](https://github.com/nothings/stb_sprintf)'s, so a program prints the same on every
  platform: the digits are glibc's, ties to even; `%p` is `0x1234` (`(nullptr)` for null), `%'d` groups
  thousands, and wide text (`%ls`, `%lc`) is UTF-8 whatever the locale.  More than 17 digits (`%.20f`)
  go to the system's; `%f` prints zeros after its 18th significant digit (from 1e12 or so).  `c2 -b`
  output does the same when `stb_sprintf.h` is on its include path.  Build with `-DC2_NO_STB_SPRINTF`
  for the system's.
- Hooks: when a script defines `void __on_enter(const char *func, const char *file, int line)` and/or
  `__on_leave(...)` (or the host provides them with `C2_add_symbol`), every other function calls them on
  entry and before each return: profilers, script call stacks, tracing.  Without them nothing is emitted.
- `void __on_crash(const char *func, const char *file, int line)`, when a program defines it, is called on a
  crash instead of c2's report (which names the function, or the line and the call stack with `-g`).
- Extra: `<dlfcn.h>` on Windows too (LoadLibrary/GetProcAddress); `strdup` in `<string.h>`.
- On Windows, by-value structs of 3, 5, 6 or 7 bytes to/from external functions are not supported
  (MIR passes them in a register, MSVC by reference).
- One translation unit per compile: no object files, no linking of several `.c` files, no debug info, no
  inline assembly.  Native executables only through `c2 -C` and another C compiler.

</details>

<details><summary><b>Build</b></summary><br/>

Build C² by typing `make` on a terminal (Windows/Linux/macOS):

```
make                  # build C² for development: unoptimized + debug symbols
make release          # build C² for release: optimized without debug symbols
                      # (to develop, plain make: much faster to build, and the tests barely notice)
make clang            # build C² with clang / clang-cl: make clang release, or make release clang
make test [SUITE...]  # all test-suites, or only those: make test c2 c2-abi  (-v: why; -k NAME: matching tests)
make bench [NAME]     # the benchmarks, or the ones matching NAME: make bench fib
make fuzz             # 200 random programs, c2's output against cc's: make fuzz ARGS="--time 3600" (an hour)
                      # (Linux/macOS: make test ARGS="c2 -v", make bench ARGS=fib)
make example          # build and run the embedding example (example.c)
make tour             # run every demo in tour/, one feature each
make tidy
```

Manually, with any of these options:

```
cl /O2 /DNDEBUG /MT c2.c 3rd\mir.c 3rd\mir-gen.c                                     # Windows (cl or clang-cl)
cc -O2 -DNDEBUG -fsigned-char -fno-tree-sra c2.c 3rd/mir.c 3rd/mir-gen.c -lm -ldl -lpthread -o c2  # Linux, macOS
cmake -S docs -B .build-cmake && cmake --build .build-cmake --config Release         # CMake (generic)
```

`-DNO_MIR=ON` would build `c2` alone, without the JIT (only `-S` and `-E` work)

</details>

<details><summary><b>Usage</b></summary><br/>

```
c2                        a REPL, as python's or lua's: declarations stay, statements run, an expression shows its value
                          (bash's keys and history; ~/.config/c2/prelude.c2 imported at the start; --no-prelude: not)
c2 file.c [args...]       compile, JIT and run main(argc, argv); its result is the exit code
c2 main.c2 util.c [--] [args...]   a program in several files, each its own translation unit (static names its own)
c2 tutorial.md            a literate program: the file's ```c / ```c2 blocks, in order (```c2 skip: not that one)
c2 --each tutorial.md     each block with a ```text block after it run, and checked against it (-x c2: ```c is C²)
c2 -S file.c              print MIR text instead of running
c2 -E file.c              print the preprocessed source
c2 -i file.c [args...]    the same with MIR's interpreter (no machine-code generator)
c2 -C -b file.c > out.c   translate to C (no JIT at all), the runtime in it: cc -O3 out.c -lm
c2 -C file.c > out.c      the same, without the runtime: compile it with c2_rt.c (c2 -b, or --bootstrap)
c2 -C --target linux f.c  the same, for one OS only (windows, macos, linux; the default writes all three)
c2 -C -b --target wasm f.c2 > f.c   for WebAssembly: emcc -O2 -sMEMORY64=2 f.c -o f.html (tests/wasm.py)
c2 -C -prefix ui_ ui.c2   the same, with what it defines named ui_... (ui_init, ui_main): scripts link together
c2 -O0..-O3 file.c        optimization level: C²'s IR passes from -O1, unrolling, recursion and functions called once from -O2, and MIR's (default -O2; lower compiles faster)
c2 -eager file.c          generate every function's code before main (the default: each at its first call)
c2 -noruntime file.c2     a .c2 program without the runtime (which it otherwise gets without #import)
c2 -g file.c              keep a script call stack: a crash prints where each function was
c2 -v file.c              errors in detail: their line, the #include chain, where a missing header was looked for
c2 --stats file.c         when the program ends, a report of the compile: time, lines (local, library, system), macros, functions, data, symbols;
                          and of the run: memory (unfreed, peaks), files, console, sockets, main() calls, time, exit code
c2 --stats-code file.c    each function compiled: file:line, prototype (static or not), MIR instructions; --stats-data: each global, its size
c2 -sandbox file.c        no deleting, renaming or writing files, starting programs or loading libraries
c2 -det file.c            deterministic: the same results on every machine (math functions, division by 0, float to int)
c2 -T / -A file.c         debug: run through the MIR text path / print what the C API built
options: -Idir, -Dname[=value]
```

</details>

<details><summary><b>Platforms</b></summary><br/>

| Target (MIR backend) | OS | Status |
|---|---|---|
| x64 | Windows | tested |
| x64 | Linux | tested |
| x64 | macOS | tested (in the CI since 1.0.4) |
| ARM64 | Windows | not supported (yet)
| ARM64 | macOS (Apple Silicon) | tested |
| ARM64 | Linux | tested (an emulator; in the CI since 1.0.4) |
| ppc64le | Linux | needs its `va_list` layout and predefined macros |
| s390x | Linux | needs its `va_list` layout, predefined macros and big-endian `__BYTE_ORDER__` |
| riscv64 | Linux | needs its `va_list` layout and predefined macros |
| WebAssembly | browsers, Node | by C: `c2 -C --target wasm`, then emscripten (no JIT there; threads, coroutines and signals not tried or not working yet) |
| 32-bit CPUs | Many | not supported (C² assumes 64-bit pointers).

</details>

<details><summary><b>Benchmarks</b></summary><br/>

`make bench [name]`; C² is timed compiling and running, gcc only running.  The last column divides the
best of the four gcc times by C²'s: above 1.00x C² is faster.  Best of three runs (`array`, which waits for memory: the
median of six; `gcc -O3` rearranges its two loops, and hardly waits).  "Compiling" is the part of C²'s time before `main()`, at most
(`c2 -eager --stats`: every function's machine code; by default, only of those that are called); gcc took 34 to 97 ms for each of the
small ones, and 1.7 and 1.9 s for bzip2 and minilua, not counted here.  Where a program's code lands in memory moves its time, by up to
20%.

|   Benchmark (Linux x86-64, Dec/2026) |     gcc |   gcc -O1 |   gcc -O2 |    gcc -O3 |        C² | gcc / C² | compiling |
|-------------------------------------:|--------:|----------:|----------:|-----------:|----------:|---------:|----------:|
|                                array |   5.50s |     1.81s |     1.80s |  **0.51s** |     1.63s |    0.31x |      2 ms |
|                         binary-trees |   2.43s |     2.19s |     1.86s |  **1.80s** |     1.83s |    0.98x |      3 ms |
|                                  fib |   2.62s |     1.52s | **0.52s** |      0.59s |     1.20s |    0.43x |      1 ms |
|                      funnkuch-reduce |   2.34s | **2.02s** |     2.14s |      2.43s |     2.15s |    0.94x |      3 ms |
|                                 hash |   4.71s |     3.90s |     3.95s |      3.95s | **3.68s** |    1.06x |      6 ms |
|                                hash2 |   7.07s |     3.86s |     3.75s |  **3.44s** |     4.40s |    0.78x |      6 ms |
|                             heapsort |   7.89s |     8.12s |     5.54s |      5.29s | **4.89s** |    1.08x |      2 ms |
|                                lists |   6.84s |     3.27s |     2.99s |  **2.78s** |     3.29s |    0.84x |      4 ms |
|                           mandelbrot |   5.47s |     2.61s | **2.52s** |  **2.52s** |     2.73s |    0.92x |      2 ms |
|                               matrix |  16.52s |     5.71s |     2.50s |  **2.49s** |     2.85s |    0.87x |      2 ms |
|                          method-call |   3.26s |     2.92s | **2.81s** |      3.16s |     3.79s |    0.74x |      2 ms |
|                                nbody |   7.43s |     2.25s | **2.24s** |      2.45s |     2.27s |    0.99x |      4 ms |
|            particles (struct locals) |  10.61s | **1.66s** |     1.75s |      1.74s |     1.85s |    0.90x |      2 ms |
|                                sieve |  10.42s |     2.12s | **1.74s** |  **1.74s** |     1.76s |    0.99x |      2 ms |
|           smallpt (structs by value) |  13.59s |     5.40s |     4.41s |  **4.07s** |     4.35s |    0.94x |     10 ms |
|                        spectral-norm |   8.45s | **4.18s** | **4.18s** |  **4.18s** |     4.39s |    0.95x |      3 ms |
|                               strcat |   4.95s | **4.08s** |     4.32s |      4.33s |     5.01s |    0.81x |      2 ms |
| minilua (Lua 5.1 running mandelbrot) |   3.51s | **2.63s** |     2.68s |      2.79s |     2.87s |    0.92x |    216 ms |
|                                bzip2 |   2.55s |     1.43s | **1.39s** |      1.40s |     1.63s |    0.85x |    128 ms |
|             **19 benchmarks, total** | 126.16s |    61.68s |    53.09s | **51.66s** |    56.57s |    0.91x |    398 ms |

</details>

<details><summary><b>Tests</b></summary><br/>

`make test [suite ...]` runs them.  Next to a test, `NAME.expect` holds its expected output,
`NAME.expectrc` its exit code, and `NAME.expecterr` lines that must appear in the compiler's messages,
in order; a test whose `.expecterr` has an error is meant not to compile.  Our own suites are named
`c2-*`; the others come from other C compilers' test-suites.

| Suite | Tests | Windows | Linux | Notes |
|---|---|---|---|---|
| `c2-tour` | 70 | 100% | 100% | the [tour/ demos](../tour/): each must compile and exit with 0 (the 3 SDL3 ones are skipped) |
| `c2-book` | 99 | 100% | 100% | the [book's examples](LANGUAGE.md) and the [quick reference's](QUICKREF.md): each must print what it shows; and both documents through `c2 --each` |
| `tests/c2` | 293 | 100% | 100% | C² features and runtime (`// shape:` lines: the code's size, its checks, its loops; `NAME.repl`: typed at `c2`'s prompt; `repl_tty.py`: its keys at a terminal; `pkg_local.py`: `c2 pkg` on a GitHub of files; `c2 --self-test`) |
| `tests/c2-errors` | 135 | 100% | 100% | C² compile errors and warnings |
| `tests/c2-abi` | 548 checks (460 on Windows) | 100% | 100% | host ⇄ script calls, typed host symbols, `C2_load`, a script compiled ahead of time |
| `tests/c2-reload` | 404 checks | 100% | 100% | hot reload and crash containment, in JIT, interpreter and lazy modes; threads |
| `tests/c2-debug` | 13 | 100% | 100% | `-g` crash reports: the call stack printed must be the expected one |
| `tests/andrewchambers_c` | 67 | 100% | 100% | |
| `tests/lacc` | 266 | 100% | 100% | C89 to C11 and GCC's keywords; 8 skipped (`NAME.skip`): variable-length arrays past the first dimension, printf's `%p`, undefined conversions |
| `tests/8cc` | 30 of 37 (25 on Windows) | 100% | 100% | each a `testmain()` with its own checks; 7 skipped (`NAME.skip`): GCC extensions c2 doesn't take, implicit int, x87's long double |
| `tests/qcc` | 31 of 32 | 100% | 100% | |
| `tests/picoc` | 20 of 22 (19 on Windows) | 100% | 100% | its tests that are C (not scripts) |
| `tests/algo-c` | 121 of 123 (96 on Windows, 102 on macOS, 101 on Intel's) | 100% | 100% | Okumura's algorithms in C, output against GCC's; other systems' `rand()` and `long` skipped there |
| `tests/rcc` | 112 of 177 | 100% | 100% | Dmitry Stogov's rcc: declarations, initializers, VLAs, and 68 programs to reject; 65 skipped (`NAME.skip`): GNU extensions, `musttail`, checks c2 doesn't make |
| `tests/tcc` | 131 of 200 (130 on Windows) | 100% | 100% | TinyCC's (LGPL, only read by the runner), kept by rcc; 69 skipped (`NAME.skip`) |
| `tests/cpp` | 58 of 63 | 100% | 100% | the preprocessor, `c2 -E`: rcc's, TinyCC's and Paul Mensonides' |
| `tests/c2m` | 106 of 124 | 100% | 100% | 18 skipped, each with a `NAME.skip` saying why: c2m-only builtins (`__builtin_prop_*`, `__builtin_jcall`), setjmp across JIT frames, `%Lf`; a test's other files: `NAME.files` |

`make fuzz` (on Windows, `python tests\fuzz.py`) writes random C programs (`tests/fuzzgen.py`) and runs each at `-O0`, `-O1` and `-O2`, with `-g`,
`-gg`, `-i`, `-det` and through `c2 -C`, against the C compiler's output.  A difference is cut down to the few lines that
show it, in `tests/fuzz-failures/`.  `--csmith` and `--yarpgen` take [Csmith](https://github.com/csmith-project/csmith)'s and
[YARPGen](https://github.com/intel/yarpgen)'s programs instead.

</details>

<details><summary><b>Limitations</b></summary><br/>

- 64-bit only
- No `long double`: just `double`
- Threads: a C² context is used by one thread at a time; several threads may compile at once, each with its own
- One translation unit per compile: no object files; `#import` modules instead
- Its own standard C headers: other libraries' headers are read; some may not parse
- Where supported: JIT, elsewhere: the interpreter, or `c2 -C` to decay to plain C.
- Windows: by-value structs of 3, 5, 6 or 7 bytes to external functions: not supported
- Not a security sandbox: a C² program can do whatever a C program can (files, memory, the network, native
  calls).  `C2_sandbox` guards scripts you control against mistakes, not hostile code.  Run only code you
  trust, packages included: an `#import "https://..."` downloads code that runs when the program does.
- No `setjmp` / `longjmp` (`<setjmp.h>` gives the type only); `_Alignas` on a variable is ignored (struct
  members only)
- Out-of-bounds indexes (arrays, not plain pointers), NULL pointers and, in C files, signed overflow are checked with `c2 -gg` only; stale containers with `-g`, partly

</details>

<details><summary><b>Packages</b></summary><br/>

A package is a GitHub repository with a topic: `c2-package` ones install into `pkg/`, `c2-package-dev`
ones into `pkg/dev/` (next to `c2`, or under `$C2_PKG_DIR`).  GitHub is the registry: tag a repository to publish it.
A module in it is `repo.c2` or `index.c2`; `c2 pkg new name` makes one.  The whole story: **[PACKAGES.md](PACKAGES.md)**.

```sh
c2 pkg dir                         # what's there, [x] what's installed
c2 pkg add user/repo               # its default branch's latest commit (user/repo@v1.2: a tag, branch or commit)
c2 pkg syn *                       # every installed one to its newest commit; del removes (what c2 pkg installed only)
c2 pkg add main.c2                 # every package main.c2 (and its packages) #import by URL, at the refs named
```

```c
#import "pkg/vec2"                          // an installed one
#import "https://github.com/bob/noise"      // installed while compiling, if it isn't yet
```

A compile installs a package an `#import` by URL names when it's missing, saying so on stderr; when it can't,
the error names the `c2 pkg add` to run (`c2 pkg add main.c2`: all of a program's).  To pin one, name its commit (`@3f5a9c0...`).  Downloads: WinINet on
Windows, `curl` (or `wget`) elsewhere, and `tar` to unpack; `$GITHUB_TOKEN`, when set, lifts GitHub's 60
requests an hour.  Code installed this way runs on your machine when you compile and run it: pin what you trust.

</details>

<details><summary><b>Editors</b></summary><br/>

A `.c2` file is C with C²'s additions, so any editor's C mode colours it.  Telling an editor so:

- GitHub: Add `*.?2 linguist-language=C` into your `.gitattributes` file, so C² displays as C.
- VS Code: `"files.associations": { "*.c2": "c", "*.h2": "c" }` in the settings (the workspace's
  `.vscode/settings.json`, or your own).
- Vim: `au BufRead,BufNewFile *.c2,*.h2 setf c` in your `.vimrc`, or `// vim: ft=c` as a file's first line.
- Emacs: `(add-to-list 'auto-mode-alist '("\\.[ch]2\\'" . c-mode))`, or `// -*- mode: c -*-` as its first line.
- Sublime Text: View > Syntax > Open all with current extension as... > C.
- Notepad++, CLion and the rest: map the `.c2` and `.h2` extensions to C in their settings.
- A C or C++ language server (clangd, Microsoft's C/C++) will underline what C² adds (`f"..."`,
`for (x : 0..10)`, methods, `#import`): turn its diagnostics off for `.c2` files, or keep only the colours.

</details>

<details><summary><b>Credits</b></summary><br/>

- [MIR](https://github.com/vnmakarov/mir "MIT Licensed"), the code generator.
- [zloc](https://github.com/peterigz/zloc "PD or MIT licensed"), the TLSF allocator.
- [minicoro](https://github.com/edubart/minicoro "PD or MIT0 licensed"), the coroutines library.
- [stb_sprintf](https://github.com/nothings/stb_sprintf "PD or MIT licensed"), the printf library.

</details>

<details open><summary><b>Links</b></summary><br/>

- [IDEAS.md](IDEAS.md), what's next.
- [CHANGELOG.md](CHANGELOG.md), what's new.
- [EMBEDDING.md](EMBEDDING.md), how to integrate C² into your C codebase.
- [PACKAGES.md](PACKAGES.md), how to use, make and publish packages (`c2 pkg`).
- [LANGUAGE.md](LANGUAGE.md), the book language; also [in one page](QUICKREF.md) or [image](QUICKREF.png).
- [tour/](../tour/) is full of short demos, one feature each, in teaching order.

</details>

<details open><summary><b>License</b></summary><br/>
    
- Everything is put into the public domain, see [LICENSE.μ](../LICENSE.μ).
- [tests/](`tests/`) subfolders come from different places and keep their own licenses.

</details>
<!--

> [!NOTE]
> Background information people should see, even when skimming.

> [!TIP]
> An optional shortcut or a better way to do something.

> [!IMPORTANT]
> Something people must know or do to succeed.

> [!WARNING]
> Something that needs attention right now to avoid problems.

> [!CAUTION]
> A risky action, like one that deletes data or can't be undone.

> [!WARNING]
> **It is recommended to use the release tags.**<br/>
> Unexpected API breaking changes may occur until the language specification is frozen.

-->