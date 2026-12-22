#include <engine/base/rng.hpp>

#include <array>
#include <bit>

namespace core {

namespace {

constexpr u64 kLow32Mask = 0xFFFF'FFFFULL;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53

constexpr void ChachaQuarterRound(u32& a, u32& b, u32& c, u32& d) noexcept {
    a += b;
    d = std::rotl(d ^ a, 16);
    c += d;
    b = std::rotl(b ^ c, 12);
    a += b;
    d = std::rotl(d ^ a, 8);
    c += d;
    b = std::rotl(b ^ c, 7);
}

} // namespace

// --- Philox4x32_10 ---

Philox4x3210::Philox4x3210(u64 key) noexcept
    : m_key{static_cast<u32>(key & kLow32Mask), static_cast<u32>(key >> 32u)} {}

Philox4x3210::Philox4x3210(Key key, Counter counter) noexcept : m_key(key), m_counter(counter) {}

Philox4x3210::Block Philox4x3210::Eval(Counter ctr, Key key) noexcept {
    static constexpr u32 kM0 = 0xD2511F53U;
    static constexpr u32 kM1 = 0xCD9E8D57U;
    static constexpr u32 kW0 = 0x9E3779B9U;
    static constexpr u32 kW1 = 0xBB67AE85U;

    for (u32 round = 0; round < 10; ++round) {
        const u64 p0 = u64{kM0} * u64{ctr[0]};
        const u64 p1 = u64{kM1} * u64{ctr[2]};

        const u32 hi0 = static_cast<u32>(p0 >> 32u);
        const u32 lo0 = static_cast<u32>(p0);
        const u32 hi1 = static_cast<u32>(p1 >> 32u);
        const u32 lo1 = static_cast<u32>(p1);

        ctr = Counter{hi1 ^ ctr[1] ^ key[0], lo1, hi0 ^ ctr[3] ^ key[1], lo0};
        key[0] += kW0;
        key[1] += kW1;
    }
    return ctr;
}

void Philox4x3210::Seek(u64 counter_lo, u64 counter_hi) noexcept {
    m_counter[0] = static_cast<u32>(counter_lo & kLow32Mask);
    m_counter[1] = static_cast<u32>(counter_lo >> 32u);
    m_counter[2] = static_cast<u32>(counter_hi & kLow32Mask);
    m_counter[3] = static_cast<u32>(counter_hi >> 32u);
    m_word_index = 4;
}

void Philox4x3210::IncrementCounter() noexcept {
    if (++m_counter[0] != 0) return;
    if (++m_counter[1] != 0) return;
    if (++m_counter[2] != 0) return;
    ++m_counter[3];
}

Philox4x3210::Block Philox4x3210::NextBlock() noexcept {
    const Block out = Eval(m_counter, m_key);
    IncrementCounter();
    m_word_index = 4;
    return out;
}

u32 Philox4x3210::NextU32() noexcept {
    if (m_word_index >= 4) {
        m_cached = Eval(m_counter, m_key);
        IncrementCounter();
        m_word_index = 0;
    }
    return m_cached[m_word_index++];
}

u64 Philox4x3210::NextU64() noexcept {
    const u64 lo = NextU32();
    const u64 hi = NextU32();
    return lo | (hi << 32u);
}

// --- ChaCha8 ---

ChaCha8::ChaCha8(u64 seed) noexcept {
    SplitMix64 sm{seed};
    for (usize i = 0; i < 4; ++i) {
        const u64 w = sm.NextU64();
        m_key[i * 2] = static_cast<u32>(w & kLow32Mask);
        m_key[i * 2 + 1] = static_cast<u32>(w >> 32u);
    }
    const u64 n = sm.NextU64();
    m_nonce[0] = static_cast<u32>(n & kLow32Mask);
    m_nonce[1] = static_cast<u32>(n >> 32u);
    m_counter = 0;
    m_word_index = 16;
}

ChaCha8::ChaCha8(std::array<u32, 8> key, std::array<u32, 2> nonce, u64 counter) noexcept
    : m_key(key), m_nonce(nonce), m_counter(counter) {}

void ChaCha8::GenerateBlock() noexcept {
    static constexpr std::array<u32, 4> kSigma{
        0x61707865U,
        0x3320646EU,
        0x79622D32U,
        0x6B206574U,
    };

    std::array<u32, 16> state{
        kSigma[0],
        kSigma[1],
        kSigma[2],
        kSigma[3],
        m_key[0],
        m_key[1],
        m_key[2],
        m_key[3],
        m_key[4],
        m_key[5],
        m_key[6],
        m_key[7],
        static_cast<u32>(m_counter & kLow32Mask),
        static_cast<u32>(m_counter >> 32u),
        m_nonce[0],
        m_nonce[1],
    };

    std::array<u32, 16> working = state;
    // 8 rounds = 4 double-rounds (column + diagonal)
    for (int i = 0; i < 4; ++i) {
        ChachaQuarterRound(working[0], working[4], working[8], working[12]);
        ChachaQuarterRound(working[1], working[5], working[9], working[13]);
        ChachaQuarterRound(working[2], working[6], working[10], working[14]);
        ChachaQuarterRound(working[3], working[7], working[11], working[15]);

        ChachaQuarterRound(working[0], working[5], working[10], working[15]);
        ChachaQuarterRound(working[1], working[6], working[11], working[12]);
        ChachaQuarterRound(working[2], working[7], working[8], working[13]);
        ChachaQuarterRound(working[3], working[4], working[9], working[14]);
    }

    for (usize i = 0; i < 16; ++i) {
        m_block[i] = working[i] + state[i];
    }
}

u32 ChaCha8::NextU32() noexcept {
    if (m_word_index >= 16) {
        GenerateBlock();
        ++m_counter;
        m_word_index = 0;
    }
    return m_block[m_word_index++];
}

u64 ChaCha8::NextU64() noexcept {
    const u64 lo = NextU32();
    const u64 hi = NextU32();
    return lo | (hi << 32u);
}

f64 ChaCha8::NextF64() noexcept {
    return static_cast<f64>(NextU64() >> 11u) * kF64UnitScale;
}

ChaCha8::State ChaCha8::SaveState() const noexcept {
    return State{m_key, m_nonce, m_counter, m_word_index};
}

void ChaCha8::RestoreState(const State& state) noexcept {
    m_key = state.key;
    m_nonce = state.nonce;
    m_counter = state.counter;
    m_word_index = state.word_index > 16 ? 16 : state.word_index;
    if (m_word_index < 16 && m_counter > 0) {
        // Regenerate the block that corresponds to (counter_ - 1)
        const u64 saved_counter = m_counter;
        m_counter = saved_counter - 1;
        GenerateBlock();
        m_counter = saved_counter;
    }
}

} // namespace core
