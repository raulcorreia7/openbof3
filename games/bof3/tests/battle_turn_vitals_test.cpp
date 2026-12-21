#include <bof3/battle_turn_vitals.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

constexpr u8 kNone = 0;
constexpr u8 kPartyDamage = 1;
constexpr u8 kPartyKo = 2;
constexpr u8 kPartyHeal = 3;
constexpr u8 kEnemyHeal = 4;

struct ReferenceHp {
    u16 hp{};
    u16 status{};
    u8 cue{};
    bool lethal{};
    bool queue_hp{};
    bool queue_ap{};

    friend constexpr bool operator==(const ReferenceHp&, const ReferenceHp&) noexcept = default;
};

struct ReferenceCommand {
    u16 ap{};
    u8 command_type{};
    bool paid{};
    bool deducted{};

    friend constexpr bool operator==(const ReferenceCommand&, const ReferenceCommand&) noexcept = default;
};

u8 cue_code(BattleTurnVitals::Cue cue) {
    switch (cue) {
    case BattleTurnVitals::Cue::PartyDamage:
        return kPartyDamage;
    case BattleTurnVitals::Cue::PartyKo:
        return kPartyKo;
    case BattleTurnVitals::Cue::PartyHeal:
        return kPartyHeal;
    case BattleTurnVitals::Cue::EnemyHeal:
        return kEnemyHeal;
    case BattleTurnVitals::Cue::None:
    default:
        return kNone;
    }
}

// The oracle keeps the retail u16/s16 stores, including the intermediate
// u16 amount before the max-HP clamp.
ReferenceHp reference_party_hp(u16 hp, u16 max_hp, i16 change, u16 status, u8 flags) {
    const bool queue_hp = (flags & 1u) != 0u;
    const bool queue_ap = (flags & 2u) != 0u;
    if (static_cast<i32>(hp) <= static_cast<i32>(change)) {
        return {0, static_cast<u16>(1u << 14u), kPartyKo, true, queue_hp, queue_ap};
    }
    const u16 amount = static_cast<u16>(static_cast<i32>(hp) - static_cast<i32>(change));
    const u16 cap = max_hp;
    const u16 next = cap < amount ? cap : amount;
    const u8 cue = change < 0 ? kPartyHeal : kPartyDamage;
    return {next, status, cue, false, queue_hp, queue_ap};
}

ReferenceHp reference_enemy_hp(u16 hp, u16 max_hp, i16 change, u16 status, u8 flags) {
    const bool queue_hp = (flags & 1u) != 0u;
    if (static_cast<i32>(hp) <= static_cast<i32>(change)) {
        return {0, static_cast<u16>(1u << 14u), kNone, true, queue_hp, false};
    }
    const u16 amount = static_cast<u16>(static_cast<i32>(hp) - static_cast<i32>(change));
    const u16 cap = max_hp;
    const u16 next = cap < amount ? cap : amount;
    const u8 cue = change < 0 ? kEnemyHeal : kNone;
    return {next, status, cue, false, queue_hp, false};
}

// Applies the projection's pinned boundary: narrow the wide survivor HP to the
// field width, then ask the policy whether max HP caps it.
ReferenceHp port_party_hp(const BattleTurnVitals& rules, u16 hp, u16 max_hp, i16 change, u16 status, u8 flags) {
    const auto result = rules.apply_party_hp({hp, max_hp, change, status, flags});
    ReferenceHp out{};
    out.status = result.status;
    out.cue = cue_code(result.cue);
    out.lethal = result.lethal;
    out.queue_hp = result.queue_hp;
    out.queue_ap = result.queue_ap;
    if (!result.lethal) {
        const u16 narrowed = static_cast<u16>(result.remaining);
        out.hp = static_cast<u16>(rules.cap_hp(narrowed, max_hp));
    }
    return out;
}

ReferenceHp port_enemy_hp(const BattleTurnVitals& rules, u16 hp, u16 max_hp, i16 change, u16 status, u8 flags) {
    const auto result = rules.apply_enemy_hp({hp, max_hp, change, status, flags});
    ReferenceHp out{};
    out.status = result.status;
    out.cue = cue_code(result.cue);
    out.lethal = result.lethal;
    out.queue_hp = result.queue_hp;
    out.queue_ap = result.queue_ap;
    if (!result.lethal) {
        const u16 narrowed = static_cast<u16>(result.remaining);
        out.hp = static_cast<u16>(rules.cap_hp(narrowed, max_hp));
    }
    return out;
}

