#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>

#include "disc_index.hpp"
#include "disc_layout.hpp"
#include "disc_source_internal.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <utility>

namespace bof3::importer::disc_src {
namespace {

using core::path_to_utf8;
using disc::lowercase;
using disc::sector_bytes;
using io::read_exact;

Str key_of(const fs::path& path) {
    auto key = lowercase(path_to_utf8(path));
    std::ranges::replace(key, '\\', '/');
    if (const auto semi = key.find(';'); semi != Str::npos) key.resize(semi);
    return key;
}

bool is_disc_file(StrView key) {
    return key == "system.cnf" || key == "slus_004.22" || key.starts_with("bin/") || key.starts_with("logo/");
}

bool is_indexed_sector_file(StrView path) {
    const bool bin_file = path.starts_with("bin/") && (path.ends_with(".emi") || path.ends_with(".str"));
    const bool logo_file = path.starts_with("logo/") && (path.ends_with(".str") || path.ends_with(".exe"));
    return bin_file || logo_file;
}

Expected<u32, Str> host_size(const fs::path& path, StrView key) {
    auto bytes = fs::file_size(path);
    if (is_stream(key)) {
        auto source = platform::open_file_source(path);
        if (!source) return std::unexpected("cannot open stream: " + path_to_utf8(path));
        const auto layout = disc::stream_layout(**source);
        if (layout.has_xa()) bytes = bytes / layout.stride * sector_bytes;
    }
    if (bytes > std::numeric_limits<u32>::max()) {
        return std::unexpected("disc file exceeds ISO size range: " + path_to_utf8(path));
    }
    return static_cast<u32>(bytes);
}

std::vector<DiscFileEntry*> collect_sector_slots(std::vector<DiscFileEntry>& entries) {
    std::vector<DiscFileEntry*> slots;
    for (auto& entry : entries) {
        if (is_indexed_sector_file(entry.path)) slots.push_back(&entry);
    }
    // ISO names sort in uppercase. Lowercasing would place BMAG_XA before BMAGIC.
    std::ranges::sort(slots, [](const auto* a, const auto* b) {
        const auto upper = [](u8 ch) { return std::toupper(ch); };
        return std::ranges::lexicographical_compare(a->path, b->path, {}, upper, upper);
    });
    for (const StrView root : {"system.cnf", "slus_004.22"}) {
        const auto it = std::ranges::find(entries, root, &DiscFileEntry::path);
        if (it == entries.end()) return {};
        slots.push_back(&*it);
    }
    return slots;
}

void bind_extracted_sectors(std::vector<DiscFileEntry>& entries, ByteSpan executable) {
    const auto slots = collect_sector_slots(entries);
    if (slots.empty()) return;
    auto start = disc_sector(executable, 0u);
    if (!start || !*start) return;
    for (usize i = 0; i < slots.size(); ++i) {
        const auto end = disc_sector(executable, i + 1u);
        if (!end || *end <= *start || slots[i]->size > (*end - *start) * sector_bytes) return;
        start = end;
    }
    for (usize i = 0; i < slots.size(); ++i) slots[i]->lba = *disc_sector(executable, i);
}

Expected<void, Str> bind_executable(Index& index) {
    const auto exe = index.local.find("slus_004.22");
    if (exe == index.local.end()) return std::unexpected("missing SLUS_004.22");
    auto source = platform::open_file_source(exe->second);
    if (!source) return std::unexpected("cannot open SLUS_004.22");
    const auto limit = disc_table_offset + (index.entries.size() + 1u) * sizeof(u32);
    std::vector<byte> table(static_cast<usize>(std::min<u64>(limit, (*source)->size())));
    if (!read_exact(**source, 0u, table)) return std::unexpected("cannot read disc sector table");
    bind_extracted_sectors(index.entries, table);
    return {};
}

} // namespace

SectorFile::SectorFile(std::shared_ptr<const byte_source> image, u64 lba, u64 size, disc::SectorLayout layout)
    : source_(std::move(image)), lba_(lba), size_(size), layout_(layout) {}

u64 SectorFile::size() const noexcept {
    return size_;
}

Expected<usize, read_error> SectorFile::read_at(u64 offset, MutByteSpan out) const {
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

bool is_stream(StrView name) {
    return name.ends_with(".str") || name.ends_with(".xa");
}

Expected<void, Str> Index::overlay(const disc::Location& location) {
    for (const auto& item : fs::recursive_directory_iterator(location.folder)) {
        if (!item.is_regular_file()) continue;
        const auto relative = item.path().lexically_relative(location.folder);
        const auto key = key_of(relative);
        if (key.empty() || !is_disc_file(key)) continue;
        if (!local.emplace(key, item.path()).second) {
            return std::unexpected("duplicate extracted disc path: " + key);
        }
        auto size = host_size(item.path(), key);
        if (!size) return std::unexpected(size.error());
        const auto [it, inserted] = by_path.emplace(key, entries.size());
        if (inserted) {
            entries.push_back({key, 0u, *size});
        } else {
            entries[it->second].size = *size;
        }
    }
    return {};
}

Expected<Index, Str> index_files(const disc::Location& location) {
    Index index;
    if (location.image) {
        auto files = disc::image_files(*location.image);
        if (!files) {
            if (location.tree != disc::Tree::Complete) return std::unexpected(files.error());
        } else {
            index.entries = std::move(*files);
        }
    }
    index.by_path.reserve(index.entries.size());
    for (usize i = 0; i < index.entries.size(); ++i) {
        if (!index.by_path.emplace(index.entries[i].path, i).second) {
            return std::unexpected("duplicate image path: " + index.entries[i].path);
        }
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

} // namespace bof3::importer::disc_src
