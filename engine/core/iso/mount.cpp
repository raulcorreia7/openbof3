#include <engine/core/bytes.hpp>
#include <engine/core/fs/files.hpp>
#include <engine/core/iso/mount.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/name_table.hpp>

#include "../fs/backend.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace platform {
namespace {

namespace fs = std::filesystem;
using core::byte;
using core::ByteSpan;
using core::MutByteSpan;
using core::PathFromUtf8;
using core::PathToUtf8;
using core::ReadLe;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::Mount;
using io::NameTable;
using io::ReadError;
using io::ReadExact;
using io::VfsError;

constexpr u64 kPvdSector = 16u;
constexpr usize kPvdIdOffset = 1u;
constexpr usize kPvdIdLen = 5u;
constexpr usize kPvdVersionOffset = 6u;
constexpr usize kPvdRootRecordOffset = 156u;
constexpr usize kDirExtentLbaOffset = 2u;
constexpr usize kDirDataLengthOffset = 10u;
constexpr usize kDirFlagsOffset = 25u;
constexpr u8 kDirFlagDirectory = 0x02u;
constexpr usize kDirNameLenOffset = 32u;
constexpr usize kDirNameOffset = 33u;
constexpr usize kMinDirRecordBytes = 34u;
constexpr usize kXaSystemUseMinBytes = 14u;
constexpr usize kXaSignatureOffset = 6u;
constexpr usize kXaAttrOffset = 4u;
constexpr u16 kXaAttrForm2Mask = 0x1000u;
constexpr u16 kXaAttrInterleavedMask = 0x2000u;
constexpr usize kSubheaderBytes = 8u;
constexpr usize kSubheaderCopyOffset = 4u;
constexpr u8 kSubmodeVideoBit = 0x02u;
constexpr u8 kSubmodeAudioBit = 0x04u;
constexpr u8 kSubmodeForm2Bit = 0x20u;
constexpr u64 kMaxCueFileBytes = 64u * 1024u;
constexpr usize kMaxBulkReadBytes = 2u * core::kBytesPerMiB;

struct PvdInfo {
    IsoSectorLayout layout;
    u32 root_lba = 0u;
    u32 root_size = 0u;
};

struct IsoEntry {
    std::string path;
    u32 lba = 0u;
    u32 logical_size = 0u;
    bool mode2_stream = false;
};

[[nodiscard]] std::optional<std::string> ParseCueFileLine(std::string_view line) {
    constexpr std::string_view kFileKeyword = "file";
    const std::string_view trimmed = core::TrimAscii(line);
    if (trimmed.size() < kFileKeyword.size() + 1u ||
        !core::EqualsIgnoreCaseAscii(trimmed.substr(0u, kFileKeyword.size()), kFileKeyword) ||
        !core::IsAsciiSpace(trimmed[kFileKeyword.size()])) {
        return std::nullopt;
    }
    const std::string_view rest = core::TrimAscii(trimmed.substr(kFileKeyword.size()));
    if (rest.empty()) return std::nullopt;
    if (rest.front() == '"') {
        const usize q2 = rest.find('"', 1u);
        if (q2 != std::string_view::npos && q2 > 1u) return std::string(rest.substr(1u, q2 - 1u));
        return std::nullopt;
    }
    usize end = 0u;
    while (end < rest.size() && !core::IsAsciiSpace(rest[end])) ++end;
    if (end == 0u) return std::nullopt;
    return std::string(rest.substr(0u, end));
}

[[nodiscard]] std::optional<std::string> ParseCueFirstTrack(const ByteSource& source) {
    const u64 size = source.size();
    if (size == 0u || size > kMaxCueFileBytes) return std::nullopt;
    std::string text(static_cast<usize>(size), '\0');
    if (!ReadExact(source, 0u, std::as_writable_bytes(std::span{text})).has_value()) return std::nullopt;
    if (text.find('\0') != std::string::npos) return std::nullopt;

    std::string_view remaining = text;
    while (!remaining.empty()) {
        const usize nl = remaining.find('\n');
        const std::string_view line = nl == std::string_view::npos ? remaining : remaining.substr(0u, nl);
        if (auto track = ParseCueFileLine(line)) return track;
        if (nl == std::string_view::npos) break;
        remaining.remove_prefix(nl + 1u);
    }
    return std::nullopt;
}

struct ResolvedCueTarget {
    backend::directory_handle parent_dir;
    std::string filename;
    fs::path full_path;
};

[[nodiscard]] std::expected<std::vector<std::string>, VfsError> ParseCueRelativeComponents(std::string_view raw) {
    if (raw.empty() || raw.contains('\0') || raw.contains(':')) return std::unexpected(VfsError::InvalidPath);
    std::string normalized(raw);
    std::ranges::replace(normalized, '\\', '/');
    if (normalized.front() == '/' || normalized.back() == '/') return std::unexpected(VfsError::InvalidPath);

    std::vector<std::string> parts;
    usize start = 0u;
    for (;;) {
        const usize slash = normalized.find('/', start);
        const usize end = slash == std::string::npos ? normalized.size() : slash;
        const std::string_view part = std::string_view{normalized}.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return std::unexpected(VfsError::InvalidPath);
        parts.emplace_back(part);
        if (slash == std::string::npos) break;
        start = slash + 1u;
    }
    return parts;
}

[[nodiscard]] std::expected<std::string, VfsError>
FindChildCaseInsensitiveRooted(const backend::directory_handle& dir, std::string_view wanted, bool want_dir) {
    if (const auto exact = backend::StatEntry(dir, wanted); exact) {
        if (exact->reparse) return std::unexpected(VfsError::Denied);
        if (want_dir ? exact->directory : exact->regular) return std::string(wanted);
        return std::unexpected(VfsError::Denied);
    } else if (exact.error() != VfsError::NotFound) {
        return std::unexpected(exact.error());
    }

    const std::string lowered = core::ToLowerAscii(wanted);
    std::optional<std::string> match;
    bool saw_reparse = false;
    const auto walked = backend::ForEachEntry(
        dir, [&](std::string_view entry_name, const backend::EntryStatus& status) -> std::expected<void, VfsError> {
            if (!core::EqualsIgnoreCaseAscii(entry_name, lowered)) return {};
            if (status.reparse) {
                saw_reparse = true;
                return {};
            }
            if (!(want_dir ? status.directory : status.regular)) return {};
            if (match) return std::unexpected(VfsError::Ambiguous);
            match = std::string(entry_name);
            return {};
        });
    if (!walked) return std::unexpected(walked.error());
    if (match) return *match;
    if (saw_reparse) return std::unexpected(VfsError::Denied);
    return std::unexpected(VfsError::NotFound);
}

[[nodiscard]] std::expected<ResolvedCueTarget, VfsError> ResolveCueTarget(const fs::path& cue_path,
                                                                          std::string_view name) {
    auto parts = ParseCueRelativeComponents(name);
    if (!parts) return std::unexpected(parts.error());

    const fs::path root = cue_path.has_parent_path() ? cue_path.parent_path() : fs::path(".");
    auto current = backend::OpenRoot(root, backend::RootAccess::Read);
    if (!current) return std::unexpected(current.error());

    fs::path resolved_path = root;
    for (usize i = 0u; i + 1u < parts->size(); ++i) {
        auto matched = FindChildCaseInsensitiveRooted(*current, (*parts)[i], true);
        if (!matched) return std::unexpected(matched.error());
        auto next = backend::OpenDirectory(*current, *matched);
        if (!next) return std::unexpected(next.error());
        current = std::move(*next);
        resolved_path /= PathFromUtf8(*matched);
    }

    auto leaf = FindChildCaseInsensitiveRooted(*current, parts->back(), false);
    if (!leaf) return std::unexpected(leaf.error());
    resolved_path /= PathFromUtf8(*leaf);
    return ResolvedCueTarget{std::move(*current), std::move(*leaf), std::move(resolved_path)};
}

[[nodiscard]] std::expected<PvdInfo, VfsError> ProbePvd(const ByteSource& backing) {
    constexpr std::array<IsoSectorLayout, 4> kLayouts = {{
        {static_cast<u32>(kRawSectorBytes), kRawMode2DataOffset},
        {static_cast<u32>(kMode2SectorBytes), kMode2DataOffset},
        {static_cast<u32>(kIsoSectorBytes), 0u},
        {static_cast<u32>(kRawSectorBytes), kRawMode1DataOffset},
    }};
    std::array<byte, kIsoSectorBytes> sector{};
    const u64 total_size = backing.size();
    for (const IsoSectorLayout& layout : kLayouts) {
        if (total_size % layout.stride != 0u || total_size / layout.stride <= kPvdSector) continue;
        if (!ReadExact(backing, layout.SectorOffset(kPvdSector), sector).has_value()) continue;
        if (sector[0] != byte{1} || std::memcmp(sector.data() + kPvdIdOffset, "CD001", kPvdIdLen) != 0 ||
            sector[kPvdVersionOffset] != byte{1}) {
            continue;
        }
        const auto root_lba = ReadLe<u32>(ByteSpan{sector}, kPvdRootRecordOffset + kDirExtentLbaOffset);
        const auto root_size = ReadLe<u32>(ByteSpan{sector}, kPvdRootRecordOffset + kDirDataLengthOffset);
        if (!root_lba || !root_size) return std::unexpected(VfsError::Corrupt);
        return PvdInfo{layout, *root_lba, *root_size};
    }
    return std::unexpected(VfsError::Corrupt);
}

[[nodiscard]] bool HasXaSystemUseMode2(ByteSpan record, usize name_len) noexcept {
    const usize su_offset = kDirNameOffset + name_len + ((name_len & 1u) == 0u ? 1u : 0u);
    if (record.size() < su_offset + kXaSystemUseMinBytes) return false;
    const ByteSpan su = record.subspan(su_offset);
    if (su[kXaSignatureOffset] != byte{'X'} || su[kXaSignatureOffset + 1u] != byte{'A'}) return false;
    // XA attributes are big-endian 16-bit at offset 4.
    const u16 attrs = static_cast<u16>((std::to_integer<u16>(su[kXaAttrOffset]) << 8u) |
                                       std::to_integer<u16>(su[kXaAttrOffset + 1u]));
    return (attrs & (kXaAttrForm2Mask | kXaAttrInterleavedMask)) != 0u;
}

[[nodiscard]] bool HasMode2StreamSubheader(const ByteSource& backing, const IsoSectorLayout& layout, u32 lba) noexcept {
    if (!layout.HasMode2Subheader()) return false;
    std::array<byte, kSubheaderBytes> sub{};
    if (!ReadExact(backing, layout.SubheaderOffset(lba), sub).has_value()) return false;
    if (std::memcmp(sub.data(), sub.data() + kSubheaderCopyOffset, kSubheaderCopyOffset) != 0) return false;
    const u8 submode = std::to_integer<u8>(sub[2]);
    return (submode & (kSubmodeForm2Bit | kSubmodeAudioBit | kSubmodeVideoBit)) != 0u;
}

[[nodiscard]] bool IsStreamExtension(std::string_view lower_path) noexcept {
    return lower_path.ends_with(".str") || lower_path.ends_with(".xa");
}

struct IsoIndexer {
    const ByteSource& backing;
    IsoSectorLayout layout;
    u64 total_sectors = 0u;
    std::vector<IsoEntry> pending_dirs;
    std::vector<u32> seen_dirs;
    std::vector<IsoEntry> files;

