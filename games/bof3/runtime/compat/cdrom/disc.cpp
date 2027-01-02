#include "compat/cdrom/disc.h"

#include <engine/core/vfs/source.hpp>

#include "compat/cdrom/disc_catalog.h"
#include "compat/compat_platform.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#if defined(_WIN32)
  #include <io.h>
  #include <sys/stat.h>
#else
  #include <dirent.h>
  #include <sys/stat.h>
#endif

namespace psx {
namespace {

constexpr usize kReadFileInitialReserveLimit = usize{1024u} * 1024u;

bool IsRegularFilePath(StrView path) noexcept {
    if (path.empty()) return false;
    const Str owned(path);
#if defined(_WIN32)
    struct _stat64 st{};
    return ::_stat64(owned.c_str(), &st) == 0 && (st.st_mode & _S_IFREG) != 0;
#else
    struct stat st{};
    return ::stat(owned.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool IsDirectoryPath(StrView path) noexcept {
    if (path.empty()) return false;
    const Str owned(path);
#if defined(_WIN32)
    struct _stat64 st{};
    return ::_stat64(owned.c_str(), &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
    struct stat st{};
    return ::stat(owned.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

Str JoinPath(StrView dir, StrView leaf) {
    if (dir.empty()) return Str(leaf);
    Str out(dir);
    if (out.back() != '/' && out.back() != '\\') out.push_back('/');
    out.append(leaf);
    return out;
}

StrView StripTrailingSlashes(StrView path) noexcept {
    while (path.size() > 1u && (path.back() == '/' || path.back() == '\\')) path.remove_suffix(1u);
    return path;
}

StrView BasenameOf(StrView path) noexcept {
    path = StripTrailingSlashes(path);
    const usize slash = path.find_last_of("/\\");
    return slash == StrView::npos ? path : path.substr(slash + 1u);
}

Str ParentOf(StrView path) {
    path = StripTrailingSlashes(path);
    const usize slash = path.find_last_of("/\\");
    if (slash == StrView::npos) return ".";
    return slash == 0u ? Str("/") : Str(path.substr(0u, slash));
}

struct DiscFolder {
    bool complete = false;
    bool has_bin = false;
    bool has_extract = false;
    std::optional<Str> cue;
};

DiscFolder InspectFolder(StrView folder, StrView boot_exe) {
    DiscFolder result;
    bool has_cnf = false;
    bool has_exe = false;
    u32 cue_count = 0u;
    const Str exe = NormalizeDiscPath(boot_exe);
    const Str folder_str(folder);

    const auto visit = [&](StrView entry_name) {
        if (entry_name == "." || entry_name == "..") return;
        const Str full = JoinPath(folder_str, entry_name);
        const Str name = NormalizeDiscPath(entry_name);
        has_cnf = has_cnf || name == "SYSTEM.CNF";
        has_exe = has_exe || name == exe;
        result.has_bin = result.has_bin || name == "BIN";
        result.has_extract |= name == "LOGO";
        if (name.ends_with(".CUE") && IsRegularFilePath(full)) {
            ++cue_count;
            result.cue = full;
        }
    };

#if defined(_WIN32)
    ::__finddata64_t fd{};
    const Str pattern = JoinPath(folder_str, "*");
    const iptr handle = ::_findfirst64(pattern.c_str(), &fd);
    if (handle == -1) return {};
    do {
        visit(fd.name);
    } while (::_findnext64(handle, &fd) == 0);
    ::_findclose(handle);
#else
    DIR* dir = ::opendir(folder_str.c_str());
    if (dir == nullptr) return {};
    while (const struct dirent* ent = ::readdir(dir)) {
        visit(ent->d_name);
    }
    ::closedir(dir);
#endif

    result.has_extract = result.has_extract || result.has_bin || has_cnf || has_exe;
    result.complete = !exe.empty() && has_cnf && has_exe;
    if (cue_count > 1u) result.cue.reset();
    return result;
}

std::unique_ptr<IDiscSource> OpenBinFolder(StrView candidate, StrView boot_exe, bool allow_bin, DiscCatalog catalog) {
    const StrView dir = StripTrailingSlashes(candidate);
    if ((!allow_bin && catalog.files.empty()) || !compat::EqualsIgnoreCaseAscii(BasenameOf(dir), "BIN")) {
        return nullptr;
    }
    const Str root = ParentOf(dir);
    if (allow_bin && HoldsExtractedDisc(root, boot_exe)) {
        return OpenExtractedTree(root, boot_exe, catalog);
    }
    return catalog.files.empty() ? nullptr : OpenExtractedTree(dir, boot_exe, catalog, "BIN/");
}

std::unique_ptr<IDiscSource> OpenCandidate(StrView candidate, StrView boot_exe, bool allow_bin, DiscCatalog catalog) {
    if (IsRegularFilePath(candidate)) return OpenDiscImage(candidate, catalog);
    if (!IsDirectoryPath(candidate)) return nullptr;

    const auto folder = InspectFolder(candidate, boot_exe);
    if (folder.has_extract && folder.cue && !catalog.files.empty()) {
        return OpenMixedTree(candidate, *folder.cue, boot_exe, catalog);
    }
    if (folder.complete) return OpenExtractedTree(candidate, boot_exe, catalog);
    if (folder.cue) return OpenCueImage(*folder.cue);
    if (folder.has_bin && !catalog.files.empty()) return OpenExtractedTree(candidate, boot_exe, catalog);
    return OpenBinFolder(candidate, boot_exe, allow_bin, catalog);
}

std::unique_ptr<IDiscSource> OpenFirst(std::span<const Str> candidates, StrView boot_exe, bool allow_bin,
                                       DiscCatalog catalog) {
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        if (auto source = OpenCandidate(candidate, boot_exe, allow_bin, catalog)) return source;
    }
    return nullptr;
}

bool MatchesSerialChar(char ch, char pattern) noexcept {
    if (pattern == 'A') return compat::IsAsciiAlpha(ch);
    if (pattern == '0') return compat::IsAsciiDigit(ch);
    return ch == pattern;
}

bool FitsSerialAt(StrView text, usize at) noexcept {
    constexpr StrView kShape = "AAAA_000.00";
    if (at + kShape.size() > text.size()) return false;
    for (usize i = 0u; i < kShape.size(); ++i) {
        if (!MatchesSerialChar(text[at + i], kShape[i])) return false;
    }
    return true;
}

} // namespace

bool HoldsExtractedDisc(StrView folder, StrView boot_exe) {
    return InspectFolder(folder, boot_exe).complete;
}

std::unique_ptr<io::ByteSource> IDiscSource::OpenFileRange(StrView) {
    return {};
}

std::optional<std::vector<u8>> IDiscSource::ReadFile(StrView path) {
    const auto file = Find(path);
    if (!file) return std::nullopt;

    const u32 last_sector = file->size == 0u ? 0u : (file->size - 1u) / kSectorSize;
    if (last_sector > std::numeric_limits<u32>::max() - file->lba) return std::nullopt;

    std::vector<u8> data;
    std::array<u8, kRawSectorSize> raw{};
    data.reserve(std::min<usize>(file->size, kReadFileInitialReserveLimit));

    u32 remaining = file->size;
    for (u32 lba = file->lba; remaining != 0u; ++lba) {
        const auto view = SectorView(lba, raw);
        if (view.size() != kRawSectorSize) return std::nullopt;
        const u32 chunk = std::min(remaining, kSectorSize);
        const auto payload = view.subspan(kSectorDataOffset, chunk);
        data.insert(data.end(), payload.begin(), payload.end());
        remaining -= chunk;
    }
    return data;
}

std::unique_ptr<IDiscSource> LocateDisc(std::span<const Str> candidates, StrView boot_exe, DiscCatalog catalog) {
    return OpenFirst(candidates, boot_exe, true, catalog);
}

std::unique_ptr<IDiscSource> LocateDisc(StrView selection, std::span<const Str> search_dirs, StrView boot_exe,
                                        DiscCatalog catalog) {
    return selection.empty() ? OpenFirst(search_dirs, boot_exe, false, catalog)
                             : OpenCandidate(selection, boot_exe, true, catalog);
}

StrView NormalizeDiscPathInto(StrView path, core::memory::Arena& arena) noexcept {
    if (const usize version = path.find(';'); version != StrView::npos) {
        path = path.substr(0u, version);
    }
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
        path.remove_prefix(1u);
    }
    auto* dst = static_cast<char*>(arena.AllocBytesNoZero(path.size() + 1u, alignof(char)));
    if (dst == nullptr) return {};
    for (usize i = 0u; i < path.size(); ++i) {
        const char c = path[i];
        dst[i] = c == '\\' ? '/' : compat::ToUpperAsciiChar(c);
    }
    dst[path.size()] = '\0';
    return {dst, path.size()};
}

Str NormalizeDiscPath(StrView path) {
    constexpr usize kPathScratchBytes = 512u;
    compat::StackArena<kPathScratchBytes> scratch;
    if (const StrView normalized = NormalizeDiscPathInto(path, scratch.Get()); !normalized.empty() || path.empty()) {
        return Str(normalized);
    }
    if (const usize version = path.find(';'); version != StrView::npos) {
        path = path.substr(0u, version);
    }
    Str out;
    out.reserve(path.size());
    for (const char c : path) {
        out += c == '\\' ? '/' : compat::ToUpperAsciiChar(c);
    }
    if (const usize first = out.find_first_not_of('/'); first != Str::npos) {
        out.erase(0u, first);
    } else {
        out.clear();
    }
    return out;
}

std::optional<Str> SerialInSystemCnf(StrView text) {
    constexpr usize kLetters = 4u;
    constexpr usize kMidDigits = 3u;
    constexpr usize kTailOffset = 9u;
    constexpr usize kTailDigits = 2u;

    for (usize at = 0u; at < text.size(); ++at) {
        if (FitsSerialAt(text, at)) {
            return std::format("{}-{}{}", text.substr(at, kLetters), text.substr(at + kLetters + 1u, kMidDigits),
                               text.substr(at + kTailOffset, kTailDigits));
        }
    }
    return std::nullopt;
}

DiscVerifyResult VerifyDisc(IDiscSource& disc, StrView expected_serial, StrView boot_exe) {
    if (const auto serial = disc.DataSerial(); !serial.empty()) {
        return {.ok = serial == expected_serial,
                .found_serial = Str(serial),
                .reason = serial == expected_serial ? "" : "data belongs to a different edition"};
    }
    const auto system = disc.ReadFile("SYSTEM.CNF");
    if (!system) {
        if (disc.Find("PSP_GAME") || disc.Find("UMD_DATA.BIN")) {
            return {.ok = false,
                    .found_serial = std::nullopt,
                    .reason = "PSP UMD detected. This build requires a PlayStation disc."};
        }
        return {.ok = false, .found_serial = std::nullopt, .reason = "SYSTEM.CNF is missing"};
    }
    const auto found = SerialInSystemCnf({reinterpret_cast<const char*>(system->data()), system->size()});
    if (found != expected_serial) {
        return {
            .ok = false, .found_serial = found, .reason = std::format("SYSTEM.CNF does not boot {}", expected_serial)};
    }
    if (!disc.Find(boot_exe)) {
        return {.ok = false, .found_serial = found, .reason = std::format("{} is missing", boot_exe)};
    }
    return {.ok = true, .found_serial = found, .reason = {}};
}

} // namespace psx
