#pragma once

// FormatAdapter registry and uncapped async AssetStore residency cache.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace engine::core {

using namespace engine::types;
using namespace engine::core::literals;

enum class AssetState : u8 {
    Pending = 0,
    Ready,
    Failed,
};

enum class AssetError : u8 {
    None = 0,
    UnknownFormat,
    VfsError,
    DecodeFailed,
    InvalidHandle,
};

struct AssetPayload {
    StrId format{};
    std::vector<byte> bytes;
    Str text;
    std::shared_ptr<const void> custom;
};

struct AssetSlot {};
using AssetHandle = Handle<AssetSlot>;

using FormatDecodeFn = std::function<Expected<AssetPayload, AssetError>(ByteSpan raw_bytes)>;

inline constexpr StrId kFormatRaw = "raw"_id;
inline constexpr StrId kFormatZstd = "zstd"_id;
inline constexpr StrId kFormatUtf8 = "utf8"_id;

// Thread-safe format adapter registry with built-in raw, zstd, and utf8 decoders.
class FormatAdapterRegistry {
public:
    FormatAdapterRegistry();

    void register_adapter(StrId format, FormatDecodeFn fn);
    [[nodiscard]] bool has_adapter(StrId format) const;
    [[nodiscard]] Expected<AssetPayload, AssetError> decode(StrId format, ByteSpan raw_bytes) const;

private:
    mutable std::shared_mutex mtx_;
    ankerl::unordered_dense::map<StrId, FormatDecodeFn> adapters_;
};

// Uncapped async residency cache: deduplicates concurrent requests, tracks ref-counts,
// and supports live hot-reload via invalidate(asset_id).
class AssetStore {
public:
    explicit AssetStore(AsyncVfs& vfs);
    ~AssetStore();

    AssetStore(const AssetStore&) = delete;
    AssetStore& operator=(const AssetStore&) = delete;

    void register_adapter(StrId format, FormatDecodeFn fn);

    // Requests an asset asynchronously on JobSystem worker threads.
    // Concurrent or repeated requests for the same asset_id deduplicate and increment ref-count.
    [[nodiscard]] AssetHandle request(StrId asset_id, StrView vfs_path, StrId format = kFormatRaw);

    [[nodiscard]] AssetState state(AssetHandle handle) const;
    [[nodiscard]] AssetError error(AssetHandle handle) const;
    [[nodiscard]] std::shared_ptr<const AssetPayload> get(AssetHandle handle) const;

    // Waits until handle is no longer Pending. Returns true if Ready.
    bool wait(AssetHandle handle) const;

    // Releases one reference; evicts slot and bumps generation when ref-count reaches zero.
    void release(AssetHandle handle);

    // Triggers an asynchronous reload of a resident asset for live hot-reload.
    // Returns true if the asset_id was resident and reload was scheduled.
    bool invalidate(StrId asset_id);

    // Triggers asynchronous reloads for resident assets whose vfs_path matches
    // the exact path or a path-boundary-aligned relative suffix of vfs_path.
    // Returns the number of resident assets scheduled for reload.
    usize invalidate_path(StrView vfs_path);

    // Triggers asynchronous reloads for all resident assets.
    // Returns the number of resident assets scheduled for reload.
    usize invalidate_all();

    [[nodiscard]] usize resident_count() const;
    [[nodiscard]] u64 dispatch_count() const noexcept;
    [[nodiscard]] u64 invalidation_count() const noexcept;

private:
    struct Entry {
        u32 generation = 1;
        bool occupied = false;
        StrId asset_id{};
        Str vfs_path;
        StrId format{};
        u32 ref_count = 0;
        u64 load_epoch = 0;
        AssetState state = AssetState::Pending;
        AssetError error = AssetError::None;
        std::shared_ptr<const AssetPayload> payload;
    };

    void dispatch_load_locked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrId format);
    void invalidate_slot_locked(u32 slot_index);
    [[nodiscard]] static constexpr u32 next_generation(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    AsyncVfs& vfs_;
    FormatAdapterRegistry adapters_;

    mutable std::mutex mtx_;
    mutable std::condition_variable cv_;
    std::vector<Entry> slots_;
    std::vector<u32> free_list_;
    ankerl::unordered_dense::map<StrId, u32> by_id_;
    u64 in_flight_ = 0;
    std::atomic<u64> dispatch_count_{0};
    std::atomic<u64> invalidation_count_{0};
};

} // namespace engine::core
