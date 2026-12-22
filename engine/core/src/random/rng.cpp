#include <engine/core/rng.hpp>
#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <bit>
#include <utility>

namespace engine::core {

namespace {

constexpr u64 kNonZeroFallbackLane = detail::kSplitMixIncrement;
constexpr u64 kDomainMixSalt = 0xA0761D6478BD642FULL;
constexpr u64 kLow32Mask = 0xFFFF'FFFFULL;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53
constexpr f32 kF32UnitScale = 1.0f / 16777216.0f;       // 2^-24

[[nodiscard]] constexpr bool is_all_zero(const Xoshiro256PlusPlus::State& s) noexcept {
    return (s[0] | s[1] | s[2] | s[3]) == 0;
}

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

// --- Xoshiro256PlusPlus ---

Xoshiro256PlusPlus::Xoshiro256PlusPlus(u64 seed) noexcept {
    SplitMix64 sm{seed};
    for (u64& lane : s_) {
        lane = sm.next_u64();
    }
    if (is_all_zero(s_)) {
        s_[0] = kNonZeroFallbackLane;
    }
}

Xoshiro256PlusPlus::Xoshiro256PlusPlus(State state) noexcept : s_(state) {
    if (is_all_zero(s_)) {
        s_[0] = kNonZeroFallbackLane;
    }
}

u64 Xoshiro256PlusPlus::next_u64() noexcept {
    const u64 result = std::rotl(s_[0] + s_[3], 23) + s_[0];
    const u64 t = s_[1] << 17u;

    s_[2] ^= s_[0];
    s_[3] ^= s_[1];
    s_[1] ^= s_[2];
    s_[0] ^= s_[3];

    s_[2] ^= t;
    s_[3] = std::rotl(s_[3], 45);
    return result;
}

u32 Xoshiro256PlusPlus::next_u32() noexcept {
    return static_cast<u32>(next_u64() >> 32u);
}

f64 Xoshiro256PlusPlus::next_f64() noexcept {
    return static_cast<f64>(next_u64() >> 11u) * kF64UnitScale;
}

f32 Xoshiro256PlusPlus::next_f32() noexcept {
    return static_cast<f32>(next_u64() >> 40u) * kF32UnitScale;
}

u64 Xoshiro256PlusPlus::range(u64 min_inclusive, u64 max_inclusive) noexcept {
    if (min_inclusive >= max_inclusive) return min_inclusive;
    const u64 span = max_inclusive - min_inclusive;
    if (span == ~u64{0}) return next_u64();
    const u64 bound = span + 1;
    const u64 threshold = (u64{0} - bound) % bound;
    for (;;) {
        const u64 r = next_u64();
        if (r >= threshold) {
            return min_inclusive + (r % bound);
        }
    }
}

void Xoshiro256PlusPlus::jump() noexcept {
    static constexpr std::array<u64, 4> kJump{
        0x180EC6D33CFD0ABAULL,
        0xD5A61266F0C9392CULL,
        0xA9582618E03FC9AAULL,
        0x39ABDC4529B1661CULL,
    };

    State acc{};
    for (u64 word : kJump) {
        for (u32 bit = 0; bit < 64u; ++bit) {
            if ((word & (u64{1} << bit)) != 0) {
                acc[0] ^= s_[0];
                acc[1] ^= s_[1];
                acc[2] ^= s_[2];
                acc[3] ^= s_[3];
            }
            (void)next_u64();
        }
    }
    s_ = acc;
}

void Xoshiro256PlusPlus::long_jump() noexcept {
    static constexpr std::array<u64, 4> kLongJump{
        0x76E15D3EFEFDCBBFULL,
        0xC5004E441C522FB3ULL,
        0x77710069854EE241ULL,
        0x39109BB02ACBE635ULL,
    };

    State acc{};
    for (u64 word : kLongJump) {
        for (u32 bit = 0; bit < 64u; ++bit) {
            if ((word & (u64{1} << bit)) != 0) {
                acc[0] ^= s_[0];
                acc[1] ^= s_[1];
                acc[2] ^= s_[2];
                acc[3] ^= s_[3];
            }
            (void)next_u64();
        }
    }
    s_ = acc;
}

Xoshiro256PlusPlus Xoshiro256PlusPlus::split_stream(u64 domain_id) const noexcept {
    const u64 domain_mix = SplitMix64{domain_id ^ kDomainMixSalt}.next_u64();
    SplitMix64 sm{s_[0] ^ domain_mix};
    State child{};
    child[0] = sm.next_u64() ^ SplitMix64 { s_[1] ^ (domain_id + detail::kSplitMixIncrement) }.next_u64();
    child[1] = sm.next_u64() ^ SplitMix64 { s_[2] ^ (domain_id + detail::kSplitMixMul1) }.next_u64();
    child[2] = sm.next_u64() ^ SplitMix64 { s_[3] ^ (domain_id + detail::kSplitMixMul2) }.next_u64();
    child[3] = sm.next_u64() ^ SplitMix64 { (s_[0] ^ s_[2]) + domain_mix }.next_u64();
    return Xoshiro256PlusPlus{child};
}

Xoshiro256PlusPlus Xoshiro256PlusPlus::split_stream(StrId domain_id) const noexcept {
    return split_stream(domain_id.hash);
}

void Xoshiro256PlusPlus::set_state(State state) noexcept {
    s_ = state;
    if (is_all_zero(s_)) {
        s_[0] = kNonZeroFallbackLane;
    }
}

Xoshiro256PlusPlus::SerializedState Xoshiro256PlusPlus::serialize_state() const noexcept {
    SerializedState out{};
    for (usize i = 0; i < 4; ++i) {
        foundation::base::store_le(out.data() + (i * sizeof(u64)), s_[i]);
    }
    return out;
}

bool Xoshiro256PlusPlus::deserialize_state(ByteSpan bytes) noexcept {
    if (bytes.size() != kStateBytes) return false;
    State next{};
    for (usize i = 0; i < 4; ++i) {
        next[i] = foundation::base::load_le<u64>(bytes.data() + (i * sizeof(u64)));
    }
    if (is_all_zero(next)) return false;
    s_ = next;
    return true;
}

Opt<Xoshiro256PlusPlus> Xoshiro256PlusPlus::from_bytes(ByteSpan bytes) noexcept {
    Xoshiro256PlusPlus rng{u64{0}};
    if (!rng.deserialize_state(bytes)) return std::nullopt;
    return rng;
}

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

// --- RngHub ---

RngHub::RngHub(u64 master_seed) : master_seed_(master_seed) {
    reseed(master_seed);
}

u64 RngHub::derive_stream_seed(u64 master_seed, StrId id) noexcept {
    SplitMix64 sm{master_seed ^ (id.hash * detail::kSplitMixIncrement)};
    const u64 mixed = sm.next_u64() ^ id.hash;
    SplitMix64 sm2{mixed};
    return sm2.next_u64();
}

void RngHub::reseed(u64 master_seed) {
    master_seed_ = master_seed;
    streams_.clear();
    for (const StrId id :
         {kStreamBattle, kStreamEncounter, kStreamDrops, kStreamAi, kStreamMinigame, kStreamFxCosmetic}) {
        streams_.emplace(id, Xoshiro256PlusPlus{derive_stream_seed(master_seed_, id)});
    }
}

Xoshiro256PlusPlus& RngHub::stream(StrId id) {
    auto it = streams_.find(id);
    if (it != streams_.end()) return it->second;
    auto [inserted, _] = streams_.emplace(id, Xoshiro256PlusPlus{derive_stream_seed(master_seed_, id)});
    return inserted->second;
}

Xoshiro256PlusPlus RngHub::split_stream(u64 domain_id) const noexcept {
    return Xoshiro256PlusPlus{master_seed_}.split_stream(domain_id);
}

Xoshiro256PlusPlus RngHub::split_stream(StrId domain_id) const noexcept {
    return split_stream(domain_id.hash);
}

std::vector<RngHub::StreamEntry> RngHub::serialize_streams() const {
    std::vector<StreamEntry> out;
    out.reserve(streams_.size());
    for (const auto& [id, rng] : streams_) {
        out.emplace_back(id, rng.serialize_state());
    }
    std::ranges::sort(out, [](const StreamEntry& a, const StreamEntry& b) { return a.first.hash < b.first.hash; });
    return out;
}

bool RngHub::deserialize_streams(u64 master_seed, Span<const StreamEntry> entries) {
    ankerl::unordered_dense::segmented_map<StrId, Xoshiro256PlusPlus> next;
    for (const auto& [id, state_bytes] : entries) {
        const auto parsed = Xoshiro256PlusPlus::from_bytes(ByteSpan{state_bytes.data(), state_bytes.size()});
        if (!parsed) return false;
        next.insert_or_assign(id, *parsed);
    }
    master_seed_ = master_seed;
    streams_ = std::move(next);
    return true;
}

} // namespace engine::core