ReferenceCommand reference_pay_command(u16 ap, u8 cost, u8 command_type) {
    const bool deducted = command_type == 4u;
    if (deducted) ap = static_cast<u16>(static_cast<i32>(ap) - static_cast<i32>(cost));
    return {ap, 0u, true, deducted};
}

ReferenceCommand port_pay_command(const BattleTurnVitals& rules, u16 ap, u8 cost, u8 command_type) {
    const auto result = rules.pay_command({ap, cost, command_type});
    return {static_cast<u16>(result.ap), result.command_type, result.paid, result.deducted};
}

enum class Event : u8 {
    HpWrite,
    StatusKo,
    PartyDamageSe,
    PartyKoSe,
    PartyHealSe,
    EnemyHealSe,
    QueueHp,
    QueueAp,
    StepAnim,
    EnemyBlock,
    SubStep,
};

struct Trace {
    std::array<Event, 8> events{};
    usize count{};

    void add(Event event) { events[count++] = event; }

    friend bool operator==(const Trace&, const Trace&) = default;
};

Trace reference_party_trace(u16 hp, i16 change, u8 flags) {
    Trace trace;
    if (static_cast<i32>(hp) <= static_cast<i32>(change)) {
        trace.add(Event::StatusKo);
        trace.add(Event::HpWrite);
        trace.add(Event::PartyKoSe);
    } else {
        trace.add(change < 0 ? Event::PartyHealSe : Event::PartyDamageSe);
        trace.add(Event::HpWrite);
    }
    if ((flags & 1u) != 0u) trace.add(Event::QueueHp);
    if ((flags & 2u) != 0u) trace.add(Event::QueueAp);
    trace.add(Event::StepAnim);
    trace.add(Event::SubStep);
    return trace;
}

Trace port_party_trace(const BattleTurnVitals& rules, u16 hp, i16 change, u8 flags) {
    const auto result = rules.apply_party_hp({hp, 0, change, 0u, flags});
    Trace trace;
    if (result.lethal) {
        trace.add(Event::StatusKo);
        trace.add(Event::HpWrite);
        trace.add(Event::PartyKoSe);
    } else {
        trace.add(result.cue == BattleTurnVitals::Cue::PartyHeal ? Event::PartyHealSe : Event::PartyDamageSe);
        trace.add(Event::HpWrite);
    }
    if (result.queue_hp) trace.add(Event::QueueHp);
    if (result.queue_ap) trace.add(Event::QueueAp);
    trace.add(Event::StepAnim);
    trace.add(Event::SubStep);
    return trace;
}

Trace reference_enemy_trace(u16 hp, i16 change, u8 flags) {
    Trace trace;
    if (static_cast<i32>(hp) <= static_cast<i32>(change)) {
        trace.add(Event::HpWrite);
        trace.add(Event::StatusKo);
    } else {
        if (change < 0) trace.add(Event::EnemyHealSe);
        trace.add(Event::HpWrite);
    }
    if ((flags & 1u) != 0u) trace.add(Event::QueueHp);
    trace.add(Event::EnemyBlock);
    trace.add(Event::SubStep);
    return trace;
}

Trace port_enemy_trace(const BattleTurnVitals& rules, u16 hp, i16 change, u8 flags) {
    const auto result = rules.apply_enemy_hp({hp, 0, change, 0u, flags});
    Trace trace;
    if (result.lethal) {
        trace.add(Event::HpWrite);
        trace.add(Event::StatusKo);
    } else {
        if (result.cue == BattleTurnVitals::Cue::EnemyHeal) trace.add(Event::EnemyHealSe);
        trace.add(Event::HpWrite);
    }
    if (result.queue_hp) trace.add(Event::QueueHp);
    trace.add(Event::EnemyBlock);
    trace.add(Event::SubStep);
    return trace;
}

