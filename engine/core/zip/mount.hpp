#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/error.hpp>

#include <limits>
#include <memory>

namespace io {

class ByteSource;
class Mount;

// Budgets apply before allocating the directory or opening an entry. Callers
// importing larger packs can set their own policy independently of the format.
struct ZipLimits {
    static constexpr core::usize kDefaultMaxEntries = 65536u;
    static constexpr core::u64 kDefaultMaxFileSize = core::u64{64} * core::kBytesPerMiB;
    static constexpr core::u64 kDefaultMaxTotalSize = core::kBytesPerGiB;
    static constexpr core::u64 kDefaultMaxRatio = 1000u;
    static constexpr core::usize kDefaultMaxDirectoryBytes = core::usize{64} * core::kBytesPerMiB;
    static constexpr core::u64 kMovieMaxFileSize = core::u64{256} * core::kBytesPerMiB;
    static constexpr core::u64 kMovieMaxTotalSize = core::u64{4} * core::kBytesPerGiB;

    core::usize max_entries = kDefaultMaxEntries;
    core::u64 max_file_size = kDefaultMaxFileSize;
    core::u64 max_total_size = kDefaultMaxTotalSize;
    core::u64 max_ratio = kDefaultMaxRatio;
    core::usize max_directory_bytes = kDefaultMaxDirectoryBytes;

    [[nodiscard]] static constexpr ZipLimits Unlimited() noexcept {
        ZipLimits limits{};
        limits.max_entries = std::numeric_limits<core::usize>::max();
        limits.max_file_size = std::numeric_limits<core::u64>::max();
        limits.max_total_size = std::numeric_limits<core::u64>::max();
        limits.max_ratio = 0u;
        limits.max_directory_bytes = std::numeric_limits<core::usize>::max();
        return limits;
    }

    [[nodiscard]] static constexpr ZipLimits MovieCapable() noexcept {
        ZipLimits limits{};
        limits.max_file_size = kMovieMaxFileSize;
        limits.max_total_size = kMovieMaxTotalSize;
        return limits;
    }

    [[nodiscard]] static constexpr ZipLimits ModArchive() noexcept { return Unlimited(); }
};

// Single-volume ZIP or ZIP64, stored, deflated, or zstd. Unix symlink entries are
// omitted from the virtual directory. The mount owns its source
// and directory. Parallel opens require a source supporting concurrent read_at.
// Stored entries stream full-entry CRC32 pre-verification in bounded 64 KiB chunks
// before returning a random-access sliced ByteSource; compressed entries own their
// decoded bytes, checked against size and CRC.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeZipMount(std::shared_ptr<const io::ByteSource> source, ZipLimits limits = {});

} // namespace io
