#include "camp_scene.hpp"

#include <bof3/systems/field/inn_controller.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>

namespace bof3::menu {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr f32 kCampfireRadius = 2.0f;
constexpr f32 kFirePhaseSpeed = 4.5f;
constexpr f32 kMoveEpsilonSq = 0.0001f;
constexpr f32 kUtilityRadius = 1.25f;
constexpr f32 kDollRadius = 0.95f;
constexpr Vec3 kBedPos{-2.9f, 0.0f, -1.6f};
constexpr Vec3 kSkillDeskPos{2.8f, 0.0f, -1.5f};
constexpr Vec3 kDiaryPedestalPos{0.0f, 0.0f, -2.8f};
constexpr Vec3 kExitDoorPos{0.0f, 0.0f, 3.35f};
constexpr f32 kMasterShelfStartX = -2.4f;
constexpr f32 kMasterShelfStepX = 0.35f;
constexpr f32 kMasterShelfY = 0.65f;
constexpr f32 kMasterShelfZ = -3.1f;
constexpr openbof::Float2 kLeaderSpriteSize{0.95f, 1.55f};
constexpr openbof::Float2 kCompanionSpriteSize{0.90f, 1.50f};
constexpr openbof::Float2 kMasterDollSpriteSize{0.42f, 0.56f};
constexpr u32 kDollLayer = 2u;
constexpr u32 kCharacterLayer = 3u;
constexpr Vec3 kDefaultLeaderStart{0.0f, 0.0f, 2.2f};
constexpr f32 kWallMarginX = 0.5f;
constexpr f32 kWallMarginBackZ = 0.5f;
constexpr f32 kWallMarginFrontZ = 0.3f;
constexpr f32 kCompanionRadius = 1.15f;
constexpr u32 kExitDoorSlotIndex = 3u;
constexpr u32 kQuadBottomRightIdx = 3u;
constexpr f32 kFlickerBase = 0.90f;
constexpr f32 kFlickerAmp = 0.10f;
constexpr f32 kFlickerFreq = 1.3f;
constexpr openbof::ColorRGBA kCampAmbient{0.08f, 0.05f, 0.03f, 1.0f};
constexpr openbof::Float3 kCampSunDir{0.0f, -0.8f, 0.6f};
constexpr f32 kCampKeyR = 0.62f;
constexpr f32 kCampKeyG = 0.48f;
constexpr f32 kCampKeyB = 0.34f;
constexpr f32 kCampFillG = 0.72f;
constexpr f32 kCampFillB = 0.42f;
constexpr f32 kCampExposure = 0.92f;
constexpr openbof::Float3 kCampCamTarget{0.0f, 0.8f, 0.0f};
constexpr openbof::Float3 kCampCamEuler{-0.48f, 0.0f, 0.0f};
constexpr f32 kCampCamDist = 9.2f;
constexpr f32 kCampCamFov = 1.6f;
constexpr f32 kCampCamNear = 0.1f;
constexpr f32 kCampCamFar = 120.0f;
constexpr openbof::ColorRGBA kCompanionTint{0.95f, 0.94f, 0.92f, 1.0f};
constexpr openbof::ColorRGBA kDollActiveTint{1.0f, 0.95f, 0.72f, 1.0f};
constexpr openbof::ColorRGBA kDollIdleTint{0.90f, 0.90f, 0.92f, 1.0f};
constexpr f32 kNoNearest = 1.0e9f;
constexpr u32 kDiarySlotCount = 15u;

[[nodiscard]] f32 DistanceXZ(Vec3 a, Vec3 b) noexcept {
    const f32 dx = a.x - b.x;
    const f32 dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

[[nodiscard]] Str CompanionName(const sim::EntityStore& reg, sim::Entity e) {
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        const void* nul = std::memchr(id->name.data(), '\0', id->name.size());
        const usize raw_len =
            nul != nullptr ? static_cast<usize>(static_cast<const char*>(nul) - id->name.data()) : id->name.size();
        const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, raw_len);
        if (len > 0u) return {id->name.data(), len};
    }
    return "Ally";
}

} // namespace

