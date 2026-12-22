#pragma once

// Deterministic multi-stream PRNG suite:
//   - SplitMix64          : seeding & stream-derivation mixer
//   - Xoshiro256PlusPlus  : Blackman & Vigna 64-bit PRNG with O(1) 2^128 jump(),
//                           domain-separated split_stream(), and 256-bit state serialization
//   - Philox4x32_10       : counter-based parallel deterministic PRNG
//   - ChaCha8             : 8-round ChaCha stream PRNG with save/restore state
//   - RNGHub              : named deterministic stream isolator derived from a master seed

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <utility>
#include <vector>

namespace core {

namespace detail {
inline constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
inline constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
inline constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
} // namespace detail

class SplitMix64 {
public:
    constexpr explicit SplitMix64(u64 seed = 0) noexcept : m_state(seed) {}

    [[nodiscard]] constexpr u64 NextU64() noexcept {
        u64 z = (m_state += detail::kSplitMixIncrement);
        z = (z ^ (z >> 30u)) * detail::kSplitMixMul1;
        z = (z ^ (z >> 27u)) * detail::kSplitMixMul2;
        return z ^ (z >> 31u);
    }

    [[nodiscard]] constexpr u64 State() const noexcept { return m_state; }

private:
    u64 m_state = 0;
};

class Xoshiro256PlusPlus {
public:
    using State = std::array<u64, 4>;
    static constexpr usize kStateBytes = 32;
    using SerializedState = std::array<byte, kStateBytes>;

    explicit Xoshiro256PlusPlus(u64 seed = 0) noexcept;
    explicit Xoshiro256PlusPlus(State state) noexcept;

    [[nodiscard]] u64 NextU64() noexcept;
    [[nodiscard]] u32 NextU32() noexcept;
    [[nodiscard]] f64 NextF64() noexcept;
    [[nodiscard]] f32 NextF32() noexcept;
    [[nodiscard]] u64 Range(u64 min_inclusive, u64 max_inclusive) noexcept;

    // O(1) jump: advances state by 2^128 steps for non-overlapping parallel substreams.
    void Jump() noexcept;
    // O(1) long jump: advances state by 2^192 steps.
    void LongJump() noexcept;

    // O(1) domain-separated substream derived from this 256-bit state and `domain_id`
    // without mutating the parent stream.
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(StrID domain_id) const noexcept;

    [[nodiscard]] State GetState() const noexcept { return m_s; }
    void SetState(State state) noexcept;

    // Canonical little-endian 256-bit (32-byte) state serialization for snapshots & replays.
    [[nodiscard]] SerializedState SerializeState() const noexcept;
    [[nodiscard]] bool DeserializeState(ByteSpan bytes) noexcept;
    [[nodiscard]] static Opt<Xoshiro256PlusPlus> FromBytes(ByteSpan bytes) noexcept;

private:
    State m_s{};
};

class Philox4x3210 {
public:
    using Counter = std::array<u32, 4>;
    using Key = std::array<u32, 2>;
    using Block = std::array<u32, 4>;

    explicit Philox4x3210(u64 key = 0) noexcept;
    explicit Philox4x3210(Key key, Counter counter = {}) noexcept;

    [[nodiscard]] static Block Eval(Counter ctr, Key key) noexcept;

    void Seek(u64 counter_lo, u64 counter_hi = 0) noexcept;
    [[nodiscard]] Counter GetCounter() const noexcept { return m_counter; }
    [[nodiscard]] Key GetKey() const noexcept { return m_key; }

    [[nodiscard]] Block NextBlock() noexcept;
    [[nodiscard]] u32 NextU32() noexcept;
    [[nodiscard]] u64 NextU64() noexcept;

private:
    void IncrementCounter() noexcept;

    Key m_key{};
    Counter m_counter{};
    Block m_cached{};
    u32 m_word_index = 4;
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

    [[nodiscard]] u32 NextU32() noexcept;
    [[nodiscard]] u64 NextU64() noexcept;
    [[nodiscard]] f64 NextF64() noexcept;

    [[nodiscard]] State SaveState() const noexcept;
    void RestoreState(const State& state) noexcept;

private:
    void GenerateBlock() noexcept;

    std::array<u32, 8> m_key{};
    std::array<u32, 2> m_nonce{};
    u64 m_counter = 0;
    std::array<u32, 16> m_block{};
    u32 m_word_index = 16;
};

// Isolates deterministic named RNG streams derived from a single master seed via SplitMix64.
class RNGHub {
public:
    static inline constexpr StrID kStreamBattle = "battle"_id;
    static inline constexpr StrID kStreamEncounter = "encounter"_id;
    static inline constexpr StrID kStreamDrops = "drops"_id;
    static inline constexpr StrID kStreamAi = "ai"_id;
    static inline constexpr StrID kStreamMinigame = "minigame"_id;
    static inline constexpr StrID kStreamFxCosmetic = "fx_cosmetic"_id;

    explicit RNGHub(u64 master_seed = 0);

    void Reseed(u64 master_seed);
    [[nodiscard]] u64 MasterSeed() const noexcept { return m_master_seed; }

    [[nodiscard]] Xoshiro256PlusPlus& Battle() { return Stream(kStreamBattle); }
    [[nodiscard]] Xoshiro256PlusPlus& Encounter() { return Stream(kStreamEncounter); }
    [[nodiscard]] Xoshiro256PlusPlus& Drops() { return Stream(kStreamDrops); }
    [[nodiscard]] Xoshiro256PlusPlus& Ai() { return Stream(kStreamAi); }
    [[nodiscard]] Xoshiro256PlusPlus& Minigame() { return Stream(kStreamMinigame); }
    [[nodiscard]] Xoshiro256PlusPlus& FxCosmetic() { return Stream(kStreamFxCosmetic); }

    using StreamEntry = std::pair<StrID, Xoshiro256PlusPlus::SerializedState>;

    [[nodiscard]] Xoshiro256PlusPlus& Stream(StrID id);
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(StrID domain_id) const noexcept;
    [[nodiscard]] static u64 DeriveStreamSeed(u64 master_seed, StrID id) noexcept;
    // Canonical deterministic stream serialization (sorted by StrID::hash) for save/reload.
    [[nodiscard]] std::vector<StreamEntry> SerializeStreams() const;
    [[nodiscard]] bool DeserializeStreams(u64 master_seed, Span<const StreamEntry> entries);

private:
    u64 m_master_seed = 0;
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> m_streams;
};

} // namespace core
