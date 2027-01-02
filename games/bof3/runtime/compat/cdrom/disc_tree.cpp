#include <engine/core/vfs/source.hpp>

#include "compat/cdrom/bcd.h"
#include "compat/cdrom/disc.h"
#include "compat/cdrom/disc_catalog.h"
#include "compat/compat_platform.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sha1.hpp>
#include <span>
#include <utility>
#include <vector>

#if defined(_WIN32)
  #include <fcntl.h>
  #include <io.h>
  #include <sys/stat.h>
#else
  #include <dirent.h>
  #include <fcntl.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace psx {
namespace {

constexpr u32 kLeadIn = 150u;
constexpr u32 kHeaderOffset = 12u;
constexpr u32 kHeaderModeOffset = 3u;
constexpr u32 kSubheaderOffset = 16u;
constexpr usize kSubheaderBytes = 8u;
constexpr u8 kSubmodeData = 0x08u;
constexpr usize kMaxReadBytes = usize{128u} * 1024u * 1024u;

template <typename Value> using DiscPathMap = compat::StringMap<Value>;

struct TreeFile {
    Str path;
    u32 lba = 0u;
    u32 size = 0u;
    bool raw_xa = false;
    u32 allocation_end = 0u;
};

bool IsXa(const TreeFile& file) noexcept {
    return file.raw_xa;
}

u32 LogicalSize(const TreeFile& file) noexcept {
    if (!IsXa(file)) return file.size;
    return static_cast<u32>((u64{file.size} / kXaSectorSize) * kSectorSize);
}

u64 SectorCount(u32 size, bool raw_xa) noexcept {
    const u32 unit = raw_xa ? kXaSectorSize : kSectorSize;
    return size == 0u ? 1u : (u64{size} + unit - 1u) / unit;
}

u64 EndLba(const TreeFile& file) noexcept {
    return u64{file.lba} + SectorCount(file.size, file.raw_xa);
}

bool IsKnownPath(StrView path, StrView boot_exe) noexcept {
    return path == "SYSTEM.CNF" || (!boot_exe.empty() && path == boot_exe) || path.starts_with("BIN/") ||
           path.starts_with("LOGO/");
}

Str JoinPath(StrView dir, StrView leaf) {
    if (dir.empty()) return Str(leaf);
    Str out(dir);
    if (out.back() != '/' && out.back() != '\\') out.push_back('/');
    out.append(leaf);
    return out;
}

class DirectoryDiscFileSystem final : public IDiscFileSystem {
public:
    explicit DirectoryDiscFileSystem(Str root) : m_root(std::move(root)) {}

    ~DirectoryDiscFileSystem() override { CloseCached(); }

    bool IndexFiles(StrView boot_exe, StrView prefix) { return WalkDir(m_root, {}, boot_exe, prefix); }

    [[nodiscard]] std::vector<DiscFileEntry> Files() const override {
        std::vector<DiscFileEntry> entries;
        entries.reserve(m_index.size());
        for (const auto& [path, file] : m_index) {
            entries.push_back({.path = path, .size = file.size});
        }
        return entries;
    }

    usize ReadAt(StrView path, u64 offset, std::span<u8> out) override {
        if (m_cached_path != path || m_cached_fd < 0) {
            const auto found = m_index.find(Str(path));
            if (found == m_index.end()) return 0u;
            CloseCached();
#if defined(_WIN32)
            m_cached_fd = ::_open(found->second.path.c_str(), _O_RDONLY | _O_BINARY);
#else
            m_cached_fd = ::open(found->second.path.c_str(), O_RDONLY);
#endif
            if (m_cached_fd < 0) {
                m_cached_path.clear();
                return 0u;
            }
            m_cached_path.assign(path);
            m_cached_size = found->second.size;
        }
        if (offset >= m_cached_size || out.empty()) return 0u;
        const usize want = static_cast<usize>(std::min<u64>(out.size(), m_cached_size - offset));
        usize done = 0u;
        while (done < want) {
#if defined(_WIN32)
            if (::_lseeki64(m_cached_fd, static_cast<i64>(offset + done), SEEK_SET) < 0) break;
            const int n = ::_read(m_cached_fd, out.data() + done, static_cast<unsigned>(want - done));
#else
            const isize n = ::pread(m_cached_fd, out.data() + done, want - done, static_cast<off_t>(offset + done));
#endif
            if (n <= 0) break;
            done += static_cast<usize>(n);
        }
        return done;
    }

