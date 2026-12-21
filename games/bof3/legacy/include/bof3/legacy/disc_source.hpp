#pragma once

#include <engine/core/jobs.hpp>
#include <engine/core/lru_cache.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <foundation/io/source.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace bof3::legacy {
using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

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
    [[nodiscard]] Expected<void, Str> open(StrView source_path);
    [[nodiscard]] const std::filesystem::path& bin_path() const noexcept;
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] bool is_directory() const noexcept;
    [[nodiscard]] bool has_image() const noexcept;
    [[nodiscard]] bool has_host_files() const noexcept;
    [[nodiscard]] u32 sector_size() const noexcept;
    [[nodiscard]] u32 sector_data_offset() const noexcept;
    [[nodiscard]] bool has_raw_xa_sectors() const noexcept;

    [[nodiscard]] std::vector<DiscFileEntry> list_files(StrView suffix_filter = {}) const;
    [[nodiscard]] Opt<DiscFileEntry> find_file(StrView normalized_path) const;
    [[nodiscard]] Expected<std::unique_ptr<foundation::io::byte_source>, Str> open_file(StrView path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> read_file(StrView normalized_path) const;
    [[nodiscard]] Expected<std::vector<byte>, Str> read_file_prefix(StrView normalized_path, usize max_bytes) const;
    [[nodiscard]] Opt<std::filesystem::path> host_path(StrView normalized_path) const;
    // Reads raw bytes from the anchored backing image at an absolute offset.
    [[nodiscard]] Expected<void, Str> read_image(u64 offset, MutByteSpan out) const;

    void read_file_async(StrView normalized_path, engine::core::JobSystem& jobs,
                         std::function<void(Expected<std::vector<byte>, Str>)> on_done) const;

    // Predictive background doorway/area prefetch into the bounded O(1) LRU cache.
    // Forced no-op when `enabled` is false (deterministic/vanilla modes).
    void prefetch_files(Span<const StrView> normalized_paths, engine::core::JobSystem& jobs, bool enabled) const;

    void set_cache_budget(usize max_entries, usize max_bytes) const;
    [[nodiscard]] engine::core::LruCacheStats cache_stats() const;
    void clear_cache() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

// Compatibility alias for existing retail adapter callers.
using DiscCueReader = DiscSource;

} // namespace bof3::legacy
