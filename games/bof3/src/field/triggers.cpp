#include <bof3/field_triggers.hpp>

#include "trigger_rules.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr u32 kForbiddenScriptStep = 8u;
constexpr u32 kScriptVarByteMask = 0xffu;
constexpr usize kAreaIdLength = 7u;
constexpr usize kAreaDigitsOffset = 4u;
constexpr u32 kDecimalBase = 10u;
constexpr u32 kChapterFlagBitCount = 64u;
constexpr f32 kHalfCellCrossingEpsilon = 0.5e-6f;

constexpr bool ExtraMatches(TriggerExtraRule rule, const TriggerContext& ctx) noexcept {
    constexpr u64 kEvents = triggers::FlagBit(5) | triggers::FlagBit(6);
    switch (rule) {
    case TriggerExtraRule::None:
        return true;
    case TriggerExtraRule::RequireGarr:
        return ctx.has_garr;
    case TriggerExtraRule::RequireNoGarr:
        return !ctx.has_garr;
    case TriggerExtraRule::RequireFlameChrysm:
        return ctx.has_flame_chrysm;
    case TriggerExtraRule::RequireNoFlameChrysm:
        return !ctx.has_flame_chrysm;
    case TriggerExtraRule::RequireColonyEvent45:
        return ctx.colony_event_45;
    case TriggerExtraRule::RequireOasisSand:
        return ctx.on_oasis_sand;
    case TriggerExtraRule::RequireDreamEvent7a:
        return ctx.dream_event_7a;
    case TriggerExtraRule::RequireNoStationEvent81:
        return !ctx.station_event_81;
    case TriggerExtraRule::RequireCurrentStepNot8:
        return ctx.current_step != kForbiddenScriptStep;
    case TriggerExtraRule::RequireEventFlags5And6:
        return (ctx.event_flags & kEvents) == kEvents;
    case TriggerExtraRule::RequireNotEventFlags5And6:
        return (ctx.event_flags & kEvents) != kEvents;
    }
    return false;
}

bool MatchesActorFilters(const FieldTrigger& trigger, const TriggerContext& ctx) noexcept {
    if (trigger.required_room >= 0 && std::cmp_not_equal(ctx.room, trigger.required_room)) return false;
    if (trigger.required_party_size >= 0 && std::cmp_not_equal(ctx.party_size, trigger.required_party_size))
        return false;
    if (trigger.required_script_var1 >= 0 &&
        (ctx.script_var1 & kScriptVarByteMask) != static_cast<u32>(trigger.required_script_var1))
        return false;
    if (trigger.required_leader >= 0 && std::cmp_not_equal(ctx.leader_id, trigger.required_leader)) return false;
    if (trigger.forbidden_leader >= 0 && std::cmp_equal(ctx.leader_id, trigger.forbidden_leader)) return false;
    return true;
}

bool MatchesHeight(f32 max_z, f32 z) noexcept {
    if (!std::isfinite(max_z)) return true;
    if (!std::isfinite(z) || z < 0.0f || z >= kFieldCoordinateLimit) return false;
    return static_cast<f64>(z) < static_cast<f64>(max_z) + kSubTileQuantum;
}

} // namespace

bool FieldTrigger::Matches(Vec2 pos, const TriggerContext& ctx) const noexcept {
    if ((ctx.flags & required_flags) != required_flags) return false;
    if ((ctx.flags & forbidden_flags) != 0u) return false;
    if (!MatchesActorFilters(*this, ctx)) return false;
    if (facing_mask != triggers::kFacingAny && (facing_mask & triggers::FacingBit(ctx.facing)) == 0u) return false;
    if (!ExtraMatches(extra, ctx)) return false;
    if (!MatchesHeight(max_z, ctx.z)) return false;
    return x.Matches(pos.x) && y.Matches(pos.y);
}

Opt<u32> ParseAreaIndex(StrView area_id) noexcept {
    if (area_id.size() != kAreaIdLength || !area_id.starts_with("area")) return {};
    u32 value = 0;
    for (usize i = kAreaDigitsOffset; i < kAreaIdLength; ++i) {
        const char ch = area_id[i];
        if (ch < '0' || ch > '9') return {};
        value = value * kDecimalBase + static_cast<u32>(ch - '0');
    }
    return value;
}

u64 ChapterFlagMask(const FieldStory& story, u32 chapter) noexcept {
    u64 mask = 0;
    for (u32 bit = 0; bit < kChapterFlagBitCount; ++bit) {
        const u16 raw = static_cast<u16>(0x0200u | bit);
        const u16 local = FieldStory::LocalFlag(chapter, bit);
        if (std::ranges::contains(story.conditions, raw) || std::ranges::contains(story.conditions, local))
            mask |= triggers::FlagBit(bit);
    }
    return mask;
}

