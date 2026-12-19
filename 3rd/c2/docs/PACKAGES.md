# Packages

C² modules can be shared as packages.  There is no package server: a package is a GitHub repository with
a topic, and GitHub's search is the list.  Publishing one means pushing a repository and tagging it, and
anyone can do that.

| Topic | Installed into | Meaning |
|---|---|---|
| `c2-package` | `pkg/` | works, and its author means to keep it working |
| `c2-package-dev` | `pkg/dev/` | new, changing, or a try |

`pkg/` is next to `c2` (where `runtime/` is), or under `$C2_PKG_DIR` when that's set, so every program on
the machine can `#import` what's installed.  `dev` can't be a package's name: `pkg/dev/` is the folder.

## Using packages

```sh
c2 pkg dir                     # every package GitHub lists under the two topics; [x]: installed
c2 pkg add alice/vec2          # install one: the latest commit of its default branch
c2 pkg add alice/vec2@v1.2     # ... or of a tag, a branch, or one commit
c2 pkg syn alice/vec2          # update it: the newest commit of the same branch or tag
c2 pkg del alice/vec2          # remove it
c2 pkg add main.c2             # every package main.c2 imports by URL (and theirs), at the refs named
```

`c2 pkg dir` prints one line per package:

```text
[x] stable alice/vec2                       2D vectors
[ ] dev    bob/noise                        Perlin noise
```

`add`, `del` and `syn` also take `*` (`add`: every listed package; `del` and `syn`: every installed one)
and `@list.txt`, a file of `user/repo` lines (`#` starts a comment): a project's packages, installed on
a new machine in one command.

A program then imports an installed package by its folder:

```c
#import "pkg/vec2"       // pkg/vec2/vec2.c2 (or pkg/vec2/index.c2)
#import "pkg/dev/noise"
```

### Importing by URL

A program can also name a package by its address, and `c2` installs it when it compiles the program,
if it isn't installed yet (or another version is), as `c2 pkg add` would:

```c
#import "https://github.com/alice/vec2"           // its default branch
#import "https://github.com/alice/vec2@v1.2"      // a tag, a branch or a commit
```

It says so on stderr (`c2: fetching github.com/alice/vec2@v1.2`).  If that fails (no network, no such
ref), the error says what to run, after the reason:

```text
main.c2:1: error: #import "https://github.com/alice/vec2@v1.2": couldn't install it (above): c2 pkg add alice/vec2@v1.2
```

To pin a package, so that every machine (CI, a colleague's) builds the same code, name its commit in
the `#import`: `@3f5a9c0d2b7e41a8c6d9e0f1a2b3c4d5e6f7a8b9`.  A branch, the default one included, gives
whatever it points to when it's installed.

`c2 pkg add main.c2` reads the program and installs every package it `#import`s by URL, at the ref each
names: the one command a fresh clone or a CI job needs.  It follows the program's own modules
(`#import "util"`: `util.c2` next to it) and each package's main file, so a package's dependencies (its
own `#import`s by URL) come too.  A ref named twice differently (a program and a package pinning two
commits of one package): the last one read is installed, as `pkg/vec2` holds one.

### Details

- Downloads use WinINet on Windows, and `curl` (or `wget`) on Linux and macOS.  A package is a tarball
  of one commit, unpacked with `tar` (Windows 10 and later have it): git isn't needed.
- GitHub allows 60 requests an hour without signing in.  With `$GITHUB_TOKEN` set (a personal access
  token, no scopes needed), `c2 pkg` sends it and gets more.
- Each installed package has a `.c2pkg` file: its `owner/repo`, topic, commit and ref.  `c2 pkg` only
  updates or deletes folders that have one, so a folder you put in `pkg/` yourself is left alone.
- Two packages with the same repository name can't both be installed (`pkg/vec2` is one folder);
  `c2 pkg add` says whose it is.
- A repository with neither topic can still be installed by name (`c2 pkg add user/repo`, or
  `c2 pkg add main.c2` for an `#import` by URL).  It goes into `pkg/dev/`, with a warning.
- Code you install runs on your machine when you compile and run it, as any code you download does.
  Install packages you trust, and pin them (`@commit`).

## Making a package

```sh
c2 pkg new vec3
```

It makes a folder ready to push:

```text
vec3/
  vec3.c2       the module
  demo.c2       c2 demo.c2: it at work
  test.c2       c2 test.c2: its checks (runtime/unittest)
  README.md     what it is, how to install and import it
```

A package is a module ([`#import`](LANGUAGE.md#import) in the book): what it offers is `[[export]]`ed, the rest is its
own.  Its main file is `<name>.c2` or `index.c2` at the repository's root, so that `#import "pkg/<name>"`
finds it.  It can have more files (`#import "util"` next to it), C files, and libraries
(`#import "SDL3"`).

Keep the name a C name (letters, digits, `_`): it's the folder, the module's name, and usually the
prefix of what it exports (`vec3_add`), since every program that imports it shares one name space.

A package can use another one: `#import "https://github.com/alice/vec2@v1.2"` in it installs that one
too, when a program using it compiles.  Pin what you depend on (a tag or a commit), so your users get
what you tested.

## Publishing

There's no registry to sign up for, and no server to run:

1. Push the folder as a GitHub repository (public).  The repository's name is the package's.
2. In the repository's *About* settings, add the topic `c2-package-dev` (or `c2-package` once
   it is), and a one-line description: `c2 pkg dir` shows it.
3. Tag releases (`git tag v1.0 && git push --tags`) for people to pin: `user/repo@v1.0`.

That's all: `c2 pkg dir` finds it at once (GitHub's search, by topic), and `c2 pkg add user/repo`
installs it.  To withdraw it, remove the topic; to move it from dev to stable, change the
topic (installed copies stay where they are until reinstalled).

The list belongs to nobody: anyone can publish, nobody approves, and a package lives in its author's
repository.  A fork is a package of its own (`c2 pkg add you/vec2`).  `$C2_PKG_API` and `$C2_PKG_TAR`
point `c2 pkg` elsewhere (a mirror, a company's copy, `file://` folders: `tests/pkg_local.py` does that).
