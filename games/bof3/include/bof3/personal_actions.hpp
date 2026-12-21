#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Age and transformation can change an actor’s behavior without changing party position.
enum class CharacterForm : u8 {
    RyuChild = 0,
    NinaChild = 1,
    Garr = 2,
    Teepo = 3,
    Rei = 4,
    Momo = 5,
    Peco = 6,
    RyuAdult = 7,
    NinaAdult = 8,
    Whelp = 9,
    None = 10,
};

// Idle field-route turn behavior for a character form.
enum class FieldTurnKind : u8 {
    Clear,
    Turn,
    RyuChild,
    RyuAdult,
};

enum class FieldTurnFinish : u8 {
    EndRoute,
    LoopAnimation,
};

struct FieldTurnProfile {
    FieldTurnKind kind{FieldTurnKind::Clear};
    u8 facing_back{3};
    u8 facing_away{5};
    u8 script40_facing{3};
    u8 script41_facing{5};
    FieldTurnFinish finish{FieldTurnFinish::EndRoute};
};

// Personal field action archetype triggered by the field action input.
enum class PersonalActionKind : u8 {
    Clear,
    WalkInteract,
    SpawnedActorTurn,
    GarrFieldTask,
    LinkSlot,
    PersonalKick,
};

struct PersonalActionProfile {
    PersonalActionKind kind{PersonalActionKind::Clear};
    u8 cue_scale{10};
    u8 windup_ticks{0};
    bool adult_height_check{false};
    bool has_cue{false};
    bool has_clearance_check{false};
    bool clear_rotation_on_unused{false};
};

struct PersonalActionRules {
    static constexpr u8 kFacingUp = 1;
    static constexpr u8 kFacingRight = 3;
    static constexpr u8 kFacingDown = 5;
    static constexpr u8 kFacingLeft = 7;
    static constexpr u8 kTurnTimerTicks = 2;
    static constexpr u8 kScenarioMyriaStation = 15;
    static constexpr u8 kLaunchScriptPc = 10;
    static constexpr i32 kBlockedStepHeight = 65;

    enum class TurnAction : u8 {
        Wait,
        Rotate,
        RequestScript,
        BeginScript,
        SelectScript,
        AdvanceOnly,
    };

    struct TurnStart {
        bool clear_mode{false};
        u8 target_facing{0};
        u8 arrival_script{0};
        u8 timer{kTurnTimerTicks};
    };

    struct TurnStep {
        TurnAction action{TurnAction::Wait};
        u8 direction{0};
        u8 timer{0};
        u8 script{0};
        u8 begin_code{0};
        bool advance_step{false};
    };

    enum class KickCellKind : u8 {
        None,
        Debris,
        BerryTree,
    };

    enum class BerryOutcome : u8 {
        Berries,
        Empty,
        Caterpillar,
    };

    enum class PaletteAction : u8 {
        StepOnceDoneCheck,
        StepOnceSelectNext,
        StepLoopWaitIdle,
    };

    struct PaletteStep {
        bool load_palette{false};
        u8 next_param{0};
        PaletteAction action{PaletteAction::StepOnceDoneCheck};
    };

    enum class LinkPollAction : u8 {
        Wait,
        RequestFacingAndClearOption,
        Finish,
    };

    enum class GarrPauseAction : u8 {
        Finish,
        StepMovement,
    };

    enum class ReleaseAction : u8 {
        FinishAnim,
        Wait,
        TriggerSpawned,
    };

    struct SpawnParams {
        i32 z_offset{0x100};
        u8 link{0};
    };

    [[nodiscard]] static FieldTurnProfile route_profile(CharacterForm form) noexcept;
    [[nodiscard]] static PersonalActionProfile action_profile(CharacterForm form) noexcept;

    [[nodiscard]] static u8 choose_turn_target(u8 direction, u8 back, u8 away) noexcept;
    [[nodiscard]] static TurnStart start_route_turn(CharacterForm form, u8 direction, u8 scenario_id,
                                                    bool cedar_flag_16, u32 field_party_count,
                                                    bool area_is_shop) noexcept;
    [[nodiscard]] static TurnStep advance_route_turn(CharacterForm form, u8 direction, u8 target, u8 timer,
                                                     i8 turn_delta, u8 ryu_script) noexcept;

    [[nodiscard]] static u8 snap_odd_back(u8 direction) noexcept;
    [[nodiscard]] static u8 facing_script_id(u8 direction, u8 base) noexcept;
    [[nodiscard]] static bool step_is_too_high(bool has_cell, i32 dist) noexcept;
    [[nodiscard]] static bool clearance_is_blocked(bool has_cell, i32 dist, i32 actor_z, i32 cell_z) noexcept;

    [[nodiscard]] static bool cell_blocks_kick(i32 cell) noexcept;
    [[nodiscard]] static KickCellKind classify_kick_cell(i32 cell) noexcept;
    [[nodiscard]] static bool kick_debris_bonus(u32 roll) noexcept;
    [[nodiscard]] static BerryOutcome kick_berry_outcome(u32 roll) noexcept;

    [[nodiscard]] static PaletteStep evaluate_palette_script(u8 param_value) noexcept;
    [[nodiscard]] static LinkPollAction evaluate_link_poll(u8 option_flags, bool anim_done, bool slot_free) noexcept;
    [[nodiscard]] static GarrPauseAction evaluate_garr_pause(u8 timer) noexcept;
    [[nodiscard]] static ReleaseAction evaluate_release_spawned(bool anim_done, u8 counter) noexcept;
    [[nodiscard]] static SpawnParams spawn_params(bool linked) noexcept;
};

} // namespace bof3
