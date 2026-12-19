# Makefile - builds the gpu2 renderer's demo on Linux, macOS and Windows with MinGW / MSYS2 / Cygwin's mingw gcc.
# (Windows with Visual Studio: Make.bat.)  Adapted from replay2's Makefile.
#
#   make                    a build (-O2)
#   make debug              -O0 -g
#   make release            -O3, NDEBUG
#   make test               tests/test.c: the scalability file, the packed vertex, the frame planner (no window, no GPU needed)
#   make shaders            shaders/*.vert|frag -> shaders/shaders.h (tools/shaders.py; the result is checked in)
#   make shots              builds, runs the demo with --shots (waits for the light, presses F9, writes out/ and docs/README.png, quits)
#   make tidy               removes what a build made
#   make SDL_DIR=/opt/sdl3  SDL3 from a folder of your own (its include/ and lib/)
#
# Needs SDL3 (3.4 or newer): Linux, your distro's libsdl3-dev or a build of your own; macOS, `brew install sdl3`;
# Windows, 3rd/SDL3/x64/SDL3.dll (linked directly, copied beside gpu2.exe).
# Three translation units: src/planner.c, src/geom.c, src/lights.c; each includes the files under src/ (unity builds). A change in src/
# rebuilds its unit only when that unit includes it, but make cannot tell which, so every src/ file is a dependency of all three.

SRC     = src/planner.c src/geom.c src/lights.c
DEPS    = $(wildcard src/*.c src/*.h *.h shaders/shaders.h 3rd/vector.h)
CC     ?= cc
OPT    ?= -O2
CFLAGS += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DGPU2_DEMO
LIBS    = -lm

ifeq ($(OS),Windows_NT)                 # MinGW, MSYS2, Cygwin (x86_64-w64-mingw32-gcc)
  EXE    = gpu2.exe
  CFLAGS += -I3rd
  SDL    = 3rd/SDL3/x64/SDL3.dll
  ifeq ($(CC),cc)
    CC   = gcc
  endif
else
  EXE    = gpu2
  LDFLAGS += -Wl,-rpath,'$$ORIGIN'
  UNAME := $(shell uname -s)
  ifneq ($(SDL_DIR),)
    CFLAGS += -I$(SDL_DIR)/include
    SDL  = $(if $(wildcard $(SDL_DIR)/lib/libSDL3.a),$(SDL_DIR)/lib/libSDL3.a,-L$(SDL_DIR)/lib -lSDL3 -Wl,-rpath,$(SDL_DIR)/lib)
  else
    CFLAGS += $(shell pkg-config --cflags sdl3 2>/dev/null)
    SDL  = $(shell pkg-config --libs sdl3 2>/dev/null || echo -lSDL3)
  endif
  ifeq ($(UNAME),Linux)
    LIBS += -ldl -lpthread
  endif
endif

all: $(EXE)

$(EXE): $(SRC) $(DEPS)
	$(CC) $(OPT) $(CFLAGS) $(SRC) -o $@ $(SDL) $(LIBS) $(LDFLAGS)
ifeq ($(OS),Windows_NT)
	cp -f 3rd/SDL3/x64/SDL3.dll .
endif

test: tests/test.c $(DEPS)
	$(CC) $(OPT) -std=c11 -Wall -Wextra -Wno-unused-parameter tests/test.c -o test_$(EXE) -lm
	./test_$(EXE)

shaders:
	python3 tools/shaders.py

shots: $(EXE)
	./$(EXE) --shots

debug:
	$(MAKE) OPT="-O0 -g" -W src/planner.c $(EXE)
release:
	$(MAKE) OPT="-O3 -DNDEBUG" -W src/planner.c $(EXE)
tidy:
	rm -rf gpu2 gpu2.exe test_gpu2 test_gpu2.exe *.o *.obj *.pdb *.ilk *.lib *.exp SDL3.dll test_scal.tmp .build

.PHONY: all debug release test shaders shots tidy
