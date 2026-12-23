#include "camp/camp_scene.hpp"

#include <bof3/systems/post_battle_recovery.hpp>

#include "inn/inn_service.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace bof3 {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kCampfireRadius = 2.0f;
constexpr f32 kTentWallHeight = 3.4f;
constexpr f32 kTentRoofPeakY = 4.6f;
constexpr usize kRingSegments = 8u;
constexpr f32 kFireRingRadius = 0.55f;
constexpr u32 kQuadLastVertexOffset = 3u;
constexpr f32 kLeaderWallMarginX = 0.6f;
constexpr f32 kLeaderWallMarginBackZ = 0.8f;
constexpr f32 kLeaderWallMarginFrontZ = 0.3f;
constexpr f32 kUtilityStationRadius = 1.25f;
constexpr f32 kCompanionStationRadius = 1.15f;
constexpr Vec3 kBedPos{-2.9f, 0.0f, -1.6f};
constexpr Vec3 kSkillDeskPos{2.8f, 0.0f, -1.5f};
constexpr Vec3 kDiaryPedestalPos{0.0f, 0.0f, -2.8f};
constexpr Vec3 kExitDoorPos{0.0f, 0.0f, 3.35f};
constexpr u32 kExitDoorSlotIndex = 3u;
constexpr f32 kCompanionArcStart = -kPi * 0.85f;
constexpr f32 kCompanionArcSpan = kPi * 1.7f;
constexpr f32 kCompanionDepthScale = 0.7f;
constexpr f32 kCompanionOffsetZ = -0.3f;
constexpr i32 kFatigueExhaustedThreshold = 8;
constexpr i32 kFatigueTiredThreshold = 5;
constexpr u32 kEarlyCampDayLimit = 7u;
constexpr f32 kNoNearestDistance = 1.0e9f;
constexpr f32 kFirePhaseSpeed = 4.5f;
constexpr f32 kMoveEpsilonSq = 0.0001f;

constexpr openbof::ColorRGBA kRugColor{0.34f, 0.23f, 0.14f, 1.0f};
constexpr openbof::ColorRGBA kBackWallColor{0.58f, 0.48f, 0.34f, 1.0f};
constexpr openbof::ColorRGBA kSideWallColor{0.48f, 0.39f, 0.27f, 1.0f};
constexpr openbof::ColorRGBA kRoofColor{0.66f, 0.56f, 0.40f, 1.0f};
constexpr f32 kFirePulseBase = 0.85f;
constexpr f32 kFirePulseAmp = 0.15f;
constexpr f32 kFireEmberPeakY = 0.12f;
constexpr f32 kFireEmberEdgeY = 0.02f;
constexpr f32 kFireEmberGreenScale = 0.52f;
constexpr f32 kFireEmberBlue = 0.14f;

