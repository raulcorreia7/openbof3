#pragma once

#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/source.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace bof3::assets::import {
using ::core::byte;
using ::core::Expected;
using ::core::MutByteSpan;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::usize;

struct DiscFileEntry {
    Str path;     // normalized lowercase path, e.g. "bin/area001.emi"
    u32 lba = 0;  // ISO-9660 starting sector
    u32 size = 0; // byte size
};

// Read-only retail disc source supporting .cue/.bin/.iso/.img images, image folders,
// extracted PS1 disc trees, and mixed overlay folders with a bounded O(1) LRU cache.
// Extracted folders take precedence over image fallbacks in the same directory;
// partial folders overlay their files on the selected image and delegate misses to it.
class DiscSource {
public:
    DiscSource();

    // Copies, mounted readers and outstanding jobs retain the source selected at submission.
    [[nodiscard]] Expected<void, Str> Open(StrView source_path);
    [[nodiscard]] const std::filesystem::path& BinPath() const noexcept;
    [[nodiscard]] bool IsOpen() const noexcept;
    [[nodiscard]] bool IsDirectory() const noexcept;
    [[nodiscard]] bool IsRemote() const noexcept;
    [[nodiscard]] bool HasImage() const noexcept;
    [[nodiscard]] bool HasHostFiles() const noexcept;
    [[nodiscard]] u32 SectorSize() const noexcept;
    [[nodiscard]] u32 SectorDataOffset() const noexcept;
    [[nodiscard]] bool HasRawXaSectors() const noexcept;

    [[nodiscard]] std::vector<DiscFileEntry> ListFiles(StrView suffix_filter = {}) const;
    [[nodiscard]] Opt<DiscFileEntry> FindFile(StrView normalized_path) const;
    [[nodiscard]] Expected<std::unique_ptr<io::ByteSource>, Str> OpenFile(StrView path) const;
    [[nodiscard]] Expected<std::unique_ptr<io::ByteSource>, Str> OpenStream(StrView path) const;
    [[nodiscard]] Expected<std::shared_ptr<const std::vector<byte>>, Str> ReadFileShared(StrView normalized_path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> ReadFile(StrView normalized_path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> ReadFilePrefix(StrView normalized_path, usize max_bytes) const;
    [[nodiscard]] Opt<std::filesystem::path> HostPath(StrView normalized_path) const;
    // Reads raw bytes from the anchored backing image at an absolute offset.
    [[nodiscard]] Expected<void, Str> ReadImage(u64 offset, MutByteSpan out) const;

    void ReadFileAsync(StrView normalized_path, ::core::JobSystem& jobs,
                       std::function<void(Expected<std::vector<byte>, Str>)> on_done) const;

    // Predictive background doorway/area prefetch into the bounded O(1) LRU cache.
    // Forced no-op when `enabled` is false (deterministic/vanilla modes).
    void PrefetchFiles(Span<const StrView> normalized_paths, ::core::JobSystem& jobs, bool enabled) const;

    void SetCacheBudget(usize max_entries, usize max_bytes) const;
    [[nodiscard]] ::core::LRUCacheStats CacheStats() const;
    void ClearCache() const;

private:
    struct State;
    std::shared_ptr<State> m_state;
};

// Compatibility alias for existing retail adapter callers.
using DiscCueReader = DiscSource;

} // namespace bof3::assets::import