    [[nodiscard]] bool AddEntry(IsoEntry entry, bool is_dir) {
        const u64 sector_count = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
        if (u64{entry.lba} + sector_count > total_sectors) return false;
        if (!is_dir) {
            files.push_back(std::move(entry));
            return true;
        }
        if (sector_count == 0u) return false;
        const auto pos = std::ranges::lower_bound(seen_dirs, entry.lba);
        if (pos != seen_dirs.end() && *pos == entry.lba) return false;
        seen_dirs.insert(pos, entry.lba);
        pending_dirs.push_back(std::move(entry));
        return true;
    }

    [[nodiscard]] static bool IsValidIsoName(std::string_view name) noexcept {
        return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\") == std::string_view::npos &&
               !name.contains('\0');
    }

    [[nodiscard]] bool IsMode2Stream(ByteSpan data, usize name_len, std::string_view full_path, u32 lba,
                                     u32 size) const {
        if (!layout.HasMode2Subheader() || size == 0u) return false;
        return HasXaSystemUseMode2(data, name_len) || IsStreamExtension(full_path) ||
               HasMode2StreamSubheader(backing, layout, lba);
    }

    [[nodiscard]] bool ParseRecord(std::string_view parent, ByteSpan data) {
        if (data.size() < kMinDirRecordBytes) return false;
        const auto name_len = std::to_integer<usize>(data[kDirNameLenOffset]);
        if (name_len == 0u || name_len > data.size() - kDirNameOffset) return false;
        if (name_len == 1u && std::to_integer<u8>(data[kDirNameOffset]) < 2u) return true;

        std::string_view name(reinterpret_cast<const char*>(data.data() + kDirNameOffset), name_len);
        name = name.substr(0u, name.find(';'));
        if (!IsValidIsoName(name)) return false;

        std::string full_path(parent);
        if (!full_path.empty()) full_path += '/';
        full_path += core::ToLowerAscii(name);

        const auto lba = ReadLe<u32>(data, kDirExtentLbaOffset);
        const auto size = ReadLe<u32>(data, kDirDataLengthOffset);
        if (!lba || !size) return false;

        const bool is_dir = (std::to_integer<u8>(data[kDirFlagsOffset]) & kDirFlagDirectory) != 0u;
        const bool mode2_stream = !is_dir && IsMode2Stream(data, name_len, full_path, *lba, *size);
        return AddEntry(IsoEntry{std::move(full_path), *lba, *size, mode2_stream}, is_dir);
    }

