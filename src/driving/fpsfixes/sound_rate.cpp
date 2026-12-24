#include <cmath>

#include "driving/fpsfixes/frame_rate.h"
#include "xdk/hle.h"

// The sound task (0x49790) runs with each drawn frame and steps its volume fades and smoothing once a run, so at
// high frame rates they finished early. It runs once per console tick, while paused too.
X86_EXTERN_FUNC(__imp__sub_00049790);
X86_FUNC(sub_00049790) {
    static double ticks = 0.0;  // not run yet
    ticks += driving::FrameTicks();
    if (ticks < 1.0) return kernel::Return(ctx, 0, 0);
    ticks -= std::floor(ticks);
    __imp__sub_00049790(ctx, base);
}
