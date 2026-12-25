#include <engine/core/fs/files.hpp>
#include <engine/core/utf8.hpp>

#include "disc_index.hpp"
#include "disc_layout.hpp"
#include "disc_source_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace bof3::assets::import::disc_src {
namespace {

using core::PathToUtf8;
using disc::kSectorBytes;
using disc::Lowercase;
using io::ReadExact;

constexpr usize kMaxBulkReadBytes = 2u * core::kBytesPerMiB;

Str KeyOf(const fs::path& path) {
    auto key = Lowercase(PathToUtf8(path));
    std::ranges::replace(key, '\\', '/');
    if (const auto semi = key.find(';'); semi != Str::npos) key.resize(semi);
    return key;
}

bool IsDiscFile(StrView key) {
    return key == "system.cnf" || key == "slus_004.22" || key.starts_with("bin/") || key.starts_with("logo/");
}

bool IsIndexedSectorFile(StrView path) {
    const bool bin_file = path.starts_with("bin/") && (path.ends_with(".emi") || path.ends_with(".str"));
    const bool logo_file = path.starts_with("logo/") && (path.ends_with(".str") || path.ends_with(".exe"));
    return bin_file || logo_file;
}

Expected<u32, Str> HostSize(const fs::path& path, StrView key) {
    auto bytes = fs::file_size(path);
    if (IsStream(key)) {
        auto source = platform::OpenFileSource(path);
        if (!source) return std::unexpected("cannot open stream: " + PathToUtf8(path));
        const auto layout = disc::StreamLayout(**source);
        if (layout.HasXa()) bytes = bytes / layout.stride * kSectorBytes;
    }
    if (bytes > std::numeric_limits<u32>::max()) {
        return std::unexpected("disc file exceeds ISO size range: " + PathToUtf8(path));
    }
    return static_cast<u32>(bytes);
}

std::vector<DiscFileEntry*> CollectSectorSlots(std::vector<DiscFileEntry>& entries) {
    std::vector<DiscFileEntry*> slots;
    for (auto& entry : entries) {
        if (IsIndexedSectorFile(entry.path)) slots.push_back(&entry);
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

void BindExtractedSectors(std::vector<DiscFileEntry>& entries, ByteSpan executable) {
    const auto slots = CollectSectorSlots(entries);
    if (slots.empty()) return;
    auto start = DiscSector(executable, 0u);
    if (!start || !*start) return;
    for (usize i = 0; i < slots.size(); ++i) {
        const auto end = DiscSector(executable, i + 1u);
        if (!end || *end <= *start || slots[i]->size > (*end - *start) * kSectorBytes) return;
        start = end;
    }
    for (usize i = 0; i < slots.size(); ++i) slots[i]->lba = *DiscSector(executable, i);
}

Expected<void, Str> BindExecutable(Index& index) {
    const auto exe = index.local.find("slus_004.22");
    if (exe == index.local.end()) return std::unexpected("missing SLUS_004.22");
    auto source = platform::OpenFileSource(exe->second);
    if (!source) return std::unexpected("cannot open SLUS_004.22");
    const auto limit = kDiscTableOffset + (index.entries.size() + 1u) * sizeof(u32);
    std::vector<byte> table(static_cast<usize>(std::min<u64>(limit, (*source)->size())));
    if (!ReadExact(**source, 0u, table)) return std::unexpected("cannot read disc sector table");
    BindExtractedSectors(index.entries, table);
    return {};
}

} // namespace

SectorFile::SectorFile(std::shared_ptr<const ByteSource> image, u64 lba, u64 size, disc::SectorLayout layout)
    : m_source(std::move(image)), m_lba(lba), m_size(size), m_layout(layout) {}

u64 SectorFile::size() const noexcept {
    return m_size;
}

[[nodiscard]] bool CopyStridedSectors(const ByteSource& source, disc::SectorLayout layout, u64 lba, u64 offset,
                                      MutByteSpan out) {
    const usize stride = layout.stride;
    const usize max_sectors = std::max<usize>(usize{1}, kMaxBulkReadBytes / stride);
    const auto first_inner = static_cast<usize>(offset % kSectorBytes);
    const usize first_avail = kSectorBytes - first_inner;
    const usize total_sectors =
        1u + (out.size() > first_avail ? (out.size() - first_avail - 1u) / kSectorBytes + 1u : 0u);
    auto raw = std::make_unique_for_overwrite<byte[]>(std::min(total_sectors, max_sectors) * stride);

    usize remaining_sectors = total_sectors;
    while (!out.empty()) {
        const auto inner = static_cast<usize>(offset % kSectorBytes);
        const u64 batch_pos = layout.Offset(lba + offset / kSectorBytes) + inner;
        const usize avail = kSectorBytes - inner;
        if (out.size() <= avail) return ReadExact(source, batch_pos, out).has_value();

        const usize batch_sectors = std::min(remaining_sectors, max_sectors);
        const usize last_idx = batch_sectors - 1u;
        const usize batch_logical = std::min(out.size(), avail + last_idx * kSectorBytes);
        const usize last_len = batch_logical - (avail + (last_idx - 1u) * kSectorBytes);
        const usize raw_bytes = last_idx * stride + last_len - inner;
        if (!ReadExact(source, batch_pos, MutByteSpan{raw.get(), raw_bytes}).has_value()) return false;

        std::memcpy(out.data(), raw.get(), avail);
        out = out.subspan(avail);
        offset += avail;
        usize raw_off = stride - inner;
        for (usize s = 1u; s < batch_sectors; ++s) {
            const usize take = std::min(out.size(), kSectorBytes);
            std::memcpy(out.data(), raw.get() + raw_off, take);
            out = out.subspan(take);
            offset += take;
            raw_off += stride;
        }
        remaining_sectors -= batch_sectors;
    }
    return true;
}

Expected<usize, ReadError> SectorFile::ReadAt(u64 offset, MutByteSpan out) const {
    if (offset > m_size) return std::unexpected(ReadError::OutOfRange);
    const auto count = static_cast<usize>(std::min<u64>(m_size - offset, out.size()));
    out = out.first(count);
    if (out.empty()) return 0u;

    const auto inner = static_cast<usize>(offset % kSectorBytes);
    const u64 first_pos = m_layout.Offset(m_lba + offset / kSectorBytes) + inner;
    if (m_layout.stride == kSectorBytes || out.size() <= kSectorBytes - inner) {
        if (!ReadExact(*m_source, first_pos, out)) return std::unexpected(ReadError::SourceFailed);
        return count;
    }
    if (!CopyStridedSectors(*m_source, m_layout, m_lba, offset, out)) {
        return std::unexpected(ReadError::SourceFailed);
    }
    return count;
}

bool IsStream(StrView name) {
    return name.ends_with(".str") || name.ends_with(".xa");
}

Expected<void, Str> Index::Overlay(const disc::Location& location) {
    for (const auto& item : fs::recursive_directory_iterator(location.folder)) {
        if (!item.is_regular_file()) continue;
        const auto relative = item.path().lexically_relative(location.folder);
        const auto key = KeyOf(relative);
        if (key.empty() || !IsDiscFile(key)) continue;
        if (!local.emplace(key, item.path()).second) {
            return std::unexpected("duplicate extracted disc path: " + key);
        }
        auto size = HostSize(item.path(), key);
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

namespace {

Expected<Index, Str> FinalizeIndex(const disc::Location& location, std::vector<DiscFileEntry> image_entries) {
    Index index;
    index.entries = std::move(image_entries);
    index.by_path.reserve(index.entries.size());
    for (usize i = 0; i < index.entries.size(); ++i) {
        if (!index.by_path.emplace(index.entries[i].path, i).second) {
            return std::unexpected("duplicate image path: " + index.entries[i].path);
        }
    }
    if (location.tree != disc::Tree::None) {
        auto overlay = index.Overlay(location);
        if (!overlay) return std::unexpected(overlay.error());
        if (location.tree == disc::Tree::Complete) {
            auto bound = BindExecutable(index);
            if (!bound) return std::unexpected(bound.error());
        }
    }
    return index;
}

} // namespace

Expected<Index, Str> IndexFiles(const disc::Location& location) {
    std::vector<DiscFileEntry> image_entries;
    if (location.image) {
        auto files = disc::ImageFiles(*location.image);
        if (!files) {
            if (location.tree != disc::Tree::Complete) return std::unexpected(files.error());
        } else {
            image_entries = std::move(*files);
        }
    }
    return FinalizeIndex(location, std::move(image_entries));
}

Expected<Index, Str> IndexFiles(const disc::Location& location, std::vector<DiscFileEntry> image_entries) {
    std::ranges::sort(image_entries, {}, &DiscFileEntry::path);
    return FinalizeIndex(location, std::move(image_entries));
}

} // namespace bof3::assets::import::disc_src
