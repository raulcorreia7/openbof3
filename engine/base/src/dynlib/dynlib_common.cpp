#include <engine/base/dynlib.hpp>
#include <engine/base/paths/utf8.hpp>

#include <algorithm>
#include <filesystem>

namespace core {

using core::PathFromUtf8;
using core::PathToUtf8;

namespace {

[[nodiscard]] constexpr c8 AsciiLower(c8 value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<c8>(value - 'A' + 'a') : value;
}

[[nodiscard]] bool HasExtension(StrView name, StrView ext, ModulePlatform platform) noexcept {
    if (name.size() < ext.size()) return false;
    if (platform != ModulePlatform::Windows) return name.ends_with(ext);
    const StrView tail = name.substr(name.size() - ext.size());
    for (usize index = 0; index < ext.size(); ++index) {
        if (AsciiLower(tail[index]) != AsciiLower(ext[index])) return false;
    }
    return true;
}

[[nodiscard]] StrView StripKnownSharedExt(StrView name, ModulePlatform platform) noexcept {
    constexpr StrView kDllExt = ".dll";
    constexpr StrView kSoExt = ".so";
    constexpr StrView kDylibExt = ".dylib";
    if (HasExtension(name, kDllExt, platform)) return name.substr(0, name.size() - kDllExt.size());
    if (HasExtension(name, kSoExt, platform)) return name.substr(0, name.size() - kSoExt.size());
    if (HasExtension(name, kDylibExt, platform)) return name.substr(0, name.size() - kDylibExt.size());
    return name;
}

void PushUnique(std::vector<Str>& out, Str candidate) {
    if (candidate.empty()) return;
    if (std::ranges::find(out, candidate) == out.end()) {
        out.push_back(std::move(candidate));
    }
}

} // namespace

Str FormatModuleFilename(StrView stem, ModulePlatform platform, bool unix_lib_prefix) {
    if (stem.empty()) return {};
    const StrView clean = StripKnownSharedExt(stem, platform);
    const StrView ext = SharedLibExtension(platform);
    const StrView prefix = unix_lib_prefix ? SharedLibPrefix(platform) : StrView{};
    if (!prefix.empty() && !clean.starts_with(prefix)) {
        return Str(prefix) + Str(clean) + Str(ext);
    }
    return Str(clean) + Str(ext);
}

std::vector<Str> CandidateModulePaths(StrView path_or_stem, ModulePlatform platform) {
    std::vector<Str> out;
    const auto raw_path = PathFromUtf8(path_or_stem);
    if (raw_path.empty()) return out;
    const std::filesystem::path parent = raw_path.parent_path();
    const Str filename = PathToUtf8(raw_path.filename());

    if (HasExtension(filename, SharedLibExtension(platform), platform)) {
        PushUnique(out, Str(path_or_stem));
    }

    const StrView stripped = StripKnownSharedExt(filename, platform);
    const StrView bare_stem = stripped.starts_with("lib") && stripped.size() > 3u ? stripped.substr(3u) : stripped;

    // MinGW also emits lib-prefixed modules. Prefer the unprefixed Windows name when both exist.
    if (!bare_stem.empty()) {
        const auto direct = FormatModuleFilename(bare_stem, platform);
        PushUnique(out, PathToUtf8(parent / PathFromUtf8(direct)));
        PushUnique(out, PathToUtf8(parent / PathFromUtf8("lib" + direct)));
    }
    if (stripped == filename) PushUnique(out, Str(path_or_stem));
    return out;
}

Str CopyLibraryToShadowDir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq) {
    const auto src = PathFromUtf8(source_path);
    const auto dir = PathFromUtf8(private_dir);
    if (src.empty() || dir.empty()) return {};

    auto filename = src.stem();
    filename += "_shadow_g" + std::to_string(generation) + "_" + std::to_string(unique_seq);
    filename += src.extension();
    const auto dst = dir / filename;
    std::error_code ec;
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {};
    return PathToUtf8(dst);
}

void RemoveLibraryFile(StrView path) noexcept {
    const auto native = PathFromUtf8(path);
    if (native.empty()) return;
    std::error_code ec;
    std::filesystem::remove(native, ec);
}

void RemovePrivateTempDir(StrView dir_path) noexcept {
    const auto native = PathFromUtf8(dir_path);
    if (native.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(native, ec);
}

bool QueryLibraryMtime(StrView path, i64& out_stamp) noexcept {
    const auto native = PathFromUtf8(path);
    if (native.empty()) return false;
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(native, ec);
    if (ec) return false;
    // The epoch and period are platform-specific. Comparing native ticks avoids
    // overflowing nanoseconds on clocks that count from 1601.
    out_stamp = static_cast<i64>(mtime.time_since_epoch().count());
    return true;
}

Str ResolveModulePath(StrView path_or_stem) {
    const auto exact = PathFromUtf8(path_or_stem);
    if (exact.empty()) return {};
    std::error_code ec;
    if (std::filesystem::is_regular_file(exact, ec)) {
        return Str(path_or_stem);
    }
    for (const Str& cand : CandidateModulePaths(path_or_stem, HostModulePlatform())) {
        ec.clear();
        if (std::filesystem::is_regular_file(PathFromUtf8(cand), ec)) {
            return cand;
        }
    }
    return {};
}

} // namespace core
