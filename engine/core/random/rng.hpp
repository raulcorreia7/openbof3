#pragma once

// Deterministic multi-stream PRNG suite:
//   - SplitMix64          : seeding & stream-derivation mixer
//   - Xoshiro256PlusPlus  : Blackman & Vigna 64-bit PRNG with O(1) 2^128 jump(),
//                           domain-separated split_stream(), and 256-bit state serialization
//   - Philox4x32_10       : counter-based parallel deterministic PRNG
//   - ChaCha8             : 8-round ChaCha stream PRNG with save/restore state
//   - RNGHub              : named deterministic stream isolator derived from a master seed

#include <engine/core/math.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <utility>
#include <vector>

namespace core {} // namespace core

namespace core::detail {
inline constexpr u64 kSplitMixIncrement = 0x9E3779B97F4A7C15ULL;
inline constexpr u64 kSplitMixMul1 = 0xBF58476D1CE4E5B9ULL;
inline constexpr u64 kSplitMixMul2 = 0x94D049BB133111EBULL;
inline constexpr u32 kSplitMixShift1 = 30u;
inline constexpr u32 kSplitMixShift2 = 27u;
inline constexpr u32 kSplitMixShift3 = 31u;
} // namespace core::detail

namespace core {

class SplitMix64 {
public:
    constexpr explicit SplitMix64(u64 seed = 0) noexcept : m_state(seed) {}

    [[nodiscard]] constexpr u64 NextU64() noexcept {
        u64 z = (m_state += detail::kSplitMixIncrement);
        z = (z ^ (z >> detail::kSplitMixShift1)) * detail::kSplitMixMul1;
        z = (z ^ (z >> detail::kSplitMixShift2)) * detail::kSplitMixMul2;
        return z ^ (z >> detail::kSplitMixShift3);
    }

    [[nodiscard]] constexpr u64 State() const noexcept { return m_state; }

private:
    u64 m_state = 0;
};

class Xoshiro256PlusPlus {
public:
    static constexpr usize kStateWords = 4u;
    using State = std::array<u64, kStateWords>;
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
    static constexpr usize kCounterWords = 4u;
    using Counter = std::array<u32, kCounterWords>;
    using Key = std::array<u32, 2>;
    using Block = std::array<u32, kCounterWords>;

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
    u32 m_word_index = static_cast<u32>(kCounterWords);
};

class ChaCha8 {
public:
    static constexpr usize kKeyWords = 8u;
    static constexpr usize kBlockWords = 16u;

    struct State {
        std::array<u32, kKeyWords> key{};
        std::array<u32, 2> nonce{};
        u64 counter = 0;
        u32 word_index = static_cast<u32>(kBlockWords);

        constexpr auto operator<=>(const State&) const noexcept = default;
    };

    explicit ChaCha8(u64 seed = 0) noexcept;
    explicit ChaCha8(std::array<u32, kKeyWords> key, std::array<u32, 2> nonce = {}, u64 counter = 0) noexcept;

    [[nodiscard]] u32 NextU32() noexcept;
    [[nodiscard]] u64 NextU64() noexcept;
    [[nodiscard]] f64 NextF64() noexcept;

    [[nodiscard]] State SaveState() const noexcept;
    void RestoreState(const State& state) noexcept;

private:
    void GenerateBlock() noexcept;

    std::array<u32, kKeyWords> m_key{};
    std::array<u32, 2> m_nonce{};
    u64 m_counter = 0;
    std::array<u32, kBlockWords> m_block{};
    u32 m_word_index = static_cast<u32>(kBlockWords);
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
    ~RNGHub();

    RNGHub(const RNGHub&) = delete;
    RNGHub& operator=(const RNGHub&) = delete;
    RNGHub(RNGHub&&) noexcept;
    RNGHub& operator=(RNGHub&&) noexcept;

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
    struct Impl;
    u64 m_master_seed = 0;
    HeapBox<Impl> m_impl;
};

} // namespace core
