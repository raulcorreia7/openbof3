#include <bof3/battle_selection.hpp>

#include <array>
#include <doctest/doctest.h>
#include <span>

namespace {

using Policy = bof3::BattleSelection;
using bof3::i8;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using bof3::usize;

constexpr u8 kPartySlots = 3;
constexpr u8 kEnemySlots = 8;
constexpr u8 kEnemyBase = 3;
constexpr u8 kCombatants = 11;
constexpr u8 kNone = 0xFF;

constexpr u16 kStatusParalyzed = 1u << 2;
constexpr u16 kStatusConfused = 1u << 5;
constexpr u16 kStatusSleeping = 1u << 6;
constexpr u16 kStatusEgg = 1u << 11;
constexpr u16 kStatusKo = 1u << 14;

struct Fixture {
    std::array<Policy::Combatant, kPartySlots> party{};
    std::array<Policy::Combatant, kEnemySlots> enemies{};
    u8 surprise{};
    u8 action_lock{};
    bool preemptive{};

    [[nodiscard]] Policy::State state() const noexcept {
        return {
            std::span<const Policy::Combatant>{party},
            std::span<const Policy::Combatant>{enemies},
            surprise,
            action_lock,
            preemptive,
        };
    }

    void set_blocked(u8 slot, bool blocked) {
        if (slot < kPartySlots) {
            party[slot].present = !blocked;
            party[slot].status = 0;
            return;
        }
        enemies[slot - kEnemyBase].present = !blocked;
        enemies[slot - kEnemyBase].status = 0;
    }
};

bool reference_blocked(const Fixture& fixture, u8 slot) {
    if (slot < kPartySlots) {
        const auto& member = fixture.party[slot];
        return !member.present || (member.status & kStatusKo) != 0u;
    }
    const auto& enemy = fixture.enemies[slot - kEnemyBase];
    return !enemy.present || (enemy.status & kStatusKo) != 0u;
}

u8 reference_target_next(const Fixture& fixture, u8 start) {
    if (start < kPartySlots) {
        for (u8 slot = start; slot < kPartySlots; ++slot) {
            if (!reference_blocked(fixture, slot)) return slot;
        }
        for (u8 slot = 0; slot < start; ++slot) {
            if (!reference_blocked(fixture, slot)) return slot;
        }
        return kNone;
    }
    for (u8 slot = start; slot < kCombatants; ++slot) {
        if (!reference_blocked(fixture, slot)) return slot;
    }
    for (u8 slot = kEnemyBase; slot < start; ++slot) {
        if (!reference_blocked(fixture, slot)) return slot;
    }
    return kNone;
}

u8 reference_target_prev(const Fixture& fixture, u8 slot) {
    if (slot < kPartySlots) {
        for (i8 index = static_cast<i8>(slot); index >= 0; --index) {
            const auto candidate = static_cast<u8>(index);
            if (!reference_blocked(fixture, candidate)) return candidate;
        }
        for (i8 index = 2; static_cast<i8>(slot) < index; --index) {
            const auto candidate = static_cast<u8>(index);
            if (!reference_blocked(fixture, candidate)) return candidate;
        }
        return kNone;
    }
    for (i8 index = static_cast<i8>(slot); index >= 3; --index) {
        const auto candidate = static_cast<u8>(index);
        if (!reference_blocked(fixture, candidate)) return candidate;
    }
    for (i8 index = 10; static_cast<i8>(slot) < index; --index) {
        const auto candidate = static_cast<u8>(index);
        if (!reference_blocked(fixture, candidate)) return candidate;
    }
    return kNone;
}

bool reference_can_command(const Fixture& fixture, u8 slot) {
    if (slot < kPartySlots) {
        const auto& member = fixture.party[slot];
        if (!member.present) return false;
        if ((member.status & 0x4964u) != 0u) return false;
        if (fixture.action_lock != 0u && (member.action_flags & (1u << 4)) == 0u) return false;
        if ((member.action_flags & ((1u << 0) | (1u << 14) | (1u << 16))) != 0u) return false;
        return fixture.surprise != 2u && fixture.surprise != 3u;
    }
    const auto& enemy = fixture.enemies[slot - kEnemyBase];
    if (!enemy.present) return false;
    if ((enemy.status & 0x4164u) != 0u) return false;
    if (fixture.action_lock != 0u && (enemy.action_flags & (1u << 4)) == 0u) return false;
    if ((enemy.action_flags & (1u << 14)) != 0u) return false;
    return fixture.surprise != 1u && fixture.surprise != 3u;
}

bool reference_can_act(const Fixture& fixture, u8 slot) {
    if (slot < kPartySlots) {
        const auto& member = fixture.party[slot];
        if (!member.present) return false;
        if ((member.status & 0x4944u) != 0u) return false;
        if (fixture.action_lock != 0u && (member.action_flags & (1u << 4)) == 0u) return false;
        return fixture.surprise != 2u && fixture.surprise != 3u;
    }
    const auto& enemy = fixture.enemies[slot - kEnemyBase];
    if (!enemy.present) return false;
    if ((enemy.status & 0x4144u) != 0u) return false;
    if (fixture.action_lock != 0u && (enemy.action_flags & (1u << 4)) == 0u) return false;
    return fixture.surprise != 1u && fixture.surprise != 3u;
}

struct OrderResult {
    std::array<u8, kPartySlots> order{};
    u8 count{};
};

OrderResult reference_build_order(const Fixture& fixture) {
    struct Entry {
        u16 value{};
        u8 index{};
    };
    std::array<Entry, kPartySlots> entries{};
    u8 n = 0;
    for (u8 i = 0; i < kPartySlots; ++i) {
        if (fixture.preemptive && (fixture.party[i].action_flags & (1u << 15)) == 0u) continue;
        if (reference_can_command(fixture, i)) {
            entries[n] = {fixture.party[i].agility, i};
            ++n;
        }
    }
    const u8 count = n;
    if (count >= 2) {
        for (u8 a = 0; a + 1 < count; ++a) {
            for (u8 b = a + 1; b < count; ++b) {
                if (entries[a].value < entries[b].value) {
                    const Entry held = entries[a];
                    entries[a] = entries[b];
                    entries[b] = held;
                }
            }
        }
    }
    OrderResult result{};
    result.order.fill(kNone);
    for (u8 i = 0; i < count; ++i) {
        if (reference_can_command(fixture, entries[i].index)) {
            result.order[result.count++] = entries[i].index;
        }
    }
    return result;
}

Policy::CommandMember reference_next_member(const Fixture& fixture, const std::array<u8, kPartySlots>& order,
                                            u8 command_count, u8 member_index) {
    u8 count = command_count;
    u8 current = member_index;
    if (count < kPartySlots) {
        for (; count < kPartySlots; ++count) {
            const u8 index = order[count];
            if (index == kNone) continue;
            current = index;
            const auto& member = fixture.party[index];
            if ((member.status & kStatusConfused) == 0u &&
                (member.action_flags & ((1u << 0) | (1u << 14) | (1u << 16))) == 0u) {
                return {index, static_cast<usize>(count), current, false};
            }
        }
    }
    return {kNone, static_cast<usize>(count), current, true};
}

void set_blocked(Fixture& fixture, u8 slot, bool blocked) {
    fixture.set_blocked(slot, blocked);
}

} // namespace