void CampScene::Enter(u32 source_area, const FieldMap* camp_emi_map, const sim::EntityStore& reg,
                      const party::PartyRoster& roster, Span<const MasterDollEntry> unlocked_masters,
                      sim::EventBus* bus) {
    (void)reg;
    m_active = true;
    m_diary_open = false;
    m_diary_slot = 1u;
    m_diary_port_index = 0u;
    m_source_area = source_area;
    m_camp_map = camp_emi_map;
    m_leader_pos = kDefaultLeaderStart;
    m_dialogue.clear();
    const auto doll_count = static_cast<isize>(std::min(unlocked_masters.size(), kMaxMasterDolls));
    m_master_dolls.assign(unlocked_masters.begin(), unlocked_masters.begin() + doll_count);
    ++m_camera_epoch;
    RebuildStations(roster);
    if (bus != nullptr) {
        bus->Trigger<CampEntered>(CampEntered{source_area});
    }
}

bool CampScene::HasEmiGeometry() const noexcept {
    return m_camp_map != nullptr && (!m_camp_map->geometry.empty() || !m_camp_map->models.empty());
}

void CampScene::SetLeaderPosition(Vec3 pos) noexcept {
    m_leader_pos.x = std::clamp(pos.x, -kDefaultHalfWidth + kWallMarginX, kDefaultHalfWidth - kWallMarginX);
    m_leader_pos.y = 0.0f;
    m_leader_pos.z = std::clamp(pos.z, -kDefaultHalfDepth + kWallMarginBackZ, kDefaultHalfDepth - kWallMarginFrontZ);
    if (m_diary_open && DistanceXZ(m_leader_pos, kDiaryPedestalPos) > kUtilityRadius) {
        m_diary_open = false;
    }
}

void CampScene::RebuildStations(const party::PartyRoster& roster) {
    m_stations.clear();
    m_stations.push_back({CampStationKind::Bed, kBedPos, kUtilityRadius, sim::kNullEntity, 0u, 0u});
    m_stations.push_back({CampStationKind::SkillDesk, kSkillDeskPos, kUtilityRadius, sim::kNullEntity, 1u, 0u});
    m_stations.push_back({CampStationKind::DiaryPedestal, kDiaryPedestalPos, kUtilityRadius, sim::kNullEntity, 2u, 0u});
    m_stations.push_back(
        {CampStationKind::ExitDoor, kExitDoorPos, kUtilityRadius, sim::kNullEntity, kExitDoorSlotIndex, 0u});

    std::vector<sim::Entity> companions{};
    for (const sim::Entity e : roster.active_members) {
        if (e != roster.leader) companions.push_back(e);
    }
    for (const sim::Entity e : roster.reserve_members) {
        companions.push_back(e);
    }
    const usize count = companions.size();
    for (usize i = 0u; i < count; ++i) {
        const f32 angle = -kPi * 0.85f + (static_cast<f32>(i) + 0.5f) * (kPi * 1.7f / static_cast<f32>(count));
        const Vec3 pos{std::sin(angle) * kCampfireRadius, 0.0f, std::cos(angle) * kCampfireRadius * 0.7f - 0.3f};
        m_stations.push_back(
            {CampStationKind::Companion, pos, kCompanionRadius, companions[i], static_cast<u32>(i), 0u});
    }

    for (usize i = 0u; i < m_master_dolls.size(); ++i) {
        const Vec3 doll_pos{kMasterShelfStartX + static_cast<f32>(i) * kMasterShelfStepX, kMasterShelfY, kMasterShelfZ};
        m_stations.push_back({CampStationKind::MasterDoll, doll_pos, kDollRadius, sim::kNullEntity, static_cast<u32>(i),
                              m_master_dolls[i].master_id});
    }
}

const CampStation* CampScene::NearestStation() const noexcept {
    const CampStation* best = nullptr;
    f32 best_dist = kNoNearest;
    for (const auto& s : m_stations) {
        const f32 d = DistanceXZ(m_leader_pos, s.position);
        if (d <= s.radius && d < best_dist) {
            best = &s;
            best_dist = d;
        }
    }
    return best;
}

