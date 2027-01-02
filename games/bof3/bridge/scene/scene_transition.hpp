#pragma once

// Authentic BOF3 scene transition state machine: read-only Query() validation
// before Execute() mutation, clean area warps, World Map overlay teardown,
// SPU bank/effect/palette reset between battles, boss actor staging from
// authentic setup_stream records with non-zero CLUT assignment, and spell
// sandbox orchestration.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/scene/scene_classifier.hpp"

namespace bof3::bridge {

using ::core::i16;
using ::core::i32;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kMaxAreaCount = 200u;

struct BossCameraDefaults {
    i32 camera_x_fixed = 0;
    i32 camera_y_fixed = 0;
    i16 camera_offset_y = 0;
    bool preserve_camera = false;
};

[[nodiscard]] u32 BossEncounterForIndex(u32 boss_index) noexcept;
[[nodiscard]] u32 BossHomeAreaForEncounter(u32 encounter_id) noexcept;
[[nodiscard]] BossCameraDefaults BossCameraDefaultsForEncounter(u32 encounter_id) noexcept;
[[nodiscard]] i32 FindNearestAuthenticFieldBossActor(i32 origin_x, i32 origin_y, i32 dir_dx, i32 dir_dy,
                                                     u32 encounter_id = 0u) noexcept;

enum class TransitionKind : u8 {
    None = 0u,
    Warp,
    EnterBattle,
    EnterBoss,
    EnterBattleAfterWarp,
    SpellSandbox,
    SpellSandboxAfterWarp,
};

enum class TransitionRejectReason : u8 {
    None = 0u,
    InvalidKind,
    InvalidArea,
    InvalidEncounter,
    InvalidBossIndex,
    InvalidSpell,
    InvalidCaster,
    InvalidMode,
    PartyNotReady,
    NoActorSlot,
    InvalidEnemyPalette,
    BlockedByVanillaPolicy,
};

[[nodiscard]] StrView TransitionRejectReasonName(TransitionRejectReason reason) noexcept;

struct SceneTransitionRequest {
    TransitionKind kind = TransitionKind::None;
    u32 area_id = 0u;
    i32 pos_x = -1;
    i32 pos_z = -1;
    u32 encounter_id = 0u;
    u32 boss_index = 0u;
    u32 spell_id = 0u;
    i32 caster_id = -1;
    bool require_enhanced_policy = false;
    EnhancementPolicy policy = kEnhancedPolicy;
};

struct TransitionQueryResult {
    bool allowed = false;
    TransitionRejectReason reason = TransitionRejectReason::None;
    TransitionKind resolved_kind = TransitionKind::None;
    u32 target_area = 0u;
    i32 target_x = -1;
    i32 target_z = -1;
    u32 encounter_id = 0u;
    u32 spell_id = 0u;
    i32 caster_id = -1;
    bool requires_warp = false;
    bool can_dispatch_warp_now = false;
    u8 staged_clut_base = 0x08u;
};

struct PendingTransition {
    TransitionKind kind = TransitionKind::None;
    u32 area_id = 0u;
    i32 pos_x = -1;
    i32 pos_z = -1;
    u32 encounter_id = 0u;
    u32 spell_id = 0u;
    i32 caster_id = -1;
    i32 ticks_remaining = 0;
    u8 party_archive_stage = 0u;
    bool warp_dispatched = false;
    bool saw_area_load = false;
};

class SceneTransitionController {
public:
    void Tick();
    void Clear() noexcept { m_pending = {}; }
    void SetPreviewReframing(bool enabled) noexcept { m_preview_reframing = enabled; }
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_policy = policy; }
    [[nodiscard]] const EnhancementPolicy& Policy() const noexcept { return m_policy; }

    [[nodiscard]] static bool CanAcceptFieldWarp() noexcept;
    [[nodiscard]] static bool CanAcceptSandboxTransition() noexcept;

    // Read-only validation: inspects runtime preconditions without mutating any state.
    [[nodiscard]] static TransitionQueryResult Query(const SceneTransitionRequest& request) noexcept;

    // Executes a transition strictly after Query() succeeds; failed queries leave all state untouched.
    [[nodiscard]] TransitionQueryResult Execute(const SceneTransitionRequest& request);

    [[nodiscard]] bool RequestWarp(u32 area_id, i32 x, i32 z);
    [[nodiscard]] bool RequestEncounter(u32 encounter_id);
    [[nodiscard]] bool RequestBoss(u32 boss_index, u32& out_encounter, u32& out_area);
    [[nodiscard]] bool RequestSpellSandbox(i32 caster_id, u32 spell_id, u32 encounter_id, u32& out_area);

    [[nodiscard]] const PendingTransition& Pending() const noexcept { return m_pending; }

private:
    EnhancementPolicy m_policy = kEnhancedPolicy;
    PendingTransition m_pending{};
    bool m_preview_reframing = false;
};

} // namespace bof3::bridge
