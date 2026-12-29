#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/field/forage.hpp>
#include <bof3/systems/field/rock_collision.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/sim/rng_modes.hpp>

#include <vector>

namespace bof3::field {

using ::core::f32;
using ::core::i32;
using ::core::Span;
using ::core::u32;
using ::core::u8;
using ::core::Vec2;
using ::core::Vec3;
enum class PersonalEntityKind : u8 {
    None = 0,
    RyuSlash,
    ReiLockpick,
    TeepoKick,
    NinaWing,
    MomoCannon,
    PecoHeadbutt,
    GarrPush,
};

struct PersonalActionEntity {
    FieldActorId id = kInvalidFieldActorId;
    PersonalEntityKind kind = PersonalEntityKind::None;
    CharacterForm form = CharacterForm::None;
    Vec3 position{0.0f};
    Vec3 velocity{0.0f};
    f32 radius = 0.5f;
    u8 facing = 5u;
    u32 remaining_ticks = 0u;
    FieldForage::State forage_state{};
    bool active = false;
    bool hit_triggered = false;
};

struct PersonalActionHitResult {
    PersonalEntityKind kind = PersonalEntityKind::None;
    bool hit_target = false;
    bool unlocked_chest = false;
    bool pushed_rock = false;
    bool forage_berries = false;
    bool forage_caterpillar = false;
    u32 bonus_coins = 0u;
    Vec2 hit_cell{0.0f};
    bool unlocked_door = false;
    bool slashed_target = false;
    bool kicked_target = false;
    bool called_birds = false;
    bool blasted_target = false;
    bool headbutted_target = false;
    bool triggered_switch = false;
    u32 hit_placement_id = 0u;
};

struct PersonalActionProbeContext {
    bool has_locked_chest = false;
    bool has_pushable_rock = false;
    bool has_destructible_target = false;
    i32 target_cell_code = 0;
    bool has_locked_door = false;
    bool has_switch_target = false;
    bool has_bird_spot = false;
    u32 target_placement_id = 0u;
};

// Manages physical personal-action actors (Ryu slash, Rei lockpick, Teepo kick, Nina/Momo/Peco/Garr actions)
// wired through FieldForage, RockCollision, and PersonalActionRules.
class PersonalActionManager {
public:
    PersonalActionEntity* Spawn(CharacterForm form, Vec3 leader_pos, u8 facing);

    std::vector<PersonalActionHitResult> Tick(sim::DeterministicRng& rng, const RockCollision& rock_rules,
                                              const FieldForage& forage_rules, const PersonalActionProbeContext& ctx);

    std::vector<PersonalActionHitResult> Tick(sim::DeterministicRng& rng, const RockCollision& rock_rules,
                                              const FieldForage& forage_rules, bool target_locked,
                                              i32 target_cell_code);

    void Clear() noexcept;

    [[nodiscard]] PersonalActionEntity* Find(FieldActorId id) noexcept { return m_entities.Find(id); }
    [[nodiscard]] const PersonalActionEntity* Find(FieldActorId id) const noexcept { return m_entities.Find(id); }
    [[nodiscard]] Span<const PersonalActionEntity> ActiveEntities() const noexcept { return m_entities.Values(); }
    [[nodiscard]] bool HasActive() const noexcept { return !m_entities.Empty(); }

    [[nodiscard]] static PersonalEntityKind KindForForm(CharacterForm form) noexcept;

private:
    ::core::memory::SlotMap<PersonalActionEntity, FieldActorTag> m_entities{};
};

} // namespace bof3::field
