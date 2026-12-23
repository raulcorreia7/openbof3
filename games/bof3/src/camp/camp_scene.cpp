#include "camp/camp_scene.hpp"

#include <bof3/systems/post_battle_recovery.hpp>

#include "inn/inn_service.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3 {
namespace {

constexpr f32 kPi = 3.1415926535f;
constexpr f32 kCampfireRadius = 2.0f;
constexpr f32 kTentWallHeight = 3.4f;
constexpr f32 kTentRoofPeakY = 4.6f;
constexpr usize kRingSegments = 8u;
constexpr f32 kFireRingRadius = 0.55f;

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
    indices.push_back(base + 3u);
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
        if (len > 0u) return Str(id->name.data(), len);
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
    m_leader_pos = {0.0f, 0.0f, 2.2f};
    m_dialogue.clear();
    ++m_camera_epoch;
    RebuildStations(roster);
    if (bus != nullptr) {
        bus->trigger(CampEntered{area_index});
    }
}

void CampScene::SetLeaderPosition(Vec3 pos) noexcept {
    m_leader_pos.x = std::clamp(pos.x, -kTentHalfWidth + 0.6f, kTentHalfWidth - 0.6f);
    m_leader_pos.y = 0.0f;
    m_leader_pos.z = std::clamp(pos.z, -kTentHalfDepth + 0.8f, kTentHalfDepth - 0.3f);
}

void CampScene::RebuildStations(const systems::PartyRoster& roster) {
    m_stations.clear();
    // Interactive utility stations inside the tent.
    m_stations.push_back({CampStationKind::Bed, {-2.9f, 0.0f, -1.6f}, 1.25f, entt::null, 0u});
    m_stations.push_back({CampStationKind::SkillDesk, {2.8f, 0.0f, -1.5f}, 1.25f, entt::null, 1u});
    m_stations.push_back({CampStationKind::DiaryPedestal, {0.0f, 0.0f, -2.8f}, 1.25f, entt::null, 2u});
    m_stations.push_back({CampStationKind::ExitDoor, {0.0f, 0.0f, 3.35f}, 1.25f, entt::null, 3u});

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
        const f32 angle = -kPi * 0.85f + (static_cast<f32>(i) + 0.5f) * (kPi * 1.7f / static_cast<f32>(count));
        const Vec3 pos{std::sin(angle) * kCampfireRadius, 0.0f, std::cos(angle) * kCampfireRadius * 0.7f - 0.3f};
        m_stations.push_back({CampStationKind::Companion, pos, 1.15f, companions[i], static_cast<u32>(i)});
    }
}

Str CampScene::CompanionLine(const entt::registry& reg, entt::entity companion, u32 camp_day, u32 chapter) {
    const Str name = CompanionName(reg, companion);
    i32 fatigue = 0;
    if (const auto* cond = reg.try_get<systems::PartyCondition>(companion)) {
        fatigue = cond->fatigue;
    }
    if (fatigue >= 8) {
        return std::format("{}: I can barely keep my eyes open. Let's rest.", name);
    }
    if (fatigue >= 5 && camp_day < 7u) {
        return std::format("{}: Tough march today. Warm fire helps.", name);
    }
    if (chapter >= 2u) {
        return std::format("{}: The road ahead feels bigger every day.", name);
    }
    return std::format("{}: Safe and warm by the fire on day {}.", name, camp_day + 1u);
}

const CampStation* CampScene::NearestStation() const noexcept {
    const CampStation* best = nullptr;
    f32 best_dist = 1.0e9f;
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
    m_fire_phase += static_cast<f32>(dt) * 4.5f;

    const f32 len_sq = move_x * move_x + move_z * move_z;
    if (len_sq > 0.0001f) {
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
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, -d}, {w, 0.0f, -d}, {w, 0.0f, d}, {-w, 0.0f, d},
            {0.34f, 0.23f, 0.14f, 1.0f}, {0.0f, 1.0f, 0.0f});
    // Back and side pitched canvas walls
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, -d}, {w, 0.0f, -d}, {w, kTentWallHeight, -d},
            {-w, kTentWallHeight, -d}, {0.58f, 0.48f, 0.34f, 1.0f}, {0.0f, 0.0f, 1.0f});
    AddQuad(batch.vertices, batch.indices, {-w, 0.0f, d}, {-w, 0.0f, -d}, {-w, kTentWallHeight, -d},
            {-w, kTentWallHeight, d}, {0.48f, 0.39f, 0.27f, 1.0f}, {1.0f, 0.0f, 0.0f});
    AddQuad(batch.vertices, batch.indices, {w, 0.0f, -d}, {w, 0.0f, d}, {w, kTentWallHeight, d},
            {w, kTentWallHeight, -d}, {0.48f, 0.39f, 0.27f, 1.0f}, {-1.0f, 0.0f, 0.0f});
    // Pitched tent roof ridge
    AddTri(batch.vertices, batch.indices, {-w, kTentWallHeight, -d}, {w, kTentWallHeight, -d},
           {0.0f, kTentRoofPeakY, 0.0f}, {0.66f, 0.56f, 0.40f, 1.0f}, {0.0f, -1.0f, 0.0f});
    // Campfire stone ring & glowing embers
    const f32 pulse = 0.85f + 0.15f * std::sin(m_fire_phase);
    for (usize i = 0u; i < kRingSegments; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kRingSegments)) * 2.0f * kPi;
        const f32 a1 = (static_cast<f32>(i + 1u) / static_cast<f32>(kRingSegments)) * 2.0f * kPi;
        AddTri(batch.vertices, batch.indices, {0.0f, 0.12f, 0.0f},
               {std::cos(a0) * kFireRingRadius, 0.02f, std::sin(a0) * kFireRingRadius},
               {std::cos(a1) * kFireRingRadius, 0.02f, std::sin(a1) * kFireRingRadius},
               {1.0f, 0.52f * pulse, 0.14f, 1.0f}, {0.0f, 1.0f, 0.0f});
    }
}

