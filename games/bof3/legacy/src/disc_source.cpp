#include <bof3/legacy/disc_source.hpp>
#include <engine/core/log.hpp>
#include <foundation/host/files.hpp>
#include <foundation/paths/utf8.hpp>

#include "disc_index.hpp"
#include "disc_layout.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cctype>
#include <limits>
#include <mutex>
#include <utility>

namespace bof3::legacy {
namespace {
namespace fs = std::filesystem;
using disc::lowercase;
using disc::sector_bytes;
using foundation::io::byte_source;
using foundation::io::read_error;
using foundation::io::read_exact;
using foundation::paths::path_to_utf8;

class SectorFile final : public byte_source {
public:
    SectorFile(std::shared_ptr<const byte_source> image, u64 lba, u64 size, disc::SectorLayout layout)
        : source_(std::move(image)), lba_(lba), size_(size), layout_(layout) {}

    [[nodiscard]] u64 size() const noexcept override { return size_; }

    [[nodiscard]] Expected<usize, read_error> read_at(u64 offset, MutByteSpan out) const override {
        if (offset > size_) return std::unexpected(read_error::out_of_range);
        const auto count = static_cast<usize>(std::min<u64>(size_ - offset, out.size()));
        out = out.first(count);
        while (!out.empty()) {
            const auto inner = static_cast<usize>(offset % sector_bytes);
            const auto chunk = layout_.stride == sector_bytes ? out.size() : std::min(out.size(), sector_bytes - inner);
            const auto start = layout_.offset(lba_ + offset / sector_bytes) + inner;
            if (!read_exact(*source_, start, out.first(chunk))) return std::unexpected(read_error::source_failed);
            out = out.subspan(chunk);
            offset += chunk;
        }
        return count;
    }

private:
    std::shared_ptr<const byte_source> source_;
    u64 lba_;
    u64 size_;
    disc::SectorLayout layout_;
};

bool is_stream(StrView name) {
    return name.ends_with(".str") || name.ends_with(".xa");
}

Str key_of(const fs::path& path) {
    auto key = lowercase(path_to_utf8(path));
    std::ranges::replace(key, '\\', '/');
    if (const auto semi = key.find(';'); semi != Str::npos) key.resize(semi);
    return key;
}

bool is_disc_file(StrView key) {
    return key == "system.cnf" || key == "slus_004.22" || key.starts_with("bin/") || key.starts_with("logo/");
}

Expected<u32, Str> host_size(const fs::path& path, StrView key) {
    auto bytes = fs::file_size(path);
    if (is_stream(key)) {
        auto source = foundation::host::open_file_source(path);
        if (!source) return std::unexpected("cannot open stream: " + path_to_utf8(path));
        const auto layout = disc::stream_layout(**source);
        if (layout.has_xa()) bytes = bytes / layout.stride * sector_bytes;
    }
    if (bytes > std::numeric_limits<u32>::max())
        return std::unexpected("disc file exceeds ISO size range: " + path_to_utf8(path));
    return static_cast<u32>(bytes);
}

void bind_extracted_sectors(std::vector<DiscFileEntry>& entries, ByteSpan executable) {
    std::vector<DiscFileEntry*> slots;
    for (auto& entry : entries) {
        const StrView path = entry.path;
        if ((path.starts_with("bin/") && (path.ends_with(".emi") || path.ends_with(".str"))) ||
            (path.starts_with("logo/") && (path.ends_with(".str") || path.ends_with(".exe")))) {
            slots.push_back(&entry);
        }
    }
    // ISO names sort in uppercase. Lowercasing would place BMAG_XA before BMAGIC.
    std::ranges::sort(slots, [](const auto* a, const auto* b) {
        const auto upper = [](u8 ch) { return std::toupper(ch); };
        return std::ranges::lexicographical_compare(a->path, b->path, {}, upper, upper);
    });
    for (const StrView root : {"system.cnf", "slus_004.22"}) {
        const auto it = std::ranges::find(entries, root, &DiscFileEntry::path);
        if (it == entries.end()) return;
        slots.push_back(&*it);
    }
    auto start = disc_sector(executable, 0);
    if (!start || !*start) return;
    for (usize i = 0; i < slots.size(); ++i) {
        const auto end = disc_sector(executable, i + 1);
        if (!end || *end <= *start || slots[i]->size > (*end - *start) * sector_bytes) return;
        start = end;
    }
    for (usize i = 0; i < slots.size(); ++i) slots[i]->lba = *disc_sector(executable, i);
}

using Paths = ankerl::unordered_dense::map<Str, fs::path>;
using Names = ankerl::unordered_dense::map<Str, usize>;
struct Index {
    std::vector<DiscFileEntry> entries;
    Paths local;
    Names by_path;