constexpr openbof::Float3 kTentSpritePos{0.0f, 1.4f, -3.5f};
constexpr openbof::Float2 kTentSpriteSize{2.6f, 2.2f};
constexpr f32 kFlickerBase = 0.90f;
constexpr f32 kFlickerAmp = 0.10f;
constexpr f32 kFlickerFreqScale = 1.3f;
constexpr openbof::ColorRGBA kEnvAmbient{0.08f, 0.05f, 0.03f, 1.0f};
constexpr openbof::Float3 kEnvSunDir{0.0f, -0.8f, 0.6f};
constexpr f32 kEnvKeyRed = 0.62f;
constexpr f32 kEnvKeyGreen = 0.48f;
constexpr f32 kEnvKeyBlue = 0.34f;
constexpr f32 kEnvFillGreen = 0.72f;
constexpr f32 kEnvFillBlue = 0.42f;
constexpr f32 kEnvExposure = 0.92f;
constexpr openbof::Float3 kCameraTarget{0.0f, 0.8f, 0.0f};
constexpr openbof::Float3 kCameraEuler{-0.48f, 0.0f, 0.0f};
constexpr f32 kCameraDistance = 9.2f;
constexpr f32 kCameraFovOrOrtho = 1.6f;
constexpr f32 kCameraNear = 0.1f;
constexpr f32 kCameraFar = 120.0f;
constexpr openbof::Float2 kLeaderSpriteSize{0.95f, 1.55f};
constexpr openbof::Float2 kCompanionSpriteSize{0.9f, 1.5f};
constexpr openbof::ColorRGBA kCompanionTint{0.95f, 0.94f, 0.92f, 1.0f};
constexpr u32 kCharacterLayer = 3u;
constexpr ChromeRect kHintWindowRect{88.0f, 12.0f, 144.0f, 20.0f};
constexpr u32 kHintWindowLayer = 24u;
constexpr f32 kHintTextX = 98.0f;
constexpr f32 kHintTextY = 17.0f;
constexpr f32 kHudFontSize = 9.0f;
constexpr u32 kHintTextLayer = 26u;
constexpr ChromeRect kDialogueWindowRect{18.0f, 182.0f, 284.0f, 44.0f};
constexpr u32 kDialogueWindowLayer = 28u;
constexpr f32 kDialogueTextX = 28.0f;
constexpr f32 kDialogueTextY = 196.0f;
constexpr u32 kDialogueTextLayer = 30u;

[[nodiscard]] cstr StationHintLabel(CampStationKind kind) noexcept {
    switch (kind) {
    case CampStationKind::Bed:
        return "[Confirm] Rest";
    case CampStationKind::SkillDesk:
        return "[Confirm] Skill Ink";
    case CampStationKind::DiaryPedestal:
        return "[Confirm] Diary Save/Load";
    case CampStationKind::ExitDoor:
        return "[Confirm] Leave Camp";
    case CampStationKind::Companion:
        return "[Confirm] Talk";
    }
    return "Camp";
}

void AddQuad(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices, openbof::Float3 p0, openbof::Float3 p1,
             openbof::Float3 p2, openbof::Float3 p3, openbof::ColorRGBA col, openbof::Float3 normal) {
    const u32 base = static_cast<u32>(verts.size());
    verts.push_back({p0, {0.0f, 0.0f}, col, normal});
    verts.push_back({p1, {1.0f, 0.0f}, col, normal});
    verts.push_back({p2, {1.0f, 1.0f}, col, normal});
    verts.push_back({p3, {0.0f, 1.0f}, col, normal});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
    indices.push_back(base + 0u);
    indices.push_back(base + 2u);
    indices.push_back(base + kQuadLastVertexOffset);
}

void AddTri(std::vector<openbof::MeshVertex>& verts, std::vector<u32>& indices, openbof::Float3 p0, openbof::Float3 p1,
            openbof::Float3 p2, openbof::ColorRGBA col, openbof::Float3 normal) {
    const u32 base = static_cast<u32>(verts.size());
    verts.push_back({p0, {0.0f, 0.0f}, col, normal});
    verts.push_back({p1, {1.0f, 0.0f}, col, normal});
    verts.push_back({p2, {0.5f, 1.0f}, col, normal});
    indices.push_back(base + 0u);
    indices.push_back(base + 1u);
    indices.push_back(base + 2u);
}

[[nodiscard]] Str CompanionName(const entt::registry& reg, entt::entity e) {
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, strnlen(id->name.data(), id->name.size()));
        if (len > 0u) return {id->name.data(), len};
    }
    return "Ally";
}