void CampScene::BuildRenderBatch(CampMeshBatch& batch, ChromeDrawBuffer& hud, WindowSkin skin,
                                 const ViewportCanvas& canvas, const entt::registry& reg,
                                 const systems::PartyRoster& roster, u64 leader_tex, u64 tent_tex) const {
    BuildTentGeometry(batch);
    batch.sprites.clear();
    if (tent_tex != 0u) {
        batch.sprites.push_back({{0.0f, 1.4f, -3.5f},
                                 {2.6f, 2.2f},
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
    const f32 flicker = 0.90f + 0.10f * std::sin(m_fire_phase * 1.3f);
    batch.environment = {
        {0.08f, 0.05f, 0.03f, 1.0f},
        {0.62f * flicker, 0.48f * flicker, 0.34f, 1.0f},
        {0.0f, -0.8f, 0.6f},
        {1.0f, 0.72f * flicker, 0.42f, 1.0f},
        0u,    // weather_kind = none
        0.0f,  // weather_intensity = 0
        0.92f, // cozy dusk-lit interior
        openbof::kTonemapOriginal,
        true, // interior = true strictly gates outdoor weather
        0u,
        false,
    };

    batch.camera = {
        {0.0f, 0.8f, 0.0f},
        {-0.48f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
        9.2f,
        1.6f,
        0.1f,
        120.0f,
        m_camera_epoch,
        true,
    };

    // Leader 3D billboard
    batch.sprites.push_back({{m_leader_pos.x, m_leader_pos.y, m_leader_pos.z},
                             {0.95f, 1.55f},
                             {0.5f, 1.0f},
                             {0.0f, 0.0f},
                             {1.0f, 1.0f},
                             {1.0f, 1.0f, 1.0f, 1.0f},
                             leader_tex,
                             0u,
                             3u,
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
                                 {0.9f, 1.5f},
                                 {0.5f, 1.0f},
                                 {0.0f, 0.0f},
                                 {1.0f, 1.0f},
                                 {0.95f, 0.94f, 0.92f, 1.0f},
                                 leader_tex,
                                 0u,
                                 3u,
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
        cstr hint = "Camp";
        switch (near_station->kind) {
        case CampStationKind::Bed:
            hint = "[Confirm] Rest";
            break;
        case CampStationKind::SkillDesk:
            hint = "[Confirm] Skill Ink";
            break;
        case CampStationKind::DiaryPedestal:
            hint = "[Confirm] Diary Save/Load";
            break;
        case CampStationKind::ExitDoor:
            hint = "[Confirm] Leave Camp";
            break;
        case CampStationKind::Companion:
            hint = "[Confirm] Talk";
            break;
        }
        if (near_station->kind == CampStationKind::Companion) {
            hint_buf = std::format("[Confirm] Talk: {}", CompanionName(reg, near_station->companion));
            hint = hint_buf.c_str();
        }
        DrawChromeWindow(hud, skin, canvas, {88.0f, 12.0f, 144.0f, 20.0f}, 24u);
        DrawChromeText(hud, canvas, 98.0f, 17.0f, 9.0f, hint, pal.accent, 26u);
    }

    if (!m_dialogue.empty()) {
        DrawChromeWindow(hud, skin, canvas, {18.0f, 182.0f, 284.0f, 44.0f}, 28u);
        DrawChromeText(hud, canvas, 28.0f, 196.0f, 9.0f, m_dialogue, pal.text, 30u);
    }
    (void)roster;
}

} // namespace bof3
