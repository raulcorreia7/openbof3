#include <engine/core/bytes.hpp>
#include <engine/core/random/rng.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <utility>

namespace core {

namespace {

constexpr u64 kNonZeroFallbackLane = detail::kSplitMixIncrement;
constexpr u64 kDomainMixSalt = 0xA0761D6478BD642FULL;
constexpr f64 kF64UnitScale = 1.0 / 9007199254740992.0; // 2^-53
constexpr f32 kF32UnitScale = 1.0f / 16777216.0f;       // 2^-24
constexpr usize kStateLaneCount = Xoshiro256PlusPlus::kStateWords;
constexpr usize kLaneLastIdx = kStateLaneCount - 1u;
constexpr u32 kBitsPerU64 = 64u;
constexpr u32 kUpper32ShiftBits = 32u;
constexpr u32 kF64MantissaShiftBits = 11u;
constexpr u32 kF32MantissaShiftBits = 40u;
constexpr int kXoshiroRotLFinal = 45;

[[nodiscard]] constexpr bool IsAllZero(const Xoshiro256PlusPlus::State& s) noexcept {
    return (s[0] | s[1] | s[2] | s[kLaneLastIdx]) == 0;
}

void AdvanceByJumpPoly(Xoshiro256PlusPlus& rng, const Xoshiro256PlusPlus::State& poly) noexcept {
    Xoshiro256PlusPlus::State acc{};
    for (const u64 word : poly) {
        for (u32 bit = 0; bit < kBitsPerU64; ++bit) {
            if ((word & (u64{1} << bit)) != 0) {
                const auto cur = rng.GetState();
                acc[0] ^= cur[0];
                acc[1] ^= cur[1];
                acc[2] ^= cur[2];
                acc[kLaneLastIdx] ^= cur[kLaneLastIdx];
            }
            (void)rng.NextU64();
        }
    }
    rng.SetState(acc);
}

} // namespace

// --- Xoshiro256PlusPlus ---

Xoshiro256PlusPlus::Xoshiro256PlusPlus(u64 seed) noexcept {
    SplitMix64 sm{seed};
    for (u64& lane : m_s) {
        lane = sm.NextU64();
    }
    if (IsAllZero(m_s)) {
        m_s[0] = kNonZeroFallbackLane;
    }
}

Xoshiro256PlusPlus::Xoshiro256PlusPlus(State state) noexcept : m_s(state) {
    if (IsAllZero(m_s)) {
        m_s[0] = kNonZeroFallbackLane;
    }
}

u64 Xoshiro256PlusPlus::NextU64() noexcept {
    const u64 result = std::rotl(m_s[0] + m_s[3], 23) + m_s[0];
    const u64 t = m_s[1] << 17u;

    m_s[2] ^= m_s[0];
    m_s[kLaneLastIdx] ^= m_s[1];
    m_s[1] ^= m_s[2];
    m_s[0] ^= m_s[kLaneLastIdx];

    m_s[2] ^= t;
    m_s[kLaneLastIdx] = std::rotl(m_s[kLaneLastIdx], kXoshiroRotLFinal);
    return result;
}

u32 Xoshiro256PlusPlus::NextU32() noexcept {
    return static_cast<u32>(NextU64() >> kUpper32ShiftBits);
}

f64 Xoshiro256PlusPlus::NextF64() noexcept {
    return static_cast<f64>(NextU64() >> kF64MantissaShiftBits) * kF64UnitScale;
}

f32 Xoshiro256PlusPlus::NextF32() noexcept {
    return static_cast<f32>(NextU64() >> kF32MantissaShiftBits) * kF32UnitScale;
}

u64 Xoshiro256PlusPlus::Range(u64 min_inclusive, u64 max_inclusive) noexcept {
    if (min_inclusive >= max_inclusive) return min_inclusive;
    const u64 span = max_inclusive - min_inclusive;
    if (span == ~u64{0}) return NextU64();
    const u64 bound = span + 1;
    const u64 threshold = (u64{0} - bound) % bound;
    for (;;) {
        const u64 r = NextU64();
        if (r >= threshold) {
            return min_inclusive + (r % bound);
        }
    }
}

void Xoshiro256PlusPlus::Jump() noexcept {
    static constexpr std::array<u64, 4> kJump{
        0x180EC6D33CFD0ABAULL,
        0xD5A61266F0C9392CULL,
        0xA9582618E03FC9AAULL,
        0x39ABDC4529B1661CULL,
    };
    AdvanceByJumpPoly(*this, kJump);
}

void Xoshiro256PlusPlus::LongJump() noexcept {
    static constexpr std::array<u64, 4> kLongJump{
        0x76E15D3EFEFDCBBFULL,
        0xC5004E441C522FB3ULL,
        0x77710069854EE241ULL,
        0x39109BB02ACBE635ULL,
    };
    AdvanceByJumpPoly(*this, kLongJump);
}

Xoshiro256PlusPlus Xoshiro256PlusPlus::SplitStream(u64 domain_id) const noexcept {
    const u64 domain_mix = SplitMix64{domain_id ^ kDomainMixSalt}.NextU64();
    SplitMix64 sm{m_s[0] ^ domain_mix};
    State child{};
    child[0] = sm.NextU64() ^ SplitMix64 { m_s[1] ^ (domain_id + detail::kSplitMixIncrement) }.NextU64();
    child[1] = sm.NextU64() ^ SplitMix64 { m_s[2] ^ (domain_id + detail::kSplitMixMul1) }.NextU64();
    child[2] = sm.NextU64() ^ SplitMix64 { m_s[kLaneLastIdx] ^ (domain_id + detail::kSplitMixMul2) }.NextU64();
    child[kLaneLastIdx] = sm.NextU64() ^ SplitMix64 { (m_s[0] ^ m_s[2]) + domain_mix }.NextU64();
    return Xoshiro256PlusPlus{child};
}

Xoshiro256PlusPlus Xoshiro256PlusPlus::SplitStream(StrID domain_id) const noexcept {
    return SplitStream(domain_id.hash);
}

void Xoshiro256PlusPlus::SetState(State state) noexcept {
    m_s = state;
    if (IsAllZero(m_s)) {
        m_s[0] = kNonZeroFallbackLane;
    }
}

Xoshiro256PlusPlus::SerializedState Xoshiro256PlusPlus::SerializeState() const noexcept {
    SerializedState out{};
    for (usize i = 0; i < kStateLaneCount; ++i) {
        core::StoreLe(out.data() + (i * sizeof(u64)), m_s[i]);
    }
    return out;
}

bool Xoshiro256PlusPlus::DeserializeState(ByteSpan bytes) noexcept {
    if (bytes.size() != kStateBytes) return false;
    State next{};
    for (usize i = 0; i < kStateLaneCount; ++i) {
        next[i] = core::LoadLe<u64>(bytes.data() + (i * sizeof(u64)));
    }
    if (IsAllZero(next)) return false;
    m_s = next;
    return true;
}

Opt<Xoshiro256PlusPlus> Xoshiro256PlusPlus::FromBytes(ByteSpan bytes) noexcept {
    Xoshiro256PlusPlus rng{u64{0}};
    if (!rng.DeserializeState(bytes)) return std::nullopt;
    return rng;
}

// --- RNGHub ---

struct RNGHub::Impl {
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> streams;
};

RNGHub::RNGHub(u64 master_seed) : m_master_seed(master_seed), m_impl(MakeHeapBox<Impl>()) {
    Reseed(master_seed);
}

RNGHub::~RNGHub() = default;
RNGHub::RNGHub(RNGHub&&) noexcept = default;
RNGHub& RNGHub::operator=(RNGHub&&) noexcept = default;

u64 RNGHub::DeriveStreamSeed(u64 master_seed, StrID id) noexcept {
    SplitMix64 sm{master_seed ^ (id.hash * detail::kSplitMixIncrement)};
    const u64 mixed = sm.NextU64() ^ id.hash;
    SplitMix64 sm2{mixed};
    return sm2.NextU64();
}

void RNGHub::Reseed(u64 master_seed) {
    m_master_seed = master_seed;
    m_impl->streams.clear();
    for (const StrID id :
         {kStreamBattle, kStreamEncounter, kStreamDrops, kStreamAi, kStreamMinigame, kStreamFxCosmetic}) {
        m_impl->streams.emplace(id, Xoshiro256PlusPlus{DeriveStreamSeed(m_master_seed, id)});
    }
}

Xoshiro256PlusPlus& RNGHub::Stream(StrID id) {
    auto it = m_impl->streams.find(id);
    if (it != m_impl->streams.end()) return it->second;
    auto [inserted, _] = m_impl->streams.emplace(id, Xoshiro256PlusPlus{DeriveStreamSeed(m_master_seed, id)});
    return inserted->second;
}

Xoshiro256PlusPlus RNGHub::SplitStream(u64 domain_id) const noexcept {
    return Xoshiro256PlusPlus{m_master_seed}.SplitStream(domain_id);
}

Xoshiro256PlusPlus RNGHub::SplitStream(StrID domain_id) const noexcept {
    return SplitStream(domain_id.hash);
}

std::vector<RNGHub::StreamEntry> RNGHub::SerializeStreams() const {
    std::vector<StreamEntry> out;
    out.reserve(m_impl->streams.size());
    for (const auto& [id, rng] : m_impl->streams) {
        out.emplace_back(id, rng.SerializeState());
    }
    std::ranges::sort(out, [](const StreamEntry& a, const StreamEntry& b) { return a.first.hash < b.first.hash; });
    return out;
}

bool RNGHub::DeserializeStreams(u64 master_seed, Span<const StreamEntry> entries) {
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> next;
    for (const auto& [id, state_bytes] : entries) {
        const auto parsed = Xoshiro256PlusPlus::FromBytes(ByteSpan{state_bytes.data(), state_bytes.size()});
        if (!parsed) return false;
        next.insert_or_assign(id, *parsed);
    }
    m_master_seed = master_seed;
    m_impl->streams = std::move(next);
    return true;
}

} // namespace core
