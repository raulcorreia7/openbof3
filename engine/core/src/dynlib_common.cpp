#include <engine/core/dynlib.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <filesystem>

namespace engine::core {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;

namespace {

[[nodiscard]] constexpr c8 ascii_lower(c8 value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<c8>(value - 'A' + 'a') : value;
}

[[nodiscard]] bool has_extension(StrView name, StrView ext, ModulePlatform platform) noexcept {
    if (name.size() < ext.size()) return false;
    if (platform != ModulePlatform::Windows) return name.ends_with(ext);
    const StrView tail = name.substr(name.size() - ext.size());
    for (usize index = 0; index < ext.size(); ++index) {
        if (ascii_lower(tail[index]) != ascii_lower(ext[index])) return false;
    }
    return true;
}

[[nodiscard]] StrView strip_known_shared_ext(StrView name, ModulePlatform platform) noexcept {
    if (has_extension(name, ".dll", platform)) return name.substr(0, name.size() - 4u);
    if (has_extension(name, ".so", platform)) return name.substr(0, name.size() - 3u);
    if (has_extension(name, ".dylib", platform)) return name.substr(0, name.size() - 6u);
    return name;
}

void push_unique(std::vector<Str>& out, Str candidate) {
    if (candidate.empty()) return;
    if (std::ranges::find(out, candidate) == out.end()) {
        out.push_back(std::move(candidate));
    }
}

} // namespace

Str format_module_filename(StrView stem, ModulePlatform platform, bool unix_lib_prefix) {
    if (stem.empty()) return {};
    const StrView clean = strip_known_shared_ext(stem, platform);
    const StrView ext = shared_lib_extension(platform);
    const StrView prefix = unix_lib_prefix ? shared_lib_prefix(platform) : StrView{};
    if (!prefix.empty() && !clean.starts_with(prefix)) {
        return Str(prefix) + Str(clean) + Str(ext);
    }
    return Str(clean) + Str(ext);
}

std::vector<Str> candidate_module_paths(StrView path_or_stem, ModulePlatform platform) {
    std::vector<Str> out;
    const auto raw_path = path_from_utf8(path_or_stem);
    if (raw_path.empty()) return out;
    const std::filesystem::path parent = raw_path.parent_path();
    const Str filename = path_to_utf8(raw_path.filename());

    if (has_extension(filename, shared_lib_extension(platform), platform)) {
        push_unique(out, Str(path_or_stem));
    }

    const StrView stripped = strip_known_shared_ext(filename, platform);
    const StrView bare_stem = stripped.starts_with("lib") && stripped.size() > 3u ? stripped.substr(3u) : stripped;

    // MinGW also emits lib-prefixed modules. Prefer the unprefixed Windows name when both exist.
    if (!bare_stem.empty()) {
        const auto direct = format_module_filename(bare_stem, platform);
        push_unique(out, path_to_utf8(parent / path_from_utf8(direct)));
        push_unique(out, path_to_utf8(parent / path_from_utf8("lib" + direct)));
    }
    if (stripped == filename) push_unique(out, Str(path_or_stem));
    return out;
}

Str copy_library_to_shadow_dir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq) {
    const auto src = path_from_utf8(source_path);
    const auto dir = path_from_utf8(private_dir);
    if (src.empty() || dir.empty()) return {};

    auto filename = src.stem();
    filename += "_shadow_g" + std::to_string(generation) + "_" + std::to_string(unique_seq);
    filename += src.extension();
    const auto dst = dir / filename;
    std::error_code ec;
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {};
    return path_to_utf8(dst);
}

void remove_library_file(StrView path) noexcept {
    const auto native = path_from_utf8(path);
    if (native.empty()) return;
    std::error_code ec;
    std::filesystem::remove(native, ec);
}

void remove_private_temp_dir(StrView dir_path) noexcept {
    const auto native = path_from_utf8(dir_path);
    if (native.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(native, ec);
}

bool query_library_mtime(StrView path, i64& out_stamp) noexcept {
    const auto native = path_from_utf8(path);
    if (native.empty()) return false;
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(native, ec);
    if (ec) return false;
    // The epoch and period are platform-specific. Comparing native ticks avoids
    // overflowing nanoseconds on clocks that count from 1601.
    out_stamp = static_cast<i64>(mtime.time_since_epoch().count());
    return true;
}

Str resolve_module_path(StrView path_or_stem) {
    const auto exact = path_from_utf8(path_or_stem);
    if (exact.empty()) return {};
    std::error_code ec;
    if (std::filesystem::is_regular_file(exact, ec)) {
        return Str(path_or_stem);
    }
    for (const Str& cand : candidate_module_paths(path_or_stem, host_module_platform())) {
        ec.clear();
        if (std::filesystem::is_regular_file(path_from_utf8(cand), ec)) {
            return cand;
        }
    }
    return {};
}

} // namespace engine::core