[[nodiscard]] f32 DistanceXZ(Vec3 a, Vec3 b) noexcept {
    const f32 dx = a.x - b.x;
    const f32 dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

void CampScene::Enter(u32 area_index, const entt::registry& reg, const systems::PartyRoster& roster,
                      entt::dispatcher* bus) {
    (void)reg;
    m_active = true;
    m_source_area = area_index;
    m_leader_pos = kDefaultCampLeaderPos;
    m_dialogue.clear();
    ++m_camera_epoch;
    RebuildStations(roster);
    if (bus != nullptr) {
        bus->trigger(CampEntered{area_index});
    }
}

void CampScene::SetLeaderPosition(Vec3 pos) noexcept {
    m_leader_pos.x = std::clamp(pos.x, -kTentHalfWidth + kLeaderWallMarginX, kTentHalfWidth - kLeaderWallMarginX);
    m_leader_pos.y = 0.0f;
    m_leader_pos.z =
        std::clamp(pos.z, -kTentHalfDepth + kLeaderWallMarginBackZ, kTentHalfDepth - kLeaderWallMarginFrontZ);
}

void CampScene::RebuildStations(const systems::PartyRoster& roster) {
    m_stations.clear();
    // Interactive utility stations inside the tent.
    m_stations.push_back({CampStationKind::Bed, kBedPos, kUtilityStationRadius, entt::null, 0u});
    m_stations.push_back({CampStationKind::SkillDesk, kSkillDeskPos, kUtilityStationRadius, entt::null, 1u});
    m_stations.push_back({CampStationKind::DiaryPedestal, kDiaryPedestalPos, kUtilityStationRadius, entt::null, 2u});
    m_stations.push_back(
        {CampStationKind::ExitDoor, kExitDoorPos, kUtilityStationRadius, entt::null, kExitDoorSlotIndex});

    // Place companions standing around the campfire circle.
    std::vector<entt::entity> companions;
    for (const entt::entity e : roster.active_members) {
        if (e != roster.leader) companions.push_back(e);
    }
    for (const entt::entity e : roster.reserve_members) {
        companions.push_back(e);
    }
    const usize count = companions.size();
    for (usize i = 0u; i < count; ++i) {
        const f32 angle =
            kCompanionArcStart + (static_cast<f32>(i) + 0.5f) * (kCompanionArcSpan / static_cast<f32>(count));
        const Vec3 pos{std::sin(angle) * kCampfireRadius, 0.0f,
                       std::cos(angle) * kCampfireRadius * kCompanionDepthScale + kCompanionOffsetZ};
        m_stations.push_back(
            {CampStationKind::Companion, pos, kCompanionStationRadius, companions[i], static_cast<u32>(i)});
    }
}

Str CampScene::CompanionLine(const entt::registry& reg, entt::entity companion, u32 camp_day, u32 chapter) {
    const Str name = CompanionName(reg, companion);
    i32 fatigue = 0;
    if (const auto* cond = reg.try_get<systems::PartyCondition>(companion)) {
        fatigue = cond->fatigue;
    }
    if (fatigue >= kFatigueExhaustedThreshold) {
        return std::format("{}: I can barely keep my eyes open. Let's rest.", name);
    }
    if (fatigue >= kFatigueTiredThreshold && camp_day < kEarlyCampDayLimit) {
        return std::format("{}: Tough march today. Warm fire helps.", name);
    }
    if (chapter >= 2u) {
        return std::format("{}: The road ahead feels bigger every day.", name);
    }
    return std::format("{}: Safe and warm by the fire on day {}.", name, camp_day + 1u);
}

const CampStation* CampScene::NearestStation() const noexcept {
    const CampStation* best = nullptr;
    f32 best_dist = kNoNearestDistance;
    for (const auto& s : m_stations) {
        const f32 d = DistanceXZ(m_leader_pos, s.position);
        if (d <= s.radius && d < best_dist) {
            best = &s;
            best_dist = d;
        }
    }
    return best;
}

CampOutcome CampScene::Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, entt::registry& reg,
                            const systems::PartyRoster& roster, u32 chapter) {
    if (!m_active) return {};
    m_fire_phase += static_cast<f32>(dt) * kFirePhaseSpeed;

    const f32 len_sq = move_x * move_x + move_z * move_z;
    if (len_sq > kMoveEpsilonSq) {
        const f32 inv = 1.0f / std::sqrt(len_sq);
        const f32 step = kWalkSpeed * static_cast<f32>(dt);
        SetLeaderPosition({m_leader_pos.x + move_x * inv * step, 0.0f, m_leader_pos.z + move_z * inv * step});
    }

    if ((pressed & openbof::kInputCancel) != 0u) {
        m_active = false;
        return {CampAction::ExitCamp, {}, entt::null};
    }

    if ((pressed & openbof::kInputConfirm) == 0u) return {};
    const CampStation* station = NearestStation();
    if (station == nullptr) return {};

    switch (station->kind) {
    case CampStationKind::Bed:
        InnService::RestoreAllMembers(reg, roster);
        m_dialogue = "The party rested soundly and recovered.";
        return {CampAction::Rested, m_dialogue, entt::null};
    case CampStationKind::Companion:
        m_dialogue = CompanionLine(reg, station->companion, m_camp_day, chapter);
        return {CampAction::Talked, m_dialogue, station->companion};
    case CampStationKind::SkillDesk:
        m_dialogue = "Transfer learned enemy skills with Skill Ink.";
        return {CampAction::OpenSkillNotes, m_dialogue, entt::null};
    case CampStationKind::DiaryPedestal:
        m_dialogue = "Record your journey in the Diary.";
        return {CampAction::OpenDiary, m_dialogue, entt::null};
    case CampStationKind::ExitDoor:
        m_active = false;
        return {CampAction::ExitCamp, {}, entt::null};
    }
    return {};
}

