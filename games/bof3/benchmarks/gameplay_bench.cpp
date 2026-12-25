#include <bof3/systems/battle/battle_damage.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <span>
#include <vector>

namespace {

constexpr bof3::usize kClassicPartySize = 3;
constexpr std::array<bof3::usize, 5> kPartySizes{kClassicPartySize, 8, 32, 128, 1024};
constexpr bof3::u64 kTargetMemberOperations = 1'000'000;
constexpr bof3::u64 kTargetTurnPairs = 4'000'000;
constexpr bof3::u64 kMinimumTurnRounds = 16;

constexpr bof3::u64 kStatsSeed = 0x5354415453000001ULL;
constexpr bof3::u64 kTurnSeed = 0x5455524E00000002ULL;
constexpr bof3::u64 kDamageSeed = 0x44414D4100000003ULL;

class DeterministicRNG {
public:
    explicit constexpr DeterministicRNG(bof3::u64 seed) noexcept : state_{seed} {}

    [[nodiscard]] bof3::u64 next() noexcept {
        state_ += 0x9E3779B97F4A7C15ULL;
        bof3::u64 value = state_;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    [[nodiscard]] bof3::u32 next_bounded(bof3::u32 bound) noexcept {
        return static_cast<bof3::u32>((next() >> 32) % static_cast<bof3::u64>(bound));
    }

private:
    bof3::u64 state_;
};

void mix_checksum(bof3::u64& checksum, bof3::u64 value) noexcept {
    checksum ^= value + 0x9E3779B97F4A7C15ULL + (checksum << 6U) + (checksum >> 2U);
}

struct Measurement {
    bof3::u64 iterations{};
    bof3::u64 operations{};
    bof3::f64 elapsed_ms{};
    bof3::f64 nanoseconds_per_operation{};
    bof3::u64 checksum{};
};

[[nodiscard]] Measurement finish_measurement(std::chrono::steady_clock::time_point start, bof3::u64 iterations,
                                             bof3::u64 operations, bof3::u64 checksum) {
    const bof3::f64 nanoseconds =
        std::chrono::duration<bof3::f64, std::nano>(std::chrono::steady_clock::now() - start).count();
    return Measurement{
        iterations, operations, nanoseconds / 1'000'000.0, nanoseconds / static_cast<bof3::f64>(operations), checksum,
    };
}

[[nodiscard]] Measurement bench_character_stats(bof3::usize party_size) {
    using namespace bof3;

    const bof3::u64 rounds = std::max<bof3::u64>(1U, kTargetMemberOperations / static_cast<bof3::u64>(party_size));
    std::vector<CharacterStats> party(party_size);
    DeterministicRNG rng{kStatsSeed};
    for (bof3::usize i = 0; i < party_size; ++i) {
        party[i] = CharacterStats{
            .hp = static_cast<bof3::i64>(100u + rng.next_bounded(500u)),
            .ap = static_cast<bof3::i64>(10u + rng.next_bounded(50u)),
            .strength = static_cast<bof3::i64>(5u + rng.next_bounded(20u)),
            .defense = static_cast<bof3::i64>(4u + rng.next_bounded(20u)),
            .agility = static_cast<bof3::i64>(3u + rng.next_bounded(20u)),
            .intelligence = static_cast<bof3::i64>(2u + rng.next_bounded(20u)),
            .level = static_cast<bof3::i64>(1u + rng.next_bounded(10u)),
            .experience = static_cast<bof3::i64>(rng.next_bounded(1000u)),
        };
    }

    const StatCaps caps{
        .hp = 1'000'000'000,
        .ap = 1'000'000'000,
        .strength = 1'000'000'000,
        .defense = 1'000'000'000,
        .agility = 1'000'000'000,
        .intelligence = 1'000'000'000,
        .level = 1'000'000,
        .experience = 1'500'000'000,
    };

    bof3::u64 checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (bof3::u64 round = 0; round < rounds; ++round) {
        for (bof3::usize i = 0; i < party_size; ++i) {
            auto& stats = party[i];
            const StatGain gain{
                .hp = static_cast<bof3::i64>(1u + rng.next_bounded(64u)),
                .ap = static_cast<bof3::i64>(rng.next_bounded(16u)),
                .strength = static_cast<bof3::i64>(rng.next_bounded(8u)),
                .defense = static_cast<bof3::i64>(rng.next_bounded(8u)),
                .agility = static_cast<bof3::i64>(rng.next_bounded(8u)),
                .intelligence = static_cast<bof3::i64>(rng.next_bounded(8u)),
            };
            const auto experience = static_cast<bof3::i64>(1u + rng.next_bounded(4096u));
            const auto applied_experience = AddExperience(stats, experience, caps);
            const auto applied_gain = ApplyGain(stats, gain, caps);
            const bool leveled = LevelUp(stats, gain, caps);

            mix_checksum(checksum, static_cast<bof3::u64>(applied_experience));
            mix_checksum(checksum, static_cast<bof3::u64>(applied_gain.hp ^ applied_gain.strength));
            mix_checksum(checksum, static_cast<bof3::u64>(stats.level));
            mix_checksum(checksum, static_cast<bof3::u64>(leveled ? 1u : 0u));
        }
    }

    return finish_measurement(start, rounds, rounds * static_cast<bof3::u64>(party_size), checksum);
}

[[nodiscard]] Measurement bench_turn_order(bof3::usize party_size, bool initiative) {
    using bof3::TurnOrder;

    const bof3::u64 members = static_cast<bof3::u64>(party_size);
    const bof3::u64 rounds = std::max(kMinimumTurnRounds, kTargetTurnPairs / (members * members));
    TurnOrder policy;
    if (initiative) policy.sort_ranks = TurnOrder::InitiativeOrder;

    std::vector<TurnOrder::PartyInput> party_inputs(party_size);
    std::vector<TurnOrder::EnemyInput> enemy_inputs(party_size);
    std::vector<TurnOrder::Rank> ranks(party_size);
    std::vector<bof3::u16> agilities(party_size);

    DeterministicRNG rng{kTurnSeed};
    for (bof3::usize i = 0; i < party_size; ++i) {
        party_inputs[i] = TurnOrder::PartyInput{
            static_cast<bof3::u16>(rng.next_bounded(256u)),
            static_cast<bof3::u16>(100u + rng.next_bounded(400u)),
            static_cast<bof3::u8>(rng.next_bounded(8u)),
            static_cast<bof3::u8>(rng.next_bounded(4u)),
        };
        enemy_inputs[i] = TurnOrder::EnemyInput{
            static_cast<bof3::u16>(rng.next_bounded(256u)),
            static_cast<bof3::i8>(static_cast<bof3::i32>(rng.next_bounded(21u)) - 10),
        };
    }

    bof3::u64 checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (bof3::u64 round = 0; round < rounds; ++round) {
        for (bof3::usize i = 0; i < party_size; ++i) {
            auto& party = party_inputs[i];
            party.agility = static_cast<bof3::u16>(rng.next_bounded(256u));
            party.multiplier = static_cast<bof3::u16>(100u + rng.next_bounded(400u));
            party.command_type = static_cast<bof3::u8>(rng.next_bounded(8u));
            party.ability_type = static_cast<bof3::u8>(rng.next_bounded(4u));

            auto& enemy = enemy_inputs[i];
            enemy.agility = static_cast<bof3::u16>(rng.next_bounded(256u));
            enemy.roll = static_cast<bof3::i8>(static_cast<bof3::i32>(rng.next_bounded(21u)) - 10);

            const auto status = static_cast<bof3::u16>(rng.next() & 0xFFFFu);
            const bool present = (rng.next() & 1u) != 0u;
            const auto party_speed = policy.party_speed(party);
            const auto enemy_speed = policy.enemy_speed(enemy);
            const bool party_able = policy.able(TurnOrder::Side::Party, present, status);
            const bool enemy_able = policy.able(TurnOrder::Side::Enemy, present, status);

            ranks[i] = TurnOrder::Rank{party_speed, i};
            agilities[i] = party.agility;
            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u16>(party_speed)));
            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u16>(enemy_speed)));
            mix_checksum(checksum, static_cast<bof3::u64>((party_able ? 1u : 0u) | (enemy_able ? 2u : 0u)));
        }

        const auto thresholds = policy.preemptive_thresholds(std::span<const bof3::u16>(agilities.data(), party_size));
        policy.sort_ranks(std::span<TurnOrder::Rank>(ranks.data(), party_size));
        mix_checksum(checksum, static_cast<bof3::u64>(thresholds.average));
        mix_checksum(checksum, static_cast<bof3::u64>(thresholds.maximum));
        mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u16>(ranks.front().value)));
        mix_checksum(checksum, static_cast<bof3::u64>(ranks[party_size - 1].index));
    }

    // One operation is a complete turn-order round: speeds, eligibility, thresholds, and rank sort.
    return finish_measurement(start, rounds, rounds, checksum);
}

