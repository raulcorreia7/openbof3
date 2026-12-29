#include <engine/core/bytes.hpp>
#include <engine/core/random/rng.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <utility>

namespace core {

namespace {

constexpr u64 kDomainMixSalt = 0xA0761D6478BD642FULL;
constexpr usize kStateLaneCount = Xoshiro256PlusPlus::kStateWords;
constexpr usize kLaneLastIdx = kStateLaneCount - 1u;
constexpr u32 kBitsPerU64 = 64u;

constexpr std::array<StrID, 6u> kBuiltinIds{
    RNGHub::kStreamBattle, RNGHub::kStreamEncounter, RNGHub::kStreamDrops,
    RNGHub::kStreamAi,     RNGHub::kStreamMinigame,  RNGHub::kStreamFxCosmetic,
};

[[nodiscard]] constexpr Opt<usize> BuiltinStreamIndex(StrID id) noexcept {
    if (id == RNGHub::kStreamBattle) return 0u;
    if (id == RNGHub::kStreamEncounter) return 1u;
    if (id == RNGHub::kStreamDrops) return 2u;
    if (id == RNGHub::kStreamAi) return 3u;
    if (id == RNGHub::kStreamMinigame) return 4u;
    if (id == RNGHub::kStreamFxCosmetic) return 5u;
    return std::nullopt;
}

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
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> custom_streams;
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
    for (usize i = 0u; i < kBuiltinStreamCount; ++i) {
        m_builtin[i] = Xoshiro256PlusPlus{DeriveStreamSeed(m_master_seed, kBuiltinIds[i])};
    }
    if (m_impl) m_impl->custom_streams.clear();
}

Xoshiro256PlusPlus& RNGHub::Stream(StrID id) {
    if (const auto idx = BuiltinStreamIndex(id)) return m_builtin[*idx];
    auto it = m_impl->custom_streams.find(id);
    if (it != m_impl->custom_streams.end()) return it->second;
    auto [inserted, _] = m_impl->custom_streams.emplace(id, Xoshiro256PlusPlus{DeriveStreamSeed(m_master_seed, id)});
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
    out.reserve(kBuiltinStreamCount + (m_impl ? m_impl->custom_streams.size() : 0u));
    for (usize i = 0u; i < kBuiltinStreamCount; ++i) {
        out.emplace_back(kBuiltinIds[i], m_builtin[i].SerializeState());
    }
    if (m_impl) {
        for (const auto& [id, rng] : m_impl->custom_streams) {
            out.emplace_back(id, rng.SerializeState());
        }
    }
    std::ranges::sort(out, [](const StreamEntry& a, const StreamEntry& b) { return a.first.hash < b.first.hash; });
    return out;
}

bool RNGHub::DeserializeStreams(u64 master_seed, Span<const StreamEntry> entries) {
    std::array<Xoshiro256PlusPlus, kBuiltinStreamCount> next_builtin{};
    for (usize i = 0u; i < kBuiltinStreamCount; ++i) {
        next_builtin[i] = Xoshiro256PlusPlus{DeriveStreamSeed(master_seed, kBuiltinIds[i])};
    }
    ankerl::unordered_dense::segmented_map<StrID, Xoshiro256PlusPlus> next_custom;
    for (const auto& [id, state_bytes] : entries) {
        const auto parsed = Xoshiro256PlusPlus::FromBytes(ByteSpan{state_bytes.data(), state_bytes.size()});
        if (!parsed) return false;
        if (const auto idx = BuiltinStreamIndex(id)) {
            next_builtin[*idx] = *parsed;
        } else {
            next_custom.insert_or_assign(id, *parsed);
        }
    }
    m_master_seed = master_seed;
    m_builtin = next_builtin;
    m_impl->custom_streams = std::move(next_custom);
    return true;
}

} // namespace core
