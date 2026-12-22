#include <engine/base/rng.hpp>

#include <array>
#include <bit>

namespace core {

namespace {

constexpr u64 kLow32Mask = 0xFFFF'FFFFULL;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53

constexpr void chacha_quarter_round(u32& a, u32& b, u32& c, u32& d) noexcept {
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

Philox4x32_10::Philox4x32_10(u64 key) noexcept
    : key_{static_cast<u32>(key & kLow32Mask), static_cast<u32>(key >> 32u)} {}

Philox4x32_10::Philox4x32_10(Key key, Counter counter) noexcept : key_(key), counter_(counter) {}

Philox4x32_10::Block Philox4x32_10::eval(Counter ctr, Key key) noexcept {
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

void Philox4x32_10::seek(u64 counter_lo, u64 counter_hi) noexcept {
    counter_[0] = static_cast<u32>(counter_lo & kLow32Mask);
    counter_[1] = static_cast<u32>(counter_lo >> 32u);
    counter_[2] = static_cast<u32>(counter_hi & kLow32Mask);
    counter_[3] = static_cast<u32>(counter_hi >> 32u);
    word_index_ = 4;
}

void Philox4x32_10::increment_counter() noexcept {
    if (++counter_[0] != 0) return;
    if (++counter_[1] != 0) return;
    if (++counter_[2] != 0) return;
    ++counter_[3];
}

Philox4x32_10::Block Philox4x32_10::next_block() noexcept {
    const Block out = eval(counter_, key_);
    increment_counter();
    word_index_ = 4;
    return out;
}

u32 Philox4x32_10::next_u32() noexcept {
    if (word_index_ >= 4) {
        cached_ = eval(counter_, key_);
        increment_counter();
        word_index_ = 0;
    }
    return cached_[word_index_++];
}

u64 Philox4x32_10::next_u64() noexcept {
    const u64 lo = next_u32();
    const u64 hi = next_u32();
    return lo | (hi << 32u);
}

// --- ChaCha8 ---

ChaCha8::ChaCha8(u64 seed) noexcept {
    SplitMix64 sm{seed};
    for (usize i = 0; i < 4; ++i) {
        const u64 w = sm.next_u64();
        key_[i * 2] = static_cast<u32>(w & kLow32Mask);
        key_[i * 2 + 1] = static_cast<u32>(w >> 32u);
    }
    const u64 n = sm.next_u64();
    nonce_[0] = static_cast<u32>(n & kLow32Mask);
    nonce_[1] = static_cast<u32>(n >> 32u);
    counter_ = 0;
    word_index_ = 16;
}

ChaCha8::ChaCha8(std::array<u32, 8> key, std::array<u32, 2> nonce, u64 counter) noexcept
    : key_(key), nonce_(nonce), counter_(counter) {}

void ChaCha8::generate_block() noexcept {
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
        key_[0],
        key_[1],
        key_[2],
        key_[3],
        key_[4],
        key_[5],
        key_[6],
        key_[7],
        static_cast<u32>(counter_ & kLow32Mask),
        static_cast<u32>(counter_ >> 32u),
        nonce_[0],
        nonce_[1],
    };

    std::array<u32, 16> working = state;
    // 8 rounds = 4 double-rounds (column + diagonal)
    for (int i = 0; i < 4; ++i) {
        chacha_quarter_round(working[0], working[4], working[8], working[12]);
        chacha_quarter_round(working[1], working[5], working[9], working[13]);
        chacha_quarter_round(working[2], working[6], working[10], working[14]);
        chacha_quarter_round(working[3], working[7], working[11], working[15]);

        chacha_quarter_round(working[0], working[5], working[10], working[15]);
        chacha_quarter_round(working[1], working[6], working[11], working[12]);
        chacha_quarter_round(working[2], working[7], working[8], working[13]);
        chacha_quarter_round(working[3], working[4], working[9], working[14]);
    }

    for (usize i = 0; i < 16; ++i) {
        block_[i] = working[i] + state[i];
    }
}

u32 ChaCha8::next_u32() noexcept {
    if (word_index_ >= 16) {
        generate_block();
        ++counter_;
        word_index_ = 0;
    }
    return block_[word_index_++];
}

u64 ChaCha8::next_u64() noexcept {
    const u64 lo = next_u32();
    const u64 hi = next_u32();
    return lo | (hi << 32u);
}

f64 ChaCha8::next_f64() noexcept {
    return static_cast<f64>(next_u64() >> 11u) * kF64UnitScale;
}

ChaCha8::State ChaCha8::save_state() const noexcept {
    return State{key_, nonce_, counter_, word_index_};
}

void ChaCha8::restore_state(const State& state) noexcept {
    key_ = state.key;
    nonce_ = state.nonce;
    counter_ = state.counter;
    word_index_ = state.word_index > 16 ? 16 : state.word_index;
    if (word_index_ < 16 && counter_ > 0) {
        // Regenerate the block that corresponds to (counter_ - 1)
        const u64 saved_counter = counter_;
        counter_ = saved_counter - 1;
        generate_block();
        counter_ = saved_counter;
    }
}

} // namespace core
