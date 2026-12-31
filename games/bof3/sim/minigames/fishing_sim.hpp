#pragma once

// Pure headless C++23 deterministic Fishing simulation.
// Models casting gauge sweep, lure flight/sink/float physics, tech rhythm combos,
// fish AI/aggro/chase/bite windows, hooked fight tension/line-break/stamina/landing,
// catch scoring, angler rank thresholds, Manillo trades, and declarative audio cues.
// Zero GPU, audio device, filesystem, or decomp headers.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/rules/combat_rules.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/event_bus.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace bof3::sim_minigames {

using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Span;
using ::core::Str;
using ::core::StrID;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr u32 kFishingRodCount = 6u;
inline constexpr u32 kFishingLureCount = 18u;
inline constexpr u32 kFishingSpeciesCount = 23u; // 22 fish species + Manillo at index 22
inline constexpr u32 kFishingRecordSlots = 32u;
inline constexpr u32 kFishingRankCount = 13u;
inline constexpr u32 kFishingTechPatternCount = 4u;
inline constexpr u32 kManilloTradeCount = 55u;
inline constexpr u32 kManilloShopCount = 17u;
inline constexpr u32 kManilloShopSlots = 10u;

inline constexpr u8 kFirstLureAccessoryId = 28u;
inline constexpr u8 kFirstRodAccessoryId = 46u;
inline constexpr i32 kFishingCatchHeight = (62 << 16) + 0x8000;
inline constexpr i32 kFishingCameraYMin = 0x100000;
inline constexpr i32 kFishingCameraYMax = 0x3C0000;
inline constexpr i32 kFishingLineBreakY = 0x8000;
inline constexpr u8 kLureTypeMask = 0x07u;
inline constexpr u8 kLureAlwaysChaseFlag = 0x80u;

struct FishingRodSpec {
    u8 cast_power_speed = 8u;
    u8 cast_sweep_direction = 0u; // 0 = linear bidir, 1 = linear unidir, 2 = quadratic bidir
    u8 max_distance = 50u;
    u8 reel_cursor_size = 0u;
    i8 cursor_return_speed = -1;
    i8 cursor_left_speed = -2;
    i8 cursor_right_speed = 3;
    i8 cursor_fast_return_speed = -3;
    u8 snap_left_tension = 15u;
    u8 snap_right_tension = 15u;
};

struct FishingLureSpec {
    i32 idle_vz = 0;
    i32 reel_vz = 0;
    i32 sideways_vz = 0;
    u16 scene_id = 0u;
    u8 type_flags = 0u;
    u8 depth_level = 0u;
    u8 tech_decay_frames = 30u;
    u8 chance = 0u;
};

struct FishingSpeciesSpec {
    u16 scene_id = 0u;
    u16 hook_scene_id = 0u;
    std::array<u8, 6u> lure_prefs{};
    u8 min_row = 0u;
    u8 swim_range = 0u;
    u8 bite_chance = 0u;
    u8 size_grade = 0u;
    u8 stamina_scale = 0u;
    u8 catch_limit = 0u;
    u8 side_pull_flag = 0u;
    u8 unused_pad = 0u;
    u16 catch_score = 0u;
    std::array<u8, 16u> pull_odds{};
};

struct FishingTechPattern {
    std::array<u8, 6u> frames{};
    u8 length = 0u;
    i8 growth = 0;
};

struct ManilloTradeRow {
    u8 reward_item_index = 0u;
    u8 reward_category = 0u;
    std::array<u8, 3u> fish_species{};
    std::array<u8, 3u> fish_counts{};
};

enum class FishingPhase : u8 {
    Idle = 0u,
    CastSweep = 1u,
    LureFlight = 2u,
    Floating = 3u,
    Hooked = 4u,
    Landed = 5u,
    LineBroke = 6u,
    Escaped = 7u,
};

enum class FishingReelMode : u8 {
    Idle = 0u,
    Slow = 1u,
    Fast = 2u,
};

enum class FishingAudioCueKind : u8 {
    CastWhoosh = 0u,
    LureSplash = 1u,
    ReelIdle = 2u,
    ReelSlow = 3u,
    ReelFast = 4u,
    FishJumpSplash = 5u,
    TensionWarning = 6u,
    BiteHooked = 7u,
    CatchLanded = 8u,
    NewRecordFanfare = 9u,
    LineBroke = 10u,
    FishEscaped = 11u,
};

