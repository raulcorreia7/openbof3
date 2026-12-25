#include <engine/core/bytes.hpp>
#include <engine/core/fs/files.hpp>
#include <engine/core/iso/iso_mount.hpp>
#include <engine/core/types.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/name_table.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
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

[[nodiscard]] std::string LowercaseAscii(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

[[nodiscard]] std::string_view TrimAscii(std::string_view text) noexcept {
    while (!text.empty() && std::isspace(static_cast<u8>(text.front()))) text.remove_prefix(1u);
    while (!text.empty() && std::isspace(static_cast<u8>(text.back()))) text.remove_suffix(1u);
    return text;
}

[[nodiscard]] std::optional<std::string> ParseCueFileLine(std::string_view line) {
    constexpr std::string_view kFileKeyword = "file";
    const std::string_view trimmed = TrimAscii(line);
    if (trimmed.size() < kFileKeyword.size() + 1u ||
        LowercaseAscii(trimmed.substr(0u, kFileKeyword.size())) != kFileKeyword ||
        !std::isspace(static_cast<u8>(trimmed[kFileKeyword.size()]))) {
        return std::nullopt;
    }
    const std::string_view rest = TrimAscii(trimmed.substr(kFileKeyword.size()));
    if (rest.empty()) return std::nullopt;
    if (rest.front() == '"') {
        const usize q2 = rest.find('"', 1u);
        if (q2 != std::string_view::npos && q2 > 1u) return std::string(rest.substr(1u, q2 - 1u));
        return std::nullopt;
    }
    usize end = 0u;
    while (end < rest.size() && !std::isspace(static_cast<u8>(rest[end]))) ++end;
    if (end == 0u) return std::nullopt;
    return std::string(rest.substr(0u, end));
}

[[nodiscard]] std::optional<std::string> ParseCueFirstTrack(const ByteSource& source) {
    const u64 size = source.size();
    if (size == 0u || size > kMaxCueFileBytes) return std::nullopt;
    std::string text(static_cast<usize>(size), '\0');
    if (!ReadExact(source, 0u, std::as_writable_bytes(std::span{text})).has_value()) return std::nullopt;
    if (text.find('\0') != std::string::npos) return std::nullopt;

    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (auto track = ParseCueFileLine(line)) return track;
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<fs::path> FindChildCaseInsensitive(const fs::path& folder, const fs::path& name) {
    std::error_code ec;
    auto direct = folder / name;
    if (fs::exists(direct, ec)) return direct;
    const std::string wanted = LowercaseAscii(PathToUtf8(name));
    std::optional<fs::path> match;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (LowercaseAscii(PathToUtf8(it->path().filename())) != wanted) continue;
        if (match) return std::nullopt;
        match = it->path();
    }
    return ec ? std::nullopt : match;
}

[[nodiscard]] std::optional<fs::path> ResolveCueTarget(const fs::path& cue_path, std::string name) {
    std::ranges::replace(name, '\\', '/');
    const fs::path relative = PathFromUtf8(name);
    if (relative.empty()) return std::nullopt;
    const fs::path root = cue_path.has_parent_path() ? cue_path.parent_path() : fs::path(".");
    std::error_code ec;
    if (fs::path exact = root / relative; fs::is_regular_file(exact, ec)) return exact;
    fs::path current = root;
    for (const auto& part : relative) {
        const auto next = FindChildCaseInsensitive(current, part);
        if (!next) return FindChildCaseInsensitive(root, relative.filename());
        current = *next;
    }
    if (!fs::is_regular_file(current, ec)) return std::nullopt;
    return current;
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
    std::unordered_set<u32> seen_dirs;
    std::vector<IsoEntry> files;

    [[nodiscard]] bool AddEntry(IsoEntry entry, bool is_dir) {
        const u64 sector_count = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
        if (u64{entry.lba} + sector_count > total_sectors) return false;
        if (!is_dir) {
            files.push_back(std::move(entry));
            return true;
        }
        if (sector_count == 0u || !seen_dirs.insert(entry.lba).second) return false;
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
        full_path += LowercaseAscii(name);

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

[[nodiscard]] bool CopyStridedBulk(const ByteSource& backing, IsoSectorLayout layout, u64 lba, usize sector_bytes,
                                   bool use_subheader, u64 offset, MutByteSpan dst) {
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
    auto file = OpenFileSource(cue_path);
    if (!file) return std::unexpected(file.error());
    auto track_name = ParseCueFirstTrack(**file);
    if (!track_name) return std::unexpected(VfsError::Corrupt);
    auto resolved = ResolveCueTarget(cue_path, std::move(*track_name));
    if (!resolved) return std::unexpected(VfsError::NotFound);
    return *resolved;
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
    const std::string ext = LowercaseAscii(PathToUtf8(path.extension()));
    fs::path image_path = path;
    auto file = OpenFileSource(image_path);
    if (!file) return std::unexpected(file.error());

    if (auto track_name = ParseCueFirstTrack(**file)) {
        auto resolved = ResolveCueTarget(image_path, std::move(*track_name));
        if (!resolved) return std::unexpected(VfsError::NotFound);
        image_path = std::move(*resolved);
        file = OpenFileSource(image_path);
        if (!file) return std::unexpected(file.error());
    } else if (ext == ".cue") {
        return std::unexpected(VfsError::Corrupt);
    }

    std::shared_ptr<const ByteSource> shared_backing(std::move(*file));
    return MakeIsoMount(std::move(shared_backing));
}

} // namespace platform
