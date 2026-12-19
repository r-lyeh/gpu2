// optimize.h: the first line of each unit. Make.bat's everyday build compiles without optimization, and then the start takes several times as long (the land, the roads, the plants are all worked out by the
// CPU) and every frame's CPU part too. So the units ask for it themselves. To step through the code in a debugger: Make.bat /DGPU2_DEBUG
#if defined(_MSC_VER) && !defined(__clang__) && !defined(GPU2_DEBUG)
#pragma optimize("gty", on)
#pragma inline_depth(16)
#endif
