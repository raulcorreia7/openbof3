#include <bof3/extras/field_light_zones.hpp>

#include <cmath>

namespace bof3::extras {
namespace {

constexpr f32 kTwoPi = 6.28318530717958647692f;
constexpr usize kLeadingRibSamples = 9u;
constexpr usize kOuterEdgeSegments = 12u;
constexpr usize kInnerVeinCount = 3u;
constexpr usize kInnerVeinSamples = 6u;

[[nodiscard]] Vec2 EvalQuadraticBezier(Vec2 p0, Vec2 p1, Vec2 p2, f32 t) noexcept {
    const f32 inv = 1.0f - t;
    const f32 a = inv * inv;
    const f32 b = 2.0f * inv * t;
    const f32 c = t * t;
    return {a * p0.x + b * p1.x + c * p2.x, a * p0.y + b * p1.y + c * p2.y};
}

void AppendLeadingRib(f32 flap_phase, f32 span_x, f32 arch_y, std::vector<Vec2>& out) {
    const Vec2 shoulder{0.0f, 0.0f};
    const Vec2 elbow{span_x * 0.48f, arch_y + 0.16f * std::sin(flap_phase)};
    const Vec2 tip{span_x, arch_y * 0.42f + 0.24f * std::cos(flap_phase)};
    out.reserve(kLeadingRibSamples);
    for (usize i = 0u; i < kLeadingRibSamples; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(kLeadingRibSamples - 1u);
        out.push_back(EvalQuadraticBezier(shoulder, elbow, tip, t));
    }
}

void AppendOuterEdge(const Vec2 tip, f32 flap_phase, f32 span_x, f32 arch_y, bool torn_outer_edge,
                     std::vector<Vec2>& out) {
    constexpr f32 kTornNotchDepth = 0.095f;
    constexpr f32 kTornNotchXScale = 0.45f;
    const Vec2 root_anchor{span_x * 0.12f, -0.32f * arch_y};
    const Vec2 mid_curve{span_x * 0.62f, -0.18f * arch_y + 0.10f * std::sin(flap_phase)};
    out.reserve(kOuterEdgeSegments + 1u);
    for (usize i = 0u; i <= kOuterEdgeSegments; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(kOuterEdgeSegments);
        Vec2 pt = EvalQuadraticBezier(tip, mid_curve, root_anchor, t);
        if (torn_outer_edge && i > 0u && i < kOuterEdgeSegments && (i % 2u == 1u)) {
            const f32 notch = kTornNotchDepth * (0.75f + 0.25f * std::sin(flap_phase + static_cast<f32>(i)));
            pt.x -= notch * kTornNotchXScale;
            pt.y += notch;
        }
        out.push_back(pt);
    }
}

void AppendInnerVeins(const std::vector<Vec2>& leading_rib, const std::vector<Vec2>& outer_edge,
                      std::vector<std::vector<Vec2>>& out) {
    out.reserve(kInnerVeinCount);
    for (usize v = 0u; v < kInnerVeinCount; ++v) {
        const usize rib_idx = std::min(leading_rib.size() - 1u, 2u + v * 2u);
        const usize edge_idx = std::min(outer_edge.size() - 1u, outer_edge.size() - 2u - v * 3u);
        const Vec2 start = leading_rib[rib_idx];
        const Vec2 end = outer_edge[edge_idx];
        const Vec2 ctrl{(start.x + end.x) * 0.5f + 0.08f, (start.y + end.y) * 0.5f + 0.06f};
        std::vector<Vec2> vein{};
        vein.reserve(kInnerVeinSamples);
        for (usize s = 0u; s < kInnerVeinSamples; ++s) {
            const f32 t = static_cast<f32>(s) / static_cast<f32>(kInnerVeinSamples - 1u);
            vein.push_back(EvalQuadraticBezier(start, ctrl, end, t));
        }
        out.push_back(std::move(vein));
    }
}

} // namespace

CurvedWingContour BuildCurvedWingContour(u32 pose_index, bool torn_outer_edge, bool inner_veins) {
    constexpr f32 kBaseSpanX = 1.35f;
    constexpr f32 kSpanFlapAmp = 0.14f;
    constexpr f32 kBaseArchY = 0.62f;
    constexpr f32 kArchFlapAmp = 0.18f;

    const u32 normalized_pose = pose_index % kSharedWingPoseCount;
    const f32 flap_phase = (static_cast<f32>(normalized_pose) / static_cast<f32>(kSharedWingPoseCount)) * kTwoPi;
    const f32 span_x = kBaseSpanX + kSpanFlapAmp * std::cos(flap_phase);
    const f32 arch_y = kBaseArchY + kArchFlapAmp * std::sin(flap_phase);

    CurvedWingContour contour{};
    contour.pose_index = normalized_pose;
    contour.torn_outer_edge = torn_outer_edge;
    contour.has_inner_veins = inner_veins;

    AppendLeadingRib(flap_phase, span_x, arch_y, contour.leading_rib);
    AppendOuterEdge(contour.leading_rib.back(), flap_phase, span_x, arch_y, torn_outer_edge, contour.outer_edge);
    if (inner_veins) {
        AppendInnerVeins(contour.leading_rib, contour.outer_edge, contour.inner_veins);
    }
    return contour;
}

} // namespace bof3::extras
