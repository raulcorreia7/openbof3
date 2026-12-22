#include <engine/base/log.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>

#include "disc_index.hpp"
#include "disc_source_internal.hpp"

#include <algorithm>
#include <limits>
#include <mutex>
#include <utility>

namespace bof3::importer {
namespace {

namespace fs = std::filesystem;
using core::path_to_utf8;
using disc::lowercase;
using disc_src::Index;
using disc_src::SectorFile;
using io::byte_source;
using io::read_exact;

constexpr usize kDefaultCacheEntries = 128u;
constexpr usize kDefaultCacheBytes = usize{16} * 1024u * 1024u;

} // namespace

struct DiscSource::State {
    Index index;
    fs::path path;
    std::shared_ptr<const byte_source> image;
    disc::SectorLayout layout{};
    bool directory = false;
    mutable std::mutex mtx;
    core::BoundedLRUCache<Str, std::shared_ptr<const std::vector<byte>>> file_lru{kDefaultCacheEntries,
                                                                                  kDefaultCacheBytes};
};

DiscSource::DiscSource() : state_(std::make_shared<State>()) {}

const fs::path& DiscSource::bin_path() const noexcept {
    static const fs::path empty;
    return state_ ? state_->path : empty;
}

bool DiscSource::is_open() const noexcept {
    return state_ && !state_->path.empty();
}
bool DiscSource::is_directory() const noexcept {
    return state_ && state_->directory;
}
bool DiscSource::has_image() const noexcept {
    return state_ && state_->image != nullptr;
}
bool DiscSource::has_host_files() const noexcept {
    return state_ && !state_->index.local.empty();
}
u32 DiscSource::sector_size() const noexcept {
    return state_ ? state_->layout.stride : 0u;
}
u32 DiscSource::sector_data_offset() const noexcept {
    return state_ ? state_->layout.data_offset : 0u;
}
bool DiscSource::has_raw_xa_sectors() const noexcept {
    return state_ && state_->layout.has_xa();
}

Expected<void, Str> DiscSource::open(StrView source_path) {
    auto location = disc::locate(source_path, "SLUS_004.22");
    if (!location) return std::unexpected(location.error());
    if (!location->image && location->tree != disc::Tree::Complete) {
        return std::unexpected("extracted disc folder requires SYSTEM.CNF and SLUS_004.22");
    }
    try {
        auto index = disc_src::index_files(*location);
        if (!index) return std::unexpected(index.error());
        const auto& image = location->image;
        if (image && !image->layout.has_xa()) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                               "disc image lacks raw XA sector headers: " + path_to_utf8(image->path));
        }
        auto next = std::make_shared<State>();
        next->index = std::move(*index);
        next->directory = location->tree == disc::Tree::Complete;
        next->path = next->directory ? location->folder : image->path;
        if (image) {
            next->image = image->source;
            next->layout = image->layout;
        }
        const auto budget = cache_stats();
        if (budget.max_entries) next->file_lru.set_budget(budget.max_entries, budget.max_bytes);
        state_ = std::move(next);
        return {};
    } catch (const fs::filesystem_error& e) {
        return std::unexpected(e.what());
    }
}

std::vector<DiscFileEntry> DiscSource::list_files(StrView suffix_filter) const {
    if (!state_) return {};
    if (suffix_filter.empty()) return state_->index.entries;
    const Str lower_suffix = lowercase(suffix_filter);
    std::vector<DiscFileEntry> out;
    for (const auto& e : state_->index.entries) {
        if (e.path.ends_with(lower_suffix)) out.push_back(e);
    }
    return out;
}

Opt<DiscFileEntry> DiscSource::find_file(StrView normalized_path) const {
    if (!state_) return {};
    const auto& index = state_->index;
    const auto it = index.by_path.find(lowercase(normalized_path));
    if (it == index.by_path.end()) return {};
    return index.entries[it->second];
}

Opt<fs::path> DiscSource::host_path(StrView normalized_path) const {
    if (!has_host_files()) return {};
    const auto& paths = state_->index.local;
    const auto it = paths.find(lowercase(normalized_path));
    if (it == paths.end()) return {};
    return it->second;
}

