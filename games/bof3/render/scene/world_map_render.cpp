#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/story/areas/area.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/field/camera.hpp>
#include <bof3/systems/world/map_controller.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <mutex>

namespace bof3::world {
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
constexpr u32 kMaxPlumeMarginCols = 8u;
constexpr f32 kPlumeAspectScale = 2.0f;
constexpr usize kMaxRetainedPresenters = 16u;

struct WorldMapTerrainCacheEntry {
    const FieldMap* field_map = nullptr;
    u16 world_area_id = 0u;
    u32 width = 0u;
    u32 height = 0u;
    const void* corner_heights_data = nullptr;
    usize corner_heights_size = 0u;
    u64 atlas_texture_id = 0u;
    u32 extra_plume_cols = 0u;
    const void* cached_verts_data = nullptr;
    usize cached_verts_size = 0u;
    field::AreaPresentStats terrain_stats{};
};

struct WorldMapTerrainCacheStore {
    std::mutex mutex;
    ankerl::unordered_dense::map<const field::AreaPresenter*, WorldMapTerrainCacheEntry> entries;
};

WorldMapTerrainCacheStore& GetWorldMapTerrainStore() noexcept {
    static WorldMapTerrainCacheStore store{};
    return store;
}

[[nodiscard]] u32 ComputeExtraPlumeCols(const field::AreaPresentOptions& options) noexcept {
    const f32 extra_aspect =
        options.allow_widescreen ? std::max(0.0f, options.aspect_ratio - field::AreaPresenter::kRetailAspect43) : 0.0f;
    return std::min<u32>(kMaxPlumeMarginCols, static_cast<u32>(std::ceil(extra_aspect * kPlumeAspectScale)));
}

[[nodiscard]] bool TryReuseRetainedWorldMapTerrain(const WorldMapController& controller, const FieldMap& fm,
                                                   const field::AreaPresenter& presenter,
                                                   const story::PsxPrimEmitter& emitter,
                                                   const field::AreaPresentOptions& options,
                                                   field::AreaPresentStats& out_stats) {
    if (emitter.CellPaletteOverrideCount() != 0u || presenter.LastMeshDraws().empty()) return false;
    const u32 extra_cols = ComputeExtraPlumeCols(options);
    const auto last_verts = presenter.LastVertices();
    auto& store = GetWorldMapTerrainStore();
    std::lock_guard lock(store.mutex);
    const auto it = store.entries.find(&presenter);
    if (it == store.entries.end()) return false;
    const auto& entry = it->second;
    const bool match = entry.field_map == &fm && entry.world_area_id == controller.ActiveWorldArea() &&
                       entry.width == fm.width && entry.height == fm.height &&
                       entry.corner_heights_data == fm.corner_heights.data() &&
                       entry.corner_heights_size == fm.corner_heights.size() &&
                       entry.atlas_texture_id == options.atlas_texture_id && entry.extra_plume_cols == extra_cols &&
                       entry.cached_verts_data == last_verts.data() && entry.cached_verts_size == last_verts.size();
    if (!match) return false;
    out_stats = entry.terrain_stats;
    return true;
}

void RecordRetainedWorldMapTerrain(const WorldMapController& controller, const FieldMap& fm,
                                   const field::AreaPresenter& presenter, const story::PsxPrimEmitter& emitter,
                                   const field::AreaPresentOptions& options,
                                   const field::AreaPresentStats& terrain_stats) {
    auto& store = GetWorldMapTerrainStore();
    std::lock_guard lock(store.mutex);
    if (emitter.CellPaletteOverrideCount() != 0u || presenter.LastMeshDraws().empty()) {
        store.entries.erase(&presenter);
        return;
    }
    if (store.entries.size() >= kMaxRetainedPresenters && !store.entries.contains(&presenter)) {
        store.entries.clear();
    }
    const auto last_verts = presenter.LastVertices();
    store.entries[&presenter] = WorldMapTerrainCacheEntry{
        .field_map = &fm,
        .world_area_id = controller.ActiveWorldArea(),
        .width = fm.width,
        .height = fm.height,
        .corner_heights_data = fm.corner_heights.data(),
        .corner_heights_size = fm.corner_heights.size(),
        .atlas_texture_id = options.atlas_texture_id,
        .extra_plume_cols = ComputeExtraPlumeCols(options),
        .cached_verts_data = last_verts.data(),
        .cached_verts_size = last_verts.size(),
        .terrain_stats = terrain_stats,
    };
}

} // namespace