    [[nodiscard]] bool WalkDirectory(const IsoEntry& folder) {
        std::array<byte, kIsoSectorBytes> sector{};
        u64 remaining = folder.logical_size;
        for (u64 lba = folder.lba; remaining > 0u; ++lba) {
            if (!ReadExact(backing, layout.SectorOffset(lba), sector).has_value()) return false;
            const auto used = static_cast<usize>(std::min<u64>(sector.size(), remaining));
            ByteSpan data = ByteSpan{sector}.first(used);
            while (!data.empty() && data.front() != byte{0}) {
                const auto record_len = std::to_integer<usize>(data.front());
                if (record_len > data.size() || !ParseRecord(folder.path, data.first(record_len))) return false;
                data = data.subspan(record_len);
            }
            remaining -= used;
        }
        return true;
    }
};

} // namespace

bool CopyStridedBulk(const ByteSource& backing, IsoSectorLayout layout, u64 lba, usize sector_bytes, bool use_subheader,
                     u64 offset, MutByteSpan dst) {
    const usize stride = layout.stride;
    const usize max_sectors = std::max<usize>(usize{1}, kMaxBulkReadBytes / stride);
    const auto first_inner = static_cast<usize>(offset % sector_bytes);
    const usize first_avail = sector_bytes - first_inner;
    const usize total_sectors =
        1u + (dst.size() > first_avail ? (dst.size() - first_avail - 1u) / sector_bytes + 1u : 0u);
    auto raw = std::make_unique_for_overwrite<byte[]>(std::min(total_sectors, max_sectors) * stride);

    usize remaining_sectors = total_sectors;
    while (!dst.empty()) {
        const auto inner = static_cast<usize>(offset % sector_bytes);
        const u64 sector_lba = lba + offset / sector_bytes;
        const u64 batch_pos =
            (use_subheader ? layout.SubheaderOffset(sector_lba) : layout.SectorOffset(sector_lba)) + inner;
        const usize avail = sector_bytes - inner;
        if (dst.size() <= avail) return ReadExact(backing, batch_pos, dst).has_value();

        const usize batch_sectors = std::min(remaining_sectors, max_sectors);
        const usize last_idx = batch_sectors - 1u;
        const usize batch_logical = std::min(dst.size(), avail + last_idx * sector_bytes);
        const usize last_len = batch_logical - (avail + (last_idx - 1u) * sector_bytes);
        const usize raw_bytes = last_idx * stride + last_len - inner;
        if (!ReadExact(backing, batch_pos, MutByteSpan{raw.get(), raw_bytes}).has_value()) return false;

        std::memcpy(dst.data(), raw.get(), avail);
        dst = dst.subspan(avail);
        offset += avail;
        usize raw_off = stride - inner;
        for (usize s = 1u; s < batch_sectors; ++s) {
            const usize take = std::min(dst.size(), sector_bytes);
            std::memcpy(dst.data(), raw.get() + raw_off, take);
            dst = dst.subspan(take);
            offset += take;
            raw_off += stride;
        }
        remaining_sectors -= batch_sectors;
    }
    return true;
}

