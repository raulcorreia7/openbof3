#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/inventory_rules.hpp>

#include <array>
#include <bit>
#include <concepts>
#include <span>

namespace bof3 {

// Round each discount up. Subtracting the savings also handles wide AP costs.
[[nodiscard]] constexpr u32 AbilityApCost(u32 base, bool spirit, bool shaman) noexcept {
    constexpr u32 kShamanDiscountDivisor = 4u;
    if (spirit) return base - base / 2;
    return shaman ? base - base / kShamanDiscountDivisor : base;
}

struct AbilityRules {
    enum class Panel : u8 { Healing, Assist, Attack, Skill, Stock };

    [[nodiscard]] static constexpr Panel Select(u32 type, Panel fallback) noexcept {
        return type <= static_cast<u32>(Panel::Skill) ? static_cast<Panel>(type) : fallback;
    }

    [[nodiscard]] static constexpr u32 FirstElement(u64 mask) noexcept {
        return mask ? static_cast<u32>(std::countr_zero(mask)) + 1 : 0;
    }

    decltype(&Select) panel{Select};
    decltype(&FirstElement) element{FirstElement};
    decltype(&AbilityApCost) cost{AbilityApCost};
    bool (*accept)(u64, Panel) noexcept = [](u64 id, Panel) noexcept { return id != 0; };

    [[nodiscard]] bool Valid() const noexcept { return panel && element && cost && accept; }

