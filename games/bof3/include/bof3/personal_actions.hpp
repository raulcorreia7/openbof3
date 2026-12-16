#pragma once

#include <cstdint>

namespace bof3 {

// Age and transformation can change an actor’s behavior without changing party position.
enum class CharacterForm : std::uint8_t {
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
enum class FieldTurnKind : std::uint8_t {
    Clear,
    Turn,
    RyuChild,
    RyuAdult,
};

enum class FieldTurnFinish : std::uint8_t {
    EndRoute,
    LoopAnimation,
};

struct FieldTurnProfile {
    FieldTurnKind kind{FieldTurnKind::Clear};
    std::uint8_t facing_back{3};
    std::uint8_t facing_away{5};
    std::uint8_t script40_facing{3};
    std::uint8_t script41_facing{5};
    FieldTurnFinish finish{FieldTurnFinish::EndRoute};
};

// Personal field action archetype triggered by the field action input.
enum class PersonalActionKind : std::uint8_t {
    Clear,
    WalkInteract,
    SpawnedActorTurn,
    GarrFieldTask,
    LinkSlot,
    PersonalKick,
};

struct PersonalActionProfile {
    PersonalActionKind kind{PersonalActionKind::Clear};
    std::uint8_t cue_scale{10};
    std::uint8_t windup_ticks{0};
    bool adult_height_check{false};
    bool has_cue{false};
    bool has_clearance_check{false};
    bool clear_rotation_on_unused{false};
};

struct PersonalActionRules {
    static constexpr std::uint8_t kFacingUp = 1;
    static constexpr std::uint8_t kFacingRight = 3;
    static constexpr std::uint8_t kFacingDown = 5;
    static constexpr std::uint8_t kFacingLeft = 7;
    static constexpr std::uint8_t kTurnTimerTicks = 2;
    static constexpr std::uint8_t kScenarioMyriaStation = 15;
    static constexpr std::uint8_t kLaunchScriptPc = 10;
    static constexpr int kBlockedStepHeight = 65;

    enum class TurnAction : std::uint8_t {
        Wait,
        Rotate,
        RequestScript,
        BeginScript,
        SelectScript,
        AdvanceOnly,
    };

    struct TurnStart {
        bool clear_mode{false};
        std::uint8_t target_facing{0};
        std::uint8_t arrival_script{0};
        std::uint8_t timer{kTurnTimerTicks};
    };

    struct TurnStep {
        TurnAction action{TurnAction::Wait};
        std::uint8_t direction{0};
        std::uint8_t timer{0};
        std::uint8_t script{0};
        std::uint8_t begin_code{0};
        bool advance_step{false};
    };

    enum class KickCellKind : std::uint8_t {
        None,
        Debris,
        BerryTree,
    };

    enum class BerryOutcome : std::uint8_t {
        Berries,
        Empty,
        Caterpillar,
    };

    enum class PaletteAction : std::uint8_t {
        StepOnceDoneCheck,
        StepOnceSelectNext,
        StepLoopWaitIdle,
    };

    struct PaletteStep {
        bool load_palette{false};
        std::uint8_t next_param{0};
        PaletteAction action{PaletteAction::StepOnceDoneCheck};
    };

    enum class LinkPollAction : std::uint8_t {
        Wait,
        RequestFacingAndClearOption,
        Finish,
    };

    enum class GarrPauseAction : std::uint8_t {
        Finish,
        StepMovement,
    };

    enum class ReleaseAction : std::uint8_t {
        FinishAnim,
        Wait,
        TriggerSpawned,
    };

    struct SpawnParams {
        int z_offset{0x100};
        std::uint8_t link{0};
    };

    [[nodiscard]] static FieldTurnProfile route_profile(CharacterForm form) noexcept;
    [[nodiscard]] static PersonalActionProfile action_profile(CharacterForm form) noexcept;

    [[nodiscard]] static std::uint8_t choose_turn_target(std::uint8_t direction, std::uint8_t back,
                                                         std::uint8_t away) noexcept;
    [[nodiscard]] static TurnStart start_route_turn(CharacterForm form, std::uint8_t direction,
                                                    std::uint8_t scenario_id, bool cedar_flag_16,
                                                    unsigned field_party_count, bool area_is_shop) noexcept;
    [[nodiscard]] static TurnStep advance_route_turn(CharacterForm form, std::uint8_t direction, std::uint8_t target,
                                                     std::uint8_t timer, std::int8_t turn_delta,
                                                     std::uint8_t ryu_script) noexcept;

    [[nodiscard]] static std::uint8_t snap_odd_back(std::uint8_t direction) noexcept;
    [[nodiscard]] static std::uint8_t facing_script_id(std::uint8_t direction, std::uint8_t base) noexcept;
    [[nodiscard]] static bool step_is_too_high(bool has_cell, int dist) noexcept;
    [[nodiscard]] static bool clearance_is_blocked(bool has_cell, int dist, int actor_z, int cell_z) noexcept;

    [[nodiscard]] static bool cell_blocks_kick(int cell) noexcept;
    [[nodiscard]] static KickCellKind classify_kick_cell(int cell) noexcept;
    [[nodiscard]] static bool kick_debris_bonus(unsigned roll) noexcept;
    [[nodiscard]] static BerryOutcome kick_berry_outcome(unsigned roll) noexcept;

    [[nodiscard]] static PaletteStep evaluate_palette_script(std::uint8_t param_value) noexcept;
    [[nodiscard]] static LinkPollAction evaluate_link_poll(std::uint8_t option_flags, bool anim_done,
                                                           bool slot_free) noexcept;
    [[nodiscard]] static GarrPauseAction evaluate_garr_pause(std::uint8_t timer) noexcept;
    [[nodiscard]] static ReleaseAction evaluate_release_spawned(bool anim_done, std::uint8_t counter) noexcept;
    [[nodiscard]] static SpawnParams spawn_params(bool linked) noexcept;
};

} // namespace bof3
