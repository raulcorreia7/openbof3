#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "camera/camera.hpp"

namespace bof3 {
using namespace engine::types;

struct ModelInstance {
    u32 model_index = 0u;
    Vec3 position{};
    u8 direction = 0u;
    Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
};

// Renders retail 3D isometric area terrain (floors, walls, fences, cell patches),
// 30 Hz animated tiles, and 3D AreaModel meshes with hardware depth buffering.
class AreaRenderer {
public:
    static void render(engine::sim::RenderFrameOutput& frame, const FieldMap& area, const FieldCamera& camera,
                       const PsxCanvas& canvas, const FieldStory& story, f64 sim_seconds,
                       Span<const ModelInstance> extra_models = {});
};

} // namespace bof3
