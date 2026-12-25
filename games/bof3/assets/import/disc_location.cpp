#include "disc_location.hpp"

#include <engine/core/bytes.hpp>
#include <engine/core/platform/files.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <sstream>
#include <vector>

namespace bof3::assets::import::disc {
namespace fs = std::filesystem;
using core::PathFromUtf8;
using core::PathToUtf8;

Str Lowercase(StrView text) {
    Str result(text);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return result;
}

namespace {
[[nodiscard]] StrView TrimAscii(StrView s) noexcept {
    while (!s.empty() && std::isspace(static_cast<u8>(s.front()))) s.remove_prefix(1u);
    while (!s.empty() && std::isspace(static_cast<u8>(s.back()))) s.remove_suffix(1u);
    return s;
}

[[nodiscard]] Opt<Str> ParseCueFileLine(StrView line) {
    constexpr StrView kFileKeyword = "file";
    const StrView trimmed = TrimAscii(line);
    if (trimmed.size() < kFileKeyword.size() + 1u ||
        Lowercase(trimmed.substr(0u, kFileKeyword.size())) != kFileKeyword ||
        !std::isspace(static_cast<u8>(trimmed[kFileKeyword.size()]))) {
        return std::nullopt;
    }
    const StrView rest = TrimAscii(trimmed.substr(kFileKeyword.size()));
    if (rest.empty()) return std::nullopt;
    if (rest.front() == '"') {
        const usize q2 = rest.find('"', 1u);
        return (q2 != StrView::npos && q2 > 1u) ? Opt<Str>{Str(rest.substr(1u, q2 - 1u))} : std::nullopt;
    }
    usize end = 0u;
    while (end < rest.size() && !std::isspace(static_cast<u8>(rest[end]))) ++end;
    return end > 0u ? Opt<Str>{Str(rest.substr(0u, end))} : std::nullopt;
}

[[nodiscard]] Opt<Str> ParseCueFirstTrack(const io::ByteSource& source) {
    constexpr u64 kMaxCueFileBytes = 64u * 1024u;
    const u64 size = source.size();
    if (size == 0u || size > kMaxCueFileBytes) return std::nullopt;
    Str text(static_cast<usize>(size), '\0');
    if (!io::ReadExact(source, 0u, std::as_writable_bytes(std::span{text})).has_value()) {
        return std::nullopt;
    }
    if (text.find('\0') != Str::npos) return std::nullopt;

    std::istringstream lines(text);
    Str line;
    while (std::getline(lines, line)) {
        if (auto track = ParseCueFileLine(line)) return track;
    }
    return std::nullopt;
}

Opt<fs::path> FindChild(const fs::path& folder, const fs::path& name) {
    std::error_code ec;
    auto direct = folder / name;
    if (fs::exists(direct, ec)) return direct;
    const auto wanted = Lowercase(PathToUtf8(name));
    Opt<fs::path> match;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (Lowercase(PathToUtf8(it->path().filename())) != wanted) continue;
        if (match) return {};
        match = it->path();
    }
    return ec ? std::nullopt : match;
}

Opt<fs::path> ResolveTrack(const fs::path& cue, Str name) {
    std::ranges::replace(name, '\\', '/');
    const auto relative = PathFromUtf8(name);
    if (relative.empty()) return {};
    const auto root = cue.has_parent_path() ? cue.parent_path() : fs::path(".");
    std::error_code ec;
    if (auto exact = root / relative; fs::is_regular_file(exact, ec)) return exact;
    auto current = root;
    for (const auto& part : relative) {
        const auto next = FindChild(current, part);
        if (!next) return FindChild(root, relative.filename());
        current = *next;
    }
    if (!fs::is_regular_file(current, ec)) return {};
    return current;
}

Expected<Image, Str> OpenImage(fs::path path) {
    using core::ReadLe;
    const auto ext = Lowercase(PathToUtf8(path.extension()));
    if (ext == ".chd")
        return std::unexpected("extract CHD first with make extract DISC=<image.chd> and open build/disc/usa");
    auto file = platform::OpenFileSource(path);
    if (!file) return std::unexpected("cannot open disc file: " + PathToUtf8(path));
    if (auto name = ParseCueFirstTrack(**file)) {
        auto track = ResolveTrack(path, std::move(*name));
        if (!track) return std::unexpected("cannot find Track 1 for " + PathToUtf8(path));
        path = std::move(*track);
        file = platform::OpenFileSource(path);
        if (!file) return std::unexpected("cannot open disc track: " + PathToUtf8(path));
    } else if (ext == ".cue")
        return std::unexpected("no Track 1 FILE entry in " + PathToUtf8(path));

    constexpr u64 kPvdSector = 16;
    constexpr usize kPvdIdOffset = 1;
    constexpr usize kPvdIdLen = 5;
    constexpr usize kPvdVersionOffset = 6;
    constexpr usize kRoot = 156;
    constexpr usize kRootExtentOffset = 2;
    constexpr usize kRootSizeOffset = 10;
    constexpr SectorLayout kLayouts[] = {{kRawSectorStride, kRawXaDataOffset},
                                         {kMode2SectorStride, kMode2XaDataOffset},
                                         {static_cast<u32>(kSectorBytes), 0},
                                         {kRawSectorStride, kRawIsoDataOffset}};
    std::array<byte, kSectorBytes> sector{};
    const auto size = (*file)->size();
    for (const auto layout : kLayouts) {
        if (size % layout.stride != 0 || size / layout.stride <= kPvdSector) continue;
        if (!io::ReadExact(**file, layout.Offset(kPvdSector), sector)) continue;
        if (sector[0] != byte{1} || std::memcmp(sector.data() + kPvdIdOffset, "CD001", kPvdIdLen) != 0 ||
            sector[kPvdVersionOffset] != byte{1})
            continue;
        return Image{std::move(path), std::move(*file), layout,
                     *ReadLe<u32>(ByteSpan(sector), kRoot + kRootExtentOffset),
                     *ReadLe<u32>(ByteSpan(sector), kRoot + kRootSizeOffset)};
    }
    return std::unexpected("invalid or unsupported disc image (expected ISO-9660 PVD): " + PathToUtf8(path));
}

struct Folder {
    bool config = false;
    bool executable = false;
    bool bin = false;
    bool logo = false;
    std::vector<fs::path> cues;
    std::vector<fs::path> images;

