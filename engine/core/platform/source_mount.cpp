#include <engine/core/io/name_table.hpp>
#include <engine/core/platform/files.hpp>
#include <engine/core/platform/iso_mount.hpp>
#include <engine/core/platform/source_mount.hpp>
#include <engine/core/types.hpp>
#include <engine/core/utf8.hpp>

#ifdef ENGINE_PLATFORM_HAS_ZIP
  #include <engine/core/platform/zip_mount.hpp>
#endif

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
using core::i32;
using core::MutByteSpan;
using core::PathToUtf8;
using core::u64;
using core::usize;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::Mount;
using io::ReadError;
using io::ReadExact;
using io::Vfs;
using io::VfsError;

constexpr std::array<byte, 12> kCdSyncPattern = {
    byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
};
constexpr usize kRawSubheaderCheckBytes = 24u;
constexpr usize kSubheaderCopyBytes = 4u;
constexpr usize kZipMagicBytes = 4u;

[[nodiscard]] std::string LowercaseAscii(std::string_view text) {
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

[[nodiscard]] bool IsRawMode2Stream(const ByteSource& source) noexcept {
    const u64 size = source.size();
    if (size < kRawSectorBytes || size % kRawSectorBytes != 0u) return false;
    std::array<byte, kRawSubheaderCheckBytes> header{};
    if (!ReadExact(source, 0u, header).has_value()) return false;
    if (std::memcmp(header.data(), kCdSyncPattern.data(), kCdSyncPattern.size()) != 0) return false;
    return std::memcmp(header.data() + kRawMode2SubheaderOffset,
                       header.data() + kRawMode2SubheaderOffset + kSubheaderCopyBytes, kSubheaderCopyBytes) == 0;
}

// Normalizes a raw 2352-byte-per-sector Mode-2 stream file into canonical 2336-byte subheader +
// payload sectors by stripping the 16-byte sync + header prefix from each sector.
class NormalizedMode2FileSource final : public ByteSource {
public:
    explicit NormalizedMode2FileSource(std::unique_ptr<ByteSource> inner)
        : m_inner(std::move(inner)), m_size((m_inner->size() / kRawSectorBytes) * kMode2SectorBytes) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] std::expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        if (offset > m_size) return std::unexpected(ReadError::OutOfRange);
        const auto count = static_cast<usize>(std::min<u64>(m_size - offset, out.size()));
        MutByteSpan dst = out.first(count);
        while (!dst.empty()) {
            const u64 sector = offset / kMode2SectorBytes;
            const auto inner = static_cast<usize>(offset % kMode2SectorBytes);
            const usize chunk = std::min(dst.size(), kMode2SectorBytes - inner);
            const u64 pos = sector * kRawSectorBytes + kRawMode2SubheaderOffset + inner;
            if (!ReadExact(*m_inner, pos, dst.first(chunk)).has_value()) {
                return std::unexpected(ReadError::SourceFailed);
            }
            dst = dst.subspan(chunk);
            offset += chunk;
        }
        return count;
    }

private:
    std::unique_ptr<ByteSource> m_inner;
    u64 m_size = 0u;
};

// Wraps a directory Mount to normalize raw 2352-byte Mode-2 stream files into canonical 2336-byte
// views and optionally filter out top-level backing optical image files in hybrid folders.
class NormalizedDirectoryMount final : public Mount {
public:
    NormalizedDirectoryMount(std::shared_ptr<const Mount> inner, std::vector<std::string> excluded_root_files)
        : m_inner(std::move(inner)), m_excluded(std::move(excluded_root_files)) {}

    [[nodiscard]] std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (IsExcluded(path)) return std::unexpected(VfsError::NotFound);
        auto info = m_inner->Stat(path);
        if (!info || info->directory) return info;
        if (info->size >= kRawSectorBytes && info->size % kRawSectorBytes == 0u) {
            auto opened = m_inner->Open(path);
            if (!opened) return std::unexpected(opened.error());
            if (IsRawMode2Stream(**opened)) {
                return EntryInfo{((*opened)->size() / kRawSectorBytes) * kMode2SectorBytes, false};
            }
        }
        return info;
    }

    [[nodiscard]] std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        if (IsExcluded(path)) return std::unexpected(VfsError::NotFound);
        auto opened = m_inner->Open(path);
        if (!opened) return opened;
        if (IsRawMode2Stream(**opened)) {
            return std::make_unique<NormalizedMode2FileSource>(std::move(*opened));
        }
        return opened;
    }

    [[nodiscard]] std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        auto entries = m_inner->List(directory);
        if (!entries || !directory.empty() || m_excluded.empty()) return entries;
        std::erase_if(*entries, [&](const DirEntry& entry) { return !entry.directory && IsExcluded(entry.name); });
        return entries;
    }

