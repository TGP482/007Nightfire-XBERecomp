#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/log.h"
#include "xdk/hle.h"

// A particle (kind 0x0E, made by 0xCD140, its update 0xCD560) moves, grows and ages on the step, but its colour and
// alpha step toward their end by a 60 fps share each frame (0xCD8BB), so past 60 fps it faded before its life ended,
// as the glass of a breaking window does. The share is scaled by 60 over the rate.
namespace {

using kernel::G;

constexpr uint32_t kStepScale = 0x17C100;  // 60 over the rate
// the particle data, in edi: red, green, blue and alpha steps, then the colour
constexpr uint32_t kColourStep = 0x0C;
constexpr uint32_t kColour = 0x1C;
constexpr uint32_t kChannels = 4;
constexpr uint32_t kType = 0x38;  // byte
// the particle object, in esi
constexpr uint32_t kParent = 0x1C;
constexpr uint32_t kRoom = 0x20;
constexpr uint32_t kKind = 0xDB;      // byte
constexpr uint32_t kCallArgs = 0x1C;  // 0xD7430's and 0xD7340's arguments, which the code pops next

// the emitters' data, in edi
constexpr uint32_t kStartColour = 0x3C;
constexpr uint32_t kEndColour = 0x40;
constexpr uint32_t kSprite = 0x44;
constexpr uint32_t kStartSize = 0x48;
constexpr uint32_t kEndSize = 0x4C;
constexpr uint32_t kLife = 0x50;  // float frames
// the emitter object, in esi
constexpr uint32_t kBirth = 0xC8;  // the frame count it was made on
constexpr uint32_t kRotation = 0x3C;
constexpr uint32_t kAlpha = 0xE2;  // byte

constexpr uint32_t kMakeParticle = 0xCD140;  // cdecl
constexpr uint32_t kPuff = 8;
constexpr uint32_t kPuffDelay = 20;  // frames
constexpr uint32_t kEveryFourth = 3;
constexpr uint32_t kEveryEighth = 7;  // 60 over the rate times 7, as a mask

struct Emitter {
    uint32_t birth = 0;
    double frames = 0.0;  // 60 fps frames since it was made
};
std::unordered_map<uint32_t, Emitter> g_emitters;  // object -> its clock

// the 60 fps frames this frame runs, first up to last
struct Frames {
    uint32_t birth;
    uint32_t first;
    uint32_t last;
};

Frames TakeFrames(uint32_t object) {
    uint32_t birth = kernel::R32(object + kBirth);
    Emitter& emitter = g_emitters[object];
    if (emitter.birth != birth) emitter = {.birth = birth};
    Frames frames{.birth = birth, .first = uint32_t(std::ceil(emitter.frames))};
    emitter.frames += G<float>(kStepScale);
    frames.last = uint32_t(std::ceil(emitter.frames));
    return frames;
}

// true when one of these frames, none before from, is one the console puffs on
bool PuffDue(const Frames& frames, uint32_t from, uint32_t mask) {
    for (uint32_t i = std::max(frames.first, from); i < frames.last; i++) {
        if (((frames.birth + i) & mask) == mask) return true;
    }
    return false;
}

// type 9's puff, the call at 0xCD7ED
void Puff(X86Context& ctx) {
    uint32_t data = ctx.edi;
    uint32_t object = ctx.esi;
    uint32_t colour = (kernel::R32(data + kStartColour) & ~0xFFu) | G<uint8_t>(object + kAlpha);
    uint32_t life = uint32_t(G<float>(data + kLife));
    kernel::CallGuest(ctx, kMakeParticle,
                      {kernel::R32(object + kRoom), data, object + kRotation, 0, kernel::R32(data + kStartSize),
                       kernel::R32(data + kEndSize), kernel::R32(data + kSprite), kPuff, colour,
                       kernel::R32(data + kEndColour), life});
}

}  // namespace

// at 0xCD8BB, in place of the colour's steps up to 0xCD8DF, which clamps the red left in st0
bool ParticleColourStep(X86Context& ctx, uint8_t*) {
    float scale = G<float>(kStepScale);
    for (uint32_t i = 0; i < kChannels; i++) {
        float step = G<float>(ctx.edi + kColourStep + i * 4);
        G<float>(ctx.edi + kColour + i * 4) += step * scale;
    }
    x87_push(ctx, G<float>(ctx.edi + kColour));
    return true;
}

// A particle stuck to a parent takes the parent's room each frame (0x2E2C1); a parent out of every room leaves it with
// none, and the falling types then read their floor through the null room ([room+0x50]). Without a room they fall
// with no floor.

// at 0xCD5BA, 0xCD632 and 0xCD68A, in place of the floor test; true goes to the no floor branch
bool ParticleWithoutRoom(X86Context& ctx, uint8_t*) {
    if (kernel::R32(ctx.esi + kRoom)) return false;
    static bool logged = false;
    if (!logged) {
        uint32_t parent = kernel::R32(ctx.esi + kParent);
        uint8_t kind = parent ? G<uint8_t>(parent + kKind) : 0;
        LOGR("particle: type %u without a room, parent %08X kind %02X", G<uint8_t>(ctx.edi + kType), parent, kind);
        logged = true;
    }
    ctx.esp += kCallArgs;
    return true;
}

// A shot's hit leaves two emitters (types 9 and 10, made by 0x6FFB0) that puff smoke on the game's frame count, which
// counts frames: type 9 waits 20 frames, unaged, then puffs on every fourth, and type 10 puffs on every eighth. Past
// 60 fps a hit made hundreds of puffs, and with that much smoke nearby objects went undrawn. They puff on 60 fps
// frames of their own.

// at 0xCD7AC, in place of type 9's wait and puff up to 0xCD8BB; true goes to 0xCDA05, which leaves it unaged
bool PuffEmitterWaits(X86Context& ctx, uint8_t*) {
    Frames frames = TakeFrames(ctx.esi);
    if (frames.last <= kPuffDelay) return true;
    if (PuffDue(frames, kPuffDelay, kEveryFourth)) Puff(ctx);
    return false;
}

// at 0xCD83A, in place of type 10's frame count test up to 0xCD85C; true goes on to its puff, false to 0xCD8BB
bool SmokeEmitterDue(X86Context& ctx, uint8_t*) {
    return PuffDue(TakeFrames(ctx.esi), 0, kEveryEighth);
}