void SpawnAreaTriggers(sim::SimWorld& world, u32 chapter, u32 area_id) {
    auto& reg = world.Registry();
    auto existing = reg.view<FieldTrigger>();
    reg.destroy(existing.begin(), existing.end());
    for (const FieldTrigger& trigger : AllChapterTriggers()) {
        if (trigger.chapter == chapter && trigger.area == area_id) {
            const entt::entity e = reg.create();
            reg.emplace<FieldTrigger>(e, trigger);
        }
    }
}

TriggerEffect EvaluateTriggerPoint(u32 chapter, u32 area_id, TriggerPhase phase, Vec2 pos,
                                   const TriggerContext& ctx) noexcept {
    for (const FieldTrigger& trigger : AllChapterTriggers()) {
        if (trigger.chapter != chapter || trigger.area != area_id || trigger.phase != phase) continue;
        if (trigger.Matches(pos, ctx)) return trigger.effect;
    }
    return {};
}

namespace {

// Only crossings inside the matchable field can trigger an event. Half-cell
// coordinates remain exact in both directions throughout this range.
struct HalfCellCrossings {
    f32 coordinate{}, limit{}, stride{};
    f32 origin{}, delta{};

    HalfCellCrossings(f32 from, f32 to) noexcept {
        // Scale both ends before subtracting so even opposite finite extremes
        // have a representable direction and interpolation parameter.
        origin = from * 0.5f;
        delta = to * 0.5f - origin;
        if (std::abs(delta) < kHalfCellCrossingEpsilon) return;
        const f32 low = std::max(0.0f, std::min(from, to));
        const f32 high = std::min(kFieldCoordinateLimit - 0.5f, std::max(from, to));
        if (low > high) return;
        stride = delta > 0 ? 0.5f : -0.5f;
        coordinate = delta > 0 ? std::ceil(low * 2) * 0.5f : std::floor(high * 2) * 0.5f;
        limit = delta > 0 ? high : low;
        if (Time() <= 0.0f) coordinate += stride;
    }

    [[nodiscard]] bool Pending() const noexcept {
        return stride > 0 ? coordinate <= limit : stride < 0 && coordinate >= limit;
    }

    [[nodiscard]] f32 Time() const noexcept { return (coordinate * 0.5f - origin) / delta; }
};

Opt<TriggerEffect> EvaluateSpawnedPhase(const sim::SimWorld& world, TriggerPhase phase, Vec2 pos,
                                        const TriggerContext& ctx) noexcept {
    const FieldTrigger* best = nullptr;
    auto view = world.Registry().view<const FieldTrigger>();
    for (const entt::entity e : view) {
        const auto& trigger = view.get<const FieldTrigger>(e);
        if (trigger.phase != phase) continue;
        if (best && trigger.priority >= best->priority) continue;
        if (trigger.Matches(pos, ctx)) best = &trigger;
    }
    if (!best) return {};
    return best->effect;
}

Opt<TriggerHit> ProbeHitAt(const sim::SimWorld& world, Vec2 position, const TriggerContext& ctx) noexcept {
    for (const auto phase : {TriggerPhase::Step, TriggerPhase::Arrive}) {
        if (const auto effect = EvaluateSpawnedPhase(world, phase, position, ctx); effect && effect->Active())
            return TriggerHit{*effect, position};
    }
    return {};
}

Vec2 AdvanceCrossingPoint(HalfCellCrossings& x, HalfCellCrossings& y, Vec2 from, Vec2 to) noexcept {
    const bool horizontal = !y.Pending() || (x.Pending() && x.Time() <= y.Time());
    auto& axis = horizontal ? x : y;
    const f32 t = axis.Time();
    const Vec2 point =
        horizontal ? Vec2{x.coordinate, std::lerp(from.y, to.y, t)} : Vec2{std::lerp(from.x, to.x, t), y.coordinate};
    axis.coordinate += axis.stride;
    return point;
}

} // namespace

Opt<TriggerHit> ProbeFieldTriggers(const sim::SimWorld& world, Vec2 from, Vec2 to, const TriggerContext& ctx) noexcept {
    if (world.Registry().view<const FieldTrigger>().empty()) return {};

    if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(to.x) || !std::isfinite(to.y)) return {};

    // Preserve insertion order on ties. X precedes Y, then the destination,
    // which is also the only sample for a stationary party.
    HalfCellCrossings x(from.x, to.x);
    HalfCellCrossings y(from.y, to.y);
    while (x.Pending() || y.Pending()) {
        if (const auto hit = ProbeHitAt(world, AdvanceCrossingPoint(x, y, from, to), ctx)) return hit;
    }
    return ProbeHitAt(world, to, ctx);
}

Opt<TriggerEffect> ProbeCellTriggers(const sim::SimWorld& world, u32 cell_x, u32 cell_y,
                                     const TriggerContext& ctx) noexcept {
    const Vec2 pos{static_cast<f32>(cell_x), static_cast<f32>(cell_y)};
    return EvaluateSpawnedPhase(world, TriggerPhase::CellInteract, pos, ctx);
}

} // namespace bof3
