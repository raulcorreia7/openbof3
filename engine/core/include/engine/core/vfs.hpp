#pragma once

// Caller-agnostic Virtual File System (engine::vfs):
//   - UnionVfs: union mounting of .pk4/.zip archives + loose /mods/ overrides + write sandbox + path-traversal blocking
//   - AsyncVfs: worker-thread async reads/streaming over foundation::io::vfs + engine::core::JobSystem
//   - Zstd compression/decompression helpers and OS-agnostic IFileWatcher contract.
// Backend implementation details are isolated strictly in vfs.cpp.

#include <engine/core/jobs.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <foundation/io/vfs.hpp>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace engine::vfs {

using namespace engine::types;
using engine::core::JobSystem;
using engine::core::Str;
using engine::core::StrView;

enum class ZstdError : u8 {
    InvalidInput = 0,
    OutputTooLarge,
    CorruptFrame,
    InternalError,
};

[[nodiscard]] Expected<std::vector<byte>, ZstdError> zstd_compress(ByteSpan input, i32 level = 3);

// Decompresses a Zstd frame with a configurable maximum output size safety cap (prevents zip-bomb OOM).
[[nodiscard]] Expected<std::vector<byte>, ZstdError> zstd_decompress(ByteSpan input,
                                                                     usize max_output_bytes = usize{256} * 1024 * 1024);

// OS-agnostic file watcher interface (implemented by host/client providers without leaking OS headers into
// engine::core).
enum class WatchAssetKind : u8 {
    Other = 0,
    Script,
    Texture,
    Locale,
    Data,
};

struct FileChangeEvent {
    Str path;
    u64 timestamp_ns = 0;
    WatchAssetKind kind = WatchAssetKind::Other;
    bool removed = false;
};

[[nodiscard]] WatchAssetKind classify_watched_path(StrView path) noexcept;

class IFileWatcher {
public:
    virtual ~IFileWatcher() = default;
    virtual bool watch_directory(StrView directory) = 0;
    [[nodiscard]] virtual std::vector<FileChangeEvent> poll_changes() = 0;
    virtual void stop() = 0;
};

// Portable recursive directory polling watcher for live hot-reload of scripts, textures, and locales.
[[nodiscard]] std::unique_ptr<IFileWatcher> make_polling_file_watcher(u64 debounce_ms = 50u);

// Executes all foundation::io::vfs byte_source reads strictly on JobSystem worker threads.
class AsyncVfs {
public:
    using ReadResult = Expected<std::vector<byte>, foundation::io::vfs_error>;
    using ReadCallback = std::function<void(ReadResult)>;
    using ChunkCallback = std::function<bool(u64 offset, ByteSpan chunk)>;
    using DoneCallback = std::function<void(Expected<u64, foundation::io::vfs_error> total_bytes)>;

    explicit AsyncVfs(JobSystem& jobs, foundation::io::vfs initial_vfs = {});
    ~AsyncVfs();

    AsyncVfs(const AsyncVfs&) = delete;
    AsyncVfs& operator=(const AsyncVfs&) = delete;

    foundation::io::vfs::mount_id add_mount(std::shared_ptr<const foundation::io::mount> provider, i32 priority,
                                            Str pack_id = {});
    foundation::io::vfs::mount_id add_mount(std::shared_ptr<const foundation::io::mount> provider);
    bool remove_mount(foundation::io::vfs::mount_id id);

    // Deterministic VFS provenance: returns the winning pack_id for `virtual_path` (highest priority first).
    [[nodiscard]] Opt<Str> resolve_provenance(StrView virtual_path) const;

    [[nodiscard]] foundation::io::vfs snapshot() const;

    // Reads an entire file asynchronously on a worker thread.
    void read_async(StrView path, ReadCallback on_complete);

    // Streams an arbitrarily large file (>100 MiB+) in bounded chunks strictly on a worker thread.
    // Returning false from `on_chunk` cancels streaming early and delivers bytes read so far to `on_done`.
    void stream_async(StrView path, usize chunk_bytes, ChunkCallback on_chunk, DoneCallback on_done);

    // Blocks until all currently queued async reads and streams have completed.
    void wait_all();

private:
    void finish_job() noexcept;

    struct MountRecord {
        foundation::io::vfs::mount_id id{};
        i32 priority = 0;
        u64 seq = 0;
        Str pack_id;
        std::shared_ptr<const foundation::io::mount> provider;
    };

    JobSystem& jobs_;
    mutable std::shared_mutex vfs_mtx_;
    foundation::io::vfs vfs_;
    std::vector<MountRecord> mounts_;
    u64 next_seq_ = 1;

    mutable std::mutex flight_mtx_;
    std::condition_variable flight_cv_;
    u64 in_flight_ = 0;
};

enum class VfsError : u8 {
    NotInitialized = 0,
    InvalidPath,
    NotFound,
    NoWriteDir,
    MountFailed,
    IoError,
};

// Single process-wide mutex serializing all global PhysFS operations across engine::core and foundation::host.
[[nodiscard]] std::mutex& physfs_global_mutex() noexcept;

// Caller-agnostic union Virtual File System.
// Supports mounting .pk4/.zip archives and loose /mods/ override directories, a confined write sandbox,
// strict path-traversal rejection, and symlink blocking.
class UnionVfs {
public:
    explicit UnionVfs(cstr argv0 = nullptr);
    ~UnionVfs();

    UnionVfs(const UnionVfs&) = delete;
    UnionVfs& operator=(const UnionVfs&) = delete;

    // Rejects empty paths, leading '/', '..', '\\', ':', NUL bytes, and ASCII control characters.
    [[nodiscard]] static bool is_safe_path(StrView virtual_path) noexcept;
    [[nodiscard]] static bool is_safe_dir_path(StrView virtual_dir) noexcept;

    [[nodiscard]] bool is_initialized() const noexcept { return initialized_; }

    // Mounts a .pk4/.zip archive or loose host directory into the union search path.
    // prepend=true places the mount ahead of existing mounts (ideal for /mods/ overrides).
    [[nodiscard]] Expected<void, VfsError> mount(StrView host_path, StrView mount_point = {}, bool prepend = true);
    [[nodiscard]] bool unmount(StrView host_path);

    // Configures the confined write sandbox directory (all writes are restricted strictly inside host_dir).
    [[nodiscard]] Expected<void, VfsError> set_write_dir(StrView host_dir);
    [[nodiscard]] Expected<void, VfsError> write_file(StrView virtual_path, ByteSpan data);
    [[nodiscard]] Expected<void, VfsError> mkdir(StrView virtual_path);
    [[nodiscard]] Expected<void, VfsError> remove_file(StrView virtual_path);

    [[nodiscard]] bool exists(StrView virtual_path) const;
    [[nodiscard]] Expected<std::vector<byte>, VfsError> read_file(StrView virtual_path) const;
    [[nodiscard]] Expected<std::vector<Str>, VfsError> list_dir(StrView virtual_dir = {}) const;
    [[nodiscard]] Opt<Str> real_dir(StrView virtual_path) const;

    // Exposes this union VFS as a foundation::io::mount for AsyncVfs worker-thread reads.
    [[nodiscard]] std::shared_ptr<const foundation::io::mount> as_mount() const;

private:
    bool initialized_ = false;
    bool owns_write_dir_ = false;
    std::vector<Str> mounted_paths_;
};

} // namespace engine::vfs

namespace engine::core {
using namespace engine::vfs;
} // namespace engine::core
