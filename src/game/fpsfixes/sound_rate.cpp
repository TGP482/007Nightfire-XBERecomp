#include <cmath>

#include "game/fpsfixes/step.h"
#include "xdk/hle.h"

// The sound update (0xCAD40) counts frames for its fades, delays, reverb and music ducking, so past 60 fps they all
// ran fast. It runs at the console's rate; the listener still moves every frame.

// at 0xCC4B0, the frame's jump to it
bool SoundBetweenFrames(X86Context&, uint8_t*) {
    static double frames = 0.0;  // console frames not run yet
    frames += kernel::R32(game::kConsoleRate) / kernel::G<float>(game::kRate);
    if (frames < 1.0) return true;
    frames -= std::floor(frames);
    return false;
}
