#include <engine/base/bytes.hpp>
#include <engine/base/rng.hpp>

#include <algorithm>
#include <bit>
#include <utility>

namespace core {

namespace {

constexpr u64 kNonZeroFallbackLane = detail::kSplitMixIncrement;
constexpr u64 kDomainMixSalt = 0xA0761D6478BD642FULL;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53
constexpr f32 kF32UnitScale = 1.0f / 16777216.0f;       // 2^-24

[[nodiscard]] constexpr bool is_all_zero(const Xoshiro256PlusPlus::State& s) noexcept {
    return (s[0] | s[1] | s[2] | s[3]) == 0;
}

void advance_by_jump_poly(Xoshiro256PlusPlus& rng, const std::array<u64, 4>& poly) noexcept {
    Xoshiro256PlusPlus::State acc{};
    for (const u64 word : poly) {
        for (u32 bit = 0; bit < 64u; ++bit) {
            if ((word & (u64{1} << bit)) != 0) {
                const auto cur = rng.state();
                acc[0] ^= cur[0];
                acc[1] ^= cur[1];
                acc[2] ^= cur[2];
                acc[3] ^= cur[3];
            }
            (void)rng.next_u64();
        }
    }
    rng.set_state(acc);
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
    advance_by_jump_poly(*this, kJump);
}

void Xoshiro256PlusPlus::long_jump() noexcept {
    static constexpr std::array<u64, 4> kLongJump{
        0x76E15D3EFEFDCBBFULL,
        0xC5004E441C522FB3ULL,
        0x77710069854EE241ULL,
        0x39109BB02ACBE635ULL,
    };
    advance_by_jump_poly(*this, kLongJump);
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

Xoshiro256PlusPlus Xoshiro256PlusPlus::split_stream(StrID domain_id) const noexcept {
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
        core::store_le(out.data() + (i * sizeof(u64)), s_[i]);
    }
    return out;
}

bool Xoshiro256PlusPlus::deserialize_state(ByteSpan bytes) noexcept {
    if (bytes.size() != kStateBytes) return false;
    State next{};
    for (usize i = 0; i < 4; ++i) {
        next[i] = core::load_le<u64>(bytes.data() + (i * sizeof(u64)));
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

// --- RNGHub ---

RNGHub::RNGHub(u64 master_seed) : master_seed_(master_seed) {
    reseed(master_seed);
}

u64 RNGHub::derive_stream_seed(u64 master_seed, StrID id) noexcept {
    SplitMix64 sm{master_seed ^ (id.hash * detail::kSplitMixIncrement)};
    const u64 mixed = sm.next_u64() ^ id.hash;
    SplitMix64 sm2{mixed};
    return sm2.next_u64();
}

void RNGHub::reseed(u64 master_seed) {
    master_seed_ = master_seed;
    streams_.clear();
    for (const StrID id :
         {kStreamBattle, kStreamEncounter, kStreamDrops, kStreamAi, kStreamMinigame, kStreamFxCosmetic}) {
        streams_.emplace(id, Xoshiro256PlusPlus{derive_stream_seed(master_seed_, id)});
    }
}

Xoshiro256PlusPlus& RNGHub::stream(StrID id) {
    auto it = streams_.find(id);
    if (it != streams_.end()) return it->second;
    auto [inserted, _] = streams_.emplace(id, Xoshiro256PlusPlus{derive_stream_seed(master_seed_, id)});
    return inserted->second;
}

Xoshiro256PlusPlus RNGHub::split_stream(u64 domain_id) const noexcept {
    return Xoshiro256PlusPlus{master_seed_}.split_stream(domain_id);
}

Xoshiro256PlusPlus RNGHub::split_stream(StrID domain_id) const noexcept {
    return split_stream(domain_id.hash);
}

std::vector<RNGHub::StreamEntry> RNGHub::serialize_streams() const {
    std::vector<StreamEntry> out;
    out.reserve(streams_.size());
    for (const auto& [id, rng] : streams_) {
        out.emplace_back(id, rng.serialize_state());
    }
    std::ranges::sort(out, [](const StreamEntry& a, const StreamEntry& b) { return a.first.hash < b.first.hash; });
    return out;
}

bool RNGHub::deserialize_streams(u64 master_seed, Span<const StreamEntry> entries) {
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> next;
    for (const auto& [id, state_bytes] : entries) {
        const auto parsed = Xoshiro256PlusPlus::from_bytes(ByteSpan{state_bytes.data(), state_bytes.size()});
        if (!parsed) return false;
        next.insert_or_assign(id, *parsed);
    }
    master_seed_ = master_seed;
    streams_ = std::move(next);
    return true;
}

} // namespace core
