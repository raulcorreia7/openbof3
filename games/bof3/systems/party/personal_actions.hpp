#pragma once

#include <bof3/assets/schema/types.hpp>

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
    static constexpr u8 kDefaultFacingBack = 3u;
    static constexpr u8 kDefaultFacingAway = 5u;

    FieldTurnKind kind{FieldTurnKind::Clear};
    u8 facing_back{kDefaultFacingBack};
    u8 facing_away{kDefaultFacingAway};
    u8 script40_facing{kDefaultFacingBack};
    u8 script41_facing{kDefaultFacingAway};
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
    static constexpr u8 kDefaultCueScale = 10u;

    PersonalActionKind kind{PersonalActionKind::Clear};
    u8 cue_scale{kDefaultCueScale};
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
        static constexpr i32 kDefaultZOffset = 0x100;
        i32 z_offset{kDefaultZOffset};
        u8 link{0};
    };

    [[nodiscard]] static FieldTurnProfile RouteProfile(CharacterForm form) noexcept;
    [[nodiscard]] static PersonalActionProfile ActionProfile(CharacterForm form) noexcept;

    [[nodiscard]] static u8 ChooseTurnTarget(u8 direction, u8 back, u8 away) noexcept;
    [[nodiscard]] static TurnStart StartRouteTurn(CharacterForm form, u8 direction, u8 scenario_id, bool cedar_flag_16,
                                                  u32 field_party_count, bool area_is_shop) noexcept;
    [[nodiscard]] static TurnStep AdvanceRouteTurn(CharacterForm form, u8 direction, u8 target, u8 timer, i8 turn_delta,
                                                   u8 ryu_script) noexcept;

    [[nodiscard]] static u8 SnapOddBack(u8 direction) noexcept;
    [[nodiscard]] static u8 FacingScriptId(u8 direction, u8 base) noexcept;
    [[nodiscard]] static bool StepIsTooHigh(bool has_cell, i32 dist) noexcept;
    [[nodiscard]] static bool ClearanceIsBlocked(bool has_cell, i32 dist, i32 actor_z, i32 cell_z) noexcept;

    [[nodiscard]] static bool CellBlocksKick(i32 cell) noexcept;
    [[nodiscard]] static KickCellKind ClassifyKickCell(i32 cell) noexcept;
    [[nodiscard]] static bool KickDebrisBonus(u32 roll) noexcept;
    [[nodiscard]] static BerryOutcome KickBerryOutcome(u32 roll) noexcept;

    [[nodiscard]] static PaletteStep EvaluatePaletteScript(u8 param_value) noexcept;
    [[nodiscard]] static LinkPollAction EvaluateLinkPoll(u8 option_flags, bool anim_done, bool slot_free) noexcept;
    [[nodiscard]] static GarrPauseAction EvaluateGarrPause(u8 timer) noexcept;
    [[nodiscard]] static ReleaseAction EvaluateReleaseSpawned(bool anim_done, u8 counter) noexcept;
    [[nodiscard]] static SpawnParams MakeSpawnParams(bool linked) noexcept;
};

} // namespace bof3