TEST_CASE("BattleSelection exposes pinned masks and validates callbacks") {
    Policy policy{};
    REQUIRE(policy.valid());

    CHECK(Policy::kNone == 0xFFu);
    CHECK(Policy::kPartySlots == 3u);
    CHECK(Policy::kEnemySlots == 8u);
    CHECK(Policy::kCombatants == 11u);
    CHECK(Policy::kPartyCommandBlocked == 0x4964u);
    CHECK(Policy::kEnemyCommandBlocked == 0x4164u);
    CHECK(Policy::kPartyActBlocked == 0x4944u);
    CHECK(Policy::kEnemyActBlocked == 0x4144u);
    CHECK(Policy::kCommandBlockingActions == 0x14001u);

    policy.next_command_member = nullptr;
    CHECK_FALSE(policy.valid());
}

TEST_CASE("BattleSelection eligibility matches pinned status, lock and surprise masks") {
    Policy policy{};
    Fixture fixture{};

    for (u8 slot = 0; slot < kCombatants; ++slot) {
        if (slot < kPartySlots) {
            fixture.party[slot] = {true, 0, 0, 0};
        } else {
            fixture.enemies[slot - kEnemyBase] = {true, 0, 0, 0};
        }
    }

    for (u8 slot = 0; slot < kCombatants; ++slot) {
        for (u32 status = 0; status <= 0xFFFFu; ++status) {
            if (slot < kPartySlots) {
                fixture.party[slot].status = static_cast<u16>(status);
            } else {
                fixture.enemies[slot - kEnemyBase].status = static_cast<u16>(status);
            }
            const auto state = fixture.state();
            CHECK(policy.blocked(state, slot) == reference_blocked(fixture, slot));
            CHECK(policy.can_command(state, slot) == reference_can_command(fixture, slot));
            CHECK(policy.can_act(state, slot) == reference_can_act(fixture, slot));
        }
        if (slot < kPartySlots) {
            fixture.party[slot].status = 0;
        } else {
            fixture.enemies[slot - kEnemyBase].status = 0;
        }
    }

    constexpr std::array<u32, 8> kActionFlags{
        0u, 1u << 0, 1u << 4, 1u << 14, 1u << 16, 1u << 15, (1u << 14) | (1u << 4), (1u << 0) | (1u << 16),
    };
    for (u32 flags : kActionFlags) {
        for (u8 slot = 0; slot < kCombatants; ++slot) {
            if (slot < kPartySlots) {
                fixture.party[slot].action_flags = flags;
            } else {
                fixture.enemies[slot - kEnemyBase].action_flags = flags;
            }
            for (u8 surprise = 0; surprise < 5; ++surprise) {
                for (u8 action_lock = 0; action_lock < 3; ++action_lock) {
                    fixture.surprise = surprise;
                    fixture.action_lock = action_lock;
                    const auto state = fixture.state();
                    CHECK(policy.can_command(state, slot) == reference_can_command(fixture, slot));
                    CHECK(policy.can_act(state, slot) == reference_can_act(fixture, slot));
                }
            }
        }
        for (u8 slot = 0; slot < kCombatants; ++slot) {
            if (slot < kPartySlots) {
                fixture.party[slot].action_flags = 0;
            } else {
                fixture.enemies[slot - kEnemyBase].action_flags = 0;
            }
        }
    }

    fixture.party[0].present = false;
    fixture.enemies[2].present = false;
    fixture.party[0].status = kStatusKo;
    fixture.enemies[2].status = kStatusKo;
    const auto state = fixture.state();
    for (u8 slot = 0; slot < kCombatants; ++slot) {
        CHECK(policy.blocked(state, slot) == reference_blocked(fixture, slot));
        CHECK(policy.can_command(state, slot) == reference_can_command(fixture, slot));
        CHECK(policy.can_act(state, slot) == reference_can_act(fixture, slot));
    }
}

