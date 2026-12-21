#include <bof3/battle_damage.hpp>
#include <bof3/character_stats.hpp>
#include <bof3/turn_order.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>

namespace {

constexpr std::size_t kLegacyPartySize = 3;
constexpr std::array<std::size_t, 5> kPartySizes{kLegacyPartySize, 8, 32, 128, 1024};
constexpr std::size_t kMaxPartySize = kPartySizes.back();
constexpr std::uint64_t kTargetMemberOperations = 1'000'000;
constexpr std::uint64_t kTargetTurnPairs = 4'000'000;
constexpr std::uint64_t kMinimumTurnRounds = 16;

constexpr std::uint64_t kStatsSeed = 0x5354415453000001ULL;
constexpr std::uint64_t kTurnSeed = 0x5455524E00000002ULL;
constexpr std::uint64_t kDamageSeed = 0x44414D4100000003ULL;

class DeterministicRng {
public:
    explicit constexpr DeterministicRng(std::uint64_t seed) noexcept : state_{seed} {}

    [[nodiscard]] std::uint64_t next() noexcept {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t value = state_;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    [[nodiscard]] std::uint32_t next_bounded(std::uint32_t bound) noexcept {
        return static_cast<std::uint32_t>((next() >> 32) % static_cast<std::uint64_t>(bound));
    }

private:
    std::uint64_t state_;
};

void mix_checksum(std::uint64_t& checksum, std::uint64_t value) noexcept {
    checksum ^= value + 0x9E3779B97F4A7C15ULL + (checksum << 6U) + (checksum >> 2U);
}

struct Measurement {
    std::uint64_t iterations{};
    std::uint64_t operations{};
    double elapsed_ms{};
    double nanoseconds_per_operation{};
    std::uint64_t checksum{};
};

[[nodiscard]] Measurement finish_measurement(std::chrono::steady_clock::time_point start, std::uint64_t iterations,
                                             std::uint64_t operations, std::uint64_t checksum) {
    const double nanoseconds =
        std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
    return Measurement{
        iterations, operations, nanoseconds / 1'000'000.0, nanoseconds / static_cast<double>(operations), checksum,
    };
}

[[nodiscard]] Measurement bench_character_stats(std::size_t party_size) {
    using namespace bof3;

    const std::uint64_t rounds =
        std::max<std::uint64_t>(1U, kTargetMemberOperations / static_cast<std::uint64_t>(party_size));
    std::array<CharacterStats, kMaxPartySize> party{};
    DeterministicRng rng{kStatsSeed};
    for (std::size_t i = 0; i < party_size; ++i) {
        party[i] = CharacterStats{
            .hp = static_cast<std::int64_t>(100u + rng.next_bounded(500u)),
            .ap = static_cast<std::int64_t>(10u + rng.next_bounded(50u)),
            .strength = static_cast<std::int64_t>(5u + rng.next_bounded(20u)),
            .defense = static_cast<std::int64_t>(4u + rng.next_bounded(20u)),
            .agility = static_cast<std::int64_t>(3u + rng.next_bounded(20u)),
            .intelligence = static_cast<std::int64_t>(2u + rng.next_bounded(20u)),
            .level = static_cast<std::int64_t>(1u + rng.next_bounded(10u)),
            .experience = static_cast<std::int64_t>(rng.next_bounded(1000u)),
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

    std::uint64_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t round = 0; round < rounds; ++round) {
        for (std::size_t i = 0; i < party_size; ++i) {
            auto& stats = party[i];
            const StatGain gain{
                .hp = static_cast<std::int64_t>(1u + rng.next_bounded(64u)),
                .ap = static_cast<std::int64_t>(rng.next_bounded(16u)),
                .strength = static_cast<std::int64_t>(rng.next_bounded(8u)),
                .defense = static_cast<std::int64_t>(rng.next_bounded(8u)),
                .agility = static_cast<std::int64_t>(rng.next_bounded(8u)),
                .intelligence = static_cast<std::int64_t>(rng.next_bounded(8u)),
            };
            const auto experience = static_cast<std::int64_t>(1u + rng.next_bounded(4096u));
            const auto applied_experience = add_experience(stats, experience, caps);
            const auto applied_gain = apply_gain(stats, gain, caps);
            const bool leveled = level_up(stats, gain, caps);

            mix_checksum(checksum, static_cast<std::uint64_t>(applied_experience));
            mix_checksum(checksum, static_cast<std::uint64_t>(applied_gain.hp ^ applied_gain.strength));
            mix_checksum(checksum, static_cast<std::uint64_t>(stats.level));
            mix_checksum(checksum, static_cast<std::uint64_t>(leveled ? 1u : 0u));
        }
    }

    return finish_measurement(start, rounds, rounds * static_cast<std::uint64_t>(party_size), checksum);
}

[[nodiscard]] Measurement bench_turn_order(std::size_t party_size, bool initiative) {
    using bof3::TurnOrder;

    const std::uint64_t members = static_cast<std::uint64_t>(party_size);
    const std::uint64_t rounds = std::max(kMinimumTurnRounds, kTargetTurnPairs / (members * members));
    TurnOrder policy;
    if (initiative) policy.sort_ranks = TurnOrder::initiative_order;

    std::array<TurnOrder::PartyInput, kMaxPartySize> party_inputs{};
    std::array<TurnOrder::EnemyInput, kMaxPartySize> enemy_inputs{};
    std::array<TurnOrder::Rank, kMaxPartySize> ranks{};
    std::array<std::uint16_t, kMaxPartySize> agilities{};

    DeterministicRng rng{kTurnSeed};
    for (std::size_t i = 0; i < party_size; ++i) {
        party_inputs[i] = TurnOrder::PartyInput{
            static_cast<std::uint16_t>(rng.next_bounded(256u)),
            static_cast<std::uint16_t>(100u + rng.next_bounded(400u)),
            static_cast<std::uint8_t>(rng.next_bounded(8u)),
            static_cast<std::uint8_t>(rng.next_bounded(4u)),
        };
        enemy_inputs[i] = TurnOrder::EnemyInput{
            static_cast<std::uint16_t>(rng.next_bounded(256u)),
            static_cast<std::int8_t>(static_cast<std::int32_t>(rng.next_bounded(21u)) - 10),
        };
    }

    std::uint64_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t round = 0; round < rounds; ++round) {
        for (std::size_t i = 0; i < party_size; ++i) {
            auto& party = party_inputs[i];
            party.agility = static_cast<std::uint16_t>(rng.next_bounded(256u));
            party.multiplier = static_cast<std::uint16_t>(100u + rng.next_bounded(400u));
            party.command_type = static_cast<std::uint8_t>(rng.next_bounded(8u));
            party.ability_type = static_cast<std::uint8_t>(rng.next_bounded(4u));

            auto& enemy = enemy_inputs[i];
            enemy.agility = static_cast<std::uint16_t>(rng.next_bounded(256u));
            enemy.roll = static_cast<std::int8_t>(static_cast<std::int32_t>(rng.next_bounded(21u)) - 10);

            const auto status = static_cast<std::uint16_t>(rng.next() & 0xFFFFu);
            const bool present = (rng.next() & 1u) != 0u;
            const auto party_speed = policy.party_speed(party);
            const auto enemy_speed = policy.enemy_speed(enemy);
            const bool party_able = policy.able(TurnOrder::Side::Party, present, status);
            const bool enemy_able = policy.able(TurnOrder::Side::Enemy, present, status);

            ranks[i] = TurnOrder::Rank{party_speed, i};
            agilities[i] = party.agility;
            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint16_t>(party_speed)));
            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint16_t>(enemy_speed)));
            mix_checksum(checksum, static_cast<std::uint64_t>((party_able ? 1u : 0u) | (enemy_able ? 2u : 0u)));
        }

        const auto thresholds =
            policy.preemptive_thresholds(std::span<const std::uint16_t>(agilities.data(), party_size));
        policy.sort_ranks(std::span<TurnOrder::Rank>(ranks.data(), party_size));
        mix_checksum(checksum, static_cast<std::uint64_t>(thresholds.average));
        mix_checksum(checksum, static_cast<std::uint64_t>(thresholds.maximum));
        mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint16_t>(ranks.front().value)));
        mix_checksum(checksum, static_cast<std::uint64_t>(ranks[party_size - 1].index));
    }

    // One operation is a complete turn-order round: speeds, eligibility, thresholds, and rank sort.
    return finish_measurement(start, rounds, rounds, checksum);
}

