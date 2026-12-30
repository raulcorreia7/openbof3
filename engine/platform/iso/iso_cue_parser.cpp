#include <engine/core/bytes.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/iso/mount.hpp>

#include "iso_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace platform {

namespace fs = std::filesystem;

namespace {

using core::byte;
using core::ByteSpan;
using core::PathFromUtf8;
using core::PathToUtf8;
using core::ReadLe;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using io::ByteSource;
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

[[nodiscard]] core::Opt<core::Str> ParseCueFileLine(core::StrView line) {
    constexpr core::StrView kFileKeyword = "file";
    const core::StrView trimmed = core::TrimAscii(line);
    if (trimmed.size() < kFileKeyword.size() + 1u ||
        !core::EqualsIgnoreCaseAscii(trimmed.substr(0u, kFileKeyword.size()), kFileKeyword) ||
        !core::IsAsciiSpace(trimmed[kFileKeyword.size()])) {
        return std::nullopt;
    }
    const core::StrView rest = core::TrimAscii(trimmed.substr(kFileKeyword.size()));
    if (rest.empty()) return std::nullopt;
    if (rest.front() == '"') {
        const usize q2 = rest.find('"', 1u);
        return (q2 != core::StrView::npos && q2 > 1u) ? core::Opt<core::Str>{core::Str(rest.substr(1u, q2 - 1u))}
                                                      : std::nullopt;
    }
    usize end = 0u;
    while (end < rest.size() && !core::IsAsciiSpace(rest[end])) ++end;
    return end > 0u ? core::Opt<core::Str>{core::Str(rest.substr(0u, end))} : std::nullopt;
}

[[nodiscard]] core::Expected<std::vector<core::Str>, VfsError> ParseCueRelativeComponents(core::StrView raw) {
    if (raw.empty() || raw.contains('\0') || raw.contains(':')) return std::unexpected(VfsError::InvalidPath);
    core::Str normalized(raw);
    std::ranges::replace(normalized, '\\', '/');
    if (normalized.front() == '/' || normalized.back() == '/') return std::unexpected(VfsError::InvalidPath);

    std::vector<core::Str> parts;
    usize start = 0u;
    for (;;) {
        const usize slash = normalized.find('/', start);
        const usize end = slash == core::Str::npos ? normalized.size() : slash;
        const core::StrView part = core::StrView{normalized}.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return std::unexpected(VfsError::InvalidPath);
        parts.emplace_back(part);
        if (slash == core::Str::npos) break;
        start = slash + 1u;
    }
    return parts;
}

[[nodiscard]] core::Expected<core::Str, VfsError> FindChildCaseInsensitiveRooted(const backend::directory_handle& dir,
                                                                                 core::StrView wanted, bool want_dir) {
    if (const auto exact = backend::StatEntry(dir, wanted); exact) {
        if (exact->reparse) return std::unexpected(VfsError::Denied);
        if (want_dir ? exact->directory : exact->regular) return core::Str(wanted);
        return std::unexpected(VfsError::Denied);
    } else if (exact.error() != VfsError::NotFound) {
        return std::unexpected(exact.error());
    }

    const core::Str lowered = core::ToLowerAscii(wanted);
    core::Opt<core::Str> match;
    bool saw_reparse = false;
    const auto walked = backend::ForEachEntry(
        dir, [&](core::StrView entry_name, const backend::EntryStatus& status) -> core::Expected<void, VfsError> {
            if (!core::EqualsIgnoreCaseAscii(entry_name, lowered)) return {};
            if (status.reparse) {
                saw_reparse = true;
                return {};
            }
            if (!(want_dir ? status.directory : status.regular)) return {};
            if (match) return std::unexpected(VfsError::Ambiguous);
            match = core::Str(entry_name);
            return {};
        });
    if (!walked) return std::unexpected(walked.error());
    if (match) return *match;
    return std::unexpected(saw_reparse ? VfsError::Denied : VfsError::NotFound);
}

[[nodiscard]] bool HasXaSystemUseMode2(ByteSpan record, usize name_len) noexcept {
    const usize su_offset = kDirNameOffset + name_len + ((name_len & 1u) == 0u ? 1u : 0u);
    if (record.size() < su_offset + kXaSystemUseMinBytes) return false;
    const ByteSpan su = record.subspan(su_offset);
    if (su[kXaSignatureOffset] != byte{'X'} || su[kXaSignatureOffset + 1u] != byte{'A'}) return false;
    const u16 attrs = static_cast<u16>((std::to_integer<u16>(su[kXaAttrOffset]) << 8u) |
                                       std::to_integer<u16>(su[kXaAttrOffset + 1u]));
    return (attrs & (kXaAttrForm2Mask | kXaAttrInterleavedMask)) != 0u;
}

struct IsoIndexer {
    const ByteSource& backing;
    IsoSectorLayout layout;
    u64 total_sectors = 0u;
    std::vector<detail::IsoEntry> pending_dirs;
    std::vector<u32> seen_dirs;
    std::vector<detail::IsoEntry> files;