TEST_CASE("BattleTurnVitals party HP application matches the retail oracle") {
    BattleTurnVitals rules{};
    REQUIRE(rules.valid());

    constexpr std::array<u16, 12> hp_values{0, 1, 2, 10, 99, 100, 9999, 32767, 32768, 40000, 65534, 65535};
    constexpr std::array<u16, 7> max_values{0, 1, 100, 9999, 32767, 40000, 65535};
    constexpr std::array<i16, 11> change_values{-32768, -32767, -1000, -100, -1, 0, 1, 100, 1000, 32766, 32767};
    constexpr std::array<u16, 3> status_values{0u, static_cast<u16>(1u << 14u), 0xFFFFu};

    for (const u16 hp : hp_values) {
        for (const u16 max_hp : max_values) {
            for (const i16 change : change_values) {
                for (const u16 status : status_values) {
                    for (u32 flags = 0; flags < 4; ++flags) {
                        const auto want = reference_party_hp(hp, max_hp, change, status, static_cast<u8>(flags));
                        CHECK(port_party_hp(rules, hp, max_hp, change, status, static_cast<u8>(flags)) == want);
                    }
                }
            }
        }
    }

    // Every signed delta across boundary HP and overflow healing cases.
    struct Sweep {
        u16 hp, max_hp;
    };
    constexpr std::array<Sweep, 6> sweeps{{
        {0, 9999},
        {1, 65535},
        {100, 100},
        {32768, 65535},
        {40000, 65535},
        {65535, 65535},
    }};
    for (const auto& sweep : sweeps) {
        for (i32 raw = -32768; raw <= 32767; ++raw) {
            const i16 change = static_cast<i16>(raw);
            const auto want = reference_party_hp(sweep.hp, sweep.max_hp, change, 0x8001u, 3u);
            CHECK(port_party_hp(rules, sweep.hp, sweep.max_hp, change, 0x8001u, 3u) == want);
        }
    }

    // Pure survivor HP remains wide; narrowing lives only at the adapter.
    const auto wide = rules.apply_party_hp({1000000, 2000000, -500, 0u, 3u});
    CHECK_FALSE(wide.lethal);
    CHECK(wide.remaining == 1000500);
    CHECK(rules.cap_hp(wide.remaining, 2000000) == 1000500);
    CHECK(rules.cap_hp(wide.remaining, 1000000) == 1000000);
}

TEST_CASE("BattleTurnVitals enemy HP application matches the retail oracle") {
    BattleTurnVitals rules{};
    REQUIRE(rules.valid());

    constexpr std::array<u16, 10> hp_values{0, 1, 2, 100, 9999, 32767, 32768, 40000, 65534, 65535};
    constexpr std::array<u16, 7> max_values{0, 1, 100, 9999, 32767, 40000, 65535};
    constexpr std::array<i16, 9> change_values{-32768, -32767, -1000, -1, 0, 1, 100, 1000, 32767};
    constexpr std::array<u16, 3> status_values{0u, static_cast<u16>(1u << 14u), 0xFFFFu};

    for (const u16 hp : hp_values) {
        for (const u16 max_hp : max_values) {
            for (const i16 change : change_values) {
                for (const u16 status : status_values) {
                    for (u32 flags = 0; flags < 4; ++flags) {
                        const auto want = reference_enemy_hp(hp, max_hp, change, status, static_cast<u8>(flags));
                        CHECK(port_enemy_hp(rules, hp, max_hp, change, status, static_cast<u8>(flags)) == want);
                    }
                }
            }
        }
    }

    for (i32 raw = -32768; raw <= 32767; ++raw) {
        const i16 change = static_cast<i16>(raw);
        const auto want = reference_enemy_hp(40000u, 65535u, change, 0x0040u, 1u);
        CHECK(port_enemy_hp(rules, 40000u, 65535u, change, 0x0040u, 1u) == want);
    }

    const auto lethal = rules.apply_enemy_hp({100, 100, 100, 0x0040u, 1u});
    CHECK(lethal.lethal);
    CHECK(lethal.remaining == 0);
    CHECK(lethal.status == BattleTurnVitals::kStatusKo);
    CHECK(lethal.cue == BattleTurnVitals::Cue::None);
    CHECK(lethal.queue_hp);
    CHECK_FALSE(lethal.queue_ap);
}

