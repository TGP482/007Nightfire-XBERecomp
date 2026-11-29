#pragma once
#include <cstdint>

#include "audio/audio.h"

// what src/audio/xaudio2.cpp adds to the SDK's audio output: the frames StartOutput pulls are in Speaker order
namespace audio {

enum Speaker : uint32_t {
    FrontLeft,
    FrontRight,
    Centre,
    Sub,
    BackLeft,
    BackRight,
};

// any thread: paused, the output stops and the mixer is not run, so every voice and stream keeps its place
void SetPaused(bool paused);

}  // namespace audio
