#pragma once

// Deterministic multi-stream PRNG suite:
//   - SplitMix64          : seeding & stream-derivation mixer
//   - Xoshiro256PlusPlus  : Blackman & Vigna 64-bit PRNG with O(1) 2^128 jump(),
//                           domain-separated split_stream(), and 256-bit state serialization
//   - Philox4x32_10       : counter-based parallel deterministic PRNG
//   - ChaCha8             : 8-round ChaCha stream PRNG with save/restore state
//   - RngHub              : named deterministic stream isolator derived from a master seed

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <utility>
#include <vector>

namespace engine::core {

using namespace engine::types;

namespace detail {
inline constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
inline constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
inline constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
} // namespace detail

class SplitMix64 {
public:
    constexpr explicit SplitMix64(u64 seed = 0) noexcept : state_(seed) {}

    [[nodiscard]] constexpr u64 next_u64() noexcept {
        u64 z = (state_ += detail::kSplitMixIncrement);
        z = (z ^ (z >> 30u)) * detail::kSplitMixMul1;
        z = (z ^ (z >> 27u)) * detail::kSplitMixMul2;
        return z ^ (z >> 31u);
    }

    [[nodiscard]] constexpr u64 state() const noexcept { return state_; }

private:
    u64 state_ = 0;
};

class Xoshiro256PlusPlus {
public:
    using State = std::array<u64, 4>;
    static constexpr usize kStateBytes = 32;
    using SerializedState = std::array<byte, kStateBytes>;

    explicit Xoshiro256PlusPlus(u64 seed = 0) noexcept;
    explicit Xoshiro256PlusPlus(State state) noexcept;

    [[nodiscard]] u64 next_u64() noexcept;
    [[nodiscard]] u32 next_u32() noexcept;
    [[nodiscard]] f64 next_f64() noexcept;
    [[nodiscard]] f32 next_f32() noexcept;
    [[nodiscard]] u64 range(u64 min_inclusive, u64 max_inclusive) noexcept;

    // O(1) jump: advances state by 2^128 steps for non-overlapping parallel substreams.
    void jump() noexcept;
    // O(1) long jump: advances state by 2^192 steps.
    void long_jump() noexcept;

    // O(1) domain-separated substream derived from this 256-bit state and `domain_id`
    // without mutating the parent stream.
    [[nodiscard]] Xoshiro256PlusPlus split_stream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus split_stream(StrId domain_id) const noexcept;

    [[nodiscard]] State state() const noexcept { return s_; }
    void set_state(State state) noexcept;

    // Canonical little-endian 256-bit (32-byte) state serialization for snapshots & replays.
    [[nodiscard]] SerializedState serialize_state() const noexcept;
    [[nodiscard]] bool deserialize_state(ByteSpan bytes) noexcept;
    [[nodiscard]] static Opt<Xoshiro256PlusPlus> from_bytes(ByteSpan bytes) noexcept;

private:
    State s_{};
};

class Philox4x32_10 {
public:
    using Counter = std::array<u32, 4>;
    using Key = std::array<u32, 2>;
    using Block = std::array<u32, 4>;

    explicit Philox4x32_10(u64 key = 0) noexcept;
    explicit Philox4x32_10(Key key, Counter counter = {}) noexcept;

    [[nodiscard]] static Block eval(Counter ctr, Key key) noexcept;

    void seek(u64 counter_lo, u64 counter_hi = 0) noexcept;
    [[nodiscard]] Counter counter() const noexcept { return counter_; }
    [[nodiscard]] Key key() const noexcept { return key_; }

    [[nodiscard]] Block next_block() noexcept;
    [[nodiscard]] u32 next_u32() noexcept;
    [[nodiscard]] u64 next_u64() noexcept;

private:
    void increment_counter() noexcept;

    Key key_{};
    Counter counter_{};
    Block cached_{};
    u32 word_index_ = 4;
};

class ChaCha8 {
public:
    struct State {
        std::array<u32, 8> key{};
        std::array<u32, 2> nonce{};
        u64 counter = 0;
        u32 word_index = 16;

        constexpr auto operator<=>(const State&) const noexcept = default;
    };

    explicit ChaCha8(u64 seed = 0) noexcept;
    explicit ChaCha8(std::array<u32, 8> key, std::array<u32, 2> nonce = {}, u64 counter = 0) noexcept;

    [[nodiscard]] u32 next_u32() noexcept;
    [[nodiscard]] u64 next_u64() noexcept;
    [[nodiscard]] f64 next_f64() noexcept;

    [[nodiscard]] State save_state() const noexcept;
    void restore_state(const State& state) noexcept;

private:
    void generate_block() noexcept;

    std::array<u32, 8> key_{};
    std::array<u32, 2> nonce_{};
    u64 counter_ = 0;
    std::array<u32, 16> block_{};
    u32 word_index_ = 16;
};

// Isolates deterministic named RNG streams derived from a single master seed via SplitMix64.
class RngHub {
public:
    static inline constexpr StrId kStreamBattle = "battle"_id;
    static inline constexpr StrId kStreamEncounter = "encounter"_id;
    static inline constexpr StrId kStreamDrops = "drops"_id;
    static inline constexpr StrId kStreamAi = "ai"_id;
    static inline constexpr StrId kStreamMinigame = "minigame"_id;
    static inline constexpr StrId kStreamFxCosmetic = "fx_cosmetic"_id;

    explicit RngHub(u64 master_seed = 0);

    void reseed(u64 master_seed);
    [[nodiscard]] u64 master_seed() const noexcept { return master_seed_; }

    [[nodiscard]] Xoshiro256PlusPlus& battle() { return stream(kStreamBattle); }
    [[nodiscard]] Xoshiro256PlusPlus& encounter() { return stream(kStreamEncounter); }
    [[nodiscard]] Xoshiro256PlusPlus& drops() { return stream(kStreamDrops); }
    [[nodiscard]] Xoshiro256PlusPlus& ai() { return stream(kStreamAi); }
    [[nodiscard]] Xoshiro256PlusPlus& minigame() { return stream(kStreamMinigame); }
    [[nodiscard]] Xoshiro256PlusPlus& fx_cosmetic() { return stream(kStreamFxCosmetic); }

    using StreamEntry = std::pair<StrId, Xoshiro256PlusPlus::SerializedState>;

    [[nodiscard]] Xoshiro256PlusPlus& stream(StrId id);
    [[nodiscard]] Xoshiro256PlusPlus split_stream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus split_stream(StrId domain_id) const noexcept;
    [[nodiscard]] static u64 derive_stream_seed(u64 master_seed, StrId id) noexcept;
    // Canonical deterministic stream serialization (sorted by StrId::hash) for save/reload.
    [[nodiscard]] std::vector<StreamEntry> serialize_streams() const;
    [[nodiscard]] bool deserialize_streams(u64 master_seed, Span<const StreamEntry> entries);

private:
    u64 master_seed_ = 0;
    ankerl::unordered_dense::segmented_map<StrId, Xoshiro256PlusPlus> streams_;
};

} // namespace engine::core
