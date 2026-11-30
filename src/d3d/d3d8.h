#pragma once
#include <cstdint>

// What the game code hands the renderer past the title's own calls: TAA's scene, sent as Clears so it keeps its
// place among the draws on the render thread
namespace gpu {

constexpr uint32_t kClearSceneView = 0x10000000;  // no D3DCLEAR flag: the rects hold a SceneView
constexpr uint32_t kClearSceneEnd = 0x08000000;   // no rects

// A view the scene is drawn through, under the viewport just set. Rows of 4: a world point's clip position is
// projection * camera * point, and the draws' clip coordinates are clip_scale times it.
struct SceneView {
    float projection[16];
    float camera[16];
    float clip_scale;
    uint32_t id;  // the same view each frame
    uint32_t unused[2];
};
constexpr uint32_t kSceneViewRects = sizeof(SceneView) / 16;
static_assert(sizeof(SceneView) % 16 == 0);

}  // namespace gpu

namespace d3d {

// TAA over a view of the frame's scene: the first begins it, and its draws are jittered from here
void SceneBegin(const gpu::SceneView& v);
// the scene is drawn: TAA resolves it before the 2D goes over it
void SceneEnd();

}  // namespace d3d