TEST_CASE("BattleTurnVitals command AP payment matches the retail oracle") {
    BattleTurnVitals rules{};
    REQUIRE(rules.valid());

    constexpr std::array<u8, 4> costs{0u, 1u, 5u, 255u};
    constexpr std::array<u8, 6> command_types{0u, 1u, 2u, 4u, 5u, 255u};
    constexpr std::array<u16, 10> ap_values{0, 1, 5, 254, 255, 256, 999, 32767, 65534, 65535};
    for (const u16 ap : ap_values) {
        for (const u8 cost : costs) {
            for (const u8 command_type : command_types) {
                CHECK(port_pay_command(rules, ap, cost, command_type) == reference_pay_command(ap, cost, command_type));
            }
        }
    }
    for (u32 raw = 0; raw <= 65535u; ++raw) {
        const u16 ap = static_cast<u16>(raw);
        for (const u8 cost : costs) {
            for (const u8 command_type : std::array<u8, 2>{0u, 4u}) {
                CHECK(port_pay_command(rules, ap, cost, command_type) == reference_pay_command(ap, cost, command_type));
            }
        }
    }

    // Pure AP stays signed and wide; the adapter's u16 store performs the wrap.
    const auto underflow = rules.pay_command({0, 1, BattleTurnVitals::kCommandAbility});
    CHECK(underflow.ap == -1);
    CHECK(underflow.command_type == BattleTurnVitals::kCommandExamine);
    CHECK(underflow.paid);
    CHECK(underflow.deducted);
    CHECK(static_cast<u16>(underflow.ap) == 65535u);

    const auto wide = rules.pay_command({70000, 300, BattleTurnVitals::kCommandAbility});
    CHECK(wide.ap == 69700);
    CHECK_FALSE(rules.pay_command({123, 7, 1u}).deducted);
    CHECK(rules.pay_command({123, 7, 1u}).ap == 123);
}

TEST_CASE("BattleTurnVitals differential traces preserve retail effect order") {
    BattleTurnVitals rules{};
    constexpr std::array<u16, 5> hp_values{0, 1, 100, 40000, 65535};
    constexpr std::array<i16, 7> changes{-32768, -100, -1, 0, 1, 100, 32767};
    for (const u16 hp : hp_values) {
        for (const i16 change : changes) {
            for (u32 flags = 0; flags < 4; ++flags) {
                const u8 mask = static_cast<u8>(flags);
                CHECK(port_party_trace(rules, hp, change, mask) == reference_party_trace(hp, change, mask));
                CHECK(port_enemy_trace(rules, hp, change, mask) == reference_enemy_trace(hp, change, mask));
            }
        }
    }
}

TEST_CASE("BattleTurnVitals defaults expose retail constants and remain replaceable") {
    BattleTurnVitals rules{};
    REQUIRE(rules.valid());
    CHECK(BattleTurnVitals::kStatusKo == 0x4000u);
    CHECK(BattleTurnVitals::kHitHp == 0x01u);
    CHECK(BattleTurnVitals::kHitAp == 0x02u);
    CHECK(BattleTurnVitals::kCommandExamine == 0u);
    CHECK(BattleTurnVitals::kCommandAbility == 4u);

    BattleTurnVitals custom{};
    custom.apply_party_hp = [](const BattleTurnVitals::HpInput& in) noexcept -> BattleTurnVitals::HpResult {
        return {
            in.hp + in.change, static_cast<u16>(in.status | 1u), BattleTurnVitals::Cue::PartyHeal, false, true, true};
    };
    custom.apply_enemy_hp = [](const BattleTurnVitals::HpInput& in) noexcept -> BattleTurnVitals::HpResult {
        return {in.max_hp, static_cast<u16>(in.status & 0x7FFFu), BattleTurnVitals::Cue::None, false, false, false};
    };
    custom.cap_hp = [](i64 candidate, i64 max_hp) noexcept { return candidate > max_hp ? max_hp : candidate; };
    custom.pay_command = [](const BattleTurnVitals::CommandInput& in) noexcept -> BattleTurnVitals::CommandResult {
        return {in.ap + in.cost, BattleTurnVitals::kCommandExamine, false, true};
    };
    REQUIRE(custom.valid());
    CHECK(custom.apply_party_hp({10, 20, 5, 0x1000u, 0u}).remaining == 15);
    CHECK(custom.apply_party_hp({10, 20, 5, 0x1000u, 0u}).status == 0x1001u);
    CHECK(custom.apply_enemy_hp({10, 20, 5, 0x3000u, 0u}).remaining == 20);
    CHECK(custom.apply_enemy_hp({10, 20, 5, 0x3000u, 0u}).status == 0x3000u);
    CHECK(custom.cap_hp(50, 20) == 20);
    CHECK(custom.pay_command({10, 5, 4u}).ap == 15);
    CHECK_FALSE(custom.pay_command({10, 5, 4u}).paid);

    BattleTurnVitals missing{};
    missing.apply_party_hp = nullptr;
    CHECK_FALSE(missing.valid());
    missing = BattleTurnVitals{};
    missing.apply_enemy_hp = nullptr;
    CHECK_FALSE(missing.valid());
    missing = BattleTurnVitals{};
    missing.cap_hp = nullptr;
    CHECK_FALSE(missing.valid());
    missing = BattleTurnVitals{};
    missing.pay_command = nullptr;
    CHECK_FALSE(missing.valid());
}

} // namespace