[[nodiscard]] Measurement bench_battle_damage(std::size_t party_size) {
    using namespace bof3;

    const std::uint64_t rounds =
        std::max<std::uint64_t>(1U, kTargetMemberOperations / static_cast<std::uint64_t>(party_size));
    constexpr std::array<std::uint8_t, 12> divisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    BattleDamage rules;
    DeterministicRng rng{kDamageSeed};

    std::uint64_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t round = 0; round < rounds; ++round) {
        for (std::size_t i = 0; i < party_size; ++i) {
            const std::uint64_t r0 = rng.next();
            const std::uint64_t r1 = rng.next();

            const auto damage = static_cast<std::int32_t>(r0 & 0x3FFFu);
            const auto power = static_cast<std::int32_t>(10u + ((r0 >> 16U) & 0x3FFu));
            const auto defense = static_cast<std::int32_t>((r0 >> 32U) & 0xFFu);
            const auto multiplier = static_cast<std::int32_t>(200u + ((r0 >> 40U) & 0x7Fu));
            const bool skip_reduction = (r0 & (1ULL << 56U)) != 0u;
            const bool demon_weapon = (r0 & (1ULL << 57U)) != 0u;
            const bool demon_target = (r0 & (1ULL << 58U)) != 0u;
            const bool dragon_weapon = (r0 & (1ULL << 59U)) != 0u;
            const bool dragon_target = (r0 & (1ULL << 60U)) != 0u;

            const auto elements = static_cast<std::uint16_t>(r1 & 0x3Fu);
            const auto element_modifier = static_cast<std::int32_t>(50u + ((r1 >> 8U) & 0xFFu));
            const auto holy_rate = static_cast<std::int32_t>(50u + ((r1 >> 16U) & 0xFFu));
            const auto random_low = static_cast<std::int32_t>((r1 >> 24U) & 0xFu);
            const auto threshold = static_cast<std::int32_t>((r1 >> 28U) & 0x7Fu);
            const auto percent_roll = static_cast<std::int32_t>((r1 >> 36U) & 0x7Fu);
            const auto party_defense = static_cast<std::uint32_t>((r1 >> 44U) & 0xFFFFu);
            const auto random_style = static_cast<std::int32_t>((r1 >> 52U) & 0x7u);
            const auto status = static_cast<std::uint16_t>((r1 >> 56U) & 0x7Fu);
            const auto attacker_level = static_cast<std::int32_t>(1u + ((r0 >> 4U) & 0x7Fu));
            const auto spread_percent = static_cast<std::int32_t>(25u + ((r0 >> 12U) & 0x7Fu));
            const auto critical_bonus = static_cast<std::int32_t>((r0 >> 24U) & 0x3Fu);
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
                std::span<const std::uint8_t>(divisors),
                random_style,
                random_low,
            });
            const bool party_hit = rules.party_hit_lands({threshold, percent_roll});
            const bool enemy_hit = rules.enemy_hit_lands({threshold, percent_roll});
            const bool evade = rules.evade_roll(static_cast<std::uint32_t>(r0));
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

            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint32_t>(scaled)));
            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint32_t>(spread)));
            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint32_t>(immune_damage)));
            mix_checksum(checksum, static_cast<std::uint64_t>(static_cast<std::uint32_t>(critical_minimum)));
            mix_checksum(checksum, static_cast<std::uint64_t>((party_hit ? 1u : 0u) | (enemy_hit ? 2u : 0u) |
                                                              (evade ? 4u : 0u) | (status_blocks ? 8u : 0u)));
        }
    }

    return finish_measurement(start, rounds, rounds * static_cast<std::uint64_t>(party_size), checksum);
}

void print_measurement(const char* name, const char* unit, std::size_t party_size, const Measurement& measurement) {
    std::printf("%-18s %5zu %10" PRIu64 " %12" PRIu64 " %10.3f %11.3f %-6s 0x%016" PRIx64 "\n", name, party_size,
                measurement.iterations, measurement.operations, measurement.elapsed_ms,
                measurement.nanoseconds_per_operation, unit, measurement.checksum);
}

} // namespace

int main() {
    std::printf("%-18s %5s %10s %12s %10s %11s %-6s %s\n", "benchmark", "party", "rounds", "operations", "total_ms",
                "ns/op", "unit", "checksum");
    for (const std::size_t party_size : kPartySizes) {
        print_measurement("character_stats", "member", party_size, bench_character_stats(party_size));
        print_measurement("turn_order", "round", party_size, bench_turn_order(party_size, false));
        print_measurement("initiative", "round", party_size, bench_turn_order(party_size, true));
        print_measurement("battle_damage", "member", party_size, bench_battle_damage(party_size));
    }
    return 0;
}
