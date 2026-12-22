#include "disc_location.hpp"

#include <engine/base/bytes.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <sstream>
#include <vector>

namespace bof3::importer::disc {
namespace fs = std::filesystem;
using core::path_from_utf8;
using core::path_to_utf8;

Str lowercase(StrView text) {
    Str result(text);
    for (char& ch : result) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return result;
}

namespace {
[[nodiscard]] StrView trim_ascii(StrView s) noexcept {
    while (!s.empty() && std::isspace(static_cast<u8>(s.front()))) s.remove_prefix(1u);
    while (!s.empty() && std::isspace(static_cast<u8>(s.back()))) s.remove_suffix(1u);
    return s;
}

[[nodiscard]] Opt<Str> parse_cue_file_line(StrView line) {
    const StrView trimmed = trim_ascii(line);
    if (trimmed.size() < 5u || lowercase(trimmed.substr(0u, 4u)) != "file" ||
        !std::isspace(static_cast<u8>(trimmed[4]))) {
        return std::nullopt;
    }
    const StrView rest = trim_ascii(trimmed.substr(4u));
    if (rest.empty()) return std::nullopt;
    if (rest.front() == '"') {
        const usize q2 = rest.find('"', 1u);
        return (q2 != StrView::npos && q2 > 1u) ? Opt<Str>{Str(rest.substr(1u, q2 - 1u))} : std::nullopt;
    }
    usize end = 0u;
    while (end < rest.size() && !std::isspace(static_cast<u8>(rest[end]))) ++end;
    return end > 0u ? Opt<Str>{Str(rest.substr(0u, end))} : std::nullopt;
}

[[nodiscard]] Opt<Str> parse_cue_first_track(const io::byte_source& source) {
    const u64 size = source.size();
    if (size == 0u || size > 64u * 1024u) return std::nullopt;
    Str text(static_cast<usize>(size), '\0');
    if (!io::read_exact(source, 0u, std::as_writable_bytes(std::span{text})).has_value()) {
        return std::nullopt;
    }
    if (text.find('\0') != Str::npos) return std::nullopt;

    std::istringstream lines(text);
    Str line;
    while (std::getline(lines, line)) {
        if (auto track = parse_cue_file_line(line)) return track;
    }
    return std::nullopt;
}

Opt<fs::path> find_child(const fs::path& folder, const fs::path& name) {
    std::error_code ec;
    auto direct = folder / name;
    if (fs::exists(direct, ec)) return direct;
    const auto wanted = lowercase(path_to_utf8(name));
    Opt<fs::path> match;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (lowercase(path_to_utf8(it->path().filename())) != wanted) continue;
        if (match) return {};
        match = it->path();
    }
    return ec ? std::nullopt : match;
}

Opt<fs::path> resolve_track(const fs::path& cue, Str name) {
    std::ranges::replace(name, '\\', '/');
    const auto relative = path_from_utf8(name);
    if (relative.empty()) return {};
    const auto root = cue.has_parent_path() ? cue.parent_path() : fs::path(".");
    std::error_code ec;
    if (auto exact = root / relative; fs::is_regular_file(exact, ec)) return exact;
    auto current = root;
    for (const auto& part : relative) {
        const auto next = find_child(current, part);
        if (!next) return find_child(root, relative.filename());
        current = *next;
    }
    if (!fs::is_regular_file(current, ec)) return {};
    return current;
}

Expected<Image, Str> open_image(fs::path path) {
    using core::read_le;
    const auto ext = lowercase(path_to_utf8(path.extension()));
    if (ext == ".chd")
        return std::unexpected("extract CHD first with make extract DISC=<image.chd> and open build/disc/usa");
    auto file = platform::open_file_source(path);
    if (!file) return std::unexpected("cannot open disc file: " + path_to_utf8(path));
    if (auto name = parse_cue_first_track(**file)) {
        auto track = resolve_track(path, std::move(*name));
        if (!track) return std::unexpected("cannot find Track 1 for " + path_to_utf8(path));
        path = std::move(*track);
        file = platform::open_file_source(path);
        if (!file) return std::unexpected("cannot open disc track: " + path_to_utf8(path));
    } else if (ext == ".cue")
        return std::unexpected("no Track 1 FILE entry in " + path_to_utf8(path));

    constexpr SectorLayout layouts[] = {{2352, 24}, {2336, 8}, {2048, 0}, {2352, 16}};
    std::array<byte, sector_bytes> sector{};
    const auto size = (*file)->size();
    for (const auto layout : layouts) {
        if (size % layout.stride != 0 || size / layout.stride <= 16) continue;
        if (!io::read_exact(**file, layout.offset(16), sector)) continue;
        if (sector[0] != byte{1} || std::memcmp(sector.data() + 1, "CD001", 5) != 0 || sector[6] != byte{1}) continue;
        constexpr usize root = 156;
        return Image{std::move(path), std::move(*file), layout, *read_le<u32>(ByteSpan(sector), root + 2),
                     *read_le<u32>(ByteSpan(sector), root + 10)};
    }
    return std::unexpected("invalid or unsupported disc image (expected ISO-9660 PVD): " + path_to_utf8(path));
}

struct Folder {
    bool config = false;
    bool executable = false;
    bool bin = false;
    bool logo = false;
    std::vector<fs::path> cues;
    std::vector<fs::path> images;