namespace {

[[nodiscard]] std::expected<usize, ReadError> ReadIsoSectorRange(const ByteSource& backing, IsoSectorLayout layout,
                                                                 u64 lba, u64 size, usize sector_bytes,
                                                                 bool use_subheader, u64 offset, MutByteSpan out) {
    if (offset > size) return std::unexpected(ReadError::OutOfRange);
    const auto count = static_cast<usize>(std::min<u64>(size - offset, out.size()));
    MutByteSpan dst = out.first(count);
    if (dst.empty()) return 0u;

    const auto inner = static_cast<usize>(offset % sector_bytes);
    const u64 sector_lba = lba + offset / sector_bytes;
    const u64 first_pos =
        (use_subheader ? layout.SubheaderOffset(sector_lba) : layout.SectorOffset(sector_lba)) + inner;
    if (layout.stride == static_cast<u32>(sector_bytes) || dst.size() <= sector_bytes - inner) {
        if (!ReadExact(backing, first_pos, dst).has_value()) return std::unexpected(ReadError::SourceFailed);
        return count;
    }
    if (!CopyStridedBulk(backing, layout, lba, sector_bytes, use_subheader, offset, dst)) {
        return std::unexpected(ReadError::SourceFailed);
    }
    return count;
}

class IsoForm1Source final : public ByteSource {
public:
    IsoForm1Source(std::shared_ptr<const ByteSource> backing, u64 lba, u64 size, IsoSectorLayout layout)
        : m_backing(std::move(backing)), m_lba(lba), m_size(size), m_layout(layout) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] std::expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        return ReadIsoSectorRange(*m_backing, m_layout, m_lba, m_size, kIsoSectorBytes, false, offset, out);
    }

