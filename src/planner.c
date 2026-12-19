// planner.c: unity unit 1 of 3: the core: the scalability tree, the frame planner, the SDL3 GPU layer (device, target, frame loop),
// and the standalone demo (only with -DGPU2_DEMO). Each included file #undefs its own macros at its end.
#include "optimize.h"
#include "common.h"
#include "scal.c"
#include "plan.c"
#include "gpu.c"
#include "ref.c"
#ifdef GPU2_DEMO
#include "demo.c"
#endif