private:
    [[nodiscard]] bool IsExcluded(std::string_view path) const noexcept {
        return std::ranges::find(m_excluded, path) != m_excluded.end();
    }

    std::shared_ptr<const Mount> m_inner;
    std::vector<std::string> m_excluded;
};

class LayeredSourceMount final : public Mount {
public:
    explicit LayeredSourceMount(Vfs vfs) : m_vfs(std::move(vfs)) {}

    [[nodiscard]] std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        return m_vfs.Stat(path);
    }

    [[nodiscard]] std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        return m_vfs.Open(path);
    }

    [[nodiscard]] std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        return m_vfs.List(directory);
    }

private:
    Vfs m_vfs;
};

[[nodiscard]] bool HasZipSignature(const fs::path& path) {
    constexpr std::array<byte, kZipMagicBytes> kZipLocalMagic = {byte{'P'}, byte{'K'}, byte{0x03}, byte{0x04}};
    constexpr std::array<byte, kZipMagicBytes> kZipEmptyMagic = {byte{'P'}, byte{'K'}, byte{0x05}, byte{0x06}};
    auto file = OpenFileSource(path);
    if (!file || (*file)->size() < kZipMagicBytes) return false;
    std::array<byte, kZipMagicBytes> magic{};
    if (!ReadExact(**file, 0u, magic).has_value()) return false;
    return magic == kZipLocalMagic || magic == kZipEmptyMagic;
}

[[nodiscard]] bool IsZipExtension(std::string_view ext) noexcept {
    return ext == ".zip" || ext == ".pk4";
}

[[nodiscard]] bool IsImageExtension(std::string_view ext) noexcept {
    return ext == ".iso" || ext == ".bin" || ext == ".img";
}

struct DirectoryImageScan {
    std::optional<fs::path> image_path;
    std::vector<std::string> image_filenames;
    bool has_loose_entries = false;
};

struct RawDirectoryEntries {
    std::vector<fs::path> cues;
    std::vector<fs::path> images;
    bool has_subdirs = false;
    usize regular_count = 0u;
};

[[nodiscard]] std::expected<RawDirectoryEntries, VfsError> CollectDirectoryEntries(const fs::path& root) {
    std::error_code ec;
    RawDirectoryEntries entries{};
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path entry_path = it->path();
        if (it->is_directory(ec)) {
            entries.has_subdirs = true;
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        ++entries.regular_count;
        const std::string ext = LowercaseAscii(PathToUtf8(entry_path.extension()));
        if (ext == ".cue") {
            entries.cues.push_back(entry_path);
        } else if (IsImageExtension(ext)) {
            entries.images.push_back(entry_path);
        }
    }
    if (ec) return std::unexpected(VfsError::Io);
    return entries;
}

[[nodiscard]] std::expected<void, VfsError> MergeDirectIsoCandidates(const std::vector<fs::path>& images,
                                                                     const std::optional<fs::path>& selected_track,
                                                                     DirectoryImageScan& scan) {
    for (const fs::path& candidate : images) {
        std::error_code eq_ec;
        if (selected_track && fs::equivalent(*selected_track, candidate, eq_ec)) continue;
        auto opened = OpenFileSource(candidate);
        if (!opened || !DetectIsoLayout(**opened).has_value()) continue;
        if (scan.image_path) return std::unexpected(VfsError::Ambiguous);
        scan.image_path = candidate;
        scan.image_filenames.push_back(LowercaseAscii(PathToUtf8(candidate.filename())));
    }
    return {};
}

