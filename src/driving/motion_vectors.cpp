// TAA's scene in Driving.xbe: a view makes its camera current (0x96FC0) just before it draws (0x8CFA0), and its HUD
// (0x8CBF0) is its last pass but a debug one. The scene ends at the HUD, else once the view is drawn.
#include "common/options.h"
#include "d3d/d3d8.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace {

using kernel::G;
using kernel::R32;

constexpr uint32_t kViewCamera = 0x18;  // of the view, in esi at 0x97042
// camera, as 0xE4BE0 makes it current: D3DX's row layout, a world point's clip position is point * view * projection
constexpr uint32_t kCameraTexture = 0x28;  // what it draws into, 0 for the screen
constexpr uint32_t kCameraProjection = 0x40;
constexpr uint32_t kCameraView = 0x80;
constexpr uint32_t kMatrixRows = 4;

bool g_open = false;

// a D3DX matrix as SceneView's rows, which take a point on the right
void ReadTransposed(uint32_t at, float (&out)[16]) {
    for (uint32_t r = 0; r < kMatrixRows; r++) {
        for (uint32_t c = 0; c < kMatrixRows; c++) out[r * kMatrixRows + c] = G<float>(at + (c * kMatrixRows + r) * 4);
    }
}

}  // namespace

namespace game {

void EndScene() {
    if (!g_open) return;
    g_open = false;
    d3d::SceneEnd();
}

}  // namespace game

// at 0x97042, once the view's camera is current; the view in esi
void DrivingSceneView(X86Context& ctx, uint8_t*) {
    uint32_t camera = R32(ctx.esi + kViewCamera);
    if (!game::Opt().taa || !camera || R32(camera + kCameraTexture)) return;
    gpu::SceneView v{};
    ReadTransposed(camera + kCameraProjection, v.projection);
    ReadTransposed(camera + kCameraView, v.camera);
    v.clip_scale = 1;
    v.id = ctx.esi;
    g_open = true;
    d3d::SceneBegin(v);
}

// a view's HUD, fastcall (view)
X86_EXTERN_FUNC(__imp__sub_0008CBF0);
X86_FUNC(sub_0008CBF0) {
    game::EndScene();
    __imp__sub_0008CBF0(ctx, base);
}

// a view's draw, fastcall (view)
X86_EXTERN_FUNC(__imp__sub_0008CFA0);
X86_FUNC(sub_0008CFA0) {
    __imp__sub_0008CFA0(ctx, base);
    game::EndScene();
}