    [[nodiscard]] Str Describe() const override { return "extracted disc " + m_root; }

private:
    void CloseCached() noexcept {
        if (m_cached_fd >= 0) {
#if defined(_WIN32)
            ::_close(m_cached_fd);
#else
            ::close(m_cached_fd);
#endif
            m_cached_fd = -1;
        }
    }

    bool WalkDir(const Str& abs_dir, const Str& rel_dir, StrView boot_exe, StrView prefix) {
        const auto visit = [&](StrView name) -> bool {
            if (name == "." || name == "..") return true;
            const Str child_abs = JoinPath(abs_dir, name);
            const Str child_rel = rel_dir.empty() ? Str(name) : JoinPath(rel_dir, name);
#if defined(_WIN32)
            struct _stat64 st{};
            if (::_stat64(child_abs.c_str(), &st) != 0) return true;
            const bool is_dir = (st.st_mode & _S_IFDIR) != 0;
            const bool is_reg = (st.st_mode & _S_IFREG) != 0;
            const u64 file_size = st.st_size >= 0 ? static_cast<u64>(st.st_size) : 0u;
#else
            struct stat st{};
            if (::stat(child_abs.c_str(), &st) != 0) return true;
            const bool is_dir = S_ISDIR(st.st_mode);
            const bool is_reg = S_ISREG(st.st_mode);
            const u64 file_size = st.st_size >= 0 ? static_cast<u64>(st.st_size) : 0u;
#endif
            if (is_dir) return WalkDir(child_abs, child_rel, boot_exe, prefix);
            const Str norm = Str(prefix) + NormalizeDiscPath(child_rel);
            if (!is_reg) {
                if (IsKnownPath(norm, boot_exe)) {
                    compat::LogError("disc", "expected a regular extracted file for {}", norm);
                    return false;
                }
                return true;
            }
            if (!std::in_range<u32>(file_size)) {
                if (IsKnownPath(norm, boot_exe)) {
                    compat::LogWarn("disc", "invalid extracted file size for {}", norm);
                    return false;
                }
                return true;
            }
            m_index.emplace(norm, DiskFile{child_abs, static_cast<u32>(file_size)});
            return true;
        };

#if defined(_WIN32)
        ::__finddata64_t fd{};
        const Str pattern = JoinPath(abs_dir, "*");
        const iptr handle = ::_findfirst64(pattern.c_str(), &fd);
        if (handle == -1) return false;
        bool ok = true;
        do {
            if (!visit(fd.name)) {
                ok = false;
                break;
            }
        } while (::_findnext64(handle, &fd) == 0);
        ::_findclose(handle);
        return ok;
#else
        DIR* dir = ::opendir(abs_dir.c_str());
        if (dir == nullptr) return false;
        bool ok = true;
        while (const struct dirent* ent = ::readdir(dir)) {
            if (!visit(ent->d_name)) {
                ok = false;
                break;
            }
        }
        ::closedir(dir);
        return ok;
#endif
    }

    struct DiskFile {
        Str path;
        u32 size = 0u;
    };

    Str m_root;
    std::multimap<Str, DiskFile> m_index;
    Str m_cached_path;
    int m_cached_fd = -1;
    u64 m_cached_size = 0u;
};

class DiscFileRange final : public io::ByteSource {
public:
    DiscFileRange(IDiscFileSystem& source, const TreeFile& file)
        : m_source(source), m_path(file.path), m_size(file.size) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] core::Expected<usize, io::ReadError> ReadAt(u64 offset, core::MutByteSpan out) const override {
        if (offset > m_size) return std::unexpected(io::ReadError::OutOfRange);
        const auto count = static_cast<usize>(std::min<u64>(out.size(), m_size - offset));
        if (count == 0u) return 0u;
        const std::span<u8> bytes{reinterpret_cast<u8*>(out.data()), count};
        if (m_source.ReadAt(m_path, offset, bytes) != count) return std::unexpected(io::ReadError::SourceFailed);
        return count;
    }

private:
    IDiscFileSystem& m_source;
    Str m_path;
    u64 m_size;
};

