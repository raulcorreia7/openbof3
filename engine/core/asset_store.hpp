#pragma once

// FormatAdapter registry and uncapped async AssetSystem residency cache.

#include <engine/core/io/async_vfs.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace core {

using core::literals::operator""_id;

enum class AssetState : u8 {
    Pending = 0,
    Ready,
    Failed,
};

enum class AssetError : u8 {
    None = 0,
    UnknownFormat,
    VFSError,
    DecodeFailed,
    InvalidHandle,
};

struct AssetPayload {
    StrID format{};
    std::vector<byte> bytes;
    Str text;
    std::shared_ptr<const void> custom;
};

struct AssetSlot {};
using AssetHandle = Handle<AssetSlot>;

using FormatDecodeFn = std::function<Expected<AssetPayload, AssetError>(ByteSpan raw_bytes)>;

inline constexpr StrID kFormatRaw = "raw"_id;
inline constexpr StrID kFormatZstd = "zstd"_id;
inline constexpr StrID kFormatUtf8 = "utf8"_id;

// Thread-safe format adapter registry with built-in raw, zstd, and utf8 decoders.
class FormatRegistry {
public:
    FormatRegistry();

    void RegisterAdapter(StrID format, FormatDecodeFn fn);
    [[nodiscard]] bool HasAdapter(StrID format) const;
    [[nodiscard]] Expected<AssetPayload, AssetError> Decode(StrID format, ByteSpan raw_bytes) const;

private:
    mutable std::shared_mutex m_mtx;
    ankerl::unordered_dense::map<StrID, FormatDecodeFn> m_adapters;
};

// Uncapped async residency cache: deduplicates concurrent requests, tracks ref-counts,
// and supports live hot-reload via invalidate(asset_id).
class AssetSystem {
public:
    explicit AssetSystem(io::AsyncVFS& vfs);
    ~AssetSystem();

    AssetSystem(const AssetSystem&) = delete;
    AssetSystem& operator=(const AssetSystem&) = delete;

    void RegisterAdapter(StrID format, FormatDecodeFn fn);

    // Requests an asset asynchronously on JobSystem worker threads.
    // Concurrent or repeated requests for the same asset_id deduplicate and increment ref-count.
    [[nodiscard]] AssetHandle Request(StrID asset_id, StrView vfs_path, StrID format = kFormatRaw);

    [[nodiscard]] AssetState State(AssetHandle handle) const;
    [[nodiscard]] AssetError error(AssetHandle handle) const;
    [[nodiscard]] std::shared_ptr<const AssetPayload> get(AssetHandle handle) const;

    // Waits until handle is no longer Pending. Returns true if Ready.
    bool Wait(AssetHandle handle) const;

    // Releases one reference; evicts slot and bumps generation when ref-count reaches zero.
    void Release(AssetHandle handle);

    // Triggers an asynchronous reload of a resident asset for live hot-reload.
    // Returns true if the asset_id was resident and reload was scheduled.
    bool Invalidate(StrID asset_id);

    // Triggers asynchronous reloads for resident assets whose vfs_path matches
    // the exact path or a path-boundary-aligned relative suffix of vfs_path.
    // Returns the number of resident assets scheduled for reload.
    usize InvalidatePath(StrView vfs_path);

    // Triggers asynchronous reloads for all resident assets.
    // Returns the number of resident assets scheduled for reload.
    usize InvalidateAll();

    [[nodiscard]] usize ResidentCount() const;
    [[nodiscard]] u64 DispatchCount() const noexcept;
    [[nodiscard]] u64 InvalidationCount() const noexcept;

private:
    struct Entry {
        u32 generation = 1;
        bool occupied = false;
        StrID asset_id{};
        Str vfs_path;
        StrID format{};
        u32 ref_count = 0;
        u64 load_epoch = 0;
        AssetState state = AssetState::Pending;
        AssetError error = AssetError::None;
        std::shared_ptr<const AssetPayload> payload;
    };

    void DispatchLoadLocked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrID format);
    void InvalidateSlotLocked(u32 slot_index);
    [[nodiscard]] static constexpr u32 NextGeneration(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    io::AsyncVFS& m_vfs;
    FormatRegistry m_adapters;

    mutable std::mutex m_mtx;
    mutable std::condition_variable m_cv;
    std::vector<Entry> m_slots;
    std::vector<u32> m_free_list;
    ankerl::unordered_dense::map<StrID, u32> m_by_id;
    u64 m_in_flight = 0;
    std::atomic<u64> m_dispatch_count{0};
    std::atomic<u64> m_invalidation_count{0};
};

} // namespace core
