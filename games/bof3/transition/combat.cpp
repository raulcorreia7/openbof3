#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "effect_clock.h"
#include "session_combat.h"
#include "vitals.h"

#include <algorithm>
#include <limits>

using bof3::i64;
using bof3::u16;
using bof3::u64;

EntryView session_entry_view(bof3::i32 target, bof3::i32 height, bof3::u32 direction, bof3::i32 stream) {
    using Sprites = bof3::BattleEntry::Sprites;
    static_assert(static_cast<bof3::u32>(Sprites::Skip) == ENTRY_SKIP &&
                  static_cast<bof3::u32>(Sprites::Down) == ENTRY_DOWN &&
                  static_cast<bof3::u32>(Sprites::Up) == ENTRY_UP);
    const auto view = session_combat().entry.prepare(i64{target} - height, direction, stream != 0);
    return {static_cast<bof3::i16>(view.rise), view.speed, view.refresh, static_cast<bof3::u32>(view.sprites)};
}

bof3::i32 session_entry_ready(bof3::i32 actors, bof3::i32 archive, bof3::i32 moving) {
    return session_combat().entry.ready(actors != 0, archive != 0, moving != 0);
}

bof3::u32 session_entry_archive(bof3::i32 scripted, bof3::i32 adult) {
    using Archive = bof3::BattleEntry::Archive;
    static_assert(static_cast<bof3::u32>(Archive::Child) == ENTRY_CHILD &&
                  static_cast<bof3::u32>(Archive::Adult) == ENTRY_ADULT &&
                  static_cast<bof3::u32>(Archive::Boss) == ENTRY_BOSS);
    return static_cast<bof3::u32>(session_combat().entry.archive(scripted != 0, adult != 0));
}

bof3::i32 session_extra_turn(bof3::i32 agility, bof3::i32 average, bof3::i32 maximum) {
    return session_combat().extra_turn(agility, average, maximum);
}

bof3::u32 session_escape_base(bof3::i32 difference, const bof3::u8* thresholds, bof3::u32 count) {
    return session_combat().escape_base(difference, {thresholds, count});
}

bof3::u32 session_escape_points(bof3::u32 base, bof3::u32 attempt, bof3::i32 low_hp) {
    const auto& rules = session_combat();
    if (const auto& bonuses = rules.escape_bonuses) return base + bonuses->bonus(attempt, low_hp != 0);
    return rules.escape_points(base, attempt, low_hp != 0);
}

bof3::u32 session_party_defense(bof3::u32 total, bof3::u32 count, bof3::u32 target) {
    return static_cast<bof3::u32>(session_combat().party_defense(total, count, target));
}

bof3::i32 session_poison_damage(bof3::u32 hp) {
    return static_cast<bof3::i32>(session_combat().poison_damage(hp));
}

VitalResult session_vital_update(VitalGauge gauge, VitalAction action, bof3::u32 current, bof3::u32 maximum,
                                 bof3::i32 amount) {
    using Gauge = bof3::Vitals::Gauge;
    using Action = bof3::Vitals::Action;
    static_assert(static_cast<bof3::i32>(Gauge::Health) == VITAL_HP &&
                  static_cast<bof3::i32>(Gauge::Ability) == VITAL_AP &&
                  static_cast<bof3::i32>(Gauge::Willpower) == VITAL_WILL);
    static_assert(static_cast<bof3::i32>(Action::Gain) == VITAL_GAIN &&
                  static_cast<bof3::i32>(Action::Restore) == VITAL_RESTORE &&
                  static_cast<bof3::i32>(Action::Spend) == VITAL_SPEND);
    const auto result = session_combat().vitals.update(
        {static_cast<Gauge>(gauge), static_cast<Action>(action), current, maximum, amount});
    return {static_cast<bof3::u32>(result.value), result.applied};
}

bof3::i32 session_vital_low_hp(VitalAction action, bof3::u32 hp, bof3::u32 maximum) {
    return session_combat().vitals.low_hp(static_cast<bof3::Vitals::Action>(action), hp, maximum);
}

bof3::u32 session_hazard(bof3::i32 protected_floor, bof3::u32 count, bof3::i32 (*touching)(bof3::u32)) {
    return session_combat().vitals.hazard(protected_floor != 0, count, touching);
}

FloorEffect session_floor_damage(bof3::u32 row, FloorEffect effect) {
    const auto damage = session_combat().vitals.floor_damage(row, {effect.hp, effect.ap, effect.status});
    constexpr auto project = [](u64 value) {
        return static_cast<bof3::u32>(std::min<u64>(value, std::numeric_limits<u16>::max()));
    };
    return {project(damage.hp), project(damage.ap), project(damage.status)};
}

FieldTick session_field_tick(bof3::i32 poison, bof3::u32 remaining, bof3::i32 start) {
    using Ailment = bof3::Vitals::Ailment;
    const auto tick =
        session_combat().vitals.field_tick(poison ? Ailment::Poison : Ailment::Confusion, remaining, start != 0);
    return {static_cast<bof3::u8>(tick.remaining), static_cast<bof3::u16>(tick.damage), tick.expired};
}

bof3::i32 session_field_regeneration(bof3::i32 armor, bof3::u32 item, bof3::u32 copies) {
    using Group = bof3::Vitals::Equipment::Group;
    const auto amount = session_combat().vitals.regenerate({armor ? Group::Armor : Group::Accessory, item, copies});
    return static_cast<bof3::i32>(
        std::clamp<i64>(amount, std::numeric_limits<bof3::i32>::min(), std::numeric_limits<bof3::i32>::max()));
}

bof3::u32 session_vital_clear(bof3::u32 status, bof3::u32 mask) {
    return static_cast<bof3::u32>(session_combat().vitals.clear(status, mask));
}

bof3::i32 session_effect_ready(EffectCue cue, bof3::i32 clock_ticks) {
    using Action = bof3::BattleEffects::Action;
    const auto& rules = session_combat().effects;
    switch (cue) {
    case CUE_START:
        return rules.start.sample(clock_ticks) != Action::Wait;
    case CUE_HIT:
        return rules.hit.sample(clock_ticks) != Action::Wait;
    case CUE_IDLE_HIT:
        return rules.idle_hit.sample(clock_ticks) != Action::Wait;
    case CUE_FINISH:
        return rules.finish.sample(clock_ticks) != Action::Wait;
    case CUE_RELEASE:
        return rules.release.sample(clock_ticks) != Action::Wait;
    case CUE_UNDERFLOW:
        return rules.underflow.sample(clock_ticks) != Action::Wait;
    case CUE_IMPACT:
        return rules.impact.sample(clock_ticks) != Action::Wait;
    case CUE_HOLD:
        return rules.hold.sample(clock_ticks) != Action::Wait;
    case CUE_FADE:
        return rules.fade.sample(clock_ticks) != Action::Wait;
    }
    return 0;
}
