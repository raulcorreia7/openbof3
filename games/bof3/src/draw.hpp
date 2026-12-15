#pragma once
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::RenderFrameOutput;

inline void rect(RenderFrameOutput& frame, f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer = 10) {
    frame.quads.push_back({x, y, w, h, color, 0.0f, layer});
}

inline void triangle(RenderFrameOutput& frame, Vec2 a, Vec2 b, Vec2 c, Vec4 color, u32 layer = 0) {
    frame.triangles.push_back({a, b, c, color, layer});
}

inline void label(RenderFrameOutput& frame, f32 x, f32 y, f32 height, StrView text, Vec4 color = Vec4{1.0f},
                  u32 layer = 20) {
    frame.labels.push_back({x, y, height, Str(text), color, layer});
}
} // namespace bof3
