# Local changes to 3rd/, and what went upstream

Every change we make to vendored code is marked `C²:` in the code and listed here, with whether it has
been sent upstream.  When updating a library, keep these unless upstream has the fix.

| File | Change | Upstream |
|---|---|---|
| `mir.c` | the scanner's "numeric constant out of range" only for an overflow, not a subnormal float | ready: patch 0009 below |
| `mir.h`, `mir.c`, `mir-interp.c`, `mir-gen-*.c` (all five targets) | `fsqrt` / `dsqrt`, square roots in one instruction | ready: patch 0013 below |
| `mir-gen.c` | LICM moves only the loop's own instructions (one after the loop went before it, ahead of its input) | ready: patch 0003 below |
| `mir.h`, `mir.c`, `mir-gen.c` | `MIR_func`'s `max_opt`: a function's own highest optimization level (`-g`: the runtime's and huge ones at -O1) | ours |
| `mir-gen.c` | dead-store and dead-code elimination keep accesses whose nonalias is `__c2v...` (volatile ones, and `-g`'s frame) | ours, with the next |
| `mir-gen.c` | GVN's `expr_eq`/`expr_hash` tell memory apart by its alias and nonalias (as `mem_expr_eq` does): c2's volatile accesses, each with a nonalias of its own, are never merged | ours for now: a candidate for upstream, with a `volatile` flag on memory instead of tags |
| `mir.c`, `mir-gen.c` | build guards at the top (NDEBUG, gcc's `no-tree-sra`, char signed), `return NULL` after an assert | ours: c2's build |
| `mir-x86_64.c` | Windows lazy-generation stub: address offsets, and stack alignment at the hook call | upstream since Dec/2026 (ccdb2e4): ours dropped |
| `mir-gen-aarch64.c` | Apple `va_start` skips the named arguments passed on the stack | upstream since Dec/2026 (b61570d): ours dropped |
| `mir-gen.c`, `mir.h` | `MIR_VALUES_DONE` (`max_opt`): no SSA form and its passes for a function c2 optimized: `MIR_simplify` keeps its addresses whole, `split_addresses` splits those the target can't take | ours |
| `mir.h`, `mir.c`, `mir-interp.c`, `mir-gen-x86_64.c` | `ROL`, `ROLS` (rotate left) and `TBEQ`, `TBEQS`, `TBNE`, `TBNES` (branch on op1 & op2), x86-64 and the interpreter | ours |
| the same and `mir-gen-aarch64.c` | `ROR`, `RORS` (rotate right) and `FBNLT`, `DBNLT`, `FBNLE`... `DBNGE` (branch when not <, <=, >, >=: so when unordered too), x86-64, aarch64 and the interpreter | ours |
| the same | `FMIN`, `DMIN`, `FMAX`, `DMAX` (a < b ? a : b, a > b ? a : b; NaN and -0 as in C), x86-64, aarch64 and the interpreter | ours |
| `mir-gen.c` | `remove_zero_extensions`: `uext32` of a value whose definitions all leave zeros in the upper half (x86-64, aarch64) is a move, which coalescing removes | ready: patch 0016 below |
| `mir-code-alloc-default.c` | Windows: `VirtualFree` with `MEM_RELEASE` needs a size of 0: generated code was never freed | ready: patch 0017 below |
| `mir.c`, `mir.h`, `mir-gen.c` | `MIR_set_code_batch`: pages of code become writable once per link; code holders of at least 64 KB | ready: patch 0018 below |
| `mir-gen.c` | the cost of splitting live ranges is counted in executions, as what it's compared with | ready: patch 0019 below |
| `mir-gen-x86_64.c`, `mir.c` | float and double constants stay immediates: read from the constant pool where they're used (0.0: `pxor`); loops aligned to 16 bytes | ours |
| `mir.h`, `mir.c`, `mir-interp.c`, `mir-gen-x86_64.c`, `mir-gen-aarch64.c` | `FFLOOR`, `DFLOOR`, `FCEIL`, `DCEIL`, `FTRUNC`, `DTRUNC` (`roundss`/`roundsd`, needs SSE4.1; `frintm`, `frintp`, `frintz`) | ours |
| `mir-gen.c` | `coalesce`: a float that doesn't live across calls isn't joined with one that does, where no FP register is saved by the callee | ours |
| `mir-gen.c` | `combine_rmw`: `[m] = [m] op x` is one instruction (x86-64) | ours |
| `mir-gen.c` | `obsolete_var_p`: a load is combined past other reads of its address's register | ready: patch 0015 below |
| `mir.c` | in a function c2 optimized, only callees of up to 20 instructions are inlined: c2 inlined before it | ours |
| `mir-gen.c` | `set_bb_weights`: a `switch`'s weight divided between its cases | ready: patch 0014 below |
| `stb_sprintf.h` | a NaN prints without its sign | ours: x86's default NaN is negative, ARM's positive |
| `minicoro.h` | none: v0.2.0 as released | |
| `zloc.h` | none (C² supplies the missing functions in `runtime/tlsf.c2`) | not yet: issue 3 below (peterigz/zloc) |

MIR took both earlier patches in Dec/2026 (MIR updated to 61e3b7e then); the one left is written
out in full here.  `git log --oneline -- 3rd/` lists every commit that touched
these files, should an unmarked change ever be suspected.

## The details

**mir.c, numeric constants** (Dec/2026).  MIR's text scanner (since 39cb155) reports "numeric constant
out of range" whenever `strtof` / `strtod` / `strtold` set `errno`, but they set `ERANGE` for a subnormal
result too (glibc), so a valid `9.9999461e-41f` (FLT_TRUE_MIN-range, c2's tests/c2/mathf.c2) was refused.
Now only an overflow (±HUGE_VAL*) is; integers are unchanged.

**stb_sprintf.h, NaN**.  A NaN's sign bit (x86's default NaN is negative, ARM's positive) printed `-nan`
on one and `nan` on the other: it prints `nan` on both.  Not a bug in stb.  (`INT_MIN` and C's `nan` and
`inf` were ours too; 2.0 has them.)

## Pull requests to send: vnmakarov/mir

Patches on upstream's master (c2ae8a86), in `3rd/mir-patches/`, numbered in the order to send them: the most important first.
Each applies alone.

**Wrong results, silently:**

- `0001-mir-gen-combine-must-not-move-an-alloca.patch`: wrong code at -O2, silent: an alloca moved between a call and its
  arguments on the stack.
- `0002-mir-gen-GVN-a-copy-of-a-call-s-result-is-not-the-cal.patch`: a call with two results has one value
  number, and copies of both took it: `x - y` and `y - x` became one.  c-tests/mir/two-results-copied.mir:
  0, and 8 at `-O2` without the fix (x86_64).
- `0003-mir-gen-LICM-don-t-move-insns-from-after-the-loop.patch`: `loop_licm` took the users of an invariant
  instruction as candidates without checking that they're in the loop.  c-tests/mir/licm-after-loop.mir: 0,
  and -42 at `-O2` without the fix (x86_64).

**Windows: wrong values, crashes of the program:**

- `0004-x86_64-Windows-floating-point-arguments-of-interpret.patch`: on Windows, a function run by the interpreter and
  called from C got garbage for a `float` or `double` among its first four parameters.  No test in it: MIR's are
  called through its own main (C²'s is in tests/c2-reload, `[interp]`: it passes on Windows with the fix).
- `0005-x86_64-Windows-touch-each-page-when-the-stack-grows-.patch`: more than a page of locals could be an access violation
  on Windows, which grows a stack one guard page at a time (C²'s tests pass on Windows with it, Dec/2026).
- `0017-Windows-free-the-pages-of-generated-code.patch`: `MIR_finish` left all the generated code of a context mapped: a leak for
  a program that compiles again and again.  From the documentation of `VirtualFree`; not yet run on a real Windows.

**The generator crashes, or refuses valid code:**

- `0006-mir-gen-insns-before-a-call-go-to-the-BB-of-the-insn.patch`: a crash of the generator, a struct by value in a call
  that is the first insn of its BB (x86_64, aarch64, riscv64).
- `0007-mir-gen-GVN-don-t-remove-a-phi-which-is-its-own-oper.patch`: in a loop never reached, `r = phi (r)` was taken
  for a copy and freed while used: a crash of the generator, now and then (AddressSanitizer: always; the program
  is in the message).
- `0008-mir-gen-copy_prop-extensions-which-use-each-other-in.patch`: the same kind of loop as 0007's: `r = ext (r)`, or two
  that use each other: a crash, or combining them for ever.
- `0009-scan-accept-subnormal-floating-constants.patch`: the scanner's "numeric constant out of range"
  only for an overflow.  mir-tests/scan-number-test.c: subnormal and underflowing constants scan, float
  and double overflows are still errors (3 of its checks fail without the fix).
- `0010-aarch64-more-than-4095-bytes-of-arguments-on-the-sta.patch`: "fatal failure in matching insn" for a call with
  that many (a big struct by value).

**Speed:**

- `0011-mir-gen-combine-base-index-scale-when-the-base-is-a-.patch`: `A[i]` of a global array took four instructions, not
  one memory operand: 1.3 times slower than of a parameter.
- `0012-x86_64-no-false-dependency-in-the-result-of-a-compar.patch`: `x = a < b` waited for the old
  value of x: conditional sums 1.8 times slower.
- `0014-mir-gen-divide-the-weight-of-a-switch-between-its-ca.patch`: (send it before 0011) the register allocator took a small
  loop in one case of an interpreter's `switch` for hotter than the interpreter's loop: minilua 12% faster with c2m (3.48 s,
  3.07; the same over 16 places of the code in memory).
- `0016-mir-gen-remove-zero-extensions-of-32-bit-results.patch`: an unsigned 32-bit index isn't extended again when what
  computes it has zeroed the upper half already: hash2 12% faster with c2m.
- `0015-mir-gen-combine-a-load-past-other-reads-of-its-addre.patch`: a load is part of the
  instruction that uses it when what is between them only reads the register of its address: spectral-norm 7% faster with c2m,
  the other benchmarks within 3% either way.
- `0018-MIR_set_code_batch-make-pages-of-generated-code-writ.patch`: 97 thousand `mprotect` calls, 14 thousand now, for c2m -eg
  compiling itself; on Windows each one makes the process's other threads wait.  The same output on c-tests/new and lacc (-eg, -el, -eb).
- `0019-mir-gen-count-the-cost-of-splitting-live-ranges-in-e.patch`: loop levels were compared with numbers of executions, so
  a split in an inner loop looked almost free: minilua 6.5% faster with c2m, the other benchmarks within 2% either way.
- `0013-Add-FSQRT-and-DSQRT.patch`: the instructions on all five targets (x86_64, aarch64, ppc64, riscv64,
  s390x), the interpreter, mir2c, MIR.md, and c-tests/mir/sqrt.mir (exact results, the same register in
  and out, a NaN for a negative argument).  Run on x86_64 (`-ei`, `-eg` at `-O0`/`-O3`, `-el`, `-eb`,
  mir2c's C); the other targets' encodings checked against llvm-mc's, not run.

To send: fork vnmakarov/mir, `git am 3rd/mir-patches/000N-*.patch` on a branch each, push, open the pull
request with the commit message as its description.  They're independent, but 0006 and
0010 change neighbouring lines of mir-gen-aarch64.c: once one is merged, the other needs a rebase.

## Issue 3 (to send): peterigz/zloc, the bit scans on other compilers

**Title:** zloc__scan_reverse / zloc__scan_forward missing outside MSVC x86/x64, gcc x86 and clang

**Body:**

> zloc.h defines `zloc__scan_reverse` and `zloc__scan_forward` only in its two compiler branches: MSVC on
> x86/x64, and gcc (4.8+) on x86/x64 or clang.  Every other compiler falls into the `#else`, which has
> `zloc__count_bits` only, so the implementation doesn't compile: gcc on ARM64 Linux, MSVC on ARM64,
> TCC, and others (found compiling zloc with C², github.com/r-lyeh/c2, which works around it by defining
> the two functions before including zloc.h).
>
> The patch below adds portable versions to the `#else`, and, when `ZLOC_THREAD_SAFE` is on, C11
> `<stdatomic.h>` versions of `zloc__compare_and_exchange` and `zloc__store_release`.  The existing
> branches are unchanged.  Tested: a pool initialized, a block allocated and freed, compiled as the
> `#else` branch.

**Diff:**

```diff
--- a/zloc.h
+++ b/zloc.h
@@ -324,6 +324,7 @@
 	__atomic_store_n(target, value, __ATOMIC_RELEASE);
 }
 #else
+/* Any other compiler or architecture (gcc on ARM64, MSVC on ARM64, TCC...): portable versions. */
 
 static inline unsigned int zloc__count_bits(unsigned int n) {
 	unsigned int count = 0;
@@ -334,6 +335,33 @@
 	return count;
 }
 
+static inline int zloc__scan_reverse(zloc_size bitmap)
+{
+	int index = -1;
+	while (bitmap) { bitmap >>= 1; index++; }
+	return index;
+}
+
+static inline int zloc__scan_forward(zloc_size bitmap)
+{
+	int index = 0;
+	if (bitmap == 0) return -1;
+	while (!(bitmap & 1)) { bitmap >>= 1; index++; }
+	return index;
+}
+
+#if defined(ZLOC_THREAD_SAFE) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
+#include <stdatomic.h>
+static inline zloc_thread_access zloc__compare_and_exchange(volatile zloc_thread_access* target, zloc_thread_access value, zloc_thread_access original) {
+	atomic_compare_exchange_strong((_Atomic zloc_thread_access *)target, &original, value);
+	return original;
+}
+
+static inline void zloc__store_release(volatile zloc_thread_access *target, zloc_thread_access value) {
+	atomic_store_explicit((_Atomic zloc_thread_access *)target, value, memory_order_release);
+}
+#endif
+
 #endif
 
 ZLOC_API zloc_allocator *zloc_InitialiseAllocator(void *memory);
```
