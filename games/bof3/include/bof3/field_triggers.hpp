#pragma once

#include <bof3/field_story.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/world.hpp>

#include <cmath>
#include <limits>
#include <span>

namespace bof3 {

using namespace engine::types;
using engine::core::StrView;

inline constexpr f64 kSubTileQuantum = 1.0 / 65536.0;
inline constexpr u32 kNoMessage = 0xffffu;
inline constexpr u32 kNoSetupParty = 0xffu;

enum class TriggerPhase : u8 {
    Step = 0,
    Arrive,
    CellInteract,
};

enum class AxisTest : u8 {
    Any = 0,
    Exact,
    Closed,
    HalfOpen,
    AtLeast,
    GreaterThan,
    AtMost,
    LessThan,
    CellRange,
};

struct AxisRange {
    AxisTest kind = AxisTest::Any;
    f32 lo = 0.0f;
    f32 hi = 0.0f;
    bool has_alt = false;
    f32 alt = 0.0f;

    [[nodiscard]] static constexpr AxisRange any() noexcept { return {}; }
    [[nodiscard]] static constexpr AxisRange exact(f32 v) noexcept { return {AxisTest::Exact, v, v, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange exact_or(f32 a, f32 b) noexcept {
        return {AxisTest::Exact, a, a, true, b};
    }
    [[nodiscard]] static constexpr AxisRange closed(f32 a, f32 b) noexcept {
        return {AxisTest::Closed, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange half_open(f32 a, f32 b) noexcept {
        return {AxisTest::HalfOpen, a, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_least(f32 a) noexcept { return {AxisTest::AtLeast, a, a, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange greater_than(f32 a) noexcept {
        return {AxisTest::GreaterThan, a, a, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange at_most(f32 b) noexcept { return {AxisTest::AtMost, b, b, false, 0.0f}; }
    [[nodiscard]] static constexpr AxisRange less_than(f32 b) noexcept {
        return {AxisTest::LessThan, b, b, false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell(u32 c) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(c), static_cast<f32>(c), false, 0.0f};
    }
    [[nodiscard]] static constexpr AxisRange cell_range(u32 a, u32 b) noexcept {
        return {AxisTest::CellRange, static_cast<f32>(a), static_cast<f32>(b), false, 0.0f};
    }

    [[nodiscard]] bool matches(f32 value) const noexcept {
        if (!std::isfinite(value) || value < 0.0f || value >= 32768.0f) return false;
        const f64 v = static_cast<f64>(value);
        switch (kind) {
        case AxisTest::Any:
            return true;
        case AxisTest::Exact: {
            const auto eq = [v](f32 target) noexcept {
                const f64 t = static_cast<f64>(target);
                return v >= t && v < t + kSubTileQuantum;
            };
            return eq(lo) || (has_alt && eq(alt));
        }
        case AxisTest::Closed:
            return v >= static_cast<f64>(lo) && v < static_cast<f64>(hi) + kSubTileQuantum;
        case AxisTest::HalfOpen:
            return v >= static_cast<f64>(lo) && v < static_cast<f64>(hi);
        case AxisTest::AtLeast:
            return v >= static_cast<f64>(lo);
        case AxisTest::GreaterThan:
            return v >= static_cast<f64>(lo) + kSubTileQuantum;
        case AxisTest::AtMost:
            return v < static_cast<f64>(hi) + kSubTileQuantum;
        case AxisTest::LessThan:
            return v < static_cast<f64>(hi);
        case AxisTest::CellRange: {
            const f64 c = std::floor(v);
            return c >= static_cast<f64>(lo) && c <= static_cast<f64>(hi);
        }
        }
        return false;
    }
};

struct TriggerEffect {
    u32 scene = 0;
    u32 sub_step = 0;
    u32 warp_area = 0;
    Vec2 warp_pos{0.0f, 0.0f};
    u32 warp_facing = 0;
    u32 set_flag = 0;
    u32 clear_flag = 0;
    u32 event_flag = 0;
    u32 message_id = kNoMessage;
    u32 setup_party = kNoSetupParty;
    u32 script_var0 = 0;
    bool blocks_step = false;
    bool script_active = false;

    [[nodiscard]] constexpr bool active() const noexcept {
        return blocks_step || script_active || scene != 0u || warp_area != 0u || set_flag != 0u || clear_flag != 0u ||
               event_flag != 0u || message_id != kNoMessage;
    }

    constexpr bool operator==(const TriggerEffect&) const noexcept = default;
};

struct TriggerContext {
    u32 room = 0;
    u32 facing = 0;
    u32 party_size = 3;
    u32 leader_id = 0;
    u32 script_var1 = 0;
    u32 current_step = 0;
    u64 flags = 0;
    u64 event_flags = 0;
    f32 z = 0.0f;
    bool has_garr = true;
    bool has_flame_chrysm = false;
    bool colony_event_45 = true;
    bool on_oasis_sand = false;
    bool dream_event_7a = true;
    bool station_event_81 = false;
};

enum class TriggerExtraRule : u8 {
    None = 0,
    RequireGarr,
    RequireNoGarr,
    RequireFlameChrysm,
    RequireNoFlameChrysm,
    RequireColonyEvent45,
    RequireOasisSand,
    RequireDreamEvent7a,
    RequireNoStationEvent81,
    RequireCurrentStepNot8,
    RequireEventFlags5And6,
    RequireNotEventFlags5And6,
};

// Native EnTT component representing a chapter-scoped spatial or cell-interact trigger.
struct FieldTrigger {
    u32 chapter = 0;
    u32 area = 0;
    TriggerPhase phase = TriggerPhase::Step;
    u32 priority = 0;
    AxisRange x{};
    AxisRange y{};
    f32 max_z = std::numeric_limits<f32>::infinity();
    u64 required_flags = 0;
    u64 forbidden_flags = 0;
    i32 required_room = -1;
    i32 required_party_size = -1;
    i32 required_script_var1 = -1;
    i32 required_leader = -1;
    i32 forbidden_leader = -1;
    u8 facing_mask = 0xffu; // Bitmask of accepted 8-way facings (0..7); 0xff matches any.
    TriggerExtraRule extra = TriggerExtraRule::None;
    TriggerEffect effect{};

    [[nodiscard]] bool matches(Vec2 pos, const TriggerContext& ctx) const noexcept;
};

struct TriggerHit {
    TriggerEffect effect{};
    Vec2 position{0.0f, 0.0f};
};

[[nodiscard]] Opt<u32> parse_area_index(StrView area_id) noexcept;
[[nodiscard]] u64 chapter_flag_mask(const FieldStory& story, u32 chapter) noexcept;

// Returns the immutable native trigger table covering all chapters SCENA00..SCENA19.
[[nodiscard]] std::span<const FieldTrigger> all_chapter_triggers() noexcept;

// Populates EnTT FieldTrigger entities in world.registry() for (chapter, area_id).
void spawn_area_triggers(engine::sim::SimWorld& world, u32 chapter, u32 area_id);

// Evaluates triggers for (chapter, area_id, phase) directly at a single tile coordinate.
[[nodiscard]] TriggerEffect evaluate_trigger_point(u32 chapter, u32 area_id, TriggerPhase phase, Vec2 pos,
                                                   const TriggerContext& ctx) noexcept;

// Evaluates a continuous movement segment [from, to] against spawned EnTT FieldTrigger entities,
// sampling exact half-cell lattice crossings (zero heap allocations).
[[nodiscard]] Opt<TriggerHit> probe_field_triggers(const engine::sim::SimWorld& world, Vec2 from, Vec2 to,
                                                   const TriggerContext& ctx) noexcept;

// Evaluates spawned CellInteract EnTT FieldTrigger entities at integer cell (cx, cy).
[[nodiscard]] Opt<TriggerEffect> probe_cell_triggers(const engine::sim::SimWorld& world, u32 cell_x, u32 cell_y,
                                                     const TriggerContext& ctx) noexcept;

} // namespace bof3
