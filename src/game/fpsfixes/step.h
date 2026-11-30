#pragma once

#include <cstdint>

// the frame's step, which 0x6B040 sets from the rate each frame (frame_rate.cpp)
namespace game {

inline constexpr uint32_t kConsoleRate = 0x17C0F0;  // int, the console's rate
inline constexpr uint32_t kRate = 0x17C0F8;         // float
inline constexpr uint32_t kRateOver60 = 0x17C0FC;
inline constexpr uint32_t kStepScale = 0x17C100;   // 60 over the rate
inline constexpr uint32_t kFrameTime = 0x17C104;   // one over the rate
inline constexpr uint32_t kFrameCount = 0x1F65B4;  // 0x6ACA0 adds one a frame unless paused; a level start sets 1

}  // namespace game