Expected<void, Str> DiscSource::read_image(u64 offset, MutByteSpan out) const {
    if (!has_image()) return std::unexpected(Str("disc reader has no backing image"));
    if (!io::read_exact(*state_->image, offset, out).has_value()) {
        return std::unexpected(Str("failed to read disc image"));
    }
    return {};
}

Expected<std::unique_ptr<byte_source>, Str> DiscSource::open_file(StrView path) const {
    const auto entry = find_file(path);
    if (!entry) return std::unexpected("disc file not found: " + Str(path));
    if (const auto local = host_path(entry->path)) {
        auto file = platform::open_file_source(*local);
        if (!file) return std::unexpected("cannot open extracted disc file: " + path_to_utf8(*local));
        if (disc_src::is_stream(entry->path)) {
            const auto layout = disc::stream_layout(**file);
            if (layout.has_xa()) return std::make_unique<SectorFile>(std::move(*file), 0u, entry->size, layout);
        }
        return std::move(*file);
    }
    if (!has_image()) return std::unexpected("disc reader has no backing image");
    return std::make_unique<SectorFile>(state_->image, entry->lba, entry->size, state_->layout);
}

Expected<std::vector<byte>, Str> DiscSource::read_file_prefix(StrView normalized_path, usize max_bytes) const {
    if (!is_open()) return std::unexpected(Str("disc reader is not open"));
    const Str key = lowercase(normalized_path);
    if (state_) {
        std::scoped_lock lock(state_->mtx);
        if (auto* hit = state_->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            const auto& cached = **hit;
            const usize take = std::min(cached.size(), max_bytes);
            return std::vector<byte>(cached.begin(), cached.begin() + static_cast<isize>(take));
        }
    }

    auto file = open_file(key);
    if (!file) return std::unexpected(file.error());
    const auto count = static_cast<usize>(std::min<u64>((*file)->size(), max_bytes));
    std::vector<byte> data(count);
    if (!read_exact(**file, 0u, data)) return std::unexpected("short disc file read: " + key);
    if (count == (*file)->size()) {
        const auto limit = cache_stats().max_bytes;
        if (limit == 0u || count <= limit) {
            auto shared = std::make_shared<const std::vector<byte>>(data);
            std::scoped_lock lock(state_->mtx);
            (void)state_->file_lru.put(key, std::move(shared), count);
        }
    }
    return data;
}

Expected<std::vector<byte>, Str> DiscSource::read_file(StrView normalized_path) const {
    return read_file_prefix(normalized_path, std::numeric_limits<usize>::max());
}

void DiscSource::read_file_async(StrView normalized_path, core::JobSystem& jobs,
                                 std::function<void(Expected<std::vector<byte>, Str>)> on_done) const {
    Str path_copy(normalized_path);
    jobs.submit_async([source = *this, path_copy = std::move(path_copy), cb = std::move(on_done)](u32) {
        cb(source.read_file(path_copy));
    });
}

void DiscSource::prefetch_files(Span<const StrView> normalized_paths, core::JobSystem& jobs, bool enabled) const {
    if (!enabled || !is_open() || normalized_paths.empty()) return;
    for (const StrView p : normalized_paths) {
        if (p.empty()) continue;
        Str key = lowercase(p);
        if (state_) {
            std::scoped_lock lock(state_->mtx);
            if (state_->file_lru.contains(key)) continue;
        }
        jobs.submit_async([source = *this, key = std::move(key)](u32) {
            if (auto result = source.read_file(key); !result) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Engine, result.error());
            }
        });
    }
}

void DiscSource::set_cache_budget(usize max_entries, usize max_bytes) const {
    if (!state_) return;
    std::scoped_lock lock(state_->mtx);
    state_->file_lru.set_budget(max_entries, max_bytes);
}

core::LRUCacheStats DiscSource::cache_stats() const {
    if (!state_) return {};
    std::scoped_lock lock(state_->mtx);
    return state_->file_lru.stats();
}

void DiscSource::clear_cache() const {
    if (!state_) return;
    std::scoped_lock lock(state_->mtx);
    state_->file_lru.clear();
}

} // namespace bof3::importer
