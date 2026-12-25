#pragma once

#include <engine/core/memory/arena_concepts.hpp>

#include <array>
#include <type_traits>

namespace core {

// Non-owning caller-provided buffer storage.
class BorrowedStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    BorrowedStorage() noexcept = default;

    BorrowedStorage(byte* base, usize capacity) noexcept : m_base(base), m_capacity(capacity) {
        AsanPoisonRegion(m_base, m_capacity);
    }

    explicit BorrowedStorage(MutByteSpan storage) noexcept : BorrowedStorage(storage.data(), storage.size()) {}

    ~BorrowedStorage() noexcept {
        if (m_base != nullptr && m_capacity > 0) {
            AsanUnpoisonRegion(m_base, m_capacity);
        }
    }

    BorrowedStorage(const BorrowedStorage&) = delete;
    BorrowedStorage& operator=(const BorrowedStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return m_base; }
    [[nodiscard]] const byte* data() const noexcept { return m_base; }
    [[nodiscard]] usize capacity() const noexcept { return m_capacity; }
    [[nodiscard]] bool EnsureCommitted(usize end) const noexcept { return end <= m_capacity; }
    static void OnReset(bool) noexcept {}

private:
    byte* m_base = nullptr;
    usize m_capacity = 0;
};

// Fixed inline stack/member storage with compile-time capacity and alignment.
template <usize N, usize Align = kDefaultAlign> class InlineStorage {
public:
    static_assert(IsPowerOfTwo(Align), "InlineStorage alignment must be a power of two");
    static constexpr bool kDefaultDecommit = false;

    InlineStorage() noexcept { AsanPoisonRegion(m_buffer.data(), N); }
    ~InlineStorage() noexcept { AsanUnpoisonRegion(m_buffer.data(), N); }

    InlineStorage(const InlineStorage&) = delete;
    InlineStorage& operator=(const InlineStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return m_buffer.data(); }
    [[nodiscard]] const byte* data() const noexcept { return m_buffer.data(); }
    [[nodiscard]] static constexpr usize capacity() noexcept { return N; }
    [[nodiscard]] static constexpr bool EnsureCommitted(usize end) noexcept { return end <= N; }
    static constexpr void OnReset(bool) noexcept {}

private:
    alignas(Align) std::array<byte, N> m_buffer;
};

inline constexpr usize kDefaultVirtualCommitGranularity = usize{64} * kBytesPerKiB;
inline constexpr usize kDefaultAreaReserveBytes = usize{64} * kBytesPerMiB;

// Platform-backed growable virtual-memory arena configuration.
// Reserves a large contiguous VA range and commits pages on demand with zero pointer relocation.
struct VirtualArenaConfig {
    usize reserve_bytes = kDefaultVirtualReserve;
    usize commit_granularity = kDefaultVirtualCommitGranularity;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

// Move-only VM reserve/commit/decommit/release storage policy.
class VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    explicit VirtualStorage(VirtualArenaConfig config = {}) noexcept;
    ~VirtualStorage() noexcept { Release(); }

    VirtualStorage(const VirtualStorage&) = delete;
    VirtualStorage& operator=(const VirtualStorage&) = delete;

    VirtualStorage(VirtualStorage&& other) noexcept;
    VirtualStorage& operator=(VirtualStorage&& other) noexcept;

    [[nodiscard]] byte* data() noexcept { return m_base; }
    [[nodiscard]] const byte* data() const noexcept { return m_base; }
    [[nodiscard]] usize capacity() const noexcept { return m_reserved; }
    [[nodiscard]] usize Committed() const noexcept { return m_committed; }
    [[nodiscard]] usize Reserved() const noexcept { return m_reserved; }
    [[nodiscard]] cstr DebugName() const noexcept { return m_debug_name; }
    [[nodiscard]] MemTag Tag() const noexcept { return m_tag; }

    [[nodiscard]] bool EnsureCommitted(usize end) noexcept { return end <= m_committed || CommitTo(end); }
    void OnReset(bool decommit_excess) noexcept;
    void Release() noexcept;

private:
    [[nodiscard]] bool CommitTo(usize end) noexcept;

    byte* m_base = nullptr;
    usize m_reserved = 0;
    usize m_committed = 0;
    usize m_commit_granularity = kDefaultVirtualCommitGranularity;
    cstr m_debug_name = "arena";
    MemTag m_tag = MemTag::General;
};

// Scoped area storage: VirtualStorage configured to decommit excess pages on reset().
class AreaStorage : public VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = true;

    explicit AreaStorage(VirtualArenaConfig config = VirtualArenaConfig{kDefaultAreaReserveBytes,
                                                                        kDefaultVirtualCommitGranularity, "area",
                                                                        MemTag::Area}) noexcept
        : VirtualStorage(config) {}
};

inline constexpr usize kStorageConceptInlineBytes = 64u;
static_assert(IArenaStorage<BorrowedStorage> && IArenaStorage<InlineStorage<kStorageConceptInlineBytes>> &&
              IArenaStorage<VirtualStorage> && IArenaStorage<AreaStorage> && !std::is_polymorphic_v<AreaStorage>);

} // namespace core
