#include "disc_location.hpp"

#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/iso/mount.hpp>

#include <vector>

namespace bof3::assets::import::disc {
namespace fs = std::filesystem;
using core::PathFromUtf8;
using core::PathToUtf8;

Str Lowercase(StrView text) {
    return core::ToLowerAscii(text);
}

namespace {

Expected<Image, Str> OpenImage(fs::path path) {
    const auto ext = Lowercase(PathToUtf8(path.extension()));
    if (ext == ".chd")
        return std::unexpected("extract CHD first with make extract DISC=<image.chd> and open build/disc/usa");
    if (ext == ".cue") {
        auto track = platform::ResolveCueTrackPath(path);
        if (!track) {
            if (track.error() == io::VfsError::Corrupt) {
                return std::unexpected("no Track 1 FILE entry in " + PathToUtf8(path));
            }
            return std::unexpected("cannot find Track 1 for " + PathToUtf8(path));
        }
        path = std::move(*track);
    }
    auto file = platform::OpenFileSource(path);
    if (!file) return std::unexpected("cannot open disc file: " + PathToUtf8(path));

    const auto layout = platform::DetectIsoLayout(**file);
    if (!layout) {
        return std::unexpected("invalid or unsupported disc image (expected ISO-9660 PVD): " + PathToUtf8(path));
    }
    return Image{std::move(path), std::move(*file), SectorLayout{layout->stride, layout->data_offset}};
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