TEST_CASE("BattleSelection target cycling matches pinned scans over every blocked mask") {
    Policy policy{};
    Fixture fixture{};

    for (u32 mask = 0; mask < (1u << kCombatants); ++mask) {
        for (u8 slot = 0; slot < kCombatants; ++slot) {
            set_blocked(fixture, slot, ((mask >> slot) & 1u) != 0u);
        }
        const auto state = fixture.state();
        for (u8 start = 0; start < kCombatants; ++start) {
            CHECK(policy.target_next(state, start, policy) == reference_target_next(fixture, start));
        }
        for (u8 slot = 0; slot < kCombatants; ++slot) {
            CHECK(policy.target_prev(state, slot, policy) == reference_target_prev(fixture, slot));
        }
    }

    fixture = {};
    for (u8 slot = 0; slot < kCombatants; ++slot) {
        const u16 status = (slot & 1u) != 0u ? kStatusKo : 0u;
        if (slot < kPartySlots) {
            fixture.party[slot] = {true, status, 0, 0};
        } else {
            fixture.enemies[slot - kEnemyBase] = {true, status, 0, 0};
        }
    }
    const auto state = fixture.state();
    for (u8 start = 0; start < kCombatants; ++start) {
        CHECK(policy.target_next(state, start, policy) == reference_target_next(fixture, start));
    }
    for (u8 slot = 0; slot < kCombatants; ++slot) {
        CHECK(policy.target_prev(state, slot, policy) == reference_target_prev(fixture, slot));
    }
}