class FileDiscSource final : public IDiscSource {
public:
    FileDiscSource(std::unique_ptr<IDiscFileSystem> source, StrView boot_exe)
        : m_source(std::move(source)), m_boot_exe(NormalizeDiscPath(boot_exe)) {}

    bool Initialize(DiscCatalog catalog, StrView cue = {}) {
        for (const DiscFileEntry& entry : m_source->Files()) {
            const auto [it, inserted] = m_index.emplace(NormalizeDiscPath(entry.path), entry.size);
            const auto& path = it->first;
            if (!inserted && IsKnownPath(path, m_boot_exe)) {
                compat::LogWarn("disc", "duplicate extracted disc path {}", path);
                return false;
            }
        }
        if (!catalog.files.empty()) {
            if (!cue.empty()) BindFallback(cue, catalog);
            return BindCatalog(catalog);
        }
        std::vector<std::pair<StrView, u32>> sorted_files;
        sorted_files.reserve(m_index.size());
        for (const auto& [path, size] : m_index) {
            sorted_files.emplace_back(path, size);
        }
        std::ranges::sort(sorted_files, {}, &std::pair<StrView, u32>::first);
        u32 next_lba = 0u;
        m_files.reserve(sorted_files.size());
        for (const auto& [path, size] : sorted_files) {
            m_files.push_back({.path = Str(path), .lba = next_lba, .size = size});
            const auto end = EndLba(m_files.back());
            if (!std::in_range<u32>(end)) return false;
            next_lba = static_cast<u32>(end);
        }
        RebuildPathIndex();
        return !m_files.empty();
    }

    [[nodiscard]] StrView DataSerial() const override { return m_data_serial; }

    std::optional<DiscFile> TimingExtent(StrView path) override {
        if (const auto file = Find(path)) return file;
        const auto it = m_absent.find(NormalizeDiscPath(path));
        return it != m_absent.end() ? std::optional{it->second} : std::nullopt;
    }

    std::optional<DiscFile> Find(StrView path) override {
        const Str want = NormalizeDiscPath(path);
        const auto it = m_path_to_file.find(want);
        if (it == m_path_to_file.end()) {
            const auto absent = m_absent.find(want);
            return m_fallback && absent != m_absent.end() ? std::optional{absent->second} : std::nullopt;
        }
        const TreeFile& file = m_files[it->second];
        const auto size = LogicalSize(file);
        if (size > std::numeric_limits<u32>::max() - (kSectorSize - 1u) &&
            (file.path == "SYSTEM.CNF" || file.path == m_boot_exe || file.path.ends_with(".EXE"))) {
            return std::nullopt;
        }
        return DiscFile{.lba = file.lba, .size = size};
    }

    std::unique_ptr<io::ByteSource> OpenFileRange(StrView path) override {
        const auto it = m_path_to_file.find(NormalizeDiscPath(path));
        if (it == m_path_to_file.end()) return {};
        const auto& file = m_files[it->second];
        if (IsXa(file) || file.size == 0u || file.size > kMaxReadBytes) return {};
        if (!m_source->SupportsRange(file.path, file.size)) return {};
        return std::make_unique<DiscFileRange>(*m_source, file);
    }

    std::optional<std::vector<u8>> ReadFile(StrView path) override {
        const Str want = NormalizeDiscPath(path);
        const auto it = m_path_to_file.find(want);
        if (it == m_path_to_file.end()) {
            return m_fallback ? m_fallback->ReadFile(path) : std::nullopt;
        }
        const TreeFile& file = m_files[it->second];
        if (IsXa(file)) return IDiscSource::ReadFile(path);
        const auto size = LogicalSize(file);
        if (size == 0u || size > kMaxReadBytes) return std::nullopt;
        std::vector<u8> data(static_cast<usize>(size));
        if (m_source->ReadAt(file.path, 0u, data) != data.size()) return std::nullopt;
        return data;
    }