[[nodiscard]] Measurement bench_battle_damage(bof3::usize party_size) {
    using namespace bof3;

    const bof3::u64 rounds = std::max<bof3::u64>(1U, kTargetMemberOperations / static_cast<bof3::u64>(party_size));
    constexpr std::array<bof3::u8, 12> divisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    BattleDamage rules;
    DeterministicRNG rng{kDamageSeed};

    bof3::u64 checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (bof3::u64 round = 0; round < rounds; ++round) {
        for (bof3::usize i = 0; i < party_size; ++i) {
            const bof3::u64 r0 = rng.next();
            const bof3::u64 r1 = rng.next();

            const auto damage = static_cast<bof3::i32>(r0 & 0x3FFFu);
            const auto power = static_cast<bof3::i32>(10u + ((r0 >> 16U) & 0x3FFu));
            const auto defense = static_cast<bof3::i32>((r0 >> 32U) & 0xFFu);
            const auto multiplier = static_cast<bof3::i32>(200u + ((r0 >> 40U) & 0x7Fu));
            const bool skip_reduction = (r0 & (1ULL << 56U)) != 0u;
            const bool demon_weapon = (r0 & (1ULL << 57U)) != 0u;
            const bool demon_target = (r0 & (1ULL << 58U)) != 0u;
            const bool dragon_weapon = (r0 & (1ULL << 59U)) != 0u;
            const bool dragon_target = (r0 & (1ULL << 60U)) != 0u;

            const auto elements = static_cast<bof3::u16>(r1 & 0x3Fu);
            const auto element_modifier = static_cast<bof3::i32>(50u + ((r1 >> 8U) & 0xFFu));
            const auto holy_rate = static_cast<bof3::i32>(50u + ((r1 >> 16U) & 0xFFu));
            const auto random_low = static_cast<bof3::i32>((r1 >> 24U) & 0xFu);
            const auto threshold = static_cast<bof3::i32>((r1 >> 28U) & 0x7Fu);
            const auto percent_roll = static_cast<bof3::i32>((r1 >> 36U) & 0x7Fu);
            const auto party_defense = static_cast<bof3::u32>((r1 >> 44U) & 0xFFFFu);
            const auto random_style = static_cast<bof3::i32>((r1 >> 52U) & 0x7u);
            const auto status = static_cast<bof3::u16>((r1 >> 56U) & 0x7Fu);
            const auto attacker_level = static_cast<bof3::i32>(1u + ((r0 >> 4U) & 0x7Fu));
            const auto spread_percent = static_cast<bof3::i32>(25u + ((r0 >> 12U) & 0x7Fu));
            const auto critical_bonus = static_cast<bof3::i32>((r0 >> 24U) & 0x3Fu);
            const bool immune = (r0 & (1ULL << 61U)) != 0u;
            const bool raises = (r0 & (1ULL << 62U)) != 0u;

            const auto scaled = rules.scale_damage({damage, multiplier, elements, element_modifier, holy_rate});
            const auto base = rules.base_damage({power, defense, skip_reduction, random_low});
            const auto party_base = rules.party_base_damage({
                power,
                defense,
                party_defense,
                skip_reduction,
                attacker_level,
                std::span<const bof3::u8>(divisors),
                random_style,
                random_low,
            });
            const bool party_hit = rules.party_hit_lands({threshold, percent_roll});
            const bool enemy_hit = rules.enemy_hit_lands({threshold, percent_roll});
            const bool evade = rules.evade_roll(static_cast<bof3::u32>(r0));
            const auto family = rules.family_damage({scaled, demon_weapon, demon_target, dragon_weapon, dragon_target});
            const bool status_blocks = rules.status_blocks_hit(status);
            const auto blocked = rules.status_blocked_damage({family, status});
            const auto minimum = rules.status_minimum_damage({blocked, status});
            const auto spread = rules.spread_damage({base, spread_percent});
            const auto critical = rules.critical_damage({party_base, critical_bonus});
            const auto formation = rules.formation_damage(critical);
            const auto poison = rules.poison_reduction(formation);
            const auto immune_damage = rules.immune_damage({poison, immune});
            const auto critical_minimum = rules.critical_minimum_damage({minimum, raises});

            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u32>(scaled)));
            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u32>(spread)));
            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u32>(immune_damage)));
            mix_checksum(checksum, static_cast<bof3::u64>(static_cast<bof3::u32>(critical_minimum)));
            mix_checksum(checksum, static_cast<bof3::u64>((party_hit ? 1u : 0u) | (enemy_hit ? 2u : 0u) |
                                                          (evade ? 4u : 0u) | (status_blocks ? 8u : 0u)));
        }
    }

    return finish_measurement(start, rounds, rounds * static_cast<bof3::u64>(party_size), checksum);
}

void print_measurement(const char* name, const char* unit, bof3::usize party_size, const Measurement& measurement) {
    std::printf("%-18s %5zu %10" PRIu64 " %12" PRIu64 " %10.3f %11.3f %-6s 0x%016" PRIx64 "\n", name, party_size,
                measurement.iterations, measurement.operations, measurement.elapsed_ms,
                measurement.nanoseconds_per_operation, unit, measurement.checksum);
}

} // namespace

int main() {
    std::printf("%-18s %5s %10s %12s %10s %11s %-6s %s\n", "benchmark", "party", "rounds", "operations", "total_ms",
                "ns/op", "unit", "checksum");
    for (const bof3::usize party_size : kPartySizes) {
        print_measurement("character_stats", "member", party_size, bench_character_stats(party_size));
        print_measurement("turn_order", "round", party_size, bench_turn_order(party_size, false));
        print_measurement("initiative", "round", party_size, bench_turn_order(party_size, true));
        print_measurement("battle_damage", "member", party_size, bench_battle_damage(party_size));
    }
    return 0;
}