    // Duplicates consume another slot. A stock entry and a personal ability
    // use the same insertion rule with independent storage supplied by the world.
    template <std::unsigned_integral T>
    [[nodiscard]] constexpr bool Learn(std::span<T> slots, T id, Panel group) const noexcept {
        return accept(id, group) && InventoryRules::ReplaceFirst(slots, T{}, id);
    }
};
namespace battle {

enum class AbilityEffectKind : u8 {
    None,
    Stomp,
    Risky,
    Combo,
    Strike,
    MindSword,
    Half,
    Multistrike,
    Blitz,
    Blind,
    Poison,
    Snap,
    Kick,
    Charge,
    AirRaid,
    Shadowwalk,
    Aura,
    Disembowel,
    Bonebreak,
    Quarter,
    Observe,
    Counter,
    Confuse,
    Drain,
    Slow,
    Heal,
    Power,
    Recall,
    Shuffle,
    Focus,
    Intelligence,
    Berserk,
    Accuracy,
    Ward,
    Paralysis,
    Dart,
    Third,
    Sleep,
    Blindness,
    PoisonMist,
    Egg,
    Magic,
    Howling,
    Sacrifice,
    Sanctuary,
    Tornado,
    Examine,
    Target,
    Celerity,
    Death,
    Weretiger,
    Pilfer,
    Tsunami,
    Chill,
    Foretell,
    Influence,
    Purify,
    Raise,
    Resurrect,
    Leech,
    Defense,
    Agility,
    Barrier,
    Silence,
    Blunt,
    Weaken,
    Kyrie,
    Depress,
    MagicBall,
    Remedy,
    Rest,
    Double,
    Whelp,
    Dragon,
    HeadCracker,
    Venom,
    Full,
    HalfBreath,
    Paralyzer,
    Triple,
    Douse,
    Accession,
    Snooze,
    Resist,
    Demonbane,
    Charm,
    Gloom,
    Jump,
    Timed,
    Transfer,
    Meditation,
    Backhand,
    Monopolize,
    LastResort,
    Cure,
    Intimidate,
    Steal,
    Restore
};

inline constexpr usize kRetailAbilityCount = 228u;

struct AbilityAction {
    AbilityEffectKind effect;
    u32 bmagic_id;
};

// Each pair gives the effect and the MAGIC archive number after resolving the
// action selector through the disc directory. A zero archive uses a local effect.
[[nodiscard]] constexpr AbilityAction AbilityActionFor(u32 id) noexcept {
    using enum AbilityEffectKind;
    static constexpr auto actions = std::to_array<AbilityAction>({
        // 0
        {None, 0u},
        {Stomp, 1u},
        {Risky, 8u},
        {Combo, 3u},
        {Strike, 4u},
        {Strike, 5u},
        {MindSword, 6u},
        {Half, 8u},
        // 8
        {Blind, 8u},
        {Poison, 9u},
        {None, 10u},
        {Multistrike, 18u},
        {Blitz, 12u},
        {Snap, 13u},
        {Kick, 15u},
        {Charge, 15u},
        // 16
        {AirRaid, 16u},
        {Shadowwalk, 17u},
        {Half, 18u},
        {Aura, 19u},
        {Disembowel, 20u},
        {Bonebreak, 21u},
        {Quarter, 18u},
        {None, 10u},
        // 24
        {Observe, 10u},
        {None, 10u},
        {Counter, 42u},
        {Confuse, 108u},
        {Drain, 8u},
        {Strike, 29u},
        {Slow, 88u},
        {Slow, 88u},
        // 32
        {Heal, 70u},
        {Heal, 71u},
        {Power, 82u},
        {Power, 82u},
        {Recall, 80u},
        {Shuffle, 80u},
        {Power, 38u},
        {Focus, 39u},
        // 40
        {Intelligence, 40u},
        {Berserk, 41u},
        {Accuracy, 42u},
        {Ward, 43u},
        {Paralysis, 44u},
        {Dart, 45u},
        {Third, 46u},
        {Third, 47u},
        // 48
        {Sleep, 48u},
        {Strike, 49u},
        {Blindness, 50u},
        {PoisonMist, 50u},
        {Egg, 52u},
        {Magic, 53u},
        {Howling, 54u},
        {Magic, 55u},
        // 56
        {Sacrifice, 56u},
        {Dart, 57u},
        {Sanctuary, 58u},
        {Tornado, 59u},
        {Examine, 60u},
        {Target, 8u},
        {Celerity, 62u},
        {Death, 63u},
        // 64
        {Weretiger, 64u},
        {Pilfer, 65u},
        {Tsunami, 66u},
        {Chill, 67u},
        {Foretell, 68u},
        {Influence, 69u},
        {Heal, 70u},
        {Heal, 71u},
        // 72
        {Heal, 72u},
        {Heal, 73u},
        {Heal, 74u},
        {Purify, 75u},
        {Raise, 77u},
        {Resurrect, 77u},
        {Leech, 78u},
        {Drain, 79u},
        // 80
        {None, 80u},
        {PoisonMist, 81u},
        {Defense, 82u},
        {Defense, 83u},
        {Agility, 82u},
        {Power, 82u},
        {Barrier, 86u},
        {Silence, 87u},
        // 88
        {Slow, 88u},
        {Blunt, 88u},
        {Weaken, 88u},
        {Magic, 91u},
        {Magic, 92u},
        {Magic, 93u},
        {Magic, 94u},
        {Magic, 95u},
        // 96
        {Magic, 96u},
        {Magic, 97u},
        {Magic, 98u},
        {Magic, 99u},
        {Magic, 100u},
        {Magic, 101u},
        {Magic, 102u},
        {Magic, 103u},
        // 104
        {Magic, 104u},
        {Kyrie, 105u},
        {Death, 106u},
        {Sleep, 107u},
        {Confuse, 108u},
        {Depress, 109u},
        {MagicBall, 110u},
        {None, 80u},
        // 112
        {None, 80u},
        {Magic, 113u},
        {Magic, 114u},
        {Remedy, 115u},
        {Magic, 116u},
        {Rest, 117u},
        {Magic, 118u},
        {Double, 18u},
        // 120
        {Whelp, 120u},
        {Dragon, 121u},
        {Third, 122u},
        {Third, 123u},
        {Third, 124u},
        {Third, 125u},
        {Death, 126u},
        {Third, 0u},
        // 128
        {HeadCracker, 0u},
        {Magic, 129u},
        {Venom, 130u},
        {Full, 131u},
        {HalfBreath, 132u},
        {Strike, 133u},
        {Strike, 134u},
        {Strike, 135u},
        // 136
        {Strike, 136u},
        {Magic, 137u},
        {Magic, 138u},
        {Paralyzer, 0u},
        {Shuffle, 80u},
        {Triple, 18u},
        {Drain, 8u},
        {Magic, 143u},
        // 144
        {Magic, 144u},
        {None, 145u},
        {None, 146u},
        {None, 80u},
        {None, 80u},
        {Douse, 117u},
        {Magic, 150u},
        {Accession, 151u},
        // 152
        {Snooze, 117u},
        {Resist, 43u},
        {Quarter, 154u},
        {Strike, 5u},
        {Strike, 156u},
        {Demonbane, 157u},
        {Charm, 158u},
        {Gloom, 159u},
        // 160
        {Jump, 1u},
        {Timed, 161u},
        {Transfer, 162u},
        {Meditation, 39u},
        {None, 8u},
        {Backhand, 8u},
        {Monopolize, 166u},
        {LastResort, 167u},
        // 168
        {Cure, 168u},
        {Raise, 169u},
        {Risky, 8u},
        {Shadowwalk, 17u},
        {MagicBall, 172u},
        {Intimidate, 173u},
        {Heal, 70u},
        {Heal, 71u},
        // 176
        {Heal, 72u},
        {Heal, 73u},
        {Heal, 74u},
        {Purify, 75u},
        {Raise, 77u},
        {Resurrect, 77u},
        {Leech, 78u},
        {Drain, 79u},
        // 184
        {Defense, 82u},
        {Defense, 83u},
        {Agility, 82u},
        {Power, 82u},
        {Barrier, 86u},
        {Silence, 87u},
        {Slow, 88u},
        {Blunt, 88u},
        // 192
        {Weaken, 88u},
        {Magic, 91u},
        {Magic, 92u},
        {Magic, 93u},
        {Magic, 94u},
        {Magic, 95u},
        {Magic, 96u},
        {Magic, 97u},
        // 200
        {Magic, 98u},
        {Magic, 99u},
        {Magic, 100u},
        {Magic, 101u},
        {Magic, 102u},
        {Magic, 103u},
        {Magic, 104u},
        {Kyrie, 105u},
        // 208
        {Death, 106u},
        {Sleep, 107u},
        {Confuse, 108u},
        {Depress, 109u},
        {MagicBall, 110u},
        {None, 213u},
        {None, 80u},
        {Remedy, 115u},
        // 216
        {Steal, 216u},
        {Restore, 0u},
        {HalfBreath, 218u},
        {HalfBreath, 219u},
        {Third, 220u},
        {HalfBreath, 221u},
        {Magic, 222u},
        {Third, 223u},
        // 224
        {HalfBreath, 223u},
        {Confuse, 225u},
        {Dragon, 226u},
        {Dragon, 227u},
    });
    static_assert(actions.size() == kRetailAbilityCount);
    return id < actions.size() ? actions[id] : AbilityAction{Magic, id};
}

} // namespace battle
} // namespace bof3