    [[nodiscard]] bool complete() const noexcept { return config && executable; }
    [[nodiscard]] bool has_root_files() const noexcept {
        return config || executable || logo || !cues.empty() || !images.empty();
    }
};

Folder inspect(const fs::path& folder, StrView boot) {
    Folder info;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const auto& path = entry.path();
        const auto name = lowercase(path_to_utf8(path.filename()));
        if (entry.is_directory()) {
            if (name == "bin") info.bin = true;
            if (name == "logo") info.logo = true;
            continue;
        }
        if (!entry.is_regular_file()) continue;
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

Expected<Opt<Image>, Str> folder_image(const Folder& info) {
    if (info.cues.size() > 1) return std::unexpected("multiple cue files, select one explicitly");
    Opt<Image> selected;
    if (!info.cues.empty()) {
        auto cue = open_image(info.cues.front());
        if (!cue) return std::unexpected(cue.error());
        selected = std::move(*cue);
    }
    for (const auto& candidate : info.images) {
        std::error_code ec;
        if (selected && fs::equivalent(selected->path, candidate, ec)) continue;
        auto image = open_image(candidate);
        if (!image) continue;
        if (selected) return std::unexpected("multiple disc images, select one explicitly");
        selected = std::move(*image);
    }
    return selected;
}

Expected<Location, Str> locate_folder(fs::path path, StrView boot) {
    auto info = inspect(path, boot);
    if (lowercase(path_to_utf8(path.filename())) == "bin" && !info.has_root_files()) {
        auto parent = path.has_parent_path() ? path.parent_path() : fs::path(".");
        auto above = inspect(parent, boot);
        if (!above.has_root_files()) return Location{std::move(path), {}, Tree::BinOnly};
        info = std::move(above);
        path = std::move(parent);
    }
    auto image = folder_image(info);
    // An ambiguous or broken optional fallback cannot disqualify a complete extraction.
    if (info.complete()) return Location{std::move(path), image ? std::move(*image) : std::nullopt, Tree::Complete};
    if (!image) return std::unexpected(image.error() + ": " + path_to_utf8(path));
    if (!*image && !info.bin) return std::unexpected("no disc source in " + path_to_utf8(path));
    const bool loose = info.config || info.executable || info.bin || info.logo;
    return Location{std::move(path), std::move(*image), loose ? Tree::Partial : Tree::None};
}
} // namespace

Expected<Location, Str> locate(StrView path, StrView boot_exe) {
    auto input = path_from_utf8(path);
    if (input.empty()) return std::unexpected("invalid disc source path");
    if (!input.has_filename()) input = input.parent_path();
    try {
        if (fs::is_directory(input)) return locate_folder(input, lowercase(boot_exe));
        if (fs::is_regular_file(input)) {
            auto image = open_image(input);
            if (!image) return std::unexpected(image.error());
            return Location{{}, std::move(*image)};
        }
    } catch (const fs::filesystem_error& e) {
        return std::unexpected(e.what());
    }
    return std::unexpected("cannot open disc source: " + Str(path));
}

} // namespace bof3::importer::disc
