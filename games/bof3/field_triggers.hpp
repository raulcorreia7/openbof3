#pragma once

#include <bof3/schema/field_story.hpp>
#include <bof3/trigger_axis.hpp>
#include <bof3/types.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/world.hpp>

#include <cmath>
#include <limits>
#include <span>

namespace bof3 {

using namespace core;
using core::StrView;

inline constexpr u32 kNoMessage = 0xffffu;
inline constexpr u32 kNoSetupParty = 0xffu;

enum class TriggerPhase : u8 {
    Step = 0,
    Arrive,
    CellInteract,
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
    bool preserve_sub_step = false;
    bool write_script_var0 = false;
    i32 script_var2 = -1;
    bool door_sound = false;
    bool switch_entry = false;

    [[nodiscard]] constexpr bool Active() const noexcept {
        return blocks_step || script_active || scene != 0u || warp_area != 0u || set_flag != 0u || clear_flag != 0u ||
               event_flag != 0u || message_id != kNoMessage;
    }

    constexpr bool operator==(const TriggerEffect&) const noexcept = default;
};

struct TriggerContext {
    u32 room = 0;
    u32 facing = 0;
    static constexpr u32 kDefaultPartySize = 3u;
    u32 party_size = kDefaultPartySize;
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
    static constexpr u8 kFacingMaskAny = 0xffu;
    TriggerPhase phase = TriggerPhase::Step;
    u8 facing_mask = kFacingMaskAny; // Bitmask of accepted 8-way facings (0..7); kFacingMaskAny matches any.
    TriggerExtraRule extra = TriggerExtraRule::None;
    TriggerEffect effect{};

    [[nodiscard]] bool Matches(Vec2 pos, const TriggerContext& ctx) const noexcept;
};

struct TriggerHit {
    TriggerEffect effect{};
    Vec2 position{0.0f, 0.0f};
};

[[nodiscard]] Opt<u32> ParseAreaIndex(StrView area_id) noexcept;
[[nodiscard]] u64 ChapterFlagMask(const FieldStory& story, u32 chapter) noexcept;

// Returns the immutable native trigger table covering all chapters SCENA00..SCENA19.
[[nodiscard]] std::span<const FieldTrigger> AllChapterTriggers() noexcept;

// Populates EnTT FieldTrigger entities in world.registry() for (chapter, area_id).
void SpawnAreaTriggers(sim::SimWorld& world, u32 chapter, u32 area_id);

// Evaluates triggers for (chapter, area_id, phase) directly at a single tile coordinate.
[[nodiscard]] TriggerEffect EvaluateTriggerPoint(u32 chapter, u32 area_id, TriggerPhase phase, Vec2 pos,
                                                 const TriggerContext& ctx) noexcept;

// Evaluates a continuous movement segment [from, to] against spawned EnTT FieldTrigger entities,
// sampling exact half-cell lattice crossings (zero heap allocations).
[[nodiscard]] Opt<TriggerHit> ProbeFieldTriggers(const sim::SimWorld& world, Vec2 from, Vec2 to,
                                                 const TriggerContext& ctx) noexcept;

// Evaluates spawned CellInteract EnTT FieldTrigger entities at integer cell (cx, cy).
[[nodiscard]] Opt<TriggerEffect> ProbeCellTriggers(const sim::SimWorld& world, u32 cell_x, u32 cell_y,
                                                   const TriggerContext& ctx) noexcept;

} // namespace bof3
