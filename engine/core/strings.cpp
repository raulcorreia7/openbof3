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

} // namespace

struct StringInterner::Impl {
    explicit Impl(usize reserve_bytes)
        : arena(VirtualArenaConfig{reserve_bytes, kDefaultVirtualCommitGranularity, "string_interner",
                                   MemTag::Strings}) {}

    mutable std::shared_mutex mutex;
    VirtualArena arena;
    ankerl::unordered_dense::map<u64, ZStrView, IdentityHash> entries;
};

StringInterner::StringInterner(usize reserve_bytes) : m_impl(std::make_unique<Impl>(reserve_bytes)) {}

StringInterner::~StringInterner() = default;

StrID StringInterner::Intern(StrView text) {
    if (text.empty()) return StrID{};

    const StrID id{text};

    // Fast path: shared lock lookup
    {
        std::shared_lock lock(m_impl->mutex);
        if (m_impl->entries.contains(id.hash)) {
            return id;
        }
    }

    // Slow path: unique lock insert into permanent VirtualArena
    std::unique_lock lock(m_impl->mutex);
    if (m_impl->entries.contains(id.hash)) {
        return id;
    }
    const ZStrView copy = m_impl->arena.DupString(text);
    if (!copy.empty()) {
        m_impl->entries.emplace(id.hash, copy);
    }
    return id;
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

} // namespace core