    [[nodiscard]] bool Complete() const noexcept { return config && executable; }
    [[nodiscard]] bool HasRootFiles() const noexcept {
        return config || executable || logo || !cues.empty() || !images.empty();
    }
};

Folder Inspect(const fs::path& folder, StrView boot) {
    Folder info;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const auto& path = entry.path();
        auto name = Lowercase(PathToUtf8(path.filename()));
        if (entry.is_directory()) {
            if (name == "bin") info.bin = true;
            if (name == "logo") info.logo = true;
            continue;
        }
        if (!entry.is_regular_file()) continue;
        if (const auto semi = name.find(';'); semi != Str::npos) name.resize(semi);
        if (name == "system.cnf")
            info.config = true;
        else if (name == boot)
            info.executable = true;
        else if (name.ends_with(".cue"))
            info.cues.push_back(path);
        else if (name.ends_with(".iso") || name.ends_with(".bin") || name.ends_with(".img"))
            info.images.push_back(path);
    }
    return info;
}

Expected<Opt<Image>, Str> FolderImage(const Folder& info) {
    if (info.cues.size() > 1) return std::unexpected("multiple cue files, select one explicitly");
    Opt<Image> selected;
    if (!info.cues.empty()) {
        auto cue = OpenImage(info.cues.front());
        if (!cue) return std::unexpected(cue.error());
        selected = std::move(*cue);
    }
    for (const auto& candidate : info.images) {
        std::error_code ec;
        if (selected && fs::equivalent(selected->path, candidate, ec)) continue;
        auto image = OpenImage(candidate);
        if (!image) continue;
        if (selected) return std::unexpected("multiple disc images, select one explicitly");
        selected = std::move(*image);
    }
    return selected;
}

Expected<Location, Str> LocateFolder(fs::path path, StrView boot) {
    auto info = Inspect(path, boot);
    if (Lowercase(PathToUtf8(path.filename())) == "bin" && !info.HasRootFiles()) {
        auto parent = path.has_parent_path() ? path.parent_path() : fs::path(".");
        auto above = Inspect(parent, boot);
        if (!above.HasRootFiles()) return Location{std::move(path), {}, Tree::BinOnly};
        info = std::move(above);
        path = std::move(parent);
    }
    auto image = FolderImage(info);
    // An ambiguous or broken optional fallback cannot disqualify a complete extraction.
    if (info.Complete()) return Location{std::move(path), image ? std::move(*image) : std::nullopt, Tree::Complete};
    if (!image) return std::unexpected(image.error() + ": " + PathToUtf8(path));
    if (!*image && !info.bin) return std::unexpected("no disc source in " + PathToUtf8(path));
    const bool loose = info.config || info.executable || info.bin || info.logo;
    return Location{std::move(path), std::move(*image), loose ? Tree::Partial : Tree::None};
}
} // namespace

Expected<Location, Str> Locate(StrView path, StrView boot_exe) {
    auto input = PathFromUtf8(path);
    if (input.empty()) return std::unexpected("invalid disc source path");
    if (!input.has_filename()) input = input.parent_path();
    try {
        if (fs::is_directory(input)) return LocateFolder(input, Lowercase(boot_exe));
        if (fs::is_regular_file(input)) {
            auto image = OpenImage(input);
            if (!image) return std::unexpected(image.error());
            return Location{{}, std::move(*image)};
        }
    } catch (const fs::filesystem_error& e) {
        return std::unexpected(e.what());
    }
    return std::unexpected("cannot open disc source: " + Str(path));
}

} // namespace bof3::assets::import::disc
