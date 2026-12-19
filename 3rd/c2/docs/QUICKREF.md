# C² quick reference

What C² adds to C, on one page. A `.c2` file has all of it; a `.c` file is plain C23. Every example
runs as shown (`python tests/test.py c2-book` checks them). The book is [LANGUAGE.md](LANGUAGE.md).

## Basics

```c
const N = 3;                        // typed by its value
int main() {                // () is (void); libc: no #includes
    i8 a = -1; u16 b = 65535; f32 c = .5;
    int z; char *p;                 // locals start at zero
    auto d = 1'000 * 2;             // C23: auto, ' in digits
    int grid[N];
    if (int n = countof(grid); n > 2)
        printf("%d %u %g %d %d %d\n", a, b, c, z, d, n);
    printf("%d %d\n", int(3.9), u8(300));   // casts as calls
    int sq = ({ int t = 7; t * t; });       // a block's value
    int twice(int x) { return 2 * x; }      // nested function
    printf("%d %d %llx\n", sq, twice(4), 'C2');
}
```

Output:

```text
-1 65535 0.5 0 2000 3
3 44
49 8 4332
```

## Functions

```c
int box(int w, int h = 2, int d = w) { return w * h * d; }
void show(int x) { printf("int %d ", x); }
void show(const char *s) { printf("text %s ", s); }
void put(int x, char end) { printf("%d%c", x, end); }
int main() {
    printf("%d %d %d\n", box(3), box(3, d: 1), box(.w = 1));
    show(1); show("hi"); put(2, 3 ... ';');   // ... a call each
    puts("");
    FILE *f = fopen(__FILE__, "r");
    defer fclose(f), puts("closed");   // at every exit
}
```

Output:

```text
18 6 2
int 1 text hi 2;3;
closed
```

## Structs, methods, operators

```c
struct vec2 { float x, y; };          // a type name, no typedef
float vec2_len(vec2 v) { return sqrtf(v.x*v.x + v.y*v.y); }
void vec2_grow(vec2 *v) { v.x *= 2; v.y *= 2; }   // . on pointers
vec2 add(vec2 a, vec2 b) [[operator+]] { return vec2(a.x+b.x, a.y+b.y); }
vec2 mul(vec2 a, float k) [[operator*]] { return vec2(a.x*k, a.y*k); }
int int_sq(int x) { return x * x; }
int main() {
    vec2 v = vec2(y: 4) + vec2(3) * 1;     // vec2(x, y) built in
    printf("%g ", v.len());               // vec2_len(v)
    v.grow();
    printf("%g %g %d ", v.x, v.y, 7.sq());
    v.xy = v.yx;                          // a swizzle
    printf("%g\n", v.x);
}
```

Output:

```text
5 6 8 49 8
```

## Owning values

```c
struct buf { char *p; };
buf buf(const char *s) { return (buf){strdup(s)}; }   // constructor
void buf_free(buf *b) [[free]] {
    printf("free %s\n", b.p); free(b.p);
}
buf buf_copy(const buf *b) [[copy]] { return buf(b.p); }
struct pair { buf a, b; };             // pair_free, pair_copy: made
int main() {
    buf x = "one";                      // buf("one")
    pair p = {buf("two"), buf("three")};
    buf y = x;                          // a copy
    y.p[0] = 'O';
    printf("%s %s\n", x.p, y.p);
}                                       // all freed, last first
```

Output:

```text
one One
free One
free three
free two
free one
```

## Strings

```c
int main() {
    string s = "hello";
    s += ", world";
    int n = 3;
    string t = f"{s} x{n:02} {n * 1.5:.1f}";
    printf("%s|%c%c|%ld\n", t.data(), s[0], s[-1], s.find("wor"));
    string csv = "a,b,,c";               // (empty parts: dropped)
    array(string) w = csv.split(",");
    printf("%zu %s ", w.count(), w.join("+").data());
    printf("%d\n", s.matchi("HE*"));
    for (string g : "é👍🏽!".glyphs()) printf("[%s]", g.data());
    puts("");
}
```

Output:

```text
hello, world x03 4.5|hd|7
3 a+b+c 1
[é][👍🏽][!]
```

## Arrays, maps, sets, for-each

```c
int main() {
    array(int) a;
    for (int i : 1..4) a.push(i * 10);      // 1 2 3
    for (int *x : a) *x += 1;
    map(string, int) age;
    age["ana"] = 31; age["bo"] += 7;
    set(int) seen;
    for (int i : 0..9) seen += i % 3;
    allocator f = arena_allocator(malloc(4096), 4096);
    array(int) tmp [[allocator(f)]];        // in arena f
    for (int x : reversed(a)) printf("%d ", x);
    for (int i : 5..0..-2) printf("%d ", i);
    for (int i : 1..=3) printf("%d ", i);
    printf("| %d %zu ", age["ana"], age.count());
    printf("%d %d\n", seen[2], a.pop());
}
```