CampOutcome CampScene::Tick(f64 dt, f32 move_x, f32 move_z, u32 pressed, sim::EntityStore& reg,
                            const party::PartyRoster& roster) {
    if (!m_active) return {};
    m_fire_phase += static_cast<f32>(dt) * kFirePhaseSpeed;

    if (m_diary_open) {
        if ((pressed & openbof::kInputUp) != 0u) {
            m_diary_slot = (m_diary_slot == 1u) ? kDiarySlotCount : (m_diary_slot - 1u);
            m_dialogue =
                std::format("Diary: Slot {} (Port {}) - Confirm to save.", m_diary_slot, m_diary_port_index + 1u);
        } else if ((pressed & openbof::kInputDown) != 0u) {
            m_diary_slot = (m_diary_slot >= kDiarySlotCount) ? 1u : (m_diary_slot + 1u);
            m_dialogue =
                std::format("Diary: Slot {} (Port {}) - Confirm to save.", m_diary_slot, m_diary_port_index + 1u);
        } else if ((pressed & (openbof::kInputLeft | openbof::kInputRight)) != 0u) {
            m_diary_port_index = m_diary_port_index == 0u ? 1u : 0u;
            m_dialogue =
                std::format("Diary: Slot {} (Port {}) - Confirm to save.", m_diary_slot, m_diary_port_index + 1u);
        } else if ((pressed & openbof::kInputCancel) != 0u) {
            m_diary_open = false;
            m_dialogue.clear();
        } else if ((pressed & openbof::kInputConfirm) != 0u) {
            m_diary_open = false;
            return {CampAction::SaveDiarySlot, m_dialogue, sim::kNullEntity, 0u, m_diary_slot, m_diary_port_index};
        }
        return {};
    }

    const f32 len_sq = move_x * move_x + move_z * move_z;
    if (len_sq > kMoveEpsilonSq) {
        const f32 inv = 1.0f / std::sqrt(len_sq);
        const f32 step = kWalkSpeed * static_cast<f32>(dt);
        SetLeaderPosition({m_leader_pos.x + move_x * inv * step, 0.0f, m_leader_pos.z + move_z * inv * step});
    }

    if ((pressed & openbof::kInputCancel) != 0u) {
        m_active = false;
        return {CampAction::ExitCamp, {}, sim::kNullEntity, 0u};
    }
    if ((pressed & openbof::kInputConfirm) == 0u) return {};

    const CampStation* station = NearestStation();
    if (station == nullptr) return {};

    switch (station->kind) {
    case CampStationKind::Bed:
        InnController::RestoreAllMembers(reg, roster);
        m_dialogue = "The party rested soundly and recovered.";
        return {CampAction::Rested, m_dialogue, sim::kNullEntity, 0u};
    case CampStationKind::Companion:
        m_dialogue =
            std::format("{}: Warm by the fire. Let's keep going tomorrow.", CompanionName(reg, station->companion));
        return {CampAction::Talked, m_dialogue, station->companion, 0u};
    case CampStationKind::MasterDoll: {
        StrView mname = "Master";
        for (const auto& d : m_master_dolls) {
            if (d.master_id == station->master_id) {
                mname = d.name;
                break;
            }
        }
        m_dialogue = std::format("Master {} doll: Ready to review apprenticeship lessons.", mname);
        return {CampAction::InspectedMasterDoll, m_dialogue, sim::kNullEntity, station->master_id};
    }
    case CampStationKind::SkillDesk:
        m_dialogue = "Transfer learned enemy skills with Skill Ink.";
        return {CampAction::OpenSkillNotes, m_dialogue, sim::kNullEntity, 0u};
    case CampStationKind::DiaryPedestal:
        m_diary_open = true;
        m_dialogue = std::format("Diary: Slot {} (Port {}) - Confirm to save.", m_diary_slot, m_diary_port_index + 1u);
        return {CampAction::OpenDiary, m_dialogue, sim::kNullEntity, 0u, m_diary_slot, m_diary_port_index};
    case CampStationKind::ExitDoor:
        m_active = false;
        return {CampAction::ExitCamp, {}, sim::kNullEntity, 0u};
    }
    return {};
}