private:
    std::shared_ptr<const ByteSource> m_backing;
    u64 m_lba = 0u;
    u64 m_size = 0u;
    IsoSectorLayout m_layout{};
};

class IsoMode2StreamSource final : public ByteSource {
public:
    IsoMode2StreamSource(std::shared_ptr<const ByteSource> backing, u64 lba, u64 sector_count, IsoSectorLayout layout)
        : m_backing(std::move(backing)), m_lba(lba), m_size(sector_count * kMode2SectorBytes), m_layout(layout) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] std::expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        return ReadIsoSectorRange(*m_backing, m_layout, m_lba, m_size, kMode2SectorBytes, true, offset, out);
    }

private:
    std::shared_ptr<const ByteSource> m_backing;
    u64 m_lba = 0u;
    u64 m_size = 0u;
    IsoSectorLayout m_layout{};
};

class IsoMount final : public Mount {
public:
    IsoMount(std::shared_ptr<const ByteSource> backing, IsoSectorLayout layout, NameTable names,
             std::vector<IsoEntry> entries)
        : m_backing(std::move(backing)), m_layout(layout), m_names(std::move(names)), m_entries(std::move(entries)) {}

    [[nodiscard]] std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (const auto index = m_names.find(path)) {
            const IsoEntry& entry = m_entries[*index];
            if (entry.mode2_stream) {
                const u64 sectors = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
                return EntryInfo{sectors * kMode2SectorBytes, false};
            }
            return EntryInfo{entry.logical_size, false};
        }
        if (m_names.IsDirectory(path)) return EntryInfo{0u, true};
        return std::unexpected(VfsError::NotFound);
    }

    [[nodiscard]] std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        const IsoEntry& entry = m_entries[*index];
        if (entry.mode2_stream) {
            const u64 sectors = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
            return std::make_unique<IsoMode2StreamSource>(m_backing, entry.lba, sectors, m_layout);
        }
        return std::make_unique<IsoForm1Source>(m_backing, entry.lba, entry.logical_size, m_layout);
    }

    [[nodiscard]] std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        return m_names.List(directory);
    }