struct FishingAudioCue {
    FishingAudioCueKind kind = FishingAudioCueKind::CastWhoosh;
    u16 area_se_id = 0u;
    u16 bgm_id = 0u;
    i32 intensity = 0;
};

struct FishingCastGauge {
    i32 pos = 0;
    i32 step_delta = 8;
    i32 quad_velocity = 0;
};

struct FishingCastResult {
    i32 distance = 0;
    i32 cue_index = 0;
    i32 target_y = 0;
    i32 camera_target_y = 0;
};

struct FishingLureState {
    i32 pos_x = 0;
    i32 pos_y = 0;
    i32 bounce_fixed = 0;
    i32 bounce_speed = 0;
    i32 bounce_accel = 0;
    i32 target_y = 0;
    i32 cue_index = 0;
    i8 tech_level = 0;
    u8 tech_decay_timer = 0u;
    u8 bounce_flag = 0u;
    std::array<u8, kFishingTechPatternCount> tech_steps{};
    std::array<u8, kFishingTechPatternCount> tech_timers{};
};

struct FishingFishState {
    bool active = false;
    u8 species_index = 0u;
    u8 fish_row = 0u;
    u8 heading = 1u;
    i32 pos_x = 0;
    i32 pos_y = 0;
    i32 depth_z = 0;
    i32 vel_x = 0;
    i32 vel_y = 0;
    i32 pull_vel = 0;
    i8 fight_depth = 0; // clamped to [-48, +48]
    i8 reel_nudge = 0;
    u8 tension_frames = 0u;
    u8 ai_timer = 0u;
    u8 fight_mode = 0u; // 0 = pull, 1 = rest, 2 = drift, 3 = jump
    u8 jump_frames = 0u;
    i8 stamina_delta = 0;
    u16 stamina = 0u;
    u16 stamina_max = 0u;
    u16 length_cm = 0u;
};

struct FishingState {
    FishingPhase phase = FishingPhase::Idle;
    u8 rod_index = 0u;  // 0..5
    u8 lure_index = 0u; // 0..17
    u8 lure_stock = 1u;
    u32 frame_count = 0u;

    FishingCastGauge cast_gauge{};
    FishingLureState lure{};

    // Reel gauge & player control state
    i16 gauge_center = 0;
    i16 gauge_vel = 0;
    u8 gauge_auto_timer = 0u;
    i8 reel_selection = 0;
    u8 reel_burst_timer = 0u;
    FishingReelMode reel_mode = FishingReelMode::Idle;
    FishingReelMode prev_reel_mode = FishingReelMode::Idle;

    i32 hooked_fish_index = -1;
    std::vector<FishingFishState> pond_fish{};

    // Angler records & fish bag
    std::array<u32, kFishingRecordSlots> best_catches{};
    std::array<u32, kFishingSpeciesCount> caught_bag{};
    u8 last_caught_species = 0u;
    u32 last_caught_length = 0u;
    u64 last_catch_points = 0u;
    bool last_catch_new_record = false;
    u32 total_catches = 0u;
    u32 sessions_completed = 0u;

    // Optional Plane 1 metadata
    Str equipped_rod_name{};
    Str equipped_lure_name{};
};

struct FishingInput {
    bool hold_left_or_down = false;
    bool press_left_or_down = false;
    bool hold_up_or_right = false;
    bool hold_reel = false;
    bool press_reel = false;
    bool press_tech = false;
    bool lock_cast = false;
};

enum class FishingActionKind : u8 {
    EquipGear = 0u,
    StartCast = 1u,
    LockCastPower = 2u,
    TickFrame = 3u,
    TradeWithManillo = 4u,
    ResetSession = 5u,
};

struct FishingAction {
    FishingActionKind kind = FishingActionKind::TickFrame;
    u8 rod_index = 0u;
    u8 lure_index = 0u;
    u8 lure_stock = 1u;
    u8 trade_index = 0u;
    FishingInput input{};
};

struct FishingActionValidation {
    bool allowed = false;
    Str reason{};
};

struct FishingStepResult {
    bool executed = false;
    FishingPhase phase = FishingPhase::Idle;
    bool hooked_now = false;
    bool landed_now = false;
    bool line_broke = false;
    bool escaped = false;
    bool new_record = false;
    u8 traded_reward_category = 0u;
    u8 traded_reward_item = 0u;
    std::vector<FishingAudioCue> audio_cues{};
    Str rejection_reason{};
};