void CampScene::BuildTentGeometry(CampMeshBatch& batch) const {
    batch.vertices.clear();
    batch.indices.clear();
    const f32 w = kTentHalfWidth;
    const f32 d = kTentHalfDepth;
    // Woven tent floor rug
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, -d}, {w, 0.0f, -d}, {w, 0.0f, d}, {-w, 0.0f, d}, kRugColor,
            {0.0f, 1.0f, 0.0f});
    // Back and side pitched canvas walls
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, -d}, {w, 0.0f, -d}, {w, kTentWallHeight, -d},
            {-w, kTentWallHeight, -d}, kBackWallColor, {0.0f, 0.0f, 1.0f});
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, d}, {-w, 0.0f, -d}, {-w, kTentWallHeight, -d},
            {-w, kTentWallHeight, d}, kSideWallColor, {1.0f, 0.0f, 0.0f});
    AddQuad(batch.vertices, batch.indices, {w, 0.0f, -d}, {w, 0.0f, d}, {w, kTentWallHeight, d},
            {w, kTentWallHeight, -d}, kSideWallColor, {-1.0f, 0.0f, 0.0f});
    // Pitched tent roof ridge
    AddTri(batch.vertices, batch.indices, {-w, kTentWallHeight, -d}, {w, kTentWallHeight, -d},
           {0.0f, kTentRoofPeakY, 0.0f}, kRoofColor, {0.0f, -1.0f, 0.0f});
    // Campfire stone ring & glowing embers
    const f32 pulse = kFirePulseBase + kFirePulseAmp * std::sin(m_fire_phase);
    for (usize i = 0u; i < kRingSegments; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingSegments)) * 2.0f * kPi;
        const f32 a1 = (static_cast<f32>(i + 1u) / static_cast<f32>(kRingSegments)) * 2.0f * kPi;
        AddTri(batch.vertices, batch.indices, {0.0f, kFireEmberPeakY, 0.0f},
               {std::cos(a0) * kFireRingRadius, kFireEmberEdgeY, std::sin(a0) * kFireRingRadius},
               {std::cos(a1) * kFireRingRadius, kFireEmberEdgeY, std::sin(a1) * kFireRingRadius},
               {1.0f, kFireEmberGreenScale * pulse, kFireEmberBlue, 1.0f}, {0.0f, 1.0f, 0.0f});
    }
}