Output:

```text
31 21 11 5 3 1 1 2 3 | 31 2 1 31
```

## Errors, coroutines

```c
void check(int hp) { if (hp <= 0) throw(7); }
void turn(void *hp) { defer puts("end"); check(*(int *)hp); }
void walk(void *arg) {
    for (int i : 0..2) { printf("step %d ", i); co_yield(); }
}
int main() {
    int hp = 0;
    printf("try: %d\n", try(turn, &hp));     // 7: thrown
    co *c = co_create(walk);
    while (c.resume()) printf("| ");
    c.free(); puts("");
}
```

Output:

```text
end
try: 7
step 0 | step 1 | 
```

## Generics, tuples

```c
struct Apple { int g; };
int Apple_grams(Apple *a) { return a.g; }
bool heavier(T *a, S *b) { return a.grams() > b.grams(); }  // generic
(int, string) parse(const char *s) { return (atoi(s), "ok"); }
int main() {
    Apple a = 120, b = 90;                  // one member: no braces
    let (n, msg) = parse("42");             // a tuple, taken apart
    int x = 1, y = 2;
    (x, y) = (y, x);                        // swapped
    printf("%d %d %s %d %d\n", heavier(&a, &b), n, msg, x, y);
}
```

Output:

```text
1 42 ok 2 1
```

## Reflection and data

```c
#import "runtime/serial"
struct Hero {
    string name;
    int hp [[clamp(0, 100)]];
    enum Class { WARRIOR, MAGE } cls;
    int tmp [[skip]];            // not saved, not shown
};
Hero hero = {"Ada", 75, MAGE};
int main() {
    int n = 0; for (auto f : Hero.fields()) printf("%s ", f.name);
    for (auto f : hero.fields())         // per field, typed:
        if (f.type.kind == C2_INT) n += member(hero, f);
    printf("| %s %d\n", f"{hero.cls}".data(), n);
    hero.parse("{hp: 250}", NULL);
    printf("%s", hero.json5().data());
    string r = {};
    eval("hero.hp * 2", &r, NULL);
    printf("%s\n", r.data());
}
```

Output:

```text
name hp cls | MAGE 75
{
  name: "Ada",
  hp: 100,
  cls: "MAGE",
}
200
```

## Modules, attributes, tests

```c
// file: lib/greet.c2
static int calls;                                // private
[[export]] void greet(const char *w) {
    printf("hi %s %d\n", w, ++calls);
}
```

```c
#import "lib/greet"          // or #import g = "lib/greet"
#import "runtime/unittest"
[[weak]] void on_save(void) { puts("save"); }
void on_save(void) { puts("backup"); on_save.weak(); }  // replaces
[[pure]] int sq(int x) { return x * x; }
int main() {
    greet("you"); greet.greet("me");
    on_save();
    suite("sq");
    test_eq(sq(4), 16);
    assert(sq(2) == 4, "math broke");
}
```

Output:

```text
hi you 1
hi me 2
backup
save
sq . 1/1

1/1 passed
```

## More attributes

`[[nodiscard]]` `[[deprecated("why")]]` `[[unclear]]` (no zeroing) `[[unroll(4)]]` `[[tail]]`
`[[complete]]` (every argument given) `[[inline]] for (f : T.fields())` `[[suffix]]` (a unit: `10km` is `km(10)`) `[[name("x")]]` `[[comment("x")]]` `[[math(precise|libc)]]`
`[[persist]]` (kept across reloads) `[[operator[]]]` `[[operator==]]` ... `__VA_OPT__` `#embed`
`#export MACRO` (a header's macros stay home) `#pragma comment(lib, "SDL3")` `__C2__` `__C2C__`
`[[allocator(a)]]` (a container's, string's or `#import`'s own)

## The c2 command

`c2 f.c2 args` JIT and run · `c2` a REPL · `-i` interpret · `-g` call stacks · `-det` same results
everywhere · `-sandbox` no files, programs, libraries · `-C -b` to C, one file · `-O0..-O3` ·
`-eager` · `--stats` (`-code`, `-data`) · `-load h.h,lib` · `-S` MIR · `-E` preprocess · `-I` `-D` · Embedding:
`C2_new`, `C2_compile`, `C2_call` (docs/EMBEDDING.md) · Packages: `c2 pkg add user/repo`, `#import "https://github.com/user/repo"`