void CampScene::BuildEmiCampGeometry(CampRenderBatch& batch) const {
    batch.vertices.clear();
    batch.indices.clear();
    batch.used_emi_geometry = false;
    if (m_camp_map == nullptr) return;

    // Emit decoded retail EMI MapQuad terrain/tent geometry (TL, TR, BL, BR).
    constexpr openbof::ColorRGBA kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    constexpr std::array<openbof::Float2, kQuadCornerCount> kDefaultUvs{
        {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}}};
    for (const MapQuad& q : m_camp_map->geometry) {
        const u32 base = static_cast<u32>(batch.vertices.size());
        for (usize c = 0u; c < kQuadCornerCount; ++c) {
            batch.vertices.push_back(openbof::MeshVertex{
                .position = {q.vertices[c].x, q.vertices[c].y, q.vertices[c].z},
                .uv = kDefaultUvs[c],
                .color = kWhite,
                .normal = {0.0f, 1.0f, 0.0f},
            });
        }
        batch.indices.push_back(base + 0u);
        batch.indices.push_back(base + 1u);
        batch.indices.push_back(base + kQuadBottomRightIdx);
        batch.indices.push_back(base + 0u);
        batch.indices.push_back(base + kQuadBottomRightIdx);
        batch.indices.push_back(base + 2u);
    }

    // Emit decoded retail EMI 3D AreaModel quads (camp tent, props, fire pit, shelf).
    for (const AreaModel& model : m_camp_map->models) {
        for (const AreaModelQuad& mq : model.quads) {
            const u32 base = static_cast<u32>(batch.vertices.size());
            for (usize c = 0u; c < kQuadCornerCount; ++c) {
                batch.vertices.push_back(openbof::MeshVertex{
                    .position = {mq.vertices[c].x, mq.vertices[c].y, mq.vertices[c].z},
                    .uv = {mq.uv[c].x, mq.uv[c].y},
                    .color = kWhite,
                    .normal = {mq.normal.x, mq.normal.y, mq.normal.z},
                });
            }
            batch.indices.push_back(base + 0u);
            batch.indices.push_back(base + 1u);
            batch.indices.push_back(base + kQuadBottomRightIdx);
            batch.indices.push_back(base + 0u);
            batch.indices.push_back(base + kQuadBottomRightIdx);
            batch.indices.push_back(base + 2u);
        }
    }

    batch.used_emi_geometry = !batch.vertices.empty();
}

void CampScene::BuildRenderBatch(CampRenderBatch& batch, u64 leader_tex) const {
    BuildEmiCampGeometry(batch);
    batch.sprites.clear();
    batch.master_doll_count = m_master_dolls.size();

    const f32 flicker = kFlickerBase + kFlickerAmp * std::sin(m_fire_phase * kFlickerFreq);
    batch.environment = {
        kCampAmbient,
        {kCampKeyR * flicker, kCampKeyG * flicker, kCampKeyB, 1.0f},
        kCampSunDir,
        {1.0f, kCampFillG * flicker, kCampFillB, 1.0f},
        0u,
        0.0f,
        kCampExposure,
        openbof::kTonemapOriginal,
        true, // interior = true strictly gates outdoor weather
        0u,
        false,
    };

    batch.camera = {
        kCampCamTarget, kCampCamEuler, {0.0f, 0.0f, 0.0f, 1.0f}, kCampCamDist, kCampCamFov,
        kCampCamNear,   kCampCamFar,   m_camera_epoch,           true,
    };

    // Leader billboard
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

    // Companions and Master dolls
    for (const CampStation& st : m_stations) {
        if (st.kind == CampStationKind::Companion) {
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
        } else if (st.kind == CampStationKind::MasterDoll) {
            const u64 doll_tex = st.slot_index < m_master_dolls.size() ? m_master_dolls[st.slot_index].texture_id
                                                                       : kDefaultMasterDollTexBaseId + st.master_id;
            const bool apprenticed = st.slot_index < m_master_dolls.size() && m_master_dolls[st.slot_index].apprenticed;
            batch.sprites.push_back({{st.position.x, st.position.y, st.position.z},
                                     kMasterDollSpriteSize,
                                     {0.5f, 1.0f},
                                     {0.0f, 0.0f},
                                     {1.0f, 1.0f},
                                     apprenticed ? kDollActiveTint : kDollIdleTint,
                                     doll_tex,
                                     0u,
                                     kDollLayer,
                                     openbof::kBlendAlpha,
                                     true,
                                     false,
                                     true,
                                     false,
                                     false});
        }
    }
}

} // namespace bof3::menu
