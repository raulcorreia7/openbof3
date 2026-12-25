#pragma once

// Caller-agnostic Virtual File System (io):
//   - AsyncVFS: worker-thread async reads/streaming over io::vfs + core::JobSystem
//   - Zstd compression/decompression helpers and IFileWatcher contract.
// Backend implementation details are isolated strictly in vfs.cpp.

#include <engine/core/io/vfs.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace io {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::i32;
using core::JobSystem;
using core::kBytesPerMiB;
using core::Opt;
using core::Str;
using core::StrView;
using core::u64;
using core::u8;
using core::usize;

enum class ZstdError : u8 {
    InvalidInput = 0,
    OutputTooLarge,
    CorruptFrame,
    InternalError,
};

inline constexpr i32 kDefaultZstdCompressionLevel = 3;
inline constexpr usize kDefaultZstdMaxOutputBytes = usize{256} * kBytesPerMiB;

[[nodiscard]] Expected<std::vector<byte>, ZstdError> ZstdCompress(ByteSpan input,
                                                                  i32 level = kDefaultZstdCompressionLevel);

// Decompresses a Zstd frame with a configurable maximum output size safety cap (prevents zip-bomb OOM).
[[nodiscard]] Expected<std::vector<byte>, ZstdError>
ZstdDecompress(ByteSpan input, usize max_output_bytes = kDefaultZstdMaxOutputBytes);

// OS-agnostic file watcher interface (implemented by host/client providers without leaking OS headers into
// core).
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

[[nodiscard]] WatchAssetKind ClassifyWatchedPath(StrView path) noexcept;

class IFileWatcher {
public:
    virtual ~IFileWatcher() = default;
    virtual bool WatchDirectory(StrView directory) = 0;
    [[nodiscard]] virtual std::vector<FileChangeEvent> PollChanges() = 0;
    virtual void Stop() = 0;
};

// Executes all io::vfs byte_source reads strictly on JobSystem worker threads.
class AsyncVFS {
public:
    using ReadResult = Expected<std::vector<byte>, io::VfsError>;
    using ReadCallback = std::function<void(ReadResult)>;
    using ChunkCallback = std::function<bool(u64 offset, ByteSpan chunk)>;
    using DoneCallback = std::function<void(Expected<u64, io::VfsError> total_bytes)>;

    explicit AsyncVFS(JobSystem& jobs, io::Vfs initial_vfs = {});
    ~AsyncVFS();

    AsyncVFS(const AsyncVFS&) = delete;
    AsyncVFS& operator=(const AsyncVFS&) = delete;

    io::Vfs::mount_id AddMount(std::shared_ptr<const io::Mount> provider, i32 priority, Str pack_id = {});
    io::Vfs::mount_id AddMount(std::shared_ptr<const io::Mount> provider);
    bool RemoveMount(io::Vfs::mount_id id);

    // Deterministic VFS provenance: returns the winning pack_id for `virtual_path` (highest priority first).
    [[nodiscard]] Opt<Str> ResolveProvenance(StrView virtual_path) const;

    [[nodiscard]] io::Vfs Snapshot() const;

    // Reads an entire file asynchronously on a worker thread.
    void ReadAsync(StrView path, ReadCallback on_complete);

    // Streams an arbitrarily large file (>100 MiB+) in bounded chunks strictly on a worker thread.
    // Returning false from `on_chunk` cancels streaming early and delivers bytes read so far to `on_done`.
    void StreamAsync(StrView path, usize chunk_bytes, ChunkCallback on_chunk, DoneCallback on_done);

    // Blocks until all currently queued async reads and streams have completed.
    void WaitAll();

private:
    void FinishJob() noexcept;

    struct MountRecord {
        io::Vfs::mount_id id{};
        i32 priority = 0;
        u64 seq = 0;
        Str pack_id;
        std::shared_ptr<const io::Mount> provider;
    };

    JobSystem& m_jobs;
    mutable std::shared_mutex m_vfs_mtx;
    io::Vfs m_vfs;
    std::vector<MountRecord> m_mounts;
    u64 m_next_seq = 1;

    mutable std::mutex m_flight_mtx;
    std::condition_variable m_flight_cv;
    u64 m_in_flight = 0;
};

} // namespace io