TEST_CASE("BattleSelection command order matches pinned agility selection and preemption") {
    Policy policy{};
    Fixture fixture{};
    constexpr std::array<std::array<u16, kPartySlots>, 6> kAgilities{
        {
            {10, 20, 30},
            {10, 10, 10},
            {5, 10, 10},
            {0, 0xFFFFu, 7},
            {30, 20, 10},
            {12, 12, 1},
        },
    };
    constexpr std::array<u32, 7> kPartyFlags{
        0u, 1u << 0, 1u << 4, 1u << 14, 1u << 15, 1u << 16, (1u << 15) | (1u << 4),
    };
    constexpr std::array<u16, 5> kStatuses{0u, kStatusParalyzed, kStatusConfused, kStatusSleeping, kStatusKo};

    for (u8 presence = 0; presence < (1u << kPartySlots); ++presence) {
        fixture = {};
        for (u8 slot = 0; slot < kPartySlots; ++slot) {
            fixture.party[slot].present = ((static_cast<u32>(presence) >> slot) & 1u) != 0u;
        }
        for (u8 surprise = 0; surprise < 4; ++surprise) {
            for (u8 action_lock = 0; action_lock < 2; ++action_lock) {
                for (const bool preemptive : {false, true}) {
                    fixture.surprise = surprise;
                    fixture.action_lock = action_lock;
                    fixture.preemptive = preemptive;
                    for (const auto& agility : kAgilities) {
                        for (u8 slot = 0; slot < kPartySlots; ++slot) {
                            fixture.party[slot].agility = agility[slot];
                            fixture.party[slot].status =
                                kStatuses[static_cast<usize>(slot + presence + surprise) % kStatuses.size()];
                            fixture.party[slot].action_flags =
                                kPartyFlags[static_cast<usize>(slot + action_lock + (preemptive ? 1u : 0u)) %
                                            kPartyFlags.size()];
                        }
                        const auto expected = reference_build_order(fixture);
                        std::array<u8, kPartySlots> order{};
                        order.fill(0xAA);
                        const auto count = policy.build_command_order(fixture.state(), order, policy);
                        CHECK(count == expected.count);
                        CHECK(order == expected.order);
                    }
                }
            }
        }
    }

    fixture = {};
    for (u8 slot = 0; slot < kPartySlots; ++slot) {
        fixture.party[slot].present = true;
        fixture.party[slot].agility = static_cast<u16>(100u - slot * 10u);
    }
    Policy override_policy{};
    override_policy.can_command = [](const Policy::State&, u8 slot) noexcept { return slot == 1u; };
    std::array<u8, kPartySlots> order{};
    const auto count = override_policy.build_command_order(fixture.state(), order, override_policy);
    CHECK(count == 1u);
    CHECK(order[0] == 1u);
    CHECK(order[1] == kNone);
    CHECK(order[2] == kNone);
}