    std::span<const u8> SectorView(u32 lba, std::span<u8, kRawSectorSize> scratch) override {
        const auto next = std::ranges::upper_bound(m_files, lba, {}, &TreeFile::lba);
        if (next == m_files.begin() || lba >= EndLba(*std::prev(next))) {
            return m_fallback ? m_fallback->SectorView(lba, scratch) : std::span<const u8>{};
        }

        const TreeFile& file = *std::prev(next);
        const u32 unit = IsXa(file) ? kXaSectorSize : kSectorSize;
        const u64 offset = static_cast<u64>(lba - file.lba) * unit;
        if (offset >= file.size) return {};

        std::array<u8, kXaSectorSize> payload{};
        const usize want_bytes = static_cast<usize>(std::min<u64>(file.size - offset, unit));
        const auto bytes = std::span(payload).first(want_bytes);
        if (m_source->ReadAt(file.path, offset, bytes) != bytes.size()) return {};

        ComposeSector(lba, bytes, scratch.data());
        return scratch;
    }

    bool ReadSector(u32 lba, u8* raw) override {
        if (raw == nullptr) return false;
        const auto view = SectorView(lba, std::span<u8, kRawSectorSize>(raw, kRawSectorSize));
        if (view.size() != kRawSectorSize) return false;
        if (view.data() != raw) std::ranges::copy(view, raw);
        return true;
    }

    [[nodiscard]] u32 TotalSectors() const override {
        if (m_fallback) return m_fallback->TotalSectors();
        return m_files.empty() ? 0u : static_cast<u32>(EndLba(m_files.back()));
    }

    [[nodiscard]] Str Cue() const override { return m_mixed_root; }

    [[nodiscard]] DiscCacheStats CacheStats() const override {
        return m_fallback ? m_fallback->CacheStats() : DiscCacheStats{};
    }

    [[nodiscard]] Str Describe() const override {
        return m_fallback ? m_source->Describe() + " over " + m_fallback->Describe() : m_source->Describe();
    }

private:
    bool Matches(const DiscCatalogEntry& file, u32 size) {
        if (size != file.size) return false;
        constexpr usize kChunk = 16384u;
        SHA1 hash;
        Str buffer;
        usize offset = 0u;
        while (offset < file.size) {
            buffer.resize(std::min<usize>(kChunk, file.size - offset));
            const std::span bytes{reinterpret_cast<u8*>(buffer.data()), buffer.size()};
            if (m_source->ReadAt(file.path, offset, bytes) != bytes.size()) return false;
            hash.update(buffer);
            offset += buffer.size();
        }
        return hash.final() == file.sha1;
    }

    void BindFallback(StrView cue, DiscCatalog catalog) {
        m_fallback = OpenDiscImage(cue, catalog);
        if (m_fallback) {
            const usize slash = cue.find_last_of("/\\");
            m_mixed_root = slash == StrView::npos ? Str{} : Str(cue.substr(0u, slash));
        }
    }

    bool BindFile(const DiscCatalogEntry& file, bool reduced, StrView serial) {
        const auto found = m_index.find(file.path);
        const bool is_boot_meta = file.path == "SYSTEM.CNF" || file.path == m_boot_exe || file.path.ends_with(".EXE");
        if (found == m_index.end()) {
            m_absent.emplace(
                Str(file.path),
                DiscFile{.lba = file.lba, .size = file.raw_xa ? (file.size / kXaSectorSize) * kSectorSize : file.size});
            if (m_fallback) return true;
            if (reduced && is_boot_meta) return true;
            compat::LogWarn("disc", "extracted {} disc is missing {}", serial, file.path);
            return false;
        }
        if (reduced && !m_fallback && !Matches(file, found->second)) {
            compat::LogWarn("disc", "extracted {} file {} failed SHA-1 verification", serial, file.path);
            return false;
        }
        TreeFile data{
            .path = Str(file.path),
            .lba = file.lba,
            .size = found->second,
            .raw_xa = file.raw_xa,
        };
        const u64 end = EndLba(data);
        if (!std::in_range<u32>(end)) return false;
        data.allocation_end = static_cast<u32>(end);
        m_files.push_back(std::move(data));
        return true;
    }