    [[nodiscard]] Expected<void, Str> overlay(const disc::Location& location) {
        for (const auto& item : fs::recursive_directory_iterator(location.folder)) {
            if (!item.is_regular_file()) continue;
            const auto relative = item.path().lexically_relative(location.folder);
            const auto key = key_of(relative);
            if (key.empty() || !is_disc_file(key)) continue;
            if (!local.emplace(key, item.path()).second)
                return std::unexpected("duplicate extracted disc path: " + key);
            auto size = host_size(item.path(), key);
            if (!size) return std::unexpected(size.error());
            const auto [it, inserted] = by_path.emplace(key, entries.size());
            if (inserted)
                entries.push_back({key, 0, *size});
            else
                entries[it->second].size = *size;
        }
        return {};
    }
};

Expected<void, Str> bind_executable(Index& index) {
    const auto exe = index.local.find("slus_004.22");
    if (exe == index.local.end()) return std::unexpected("missing SLUS_004.22");
    auto source = foundation::host::open_file_source(exe->second);
    if (!source) return std::unexpected("cannot open SLUS_004.22");
    const auto limit = disc_table_offset + (index.entries.size() + 1) * sizeof(u32);
    std::vector<byte> table(static_cast<usize>(std::min<u64>(limit, (*source)->size())));
    if (!read_exact(**source, 0, table)) return std::unexpected("cannot read disc sector table");
    bind_extracted_sectors(index.entries, table);
    return {};
}

Expected<Index, Str> index_files(const disc::Location& location) {
    Index index;
    if (location.image) {
        auto files = disc::image_files(*location.image);
        if (!files) {
            if (location.tree != disc::Tree::Complete) return std::unexpected(files.error());
        } else
            index.entries = std::move(*files);
    }
    index.by_path.reserve(index.entries.size());
    for (usize i = 0; i < index.entries.size(); ++i) {
        if (!index.by_path.emplace(index.entries[i].path, i).second)
            return std::unexpected("duplicate image path: " + index.entries[i].path);
    }
    if (location.tree != disc::Tree::None) {
        auto overlay = index.overlay(location);
        if (!overlay) return std::unexpected(overlay.error());
        if (location.tree == disc::Tree::Complete) {
            auto bound = bind_executable(index);
            if (!bound) return std::unexpected(bound.error());
        }
    }
    return index;
}
} // namespace

struct DiscSource::State {
    Index index;
    fs::path path;
    std::shared_ptr<const byte_source> image;
    disc::SectorLayout layout{};
    bool directory = false;
    mutable std::mutex mtx;
    engine::core::BoundedLruCache<Str, std::shared_ptr<const std::vector<byte>>> file_lru{128u,
                                                                                          usize{16} * 1024 * 1024};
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
    return state_ ? state_->layout.stride : 0;
}
u32 DiscSource::sector_data_offset() const noexcept {
    return state_ ? state_->layout.data_offset : 0;
}
bool DiscSource::has_raw_xa_sectors() const noexcept {
    return state_ && state_->layout.has_xa();
}

Expected<void, Str> DiscSource::open(StrView source_path) {
    auto location = disc::locate(source_path, "SLUS_004.22");
    if (!location) return std::unexpected(location.error());
    if (!location->image && location->tree != disc::Tree::Complete)
        return std::unexpected("extracted disc folder requires SYSTEM.CNF and SLUS_004.22");
    try {
        auto index = index_files(*location);
        if (!index) return std::unexpected(index.error());
        const auto& image = location->image;
        if (image && !image->layout.has_xa()) {
            ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine,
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
        if (e.path.ends_with(lower_suffix)) {
            out.push_back(e);
        }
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
    if (!foundation::io::read_exact(*state_->image, offset, out).has_value()) {
        return std::unexpected(Str("failed to read disc image"));
    }
    return {};
}

Expected<std::unique_ptr<byte_source>, Str> DiscSource::open_file(StrView path) const {
    const auto entry = find_file(path);
    if (!entry) return std::unexpected("disc file not found: " + Str(path));
    if (const auto local = host_path(entry->path)) {
        auto file = foundation::host::open_file_source(*local);
        if (!file) return std::unexpected("cannot open extracted disc file: " + path_to_utf8(*local));
        if (is_stream(entry->path)) {
            const auto layout = disc::stream_layout(**file);
            if (layout.has_xa()) return std::make_unique<SectorFile>(std::move(*file), 0, entry->size, layout);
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
    if (!read_exact(**file, 0, data)) return std::unexpected("short disc file read: " + key);
    if (count == (*file)->size()) {
        const auto limit = cache_stats().max_bytes;
        if (limit == 0 || count <= limit) {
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

void DiscSource::read_file_async(StrView normalized_path, engine::core::JobSystem& jobs,
                                 std::function<void(Expected<std::vector<byte>, Str>)> on_done) const {
    Str path_copy(normalized_path);
    jobs.submit_async([source = *this, path_copy = std::move(path_copy), cb = std::move(on_done)](u32) {
        cb(source.read_file(path_copy));
    });
}

void DiscSource::prefetch_files(Span<const StrView> normalized_paths, engine::core::JobSystem& jobs,
                                bool enabled) const {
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
                ENGINE_LOG_CH_WARN(engine::core::LogChannel::Engine, result.error());
            }
        });
    }
}

void DiscSource::set_cache_budget(usize max_entries, usize max_bytes) const {
    if (!state_) return;
    std::scoped_lock lock(state_->mtx);
    state_->file_lru.set_budget(max_entries, max_bytes);
}

engine::core::LruCacheStats DiscSource::cache_stats() const {
    if (!state_) return {};
    std::scoped_lock lock(state_->mtx);
    return state_->file_lru.stats();
}

void DiscSource::clear_cache() const {
    if (!state_) return;
    std::scoped_lock lock(state_->mtx);
    state_->file_lru.clear();
}

} // namespace bof3::legacy
