#include <engine/core/strings.hpp>

#include <engine/core/arena.hpp>

#include <ankerl/unordered_dense.h>

#include <mutex>
#include <shared_mutex>

namespace engine::core {

namespace {

struct IdentityHash {
    [[nodiscard]] usize operator()(u64 value) const noexcept { return static_cast<usize>(value); }
};

} // namespace

struct StringInterner::Impl {
    explicit Impl(usize reserve_bytes)
        : arena(VirtualArenaConfig{reserve_bytes, usize{64} * 1024, "string_interner", MemTag::Strings}) {}

    mutable std::shared_mutex mutex;
    VirtualArena arena;
    ankerl::unordered_dense::map<u64, ZStrView, IdentityHash> entries;
};

StringInterner::StringInterner(usize reserve_bytes) : impl_(std::make_unique<Impl>(reserve_bytes)) {}

StringInterner::~StringInterner() = default;

StrId StringInterner::intern(StrView text) {
    if (text.empty()) return StrId{};

    const StrId id{text};

    // Fast path: shared lock lookup
    {
        std::shared_lock lock(impl_->mutex);
        if (impl_->entries.contains(id.hash)) {
            return id;
        }
    }

    // Slow path: unique lock insert into permanent VirtualArena
    std::unique_lock lock(impl_->mutex);
    if (impl_->entries.contains(id.hash)) {
        return id;
    }
    const ZStrView copy = impl_->arena.dup_string(text);
    if (!copy.empty()) {
        impl_->entries.emplace(id.hash, copy);
    }
    return id;
}

ZStrView StringInterner::resolve(StrId id) const noexcept {
    if (id.empty()) return ZStrView{""};
    std::shared_lock lock(impl_->mutex);
    const auto it = impl_->entries.find(id.hash);
    return it != impl_->entries.end() ? it->second : ZStrView{""};
}

usize StringInterner::count() const noexcept {
    std::shared_lock lock(impl_->mutex);
    return impl_->entries.size();
}

StringInterner& global_interner() noexcept {
    static StringInterner instance{};
    return instance;
}

} // namespace engine::core