    bool BindCatalog(DiscCatalog catalog) {
        const bool reduced = !m_index.contains("SYSTEM.CNF") || !m_index.contains(m_boot_exe);
        m_files.reserve(catalog.files.size());
        for (const auto& file : catalog.files) {
            if (!BindFile(file, reduced, catalog.serial)) return false;
        }
        std::ranges::sort(m_files, {}, &TreeFile::lba);
        if (m_fallback) {
            compat::LogInfo("disc", "{} extracted files over {}", m_files.size(), m_fallback->Describe());
        }
        m_data_serial = reduced && !m_fallback ? Str(catalog.serial) : Str{};
        m_catalog_bound = true;
        RebuildPathIndex();
        return true;
    }

    void RebuildPathIndex() {
        m_path_to_file.clear();
        m_path_to_file.reserve(m_files.size());
        for (usize i = 0u; i < m_files.size(); ++i) {
            m_path_to_file.emplace(m_files[i].path, i);
        }
    }

    std::unique_ptr<IDiscFileSystem> m_source;
    std::unique_ptr<IDiscSource> m_fallback;
    Str m_mixed_root;
    Str m_boot_exe;
    Str m_data_serial;
    bool m_catalog_bound = false;
    DiscPathMap<DiscFile> m_absent;
    DiscPathMap<u32> m_index;
    std::vector<TreeFile> m_files;
    DiscPathMap<usize> m_path_to_file;
};

} // namespace

std::unique_ptr<IDiscSource> OpenFileDisc(std::unique_ptr<IDiscFileSystem> files, StrView boot_exe,
                                          DiscCatalog catalog) {
    if (!files) return nullptr;
    auto disc = std::make_unique<FileDiscSource>(std::move(files), boot_exe);
    return disc->Initialize(catalog) ? std::move(disc) : nullptr;
}

std::unique_ptr<IDiscSource> OpenExtractedTree(StrView root, StrView boot_exe, DiscCatalog catalog, StrView prefix) {
    auto files = std::make_unique<DirectoryDiscFileSystem>(Str(root));
    if (!files->IndexFiles(NormalizeDiscPath(boot_exe), prefix)) return nullptr;
    return OpenFileDisc(std::move(files), boot_exe, catalog);
}

std::unique_ptr<IDiscSource> OpenMixedTree(StrView root, StrView cue, StrView boot_exe, DiscCatalog catalog) {
    auto files = std::make_unique<DirectoryDiscFileSystem>(Str(root));
    if (!files->IndexFiles(NormalizeDiscPath(boot_exe), {})) return nullptr;
    auto disc = std::make_unique<FileDiscSource>(std::move(files), boot_exe);
    return disc->Initialize(catalog, cue) ? std::move(disc) : nullptr;
}

void ComposeSector(u32 lba, std::span<const u8> payload, u8* raw) {
    compat::MemorySet(raw, 0, kRawSectorSize);
    compat::MemoryCopy(raw, kSectorSync.data(), kSectorSync.size());

    const u64 frames = u64{lba} + kLeadIn;
    const auto seconds = static_cast<u32>(frames / kFramesPerSecond);
    raw[kHeaderOffset + 0u] = ToBcd(seconds / kSecondsPerMinute);
    raw[kHeaderOffset + 1u] = ToBcd(seconds % kSecondsPerMinute);
    raw[kHeaderOffset + 2u] = ToBcd(static_cast<u32>(frames % kFramesPerSecond));
    raw[kHeaderOffset + kHeaderModeOffset] = kMode2;

    if (payload.size() == kXaSectorSize) {
        compat::MemoryCopy(raw + kSubheaderOffset, payload.data(), kXaSectorSize);
        return;
    }

    const std::array<u8, kSubheaderBytes> subheader = {0u, 0u, kSubmodeData, 0u, 0u, 0u, kSubmodeData, 0u};
    compat::MemoryCopy(raw + kSubheaderOffset, subheader.data(), subheader.size());
    compat::MemoryCopy(raw + kSectorDataOffset, payload.data(), std::min<usize>(payload.size(), kSectorSize));
}

} // namespace psx