TEST_CASE("BattleSelection next command member matches pinned scan and cursor") {
    Policy policy{};
    Fixture fixture{};
    constexpr std::array<std::array<u16, kPartySlots>, 5> kStatuses{
        {
            {0, 0, 0},
            {kStatusConfused, 0, 0},
            {0, kStatusConfused, 0},
            {kStatusConfused, kStatusConfused, kStatusConfused},
            {0, 0, kStatusKo},
        },
    };
    constexpr std::array<std::array<u32, kPartySlots>, 5> kFlags{
        {
            {0, 0, 0},
            {1u << 0, 0, 0},
            {0, 1u << 14, 0},
            {0, 0, 1u << 16},
            {1u << 0, 1u << 14, 1u << 16},
        },
    };

    for (u32 order_code = 0; order_code < 64u; ++order_code) {
        std::array<u8, kPartySlots> order{};
        u32 value = order_code;
        for (u8 slot = 0; slot < kPartySlots; ++slot) {
            const u8 digit = static_cast<u8>(value & 3u);
            order[slot] = digit == 3u ? kNone : digit;
            value >>= 2;
        }
        for (const auto& statuses : kStatuses) {
            for (const auto& flags : kFlags) {
                for (u8 slot = 0; slot < kPartySlots; ++slot) {
                    fixture.party[slot] = {true, statuses[slot], flags[slot], 0};
                }
                const auto state = fixture.state();
                for (u8 command_count = 0; command_count <= 4; ++command_count) {
                    for (u8 member_index : {static_cast<u8>(0), static_cast<u8>(1), static_cast<u8>(2), kNone}) {
                        const auto result =
                            policy.next_command_member(state, order, static_cast<usize>(command_count), member_index);
                        CHECK(result == reference_next_member(fixture, order, command_count, member_index));
                    }
                }
            }
        }
    }

    fixture = {};
    for (u8 slot = 0; slot < kPartySlots; ++slot) fixture.party[slot] = {true, 0, 0, 0};
    fixture.party[0].status = kStatusConfused;
    const std::array<u8, kPartySlots> order{0, 1, 2};
    auto result = policy.next_command_member(fixture.state(), order, 0u, 0u);
    CHECK(result.member == 1u);
    CHECK(result.count == 1u);
    CHECK(result.member_index == 1u);
    CHECK_FALSE(result.finished);
    result = policy.next_command_member(fixture.state(), order, 1u, 1u);
    CHECK(result.member == 1u);
    CHECK(result.count == 1u);
    CHECK(result.member_index == 1u);
    CHECK_FALSE(result.finished);
    fixture.party[1].status = kStatusConfused;
    fixture.party[2].status = kStatusConfused;
    result = policy.next_command_member(fixture.state(), order, 1u, 1u);
    CHECK(result.member == kNone);
    CHECK(result.count == 3u);
    CHECK(result.member_index == 2u);
    CHECK(result.finished);
}

TEST_CASE("BattleSelection overrides drive dependent rules and tolerate missing slots") {
    Policy policy{};
    Fixture fixture{};
    for (u8 slot = 0; slot < kCombatants; ++slot) set_blocked(fixture, slot, false);
    set_blocked(fixture, 4, true);

    Policy only_slot_four{};
    only_slot_four.blocked = [](const Policy::State&, u8 slot) noexcept { return slot != 4u; };
    CHECK(only_slot_four.target_next(fixture.state(), 0u, only_slot_four) == kNone);
    CHECK(only_slot_four.target_next(fixture.state(), 3u, only_slot_four) == 4u);
    CHECK(only_slot_four.target_prev(fixture.state(), 10u, only_slot_four) == 4u);

    Fixture short_fixture{};
    Policy::State short_state{};
    short_state.surprise = 0;
    short_state.action_lock = 0;
    short_state.preemptive_turn = false;
    short_state.party = std::span<const Policy::Combatant>{short_fixture.party.data(), 1};
    short_state.enemies = std::span<const Policy::Combatant>{short_fixture.enemies.data(), 0};
    CHECK(policy.blocked(short_state, 0u));
    CHECK(policy.blocked(short_state, 3u));
    CHECK(policy.target_next(short_state, 0u, policy) == kNone);
    CHECK_FALSE(policy.can_command(short_state, 0u));
    CHECK_FALSE(policy.can_act(short_state, 3u));

    Policy empty_state_policy{};
    const std::array<u8, kPartySlots> order{kNone, kNone, kNone};
    const auto result = empty_state_policy.next_command_member(short_state, order, 3u, 2u);
    CHECK(result.member == kNone);
    CHECK(result.count == 3u);
    CHECK(result.member_index == 2u);
    CHECK(result.finished);
}
