#include <engine/core/random/rng.hpp>

#include <array>
#include <bit>

namespace core {

namespace {

constexpr u64 kLow32Mask = 0xFFFF'FFFFULL;
constexpr u32 kWord32ShiftBits = 32u;
constexpr u32 kF64MantissaShiftBits = 11u;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53
constexpr u32 kPhiloxRounds = 10u;
constexpr usize kPhiloxWords = Philox4x3210::kCounterWords;
constexpr usize kPhiloxLastIdx = kPhiloxWords - 1u;
constexpr int kChaChaDoubleRounds = 4;
constexpr usize kChaChaQuarterWords = 4u;
constexpr usize kChaChaKeyWords = ChaCha8::kKeyWords;
constexpr usize kChaChaBlockWords = ChaCha8::kBlockWords;
constexpr int kChaChaRot1 = 16;
constexpr int kChaChaRot2 = 12;
constexpr int kChaChaRot3 = 8;
constexpr int kChaChaRot4 = 7;

constexpr std::array<std::array<usize, kChaChaQuarterWords>, kChaChaQuarterWords> kChaChaColumns{{
    {0u, 4u, 8u, 12u},
    {1u, 5u, 9u, 13u},
    {2u, 6u, 10u, 14u},
    {3u, 7u, 11u, 15u},
}};
constexpr std::array<std::array<usize, kChaChaQuarterWords>, kChaChaQuarterWords> kChaChaDiagonals{{
    {0u, 5u, 10u, 15u},
    {1u, 6u, 11u, 12u},
    {2u, 7u, 8u, 13u},
    {3u, 4u, 9u, 14u},
}};

constexpr void ChachaQuarterRound(u32& a, u32& b, u32& c, u32& d) noexcept {
    a += b;
    d = std::rotl(d ^ a, kChaChaRot1);
    c += d;
    b = std::rotl(b ^ c, kChaChaRot2);
    a += b;
    d = std::rotl(d ^ a, kChaChaRot3);
    c += d;
    b = std::rotl(b ^ c, kChaChaRot4);
}

} // namespace

// --- Philox4x32_10 ---

Philox4x3210::Philox4x3210(u64 key) noexcept
    : m_key{static_cast<u32>(key & kLow32Mask), static_cast<u32>(key >> kWord32ShiftBits)} {}

Philox4x3210::Philox4x3210(Key key, Counter counter) noexcept : m_key(key), m_counter(counter) {}

Philox4x3210::Block Philox4x3210::Eval(Counter ctr, Key key) noexcept {
    static constexpr u32 kM0 = 0xD2511F53U;
    static constexpr u32 kM1 = 0xCD9E8D57U;
    static constexpr u32 kW0 = 0x9E3779B9U;
    static constexpr u32 kW1 = 0xBB67AE85U;

    for (u32 round = 0; round < kPhiloxRounds; ++round) {
        const u64 p0 = u64{kM0} * u64{ctr[0]};
        const u64 p1 = u64{kM1} * u64{ctr[2]};

        const u32 hi0 = static_cast<u32>(p0 >> kWord32ShiftBits);
        const u32 lo0 = static_cast<u32>(p0);
        const u32 hi1 = static_cast<u32>(p1 >> kWord32ShiftBits);
        const u32 lo1 = static_cast<u32>(p1);

        ctr = Counter{hi1 ^ ctr[1] ^ key[0], lo1, hi0 ^ ctr[kPhiloxLastIdx] ^ key[1], lo0};
        key[0] += kW0;
        key[1] += kW1;
    }
    return ctr;
}

void Philox4x3210::Seek(u64 counter_lo, u64 counter_hi) noexcept {
    m_counter[0] = static_cast<u32>(counter_lo & kLow32Mask);
    m_counter[1] = static_cast<u32>(counter_lo >> kWord32ShiftBits);
    m_counter[2] = static_cast<u32>(counter_hi & kLow32Mask);
    m_counter[kPhiloxLastIdx] = static_cast<u32>(counter_hi >> kWord32ShiftBits);
    m_word_index = static_cast<u32>(kPhiloxWords);
}

void Philox4x3210::IncrementCounter() noexcept {
    if (++m_counter[0] != 0) return;
    if (++m_counter[1] != 0) return;
    if (++m_counter[2] != 0) return;
    ++m_counter[kPhiloxLastIdx];
}

Philox4x3210::Block Philox4x3210::NextBlock() noexcept {
    const Block out = Eval(m_counter, m_key);
    IncrementCounter();
    m_word_index = static_cast<u32>(kPhiloxWords);
    return out;
}

u32 Philox4x3210::NextU32() noexcept {
    if (m_word_index >= static_cast<u32>(kPhiloxWords)) {
        m_cached = Eval(m_counter, m_key);
        IncrementCounter();
        m_word_index = 0;
    }
    return m_cached[m_word_index++];
}

u64 Philox4x3210::NextU64() noexcept {
    const u64 lo = NextU32();
    const u64 hi = NextU32();
    return lo | (hi << kWord32ShiftBits);
}

// --- ChaCha8 ---

ChaCha8::ChaCha8(u64 seed) noexcept {
    SplitMix64 sm{seed};
    for (usize i = 0; i < kChaChaKeyWords / 2u; ++i) {
        const u64 w = sm.NextU64();
        m_key[i * 2] = static_cast<u32>(w & kLow32Mask);
        m_key[i * 2 + 1] = static_cast<u32>(w >> kWord32ShiftBits);
    }
    const u64 n = sm.NextU64();
    m_nonce[0] = static_cast<u32>(n & kLow32Mask);
    m_nonce[1] = static_cast<u32>(n >> kWord32ShiftBits);
    m_counter = 0;
    m_word_index = static_cast<u32>(kChaChaBlockWords);
}

ChaCha8::ChaCha8(std::array<u32, kKeyWords> key, std::array<u32, 2> nonce, u64 counter) noexcept
    : m_key(key), m_nonce(nonce), m_counter(counter) {}

void ChaCha8::GenerateBlock() noexcept {
    static constexpr std::array<u32, kChaChaQuarterWords> kSigma{
        0x61707865U,
        0x3320646EU,
        0x79622D32U,
        0x6B206574U,
    };

    std::array<u32, kBlockWords> state{};
    for (usize i = 0; i < kSigma.size(); ++i) state[i] = kSigma[i];
    for (usize i = 0; i < kKeyWords; ++i) state[kSigma.size() + i] = m_key[i];
    const usize counter_off = kSigma.size() + kKeyWords;
    state[counter_off] = static_cast<u32>(m_counter & kLow32Mask);
    state[counter_off + 1u] = static_cast<u32>(m_counter >> kWord32ShiftBits);
    state[counter_off + 2u] = m_nonce[0];
    state[counter_off + 2u + 1u] = m_nonce[1];

    std::array<u32, kBlockWords> working = state;
    // 8 rounds = 4 double-rounds (column + diagonal)
    for (int i = 0; i < kChaChaDoubleRounds; ++i) {
        for (const auto& q : kChaChaColumns) {
            ChachaQuarterRound(working[q[0]], working[q[1]], working[q[2]], working[q[kChaChaQuarterWords - 1u]]);
        }
        for (const auto& q : kChaChaDiagonals) {
            ChachaQuarterRound(working[q[0]], working[q[1]], working[q[2]], working[q[kChaChaQuarterWords - 1u]]);
        }
    }

    for (usize i = 0; i < kBlockWords; ++i) {
        m_block[i] = working[i] + state[i];
    }
}

u32 ChaCha8::NextU32() noexcept {
    if (m_word_index >= static_cast<u32>(kBlockWords)) {
        GenerateBlock();
        ++m_counter;
        m_word_index = 0;
    }
    return m_block[m_word_index++];
}

u64 ChaCha8::NextU64() noexcept {
    const u64 lo = NextU32();
    const u64 hi = NextU32();
    return lo | (hi << kWord32ShiftBits);
}

f64 ChaCha8::NextF64() noexcept {
    return static_cast<f64>(NextU64() >> kF64MantissaShiftBits) * kF64UnitScale;
}

ChaCha8::State ChaCha8::SaveState() const noexcept {
    return State{m_key, m_nonce, m_counter, m_word_index};
}

void ChaCha8::RestoreState(const State& state) noexcept {
    constexpr auto kBlockWordCount = static_cast<u32>(kBlockWords);
    m_key = state.key;
    m_nonce = state.nonce;
    m_counter = state.counter;
    m_word_index = state.word_index > kBlockWordCount ? kBlockWordCount : state.word_index;
    if (m_word_index < kBlockWordCount && m_counter > 0) {
        // Regenerate the block that corresponds to (counter_ - 1)
        const u64 saved_counter = m_counter;
        m_counter = saved_counter - 1;
        GenerateBlock();
        m_counter = saved_counter;
    }
}

} // namespace core
