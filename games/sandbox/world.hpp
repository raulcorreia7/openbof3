#pragma once

#include <engine/core/scalars.hpp>
#include <openbof/contract.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <string_view>

namespace sandbox {

inline constexpr core::u32 kStateSchemaVersion = 1u;
inline constexpr core::u32 kSnapshotMagic = 0x53425831u; // "SBX1"
inline constexpr core::f64 kFixedStepDt = 1.0 / 60.0;
inline constexpr core::usize kMaxDrones = 8u;
inline constexpr core::usize kMaxOrbs = 16u;
inline constexpr core::usize kMaxQuads = 64u;
inline constexpr core::usize kMaxLabels = 8u;
inline constexpr core::usize kMaxCounters = 4u;
inline constexpr core::usize kStatusBufBytes = 96u;
inline constexpr core::u32 kDefaultDroneCount = 3u;
inline constexpr core::u32 kDefaultOrbCount = 6u;
inline constexpr core::f32 kDefaultPlayerSpeed = 0.55f;
inline constexpr core::f32 kDefaultDroneSpeed = 0.24f;
inline constexpr core::u16 kOrbRespawnTicks = 90u;
inline constexpr core::u32 kOrbBasePoints = 10u;
inline constexpr core::u64 kDefaultRngSeed = 0x5A4D'B0F0'1234'5678ULL;

enum class EntityRole : core::u8 {
    Player = 1u,
    Drone = 2u,
    Orb = 3u,
};

struct Transform2D {
    core::f32 x{0.5f};
    core::f32 y{0.5f};
    core::f32 radius{0.025f};
};

struct Velocity2D {
    core::f32 vx{0.0f};
    core::f32 vy{0.0f};
};

struct EntityState {
    EntityRole role{EntityRole::Orb};
    core::u8 active{1u};
    core::u16 respawn_ticks{0u};
    core::u32 points{0u};
};

struct SnapshotEntity {
    Transform2D transform{};
    Velocity2D velocity{};
    EntityState state{};
};

struct SnapshotRecord {
    core::u32 magic{kSnapshotMagic};
    core::u32 schema_version{kStateSchemaVersion};
    core::u64 checksum{0u};
    core::u64 tick{0u};
    core::f64 accumulator{0.0};
    core::u32 score{0u};
    core::u32 orbs_collected{0u};
    core::u32 hits{0u};
    core::u32 mod_reloads{0u};
    core::u32 hot_reloads{0u};
    core::f32 player_speed{kDefaultPlayerSpeed};
    core::u64 rng_state{kDefaultRngSeed};
    core::u8 paused{0u};
    core::u8 drone_count{0u};
    core::u8 orb_count{0u};
    core::u8 reserved{0u};
    SnapshotEntity player{};
    std::array<SnapshotEntity, kMaxDrones> drones{};
    std::array<SnapshotEntity, kMaxOrbs> orbs{};
};

class SandboxWorld {
public:
    SandboxWorld() = default;

    bool Load(const openbof::HostServiceTable* services, bool is_reload);
    void Quiesce(const openbof::HostServiceTable* services, bool is_reload);
    void Unload(const openbof::HostServiceTable* services, bool is_reload);

    void Tick(const openbof::HostServiceTable* services, core::f64 dt);
    void RenderExtract(const openbof::HostServiceTable* services, core::f64 alpha);

    bool Serialize(const openbof::StateWriter* writer) const;
    bool Deserialize(const openbof::StateView* state);

    bool ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                    core::usize mod_count);
    bool QueryDomainJson(std::string_view domain_name, char* out_json, core::usize capacity,
                         core::usize* out_size) const;
    bool ExecDevCommand(std::string_view command_line, char* out_reply, core::usize capacity, core::usize* out_size);

    void Reset();
    core::u64 StateHash() const noexcept;

private:
    void StepFixed(const openbof::GameInput& input) noexcept;
    core::f32 NextUnitFloat() noexcept;
    entt::entity SpawnEntity(const SnapshotEntity& data);

    entt::registry m_registry{};
    entt::entity m_player{entt::null};
    std::array<entt::entity, kMaxDrones> m_drones{};
    std::array<entt::entity, kMaxOrbs> m_orbs{};
    core::u32 m_drone_count{0u};
    core::u32 m_orb_count{0u};

    core::u64 m_tick{0u};
    core::f64 m_accumulator{0.0};
    core::u32 m_score{0u};
    core::u32 m_orbs_collected{0u};
    core::u32 m_hits{0u};
    core::u32 m_mod_reloads{0u};
    core::u32 m_hot_reloads{0u};
    core::f32 m_player_speed{kDefaultPlayerSpeed};
    core::u64 m_rng_state{kDefaultRngSeed};
    bool m_paused{false};

    std::array<openbof::Quad2D, kMaxQuads> m_quads{};
    std::array<openbof::Label2D, kMaxLabels> m_labels{};
    std::array<openbof::HudCounter, kMaxCounters> m_counters{};
    std::array<char, kStatusBufBytes> m_status_buf{};
};

} // namespace sandbox
