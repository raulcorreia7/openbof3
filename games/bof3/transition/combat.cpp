#include <bof3/combat_formulas.hpp>

#include "effect_clock.h"
#include "session_combat.h"
#include "vitals.h"

#include <algorithm>
#include <limits>

EntryView session_entry_view(int target, int height, unsigned direction, int stream) {
    using Sprites = bof3::BattleEntry::Sprites;
    static_assert(static_cast<unsigned>(Sprites::Skip) == ENTRY_SKIP &&
                  static_cast<unsigned>(Sprites::Down) == ENTRY_DOWN && static_cast<unsigned>(Sprites::Up) == ENTRY_UP);
    const auto view = session_combat().entry.prepare(std::int64_t{target} - height, direction, stream != 0);
    return {static_cast<short>(view.rise), view.speed, view.refresh, static_cast<unsigned>(view.sprites)};
}

int session_entry_ready(int actors, int archive, int moving) {
    return session_combat().entry.ready(actors != 0, archive != 0, moving != 0);
}

unsigned session_entry_archive(int scripted, int adult) {
    using Archive = bof3::BattleEntry::Archive;
    static_assert(static_cast<unsigned>(Archive::Child) == ENTRY_CHILD &&
                  static_cast<unsigned>(Archive::Adult) == ENTRY_ADULT &&
                  static_cast<unsigned>(Archive::Boss) == ENTRY_BOSS);
    return static_cast<unsigned>(session_combat().entry.archive(scripted != 0, adult != 0));
}

int session_extra_turn(int agility, int average, int maximum) {
    return session_combat().extra_turn(agility, average, maximum);
}

unsigned session_escape_base(int difference, const unsigned char* thresholds, unsigned count) {
    return session_combat().escape_base(difference, {thresholds, count});
}

unsigned session_escape_points(unsigned base, unsigned attempt, int low_hp) {
    const auto& rules = session_combat();
    if (const auto& bonuses = rules.escape_bonuses) return base + bonuses->bonus(attempt, low_hp != 0);
    return rules.escape_points(base, attempt, low_hp != 0);
}

unsigned session_party_defense(unsigned total, unsigned count, unsigned target) {
    return static_cast<unsigned>(session_combat().party_defense(total, count, target));
}

int session_poison_damage(unsigned hp) {
    return static_cast<int>(session_combat().poison_damage(hp));
}

VitalResult session_vital_update(VitalGauge gauge, VitalAction action, unsigned current, unsigned maximum, int amount) {
    using Gauge = bof3::Vitals::Gauge;
    using Action = bof3::Vitals::Action;
    static_assert(static_cast<int>(Gauge::Health) == VITAL_HP && static_cast<int>(Gauge::Ability) == VITAL_AP &&
                  static_cast<int>(Gauge::Willpower) == VITAL_WILL);
    static_assert(static_cast<int>(Action::Gain) == VITAL_GAIN && static_cast<int>(Action::Restore) == VITAL_RESTORE &&
                  static_cast<int>(Action::Spend) == VITAL_SPEND);
    const auto result = session_combat().vitals.update(
        {static_cast<Gauge>(gauge), static_cast<Action>(action), current, maximum, amount});
    return {static_cast<unsigned>(result.value), result.applied};
}

int session_vital_low_hp(VitalAction action, unsigned hp, unsigned maximum) {
    return session_combat().vitals.low_hp(static_cast<bof3::Vitals::Action>(action), hp, maximum);
}

unsigned session_hazard(int protected_floor, unsigned count, int (*touching)(unsigned)) {
    return session_combat().vitals.hazard(protected_floor != 0, count, touching);
}

FloorEffect session_floor_damage(unsigned row, FloorEffect effect) {
    const auto damage = session_combat().vitals.floor_damage(row, {effect.hp, effect.ap, effect.status});
    constexpr auto project = [](std::uint64_t value) {
        return static_cast<unsigned>(std::min<std::uint64_t>(value, std::numeric_limits<std::uint16_t>::max()));
    };
    return {project(damage.hp), project(damage.ap), project(damage.status)};
}

FieldTick session_field_tick(int poison, unsigned remaining, int start) {
    using Ailment = bof3::Vitals::Ailment;
    const auto tick =
        session_combat().vitals.field_tick(poison ? Ailment::Poison : Ailment::Confusion, remaining, start != 0);
    return {static_cast<unsigned char>(tick.remaining), static_cast<unsigned short>(tick.damage), tick.expired};
}

int session_field_regeneration(int armor, unsigned item, unsigned copies) {
    using Group = bof3::Vitals::Equipment::Group;
    const auto amount = session_combat().vitals.regenerate({armor ? Group::Armor : Group::Accessory, item, copies});
    return static_cast<int>(
        std::clamp<std::int64_t>(amount, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

unsigned session_vital_clear(unsigned status, unsigned mask) {
    return static_cast<unsigned>(session_combat().vitals.clear(status, mask));
}

int session_effect_ready(EffectCue cue, int clock_ticks) {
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
