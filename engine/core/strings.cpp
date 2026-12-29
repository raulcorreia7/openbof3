#include <engine/core/memory/arena.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <mutex>
#include <shared_mutex>

namespace core {

namespace {

struct IdentityHash {
    [[nodiscard]] usize operator()(u64 value) const noexcept { return static_cast<usize>(value); }
};

[[nodiscard]] constexpr u64 InitialSlotHash(StrView text) noexcept {
    const u64 h = HashStr64(text);
    return h == 0u ? 1u : h;
}

[[nodiscard]] constexpr u64 NextProbeHash(u64 h) noexcept {
    const u64 next = h + 1u;
    return next == 0u ? 1u : next;
}

} // namespace

struct StringInterner::Impl {
    explicit Impl(usize reserve_bytes)
        : arena(VirtualArenaConfig{reserve_bytes, kDefaultVirtualCommitGranularity, "string_interner",
                                   MemTag::Strings}) {}

    mutable std::shared_mutex mutex;
    VirtualArena arena;
    ankerl::unordered_dense::map<u64, ZStrView, IdentityHash> entries;

    [[nodiscard]] bool FindExisting(StrView text, u64& out_hash) const noexcept {
        u64 h = InitialSlotHash(text);
        for (;;) {
            const auto it = entries.find(h);
            if (it == entries.end()) {
                out_hash = h;
                return false;
            }
            if (it->second.View() == text) {
                out_hash = h;
                return true;
            }
            h = NextProbeHash(h);
        }
    }
};

StringInterner::StringInterner(usize reserve_bytes) : m_impl(new Impl(reserve_bytes)) {}

StringInterner::~StringInterner() {
    delete m_impl;
}

StrID StringInterner::Intern(StrView text) {
    if (text.empty()) return StrID{};

    // Fast path: shared lock lookup with exact string equality probing
    {
        std::shared_lock lock(m_impl->mutex);
        u64 found_hash = 0u;
        if (m_impl->FindExisting(text, found_hash)) {
            return StrID{found_hash};
        }
    }

    // Slow path: unique lock insert into permanent VirtualArena
    std::unique_lock lock(m_impl->mutex);
    u64 slot_hash = 0u;
    if (m_impl->FindExisting(text, slot_hash)) {
        return StrID{slot_hash};
    }
    const ZStrView copy = m_impl->arena.DupString(text);
    if (copy.empty()) return StrID{};
    m_impl->entries.emplace(slot_hash, copy);
    return StrID{slot_hash};
}

ZStrView StringInterner::Resolve(StrID id) const noexcept {
    if (id.empty()) return ZStrView{""};
    std::shared_lock lock(m_impl->mutex);
    const auto it = m_impl->entries.find(id.hash);
    return it != m_impl->entries.end() ? it->second : ZStrView{""};
}

usize StringInterner::Count() const noexcept {
    std::shared_lock lock(m_impl->mutex);
    return m_impl->entries.size();
}

StringInterner& GlobalInterner() noexcept {
    static StringInterner instance{};
    return instance;
}

Str ToLowerAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const c8 ch : text) out.push_back(ToLowerAscii(ch));
    return out;
}

Str ToUpperAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const c8 ch : text) out.push_back(ToUpperAscii(ch));
    return out;
}

} // namespace core