// Authentic retail tables matching area030/04.
extern const std::array<FishingRodSpec, kFishingRodCount> kFishingRods;
extern const std::array<FishingLureSpec, kFishingLureCount> kFishingLures;
extern const std::array<u8, 16u> kFishingPullPatterns;
extern const std::array<FishingSpeciesSpec, kFishingSpeciesCount> kFishingSpecies;
extern const std::array<u16, kFishingRankCount> kFishingRankThresholds;
extern const std::array<FishingTechPattern, kFishingTechPatternCount> kFishingTechPatterns;
extern const std::array<ManilloTradeRow, kManilloTradeCount> kManilloTrades;
extern const std::array<std::array<u8, kManilloShopSlots>, kManilloShopCount> kManilloShopStock;

// Pure deterministic helpers matching area030/04 1:1.
void InitCastGauge(FishingCastGauge& gauge, const FishingRodSpec& rod) noexcept;
void StepCastGauge(FishingCastGauge& gauge, const FishingRodSpec& rod) noexcept;
[[nodiscard]] FishingCastResult ComputeCastDistance(const FishingRodSpec& rod, i32 cast_power,
                                                    i32 player_y_fixed = (65 << 16)) noexcept;
void StepTechRhythm(FishingLureState& lure, const FishingLureSpec& spec, bool pressed) noexcept;
void StepLureFloat(FishingLureState& lure, const FishingLureSpec& spec, i32 vel_x, i32 vel_y,
                   std::vector<FishingAudioCue>* out_cues = nullptr);
[[nodiscard]] i8 ClampFishDepth(i32 depth) noexcept;
[[nodiscard]] u16 ApplyFishStaminaDelta(u16 stamina, u16 stamina_max, i8 delta) noexcept;
[[nodiscard]] bool RollCursorDistanceSnap(const FishingRodSpec& rod, i8 fish_depth, u8 bound, u8 multiplier,
                                          sim_rules::DeterministicRng& rng) noexcept;
[[nodiscard]] u64 ComputeCatchScore(u8 species_index, u32 length_cm, bool unlocked_modern = false) noexcept;
[[nodiscard]] u64 ComputeTotalFishingScore(Span<const u32> best_catches, bool unlocked_modern = false) noexcept;
[[nodiscard]] u8 ComputeFishingRank(u64 total_score) noexcept;

struct FishingEvent {
    StrID event_id{};
    u8 species_index = 0u;
    u32 value = 0u;
};

class FishingSim {
public:
    FishingSim(const data::PrototypeCatalog* catalog = nullptr,
               sim_rules::RuleLimits limits = sim_rules::RuleLimits::Classic1to1(), sim::EventBus* event_bus = nullptr);

    void SetLimits(sim_rules::RuleLimits limits) noexcept { m_limits = limits; }
    [[nodiscard]] const sim_rules::RuleLimits& Limits() const noexcept { return m_limits; }

    void ResetSession(u8 rod_index, u8 lure_index, u8 lure_stock = 1u);
    void SpawnPondFish(u8 species_index, u8 fish_row, i32 pos_x, i32 pos_y, i32 depth_z, u16 length_cm);
    void ForceHookFish(u32 fish_slot, i32 start_y = (40 << 16));
    void SyncCatalogMetadata();

    [[nodiscard]] FishingActionValidation Query(const FishingAction& action) const;
    [[nodiscard]] FishingStepResult Execute(const FishingAction& action, sim_rules::DeterministicRng& rng);

    [[nodiscard]] const FishingState& State() const noexcept { return m_state; }
    [[nodiscard]] FishingState& MutableState() noexcept { return m_state; }
    [[nodiscard]] u64 TotalScore() const noexcept;
    [[nodiscard]] u8 CurrentRank() const noexcept;

private:
    void StepReelControls(const FishingInput& input, std::vector<FishingAudioCue>& cues);
    void StepReelGauge(std::vector<FishingAudioCue>& cues);
    void StepFloatingFish(sim_rules::DeterministicRng& rng, FishingStepResult& result);
    void StepHookedFish(sim_rules::DeterministicRng& rng, FishingStepResult& result);
    void EmitReelAudioCue(std::vector<FishingAudioCue>& cues);
    void PublishFishingEvent(StrID event_id, u8 species_index, u32 value) const;

    const data::PrototypeCatalog* m_catalog = nullptr;
    sim_rules::RuleLimits m_limits{};
    sim::EventBus* m_event_bus = nullptr;
    FishingState m_state{};
};

} // namespace bof3::sim_minigames
