#pragma once

#include <bof3/personal_actions.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>

#include <array>

namespace bof3 {

using namespace core;

inline constexpr usize kCanonicalPartyCount = 8u;
inline constexpr u32 kWhelpCharacterId = 10u;
inline constexpr u32 kDefaultFollowerTrailSteps = 4u;

struct PartyMemberSpec {
    u32 character_id = 0u;
    StrView slug{};
    StrView catalog_category{"character"};
    u8 age_stage = 0u;
    u32 sprite_index = 0u;
    bool default_active = false;
};

inline constexpr u32 kWhelpSpriteSlot = 43u;

inline constexpr std::array<PartyMemberSpec, kCanonicalPartyCount> kCanonicalPartySpecs{{
    {0u, "ryu", "character", 0u, 0u, true},
    {1u, "nina", "character", 0u, 1u, false},
    {2u, "garr", "character", 0u, 6u, false},
    {3u, "teepo", "character", 0u, 3u, true},
    {4u, "rei", "character", 0u, 2u, true},
    {5u, "momo", "character", 0u, 4u, false},
    {6u, "peco", "character", 0u, 5u, false},
    {kWhelpCharacterId, "whelp", "dragon_form", 0u, kWhelpSpriteSlot, false},
}};

struct PersonalActionOutcome {
    CharacterForm form = CharacterForm::None;
    PersonalActionKind action_kind = PersonalActionKind::Clear;
    core::StrID action_id{};
    entt::entity actor = entt::null;
    entt::entity target = entt::null;
    u32 placement_id = 0u;
    PersonalActionRules::KickCellKind kick_kind = PersonalActionRules::KickCellKind::None;
    PersonalActionRules::BerryOutcome berry_outcome = PersonalActionRules::BerryOutcome::Empty;
    bool debris_bonus = false;
    bool triggered = false;
    bool unlocked_lock = false;
    bool pushed_block = false;
    bool projectile_fired = false;
    bool airborne = false;
};

// Spawns canonical party members from GameContent::catalog into the SimWorld and PartyRoster.
usize SpawnPartyFromCatalog(sim::SimWorld& world, GameContext& ctx, Vec3 origin, Span<const StrView> active_slugs = {});

// Advances 3D PartyTrail followers behind the leader with terrain grounding, facing, and walk animation.
void UpdatePartyFollowers(sim::SimWorld& world, const GameContext& ctx, const FieldMap* area, f64 dt);

// Rotates the active leader on openbof::kInputLeader, swapping tags and preserving trail continuity.
entt::entity CyclePartyLeader(sim::SimWorld& world, GameContext& ctx, i32 step = 1);

// Maps a CharacterIdentity to its PersonalActionRules CharacterForm.
[[nodiscard]] CharacterForm ResolveCharacterForm(const CharacterIdentity& identity) noexcept;

// Executes the current leader's personal field action, wiring PersonalActionRules and InteractionTriggered.
PersonalActionOutcome PerformPersonalAction(sim::SimWorld& world, GameContext& ctx, const FieldMap* area,
                                            u32 front_cell_code = 0u);

// Returns the unit horizontal XZ vector for an 8-way facing octant (0 = NW, clockwise by 45 deg).
[[nodiscard]] Vec2 OctantUnitVector(u8 direction) noexcept;

// Computes 8-way facing octant (0..7) and left mirror flag from a horizontal XZ direction vector.
[[nodiscard]] Facing FacingFromDirection(Vec2 dir_xz, Facing fallback) noexcept;

} // namespace bof3
