#pragma once

// Deterministic multi-stream PRNG suite:
//   - SplitMix64          : seeding & stream-derivation mixer
//   - Xoshiro256PlusPlus  : Blackman & Vigna 64-bit PRNG with O(1) 2^128 jump(),
//                           domain-separated split_stream(), and 256-bit state serialization
//   - Philox4x32_10       : counter-based parallel deterministic PRNG
//   - ChaCha8             : 8-round ChaCha stream PRNG with save/restore state
//   - RNGHub              : named deterministic stream isolator derived from a master seed

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <bit>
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

    constexpr Xoshiro256PlusPlus() noexcept : Xoshiro256PlusPlus(u64{0}) {}

    constexpr explicit Xoshiro256PlusPlus(u64 seed) noexcept {
        SplitMix64 sm{seed};
        for (u64& lane : m_s) lane = sm.NextU64();
        if ((m_s[0] | m_s[1] | m_s[2] | m_s[3]) == 0u) m_s[0] = detail::kSplitMixIncrement;
    }

    constexpr explicit Xoshiro256PlusPlus(State state) noexcept : m_s(state) {
        if ((m_s[0] | m_s[1] | m_s[2] | m_s[3]) == 0u) m_s[0] = detail::kSplitMixIncrement;
    }

    [[nodiscard]] constexpr u64 NextU64() noexcept {
        const u64 result = std::rotl(m_s[0] + m_s[3], 23) + m_s[0];
        const u64 t = m_s[1] << 17u;
        m_s[2] ^= m_s[0];
        m_s[3] ^= m_s[1];
        m_s[1] ^= m_s[2];
        m_s[0] ^= m_s[3];
        m_s[2] ^= t;
        m_s[3] = std::rotl(m_s[3], 45);
        return result;
    }

    [[nodiscard]] constexpr u32 NextU32() noexcept { return static_cast<u32>(NextU64() >> 32u); }
    [[nodiscard]] constexpr f64 NextF64() noexcept {
        return static_cast<f64>(NextU64() >> 11u) * (1.0 / 9007199254740992.0);
    }
    [[nodiscard]] constexpr f32 NextF32() noexcept { return static_cast<f32>(NextU64() >> 40u) * (1.0f / 16777216.0f); }

    [[nodiscard]] constexpr u64 Range(u64 min_inclusive, u64 max_inclusive) noexcept {
        if (min_inclusive >= max_inclusive) return min_inclusive;
        const u64 span = max_inclusive - min_inclusive;
        if (span == ~u64{0}) return NextU64();
        const u64 bound = span + 1u;
        const u64 threshold = (u64{0} - bound) % bound;
        for (;;) {
            const u64 r = NextU64();
            if (r >= threshold) return min_inclusive + (r % bound);
        }
    }

    // O(1) jump: advances state by 2^128 steps for non-overlapping parallel substreams.
    void Jump() noexcept;
    // O(1) long jump: advances state by 2^192 steps.
    void LongJump() noexcept;

    // O(1) domain-separated substream derived from this 256-bit state and `domain_id`
    // without mutating the parent stream.
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(StrID domain_id) const noexcept;

    [[nodiscard]] constexpr State GetState() const noexcept { return m_s; }
    constexpr void SetState(State state) noexcept {
        m_s = state;
        if ((m_s[0] | m_s[1] | m_s[2] | m_s[3]) == 0u) m_s[0] = detail::kSplitMixIncrement;
    }

    // Canonical little-endian 256-bit (32-byte) state serialization for snapshots & replays.
    [[nodiscard]] SerializedState SerializeState() const noexcept;
    [[nodiscard]] bool DeserializeState(ByteSpan bytes) noexcept;
    [[nodiscard]] static Opt<Xoshiro256PlusPlus> FromBytes(ByteSpan bytes) noexcept;

private:
    State m_s{};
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

    [[nodiscard]] Xoshiro256PlusPlus& Battle() noexcept { return m_builtin[0]; }
    [[nodiscard]] Xoshiro256PlusPlus& Encounter() noexcept { return m_builtin[1]; }
    [[nodiscard]] Xoshiro256PlusPlus& Drops() noexcept { return m_builtin[2]; }
    [[nodiscard]] Xoshiro256PlusPlus& Ai() noexcept { return m_builtin[3]; }
    [[nodiscard]] Xoshiro256PlusPlus& Minigame() noexcept { return m_builtin[4]; }
    [[nodiscard]] Xoshiro256PlusPlus& FxCosmetic() noexcept { return m_builtin[5]; }

    using StreamEntry = std::pair<StrID, Xoshiro256PlusPlus::SerializedState>;

    [[nodiscard]] Xoshiro256PlusPlus& Stream(StrID id);
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(u64 domain_id) const noexcept;
    [[nodiscard]] Xoshiro256PlusPlus SplitStream(StrID domain_id) const noexcept;
    [[nodiscard]] static u64 DeriveStreamSeed(u64 master_seed, StrID id) noexcept;
    // Canonical deterministic stream serialization (sorted by StrID::hash) for save/reload.
    [[nodiscard]] std::vector<StreamEntry> SerializeStreams() const;
    [[nodiscard]] bool DeserializeStreams(u64 master_seed, Span<const StreamEntry> entries);

private:
    static constexpr usize kBuiltinStreamCount = 6u;
    struct Impl;
    u64 m_master_seed = 0;
    std::array<Xoshiro256PlusPlus, kBuiltinStreamCount> m_builtin{};
    HeapBox<Impl> m_impl;
};

} // namespace core
