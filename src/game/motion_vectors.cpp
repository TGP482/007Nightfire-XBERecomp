// The scene TAA, FSR and SMAA take: 0xDD950 sets a view's projection, camera and viewport before each of its passes,
// and the frame's views (0xDAC20) draw the world through the players' views and the cutscene camera before any 2D layer
// (0xD9410) of theirs. The scene ends at the first 2D layer, else once the frame's views are drawn.
#include "common/options.h"
#include "d3d/d3d8.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace {

using kernel::G;
using kernel::R32;

constexpr uint32_t kViews = 0x1F661C;
constexpr uint32_t kWorldViews = 5;         // the players, then the cutscene camera
constexpr uint32_t kViewDrawsWorld = 0x29;  // byte, as 0xDAC20 tests it
// as 0xDD950 leaves them: 0xE3AA0's projection and scale, 0xE4E80's world to camera
constexpr uint32_t kProjection = 0x2FF0EC;
constexpr uint32_t kProjectionScale = 0x2FF26C;  // the draws' projection is this times it
constexpr uint32_t kCamera = 0x2FF1AC;
constexpr uint32_t kMatrixFloats = 16;

bool g_open = false;

// the view's slot, kWorldViews when it draws no world
uint32_t WorldView(uint32_t view) {
    for (uint32_t i = 0; i < kWorldViews; i++) {
        if (R32(kViews + i * 4) != view) continue;
        return G<uint8_t>(view + kViewDrawsWorld) ? i : kWorldViews;
    }
    return kWorldViews;
}

void SendView(uint32_t id) {
    gpu::SceneView v{};
    for (uint32_t i = 0; i < kMatrixFloats; i++) {
        v.projection[i] = G<float>(kProjection + i * 4);
        v.camera[i] = G<float>(kCamera + i * 4);
    }
    v.clip_scale = G<float>(kProjectionScale);
    v.id = id;
    g_open = true;
    d3d::SceneBegin(v);
}

}  // namespace

namespace game {

void EndScene() {
    if (!g_open) return;
    g_open = false;
    d3d::SceneEnd();
}

}  // namespace game

// a view's projection, camera and viewport for its passes (view, 1), cdecl
X86_EXTERN_FUNC(__imp__sub_000DD950);
X86_FUNC(sub_000DD950) {
    uint32_t view = R32(ctx.esp + 4);
    __imp__sub_000DD950(ctx, base);
    if (!game::Opt().taa && !game::Opt().fsr && !game::Opt().smaa) return;
    uint32_t id = WorldView(view);
    if (id < kWorldViews) SendView(id);
}

// the frame's views, each through its passes
X86_EXTERN_FUNC(__imp__sub_000DAC20);
X86_FUNC(sub_000DAC20) {
    __imp__sub_000DAC20(ctx, base);
    game::EndScene();
}