private:
    std::shared_ptr<const ByteSource> m_backing;
    IsoSectorLayout m_layout{};
    NameTable m_names;
    std::vector<IsoEntry> m_entries;
};

} // namespace

std::expected<IsoSectorLayout, VfsError> DetectIsoLayout(const ByteSource& backing) {
    auto pvd = ProbePvd(backing);
    if (!pvd) return std::unexpected(pvd.error());
    return pvd->layout;
}

std::expected<fs::path, VfsError> ResolveCueTrackPath(const fs::path& cue_path) {
    if (!core::EqualsIgnoreCaseAscii(PathToUtf8(cue_path.extension()), ".cue")) {
        return std::unexpected(VfsError::InvalidPath);
    }
    auto file = OpenFileSource(cue_path);
    if (!file) return std::unexpected(file.error());
    auto track_name = ParseCueFirstTrack(**file);
    if (!track_name) return std::unexpected(VfsError::Corrupt);
    auto resolved = ResolveCueTarget(cue_path, *track_name);
    if (!resolved) return std::unexpected(resolved.error());
    return std::move(resolved->full_path);
}

std::expected<std::shared_ptr<const Mount>, VfsError> MakeIsoMount(std::shared_ptr<const ByteSource> backing,
                                                                   std::vector<IsoFileRecord>* out_entries) {
    if (!backing) return std::unexpected(VfsError::Io);
    auto pvd = ProbePvd(*backing);
    if (!pvd) return std::unexpected(pvd.error());

    IsoIndexer indexer{*backing, pvd->layout, backing->size() / pvd->layout.stride, {}, {}, {}};
    if (!indexer.AddEntry(IsoEntry{{}, pvd->root_lba, pvd->root_size, false}, true)) {
        return std::unexpected(VfsError::Corrupt);
    }
    while (!indexer.pending_dirs.empty()) {
        IsoEntry folder = std::move(indexer.pending_dirs.back());
        indexer.pending_dirs.pop_back();
        if (!indexer.WalkDirectory(folder)) return std::unexpected(VfsError::Corrupt);
    }

    if (out_entries) {
        out_entries->clear();
        out_entries->reserve(indexer.files.size());
        for (const IsoEntry& entry : indexer.files) {
            out_entries->push_back(IsoFileRecord{entry.path, entry.lba, entry.logical_size});
        }
    }

    std::vector<std::string_view> raw_names;
    raw_names.reserve(indexer.files.size());
    for (const IsoEntry& entry : indexer.files) raw_names.push_back(entry.path);
    auto names = NameTable::Build(raw_names);
    if (!names) return std::unexpected(names.error());

    return std::make_shared<const IsoMount>(std::move(backing), pvd->layout, std::move(*names),
                                            std::move(indexer.files));
}

std::expected<std::shared_ptr<const Mount>, VfsError> MakeIsoMount(const fs::path& path) {
    const std::string ext = core::ToLowerAscii(PathToUtf8(path.extension()));
    auto file = OpenFileSource(path);
    if (!file) return std::unexpected(file.error());

    if (ext == ".cue") {
        auto track_name = ParseCueFirstTrack(**file);
        if (!track_name) return std::unexpected(VfsError::Corrupt);
        auto resolved = ResolveCueTarget(path, *track_name);
        if (!resolved) return std::unexpected(resolved.error());
        file = backend::OpenFile(resolved->parent_dir, resolved->filename);
        if (!file) return std::unexpected(file.error());
    }

    std::shared_ptr<const ByteSource> shared_backing(std::move(*file));
    return MakeIsoMount(std::move(shared_backing));
}

} // namespace platform