[[nodiscard]] std::expected<DirectoryImageScan, VfsError> ScanDirectoryForImage(const fs::path& root) {
    auto entries = CollectDirectoryEntries(root);
    if (!entries) return std::unexpected(entries.error());
    if (entries->cues.size() > 1u) return std::unexpected(VfsError::Ambiguous);

    DirectoryImageScan scan{};
    std::optional<fs::path> selected_track;
    if (!entries->cues.empty()) {
        auto track = ResolveCueTrackPath(entries->cues.front());
        if (!track) return std::unexpected(track.error());
        scan.image_path = entries->cues.front();
        selected_track = *track;
        scan.image_filenames.push_back(LowercaseAscii(PathToUtf8(entries->cues.front().filename())));
        if (track->parent_path() == root) {
            scan.image_filenames.push_back(LowercaseAscii(PathToUtf8(track->filename())));
        }
    }

    if (auto merged = MergeDirectIsoCandidates(entries->images, selected_track, scan); !merged) {
        return std::unexpected(merged.error());
    }

    scan.has_loose_entries = entries->has_subdirs || entries->regular_count > scan.image_filenames.size();
    return scan;
}

[[nodiscard]] std::expected<std::shared_ptr<const Mount>, VfsError> MakeSingleFileMount(const fs::path& path) {
    const std::string ext = LowercaseAscii(PathToUtf8(path.extension()));
    if (IsZipExtension(ext) || HasZipSignature(path)) {
#ifdef ENGINE_PLATFORM_HAS_ZIP
        return MakeZipMount(path);
#else
        return std::unexpected(VfsError::Denied);
#endif
    }
    return MakeIsoMount(path);
}

} // namespace

std::expected<std::vector<Vfs::mount_id>, VfsError> MountSourceIntoVfs(Vfs& vfs, const fs::path& path,
                                                                       i32 base_priority, DirectoryLimits limits) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return std::unexpected(VfsError::NotFound);

    if (fs::is_regular_file(path, ec)) {
        auto mount = MakeSingleFileMount(path);
        if (!mount) return std::unexpected(mount.error());
        return std::vector<Vfs::mount_id>{vfs.Add(std::move(*mount), base_priority)};
    }

    if (!fs::is_directory(path, ec)) return std::unexpected(VfsError::Denied);

    auto scan = ScanDirectoryForImage(path);
    if (!scan) return std::unexpected(scan.error());

    std::vector<Vfs::mount_id> ids;
    if (scan->image_path) {
        auto iso_mount = MakeIsoMount(*scan->image_path);
        if (!iso_mount) return std::unexpected(iso_mount.error());
        ids.push_back(vfs.Add(std::move(*iso_mount), base_priority));
    }

    if (scan->has_loose_entries || !scan->image_path) {
        auto dir_mount = MakeDirectoryMount(path, limits);
        if (!dir_mount) {
            for (const auto id : ids) vfs.Remove(id);
            return std::unexpected(dir_mount.error());
        }
        auto normalized =
            std::make_shared<const NormalizedDirectoryMount>(std::move(*dir_mount), std::move(scan->image_filenames));
        const i32 overlay_priority = scan->image_path ? (base_priority + 1) : base_priority;
        ids.push_back(vfs.Add(std::move(normalized), overlay_priority));
    }
    return ids;
}

std::expected<std::shared_ptr<const Mount>, VfsError> MakeSourceMount(const fs::path& path, DirectoryLimits limits) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return std::unexpected(VfsError::NotFound);

    if (fs::is_regular_file(path, ec)) return MakeSingleFileMount(path);
    if (!fs::is_directory(path, ec)) return std::unexpected(VfsError::Denied);

    auto scan = ScanDirectoryForImage(path);
    if (!scan) return std::unexpected(scan.error());

    if (scan->image_path && !scan->has_loose_entries) {
        return MakeIsoMount(*scan->image_path);
    }

    if (!scan->image_path) {
        auto dir_mount = MakeDirectoryMount(path, limits);
        if (!dir_mount) return std::unexpected(dir_mount.error());
        return std::make_shared<const NormalizedDirectoryMount>(std::move(*dir_mount), std::vector<std::string>{});
    }

    Vfs layered;
    auto mounted = MountSourceIntoVfs(layered, path, 0, limits);
    if (!mounted) return std::unexpected(mounted.error());
    return std::make_shared<const LayeredSourceMount>(std::move(layered));
}

} // namespace platform
