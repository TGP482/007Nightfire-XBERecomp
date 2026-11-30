#include <cmath>

#include "xdk/hle.h"

// A mounted turret's update (0x27FC0) eases its drawn aim 0.15 of the way to the sticks' aim each frame (0x24000), so
// past 60 fps it caught up sooner and swayed less. The share is the one that eases as far over the frame's time.
namespace {

using kernel::G;

constexpr uint32_t kStepScale = 0x17C100;  // 60 over the rate
constexpr uint32_t kEaseShare = 8;         // 0x24000's third argument, from the stack pointer at the call
constexpr double kConsoleKeep = 0.85;      // of the gap left after a 60 fps frame

}  // namespace

// at 0x280F6 and 0x2810B, the pitch's and the yaw's ease
void TurretSwayEase(X86Context& ctx, uint8_t*) {
    G<float>(ctx.esp + kEaseShare) = float(1.0 - std::pow(kConsoleKeep, G<float>(kStepScale)));
}