    [[nodiscard]] bool AddEntry(detail::IsoEntry entry, bool is_dir) {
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

    [[nodiscard]] detail::Mode2StreamState ClassifyMode2Stream(ByteSpan data, usize name_len, core::StrView full_path,
                                                               u32 size) const noexcept {
        if (!layout.HasMode2Subheader() || size == 0u) return detail::Mode2StreamState::Form1;
        if (HasXaSystemUseMode2(data, name_len) || full_path.ends_with(".str") || full_path.ends_with(".xa")) {
            return detail::Mode2StreamState::Stream;
        }
        // Defer physical sector subheader probing until Stat/Open touches this file so MakeIsoMount never
        // seeks across untouched file bodies on remote or large discs.
        return detail::Mode2StreamState::Unknown;
    }

    [[nodiscard]] bool ParseRecord(core::StrView parent, ByteSpan data) {
        if (data.size() < kMinDirRecordBytes) return false;
        const auto name_len = std::to_integer<usize>(data[kDirNameLenOffset]);
        if (name_len == 0u || name_len > data.size() - kDirNameOffset) return false;
        if (name_len == 1u && std::to_integer<u8>(data[kDirNameOffset]) < 2u) return true;

        core::StrView name(reinterpret_cast<const char*>(data.data() + kDirNameOffset), name_len);
        name = name.substr(0u, name.find(';'));
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != core::StrView::npos ||
            name.contains('\0')) {
            return false;
        }

        core::Str full_path(parent);
        if (!full_path.empty()) full_path += '/';
        full_path += core::ToLowerAscii(name);

        const auto lba = ReadLe<u32>(data, kDirExtentLbaOffset);
        const auto size = ReadLe<u32>(data, kDirDataLengthOffset);
        if (!lba || !size) return false;

        const bool is_dir = (std::to_integer<u8>(data[kDirFlagsOffset]) & kDirFlagDirectory) != 0u;
        const detail::Mode2StreamState mode2_state =
            is_dir ? detail::Mode2StreamState::Form1 : ClassifyMode2Stream(data, name_len, full_path, *size);
        return AddEntry(detail::IsoEntry{std::move(full_path), *lba, *size, mode2_state}, is_dir);
    }

    [[nodiscard]] bool WalkDirectory(const detail::IsoEntry& folder) {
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

} // namespace platform

namespace platform::detail {

bool HasMode2StreamSubheader(const io::ByteSource& backing, const IsoSectorLayout& layout, core::u32 lba) noexcept {
    if (!layout.HasMode2Subheader()) return false;
    std::array<byte, kSubheaderBytes> sub{};
    if (!ReadExact(backing, layout.SubheaderOffset(lba), sub).has_value()) return false;
    if (std::memcmp(sub.data(), sub.data() + kSubheaderCopyOffset, kSubheaderCopyOffset) != 0) return false;
    return (std::to_integer<u8>(sub[2]) & (kSubmodeForm2Bit | kSubmodeAudioBit | kSubmodeVideoBit)) != 0u;
}

core::Opt<core::Str> ParseCueFirstTrack(const ByteSource& source) {
    const u64 size = source.size();
    if (size == 0u || size > kMaxCueFileBytes) return std::nullopt;
    core::Str text(static_cast<usize>(size), '\0');
    if (!ReadExact(source, 0u, std::as_writable_bytes(std::span{text})).has_value()) return std::nullopt;
    if (text.find('\0') != core::Str::npos) return std::nullopt;

    core::StrView remaining = text;
    while (!remaining.empty()) {
        const usize nl = remaining.find('\n');
        const core::StrView line = nl == core::StrView::npos ? remaining : remaining.substr(0u, nl);
        if (auto track = ParseCueFileLine(line)) return track;
        if (nl == core::StrView::npos) break;
        remaining.remove_prefix(nl + 1u);
    }
    return std::nullopt;
}

core::Expected<ResolvedCueTarget, VfsError> ResolveCueTarget(const fs::path& cue_path, core::StrView name) {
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

core::Expected<PvdInfo, VfsError> ProbePvd(const ByteSource& backing) {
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

core::Expected<std::vector<IsoEntry>, VfsError> IndexIsoFiles(const ByteSource& backing, const PvdInfo& pvd) {
    IsoIndexer indexer{backing, pvd.layout, backing.size() / pvd.layout.stride, {}, {}, {}};
    if (!indexer.AddEntry(IsoEntry{{}, pvd.root_lba, pvd.root_size, Mode2StreamState::Form1}, true)) {
        return std::unexpected(VfsError::Corrupt);
    }
    while (!indexer.pending_dirs.empty()) {
        IsoEntry folder = std::move(indexer.pending_dirs.back());
        indexer.pending_dirs.pop_back();
        if (!indexer.WalkDirectory(folder)) return std::unexpected(VfsError::Corrupt);
    }
    return std::move(indexer.files);
}

} // namespace platform::detail

namespace platform {

core::Expected<IsoSectorLayout, VfsError> DetectIsoLayout(const ByteSource& backing) {
    auto pvd = detail::ProbePvd(backing);
    if (!pvd) return std::unexpected(pvd.error());
    return pvd->layout;
}

core::Expected<fs::path, VfsError> ResolveCueTrackPath(const fs::path& cue_path) {
    if (!core::EqualsIgnoreCaseAscii(PathToUtf8(cue_path.extension()), ".cue")) {
        return std::unexpected(VfsError::InvalidPath);
    }
    auto file = OpenFileSource(cue_path);
    if (!file) return std::unexpected(file.error());
    auto track_name = detail::ParseCueFirstTrack(**file);
    if (!track_name) return std::unexpected(VfsError::Corrupt);
    auto resolved = detail::ResolveCueTarget(cue_path, *track_name);
    if (!resolved) return std::unexpected(resolved.error());
    return std::move(resolved->full_path);
}

} // namespace platform