WorldMapRenderStats RenderWorldMap(const WorldMapController& controller, field::AreaPresenter& presenter,
                                   story::PsxPrimEmitter& emitter, const field::AreaPresentOptions& options) {
    WorldMapRenderStats stats{};
    const Vec3 pos = controller.LeaderPosition();
    field::FieldCamera camera{};
    camera.SnapCut(pos);

    if (const FieldMap* fm = controller.ActiveFieldMap(); fm != nullptr) {
        if (TryReuseRetainedWorldMapTerrain(controller, *fm, presenter, emitter, options, stats.terrain_stats)) {
            emitter.BeginFrame();
        } else {
            stats.terrain_stats = presenter.Present(*fm, camera, emitter, options);
            RecordRetainedWorldMapTerrain(controller, *fm, presenter, emitter, options, stats.terrain_stats);
        }
    } else {
        emitter.BeginFrame();
    }

    const auto nodes = controller.Nodes();
    for (usize i = 0u; i + 1u < nodes.size(); ++i) {
        if (!nodes[i].discovered || !nodes[i + 1u].discovered) continue;
        const Vec2 a = nodes[i].position;
        const Vec2 b = nodes[i + 1u].position;
        for (usize step = 1u; step <= kRouteDotsPerEdge; ++step) {
            const f32 t = static_cast<f32>(step) / static_cast<f32>(kRouteDotsPerEdge + 1u);
            const Vec2 p{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            const f32 y = controller.SampleFieldHeight(p) + kRouteDotLift;
            emitter.EmitSprt({p.x, y, p.y}, {kRouteDotSize, kRouteDotSize}, {0.0f, 0.0f}, {1.0f, 1.0f}, 0u,
                             kRouteDotOtZ, kSpriteLayerPins, kRouteDotR, kRouteDotG, kRouteDotB);
            ++stats.route_dot_sprites;
        }
    }

    constexpr u8 kTeleporterPinR = 140u;
    constexpr u8 kTeleporterPinG = 255u;
    constexpr u8 kTeleporterPinB = 255u;
    for (const auto& node : nodes) {
        if (!node.discovered) continue;
        const f32 y = controller.SampleFieldHeight(node.position) + kPinLift;
        u8 r = kLocPinR;
        u8 g = kLocPinG;
        u8 b = kLocPinB;
        if (node.is_fairy_village) {
            r = kFairyPinR;
            g = kFairyPinG;
            b = kFairyPinB;
        } else if (node.is_teleporter) {
            r = kTeleporterPinR;
            g = kTeleporterPinG;
            b = kTeleporterPinB;
        } else if (node.fishing_spot > 0u) {
            r = kFishPinR;
            g = kFishPinG;
            b = kFishPinB;
        } else if (node.is_sea_port) {
            r = kSeaPinR;
            g = kSeaPinG;
            b = kSeaPinB;
        }
        emitter.EmitSprt({node.position.x, y, node.position.y}, {kPinWidth, kPinHeight}, {0.0f, 0.0f}, {1.0f, 1.0f}, 0u,
                         kPinOtZ, kSpriteLayerPins, r, g, b);
        ++stats.pin_sprites;
    }

    const bool sailing =
        (controller.Vehicle() == WorldVehicle::Ship || controller.Vehicle() == WorldVehicle::BlackShip);
    if (sailing) {
        constexpr usize kWakeRings = 3u;
        constexpr f32 kWakeLift = 0.08f;
        constexpr i32 kWakeOtZ = 44;
        const f32 phase = std::fmod(static_cast<f32>(options.frame_count) * 0.08f, 1.0f);
        for (usize w = 0u; w < kWakeRings; ++w) {
            const f32 t = std::fmod(phase + static_cast<f32>(w) / static_cast<f32>(kWakeRings), 1.0f);
            const f32 wx = std::floor(pos.x * 2.0f) * 0.5f - t * 0.65f;
            const f32 wz = std::floor(pos.z * 2.0f) * 0.5f + t * 0.45f;
            const f32 wy = controller.SampleFieldHeight({wx, wz}) + kWakeLift;
            const f32 sz = 0.35f + t * 0.65f;
            const auto shade = static_cast<u8>(std::clamp((1.0f - t) * 235.0f, 40.0f, 235.0f));
            emitter.EmitSprt({wx, wy, wz}, {sz, sz * 0.65f}, {0.0f, 0.0f}, {1.0f, 1.0f}, 0u, kWakeOtZ, kSpriteLayerPins,
                             shade, std::min<u8>(255u, static_cast<u8>(shade + 15u)), 255u, true,
                             story::PsxAbrMode::Additive);
        }
    }

    const f32 lift = (controller.Vehicle() == WorldVehicle::Air) ? kAirLift : (sailing ? 0.25f : 0.0f);
    emitter.EmitSprt({pos.x, pos.y + lift, pos.z}, {kLeaderWidth, kLeaderHeight}, {0.0f, 0.0f}, {1.0f, 1.0f}, 0u,
                     kLeaderOtZ, kSpriteLayerLeader);

    if (controller.ActiveQuestionMark().active) {
        const f32 pulse = kPulseBase + kPulseAmp * std::sin(controller.PulsePhase());
        u8 qr = kQuestionR;
        u8 qg = kQuestionG;
        u8 qb = kQuestionB;
        if (controller.ActiveQuestionMark().kind == QuestionEventKind::Treasure) {
            qr = 120u;
            qg = 255u;
            qb = 140u;
        } else if (controller.ActiveQuestionMark().kind == QuestionEventKind::Merchant) {
            qr = 120u;
            qg = 210u;
            qb = 255u;
        } else if (controller.ActiveQuestionMark().kind == QuestionEventKind::RestSpot) {
            qr = 180u;
            qg = 255u;
            qb = 220u;
        }
        emitter.EmitSprt({pos.x, pos.y + kQuestionLift, pos.z}, {kQuestionSize * pulse, kQuestionSize * pulse},
                         {0.0f, 0.0f}, {1.0f, 1.0f}, 0u, kQuestionOtZ, kSpriteLayerQuestion, qr, qg, qb);
        stats.question_mark_drawn = true;
    }

    if (controller.IsDesertRegion()) {
        const usize before_prims = emitter.PrimitiveCount();
        story::EmitDesertCompassOverlay(controller.DesertNav(), &emitter);
        const usize after_prims = emitter.PrimitiveCount();
        stats.sky_star_sprites = after_prims > before_prims ? (after_prims - before_prims) : 0u;
    }

    return stats;
}

} // namespace bof3::world
