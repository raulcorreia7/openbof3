#pragma once

#include <engine/base/arena_concepts.hpp>

#include <array>
#include <type_traits>

namespace core {

// Non-owning caller-provided buffer storage.
class BorrowedStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    BorrowedStorage() noexcept = default;

    BorrowedStorage(byte* base, usize capacity) noexcept : base_(base), capacity_(capacity) {
        asan_poison_region(base_, capacity_);
    }

    explicit BorrowedStorage(MutByteSpan storage) noexcept : BorrowedStorage(storage.data(), storage.size()) {}

    ~BorrowedStorage() noexcept {
        if (base_ != nullptr && capacity_ > 0) {
            asan_unpoison_region(base_, capacity_);
        }
    }

    BorrowedStorage(const BorrowedStorage&) = delete;
    BorrowedStorage& operator=(const BorrowedStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return base_; }
    [[nodiscard]] const byte* data() const noexcept { return base_; }
    [[nodiscard]] usize capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool ensure_committed(usize end) const noexcept { return end <= capacity_; }
    static void on_reset(bool) noexcept {}

private:
    byte* base_ = nullptr;
    usize capacity_ = 0;
};

// Fixed inline stack/member storage with compile-time capacity and alignment.
template <usize N, usize Align = kDefaultAlign> class InlineStorage {
public:
    static_assert(is_power_of_two(Align), "InlineStorage alignment must be a power of two");
    static constexpr bool kDefaultDecommit = false;

    InlineStorage() noexcept { asan_poison_region(buffer_.data(), N); }
    ~InlineStorage() noexcept { asan_unpoison_region(buffer_.data(), N); }

    InlineStorage(const InlineStorage&) = delete;
    InlineStorage& operator=(const InlineStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return buffer_.data(); }
    [[nodiscard]] const byte* data() const noexcept { return buffer_.data(); }
    [[nodiscard]] static constexpr usize capacity() noexcept { return N; }
    [[nodiscard]] static constexpr bool ensure_committed(usize end) noexcept { return end <= N; }
    static constexpr void on_reset(bool) noexcept {}

private:
    alignas(Align) std::array<byte, N> buffer_;
};

// Platform-backed growable virtual-memory arena configuration.
// Reserves a large contiguous VA range and commits pages on demand with zero pointer relocation.
struct VirtualArenaConfig {
    usize reserve_bytes = kDefaultVirtualReserve;
    usize commit_granularity = usize{64} * 1024;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

// Move-only VM reserve/commit/decommit/release storage policy.
class VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    explicit VirtualStorage(VirtualArenaConfig config = {}) noexcept;
    ~VirtualStorage() noexcept { release(); }

    VirtualStorage(const VirtualStorage&) = delete;
    VirtualStorage& operator=(const VirtualStorage&) = delete;

    VirtualStorage(VirtualStorage&& other) noexcept;
    VirtualStorage& operator=(VirtualStorage&& other) noexcept;

    [[nodiscard]] byte* data() noexcept { return base_; }
    [[nodiscard]] const byte* data() const noexcept { return base_; }
    [[nodiscard]] usize capacity() const noexcept { return reserved_; }
    [[nodiscard]] usize committed() const noexcept { return committed_; }
    [[nodiscard]] usize reserved() const noexcept { return reserved_; }
    [[nodiscard]] cstr debug_name() const noexcept { return debug_name_; }
    [[nodiscard]] MemTag tag() const noexcept { return tag_; }

    [[nodiscard]] bool ensure_committed(usize end) noexcept { return end <= committed_ || commit_to(end); }
    void on_reset(bool decommit_excess) noexcept;
    void release() noexcept;

private:
    [[nodiscard]] bool commit_to(usize end) noexcept;

    byte* base_ = nullptr;
    usize reserved_ = 0;
    usize committed_ = 0;
    usize commit_granularity_ = usize{64} * 1024;
    cstr debug_name_ = "arena";
    MemTag tag_ = MemTag::General;
};

// Scoped area storage: VirtualStorage configured to decommit excess pages on reset().
class AreaStorage : public VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = true;

    explicit AreaStorage(VirtualArenaConfig config = VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024,
                                                                        "area", MemTag::Area}) noexcept
        : VirtualStorage(config) {}
};

static_assert(IArenaStorage<BorrowedStorage> && IArenaStorage<InlineStorage<64>> && IArenaStorage<VirtualStorage> &&
              IArenaStorage<AreaStorage> && !std::is_polymorphic_v<AreaStorage>);

} // namespace core