void CampScene::BuildRenderBatch(CampMeshBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin,
                                 const ViewportCanvas& canvas, const entt::registry& reg,
                                 const systems::PartyRoster& roster, u64 leader_tex, u64 tent_tex) const {
    BuildTentGeometry(batch);
    batch.sprites.clear();
    if (tent_tex != 0u) {
        batch.sprites.push_back({kTentSpritePos,
                                 kTentSpriteSize,
                                 {0.5f, 0.5f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 {1.0f, 1.0f, 1.0f, 1.0f},
                                 tent_tex,
                                 0u,
                                 1u,
                                 openbof::kBlendAlpha,
                                 true,
                                 false,
                                 true,
                                 false,
                                 false});
    }

    // Strictly gate off all outdoor weather and atmosphere inside the camp tent.
    const f32 flicker = kFlickerBase + kFlickerAmp * std::sin(m_fire_phase * kFlickerFreqScale);
    batch.environment = {
        kEnvAmbient,
        {kEnvKeyRed * flicker, kEnvKeyGreen * flicker, kEnvKeyBlue, 1.0f},
        kEnvSunDir,
        {1.0f, kEnvFillGreen * flicker, kEnvFillBlue, 1.0f},
        0u,           // weather_kind = none
        0.0f,         // weather_intensity = 0
        kEnvExposure, // cozy dusk-lit interior
        openbof::kTonemapOriginal,
        true, // interior = true strictly gates outdoor weather
        0u,
        false,
    };

    batch.camera = {
        kCameraTarget,   kCameraEuler,      {0.0f, 0.0f, 0.0f, 1.0f},
        kCameraDistance, kCameraFovOrOrtho, kCameraNear,
        kCameraFar,      m_camera_epoch,    true,
    };

    // Leader 3D billboard
    batch.sprites.push_back({{m_leader_pos.x, m_leader_pos.y, m_leader_pos.z},
                             kLeaderSpriteSize,
                             {0.5f, 1.0f},
                             {0.0f, 0.0f},
                             {1.0f, 1.0f},
                             {1.0f, 1.0f, 1.0f, 1.0f},
                             leader_tex,
                             0u,
                             kCharacterLayer,
                             openbof::kBlendAlpha,
                             true,
                             false,
                             true,
                             false,
                             false});

    // Companions and prop beacons around the fire
    for (const auto& st : m_stations) {
        if (st.kind != CampStationKind::Companion) continue;
        batch.sprites.push_back({{st.position.x, st.position.y, st.position.z},
                                 kCompanionSpriteSize,
                                 {0.5f, 1.0f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 kCompanionTint,
                                 leader_tex,
                                 0u,
                                 kCharacterLayer,
                                 openbof::kBlendAlpha,
                                 true,
                                 false,
                                 true,
                                 false,
                                 false});
    }

    const SkinPalette pal = LookupSkinPalette(skin);
    if (const CampStation* near_station = NearestStation()) {
        Str hint_buf;
        cstr hint = StationHintLabel(near_station->kind);
        if (near_station->kind == CampStationKind::Companion) {
            hint_buf = std::format("[Confirm] Talk: {}", CompanionName(reg, near_station->companion));
            hint = hint_buf.c_str();
        }
        DrawChromeWindow(hud, skin, canvas, kHintWindowRect, kHintWindowLayer);
        DrawChromeText(hud, canvas, kHintTextX, kHintTextY, kHudFontSize, hint, pal.accent, kHintTextLayer);
    }

    if (!m_dialogue.empty()) {
        DrawChromeWindow(hud, skin, canvas, kDialogueWindowRect, kDialogueWindowLayer);
        DrawChromeText(hud, canvas, kDialogueTextX, kDialogueTextY, kHudFontSize, m_dialogue, pal.text,
                       kDialogueTextLayer);
    }
    (void)roster;
}

} // namespace bof3
