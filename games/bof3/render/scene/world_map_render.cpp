#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/systems/field/field_camera.hpp>

#include <cmath>

namespace bof3::worldmap {
namespace {

using namespace ::core;

constexpr usize kRouteDotsPerEdge = 4u;
constexpr f32 kRouteDotLift = 0.25f;
constexpr f32 kRouteDotSize = 0.28f;
constexpr i32 kRouteDotOtZ = 52;
constexpr u32 kSpriteLayerPins = 2u;
constexpr u32 kSpriteLayerLeader = 3u;
constexpr u32 kSpriteLayerQuestion = 4u;
constexpr u8 kRouteDotR = 230u;
constexpr u8 kRouteDotG = 220u;
constexpr u8 kRouteDotB = 180u;
constexpr f32 kPinLift = 0.35f;
constexpr f32 kPinWidth = 0.8f;
constexpr f32 kPinHeight = 0.8f;
constexpr i32 kPinOtZ = 48;
constexpr u8 kLocPinR = 255u;
constexpr u8 kLocPinG = 240u;
constexpr u8 kLocPinB = 160u;
constexpr u8 kFairyPinR = 255u;
constexpr u8 kFairyPinG = 160u;
constexpr u8 kFairyPinB = 255u;
constexpr u8 kFishPinR = 120u;
constexpr u8 kFishPinG = 210u;
constexpr u8 kFishPinB = 255u;
constexpr u8 kSeaPinR = 160u;
constexpr u8 kSeaPinG = 230u;
constexpr u8 kSeaPinB = 255u;
constexpr f32 kAirLift = 1.6f;
constexpr f32 kLeaderWidth = 1.0f;
constexpr f32 kLeaderHeight = 1.4f;
constexpr i32 kLeaderOtZ = 40;
constexpr f32 kQuestionLift = 1.8f;
constexpr f32 kQuestionSize = 0.9f;
constexpr f32 kPulseBase = 1.0f;
constexpr f32 kPulseAmp = 0.2f;
constexpr i32 kQuestionOtZ = 32;
constexpr u8 kQuestionR = 255u;
constexpr u8 kQuestionG = 240u;
constexpr u8 kQuestionB = 80u;

} // namespace

WorldMapRenderStats RenderWorldMap(const WorldMapController& controller, field::AreaPresenter& presenter,
                                   overlays::PsxPrimEmitter& emitter, const field::AreaPresentOptions& options) {
    WorldMapRenderStats stats{};
    const Vec3 pos = controller.LeaderPosition();
    field::FieldCamera camera{};
    camera.SnapCut(pos);

    if (const FieldMap* fm = controller.ActiveFieldMap(); fm != nullptr) {
        stats.terrain_stats = presenter.Present(*fm, camera, emitter, options);
    } else {
        emitter.BeginFrame();
    }

    const auto nodes = controller.Nodes();
    for (usize i = 0u; i + 1u < nodes.size(); ++i) {
        const Vec2 a = nodes[i].position;
        const Vec2 b = nodes[i + 1u].position;
        for (usize step = 1u; step <= kRouteDotsPerEdge; ++step) {
            const f32 t = static_cast<f32>(step) / static_cast<f32>(kRouteDotsPerEdge + 1u);
            const Vec2 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            const f32 y = controller.SampleFieldHeight(p) + kRouteDotLift;
            emitter.EmitSprt({p.x, y, p.y}, {kRouteDotSize, kRouteDotSize}, {0.0f, 0.0f}, {1.0f, 1.0f},
                             options.atlas_texture_id, kRouteDotOtZ, kSpriteLayerPins, kRouteDotR, kRouteDotG,
                             kRouteDotB);
            ++stats.route_dot_sprites;
        }
    }

    for (const auto& node : nodes) {
        const f32 y = controller.SampleFieldHeight(node.position) + kPinLift;
        u8 r = kLocPinR;
        u8 g = kLocPinG;
        u8 b = kLocPinB;
        if (node.is_fairy_village) {
            r = kFairyPinR;
            g = kFairyPinG;
            b = kFairyPinB;
        } else if (node.fishing_spot > 0u) {
            r = kFishPinR;
            g = kFishPinG;
            b = kFishPinB;
        } else if (node.is_sea_port) {
            r = kSeaPinR;
            g = kSeaPinG;
            b = kSeaPinB;
        }
        emitter.EmitSprt({node.position.x, y, node.position.y}, {kPinWidth, kPinHeight}, {0.0f, 0.0f}, {1.0f, 1.0f},
                         options.atlas_texture_id, kPinOtZ, kSpriteLayerPins, r, g, b);
        ++stats.pin_sprites;
    }

    const f32 lift = (controller.Vehicle() == WorldVehicle::Air) ? kAirLift : 0.0f;
    emitter.EmitSprt({pos.x, pos.y + lift, pos.z}, {kLeaderWidth, kLeaderHeight}, {0.0f, 0.0f}, {1.0f, 1.0f},
                     options.atlas_texture_id, kLeaderOtZ, kSpriteLayerLeader);

    if (controller.ActiveQuestionMark().active) {
        const f32 pulse = kPulseBase + kPulseAmp * std::sin(controller.PulsePhase());
        emitter.EmitSprt({pos.x, pos.y + kQuestionLift, pos.z}, {kQuestionSize * pulse, kQuestionSize * pulse},
                         {0.0f, 0.0f}, {1.0f, 1.0f}, options.atlas_texture_id, kQuestionOtZ, kSpriteLayerQuestion,
                         kQuestionR, kQuestionG, kQuestionB);
        stats.question_mark_drawn = true;
    }

    return stats;
}

} // namespace bof3::worldmap
