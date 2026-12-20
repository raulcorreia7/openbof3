#include <engine/core/dynlib.hpp>

#include <algorithm>
#include <filesystem>

namespace engine::core {

namespace {

[[nodiscard]] bool has_known_shared_ext(StrView name) noexcept {
    return name.ends_with(".dll") || name.ends_with(".so") || name.ends_with(".dylib");
}

[[nodiscard]] StrView strip_known_shared_ext(StrView name) noexcept {
    if (name.ends_with(".dylib")) return name.substr(0, name.size() - 6u);
    if (name.ends_with(".dll")) return name.substr(0, name.size() - 4u);
    if (name.ends_with(".so")) return name.substr(0, name.size() - 3u);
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
    const StrView clean = strip_known_shared_ext(stem);
    const StrView ext = shared_lib_extension(platform);
    const StrView prefix = unix_lib_prefix ? shared_lib_prefix(platform) : StrView{};
    if (!prefix.empty() && !clean.starts_with(prefix)) {
        return Str(prefix) + Str(clean) + Str(ext);
    }
    return Str(clean) + Str(ext);
}

std::vector<Str> candidate_module_paths(StrView path_or_stem, ModulePlatform platform) {
    std::vector<Str> out;
    if (path_or_stem.empty()) return out;

    const std::filesystem::path raw_path{Str(path_or_stem)};
    const std::filesystem::path parent = raw_path.parent_path();
    const Str filename = raw_path.filename().string();
    const StrView host_ext = shared_lib_extension(platform);

    if (StrView{filename}.ends_with(host_ext)) {
        push_unique(out, raw_path.string());
    }

    const StrView stripped = strip_known_shared_ext(filename);
    const StrView bare_stem = stripped.starts_with("lib") && stripped.size() > 3u ? stripped.substr(3u) : stripped;

    auto join_dir = [&parent](const Str& fname) -> Str { return parent.empty() ? fname : (parent / fname).string(); };

    // 1. Direct <stem><ext> (e.g. game.dll / game.so / game.dylib)
    push_unique(out, join_dir(format_module_filename(bare_stem, platform, false)));

    // 2. Unix lib-prefixed <lib><stem><ext> (e.g. libgame.so / libgame.dylib)
    if (platform != ModulePlatform::Windows) {
        push_unique(out, join_dir(format_module_filename(bare_stem, platform, true)));
    }

    // 3. Preserve original stem if it already started with "lib" (e.g. libfoo -> libfoo.so)
    if (stripped != bare_stem) {
        push_unique(out, join_dir(format_module_filename(stripped, platform, false)));
    }

    // 4. Exact input fallback if it had a non-standard extension or no extension
    if (!has_known_shared_ext(filename)) {
        push_unique(out, raw_path.string());
    }

    return out;
}

Str copy_library_to_shadow_dir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq) {
    std::error_code ec;
    const std::filesystem::path src{Str(source_path)};
    if (!std::filesystem::exists(src, ec) || private_dir.empty()) {
        return {};
    }

    const Str stem = src.stem().string();
    const Str ext = src.extension().string();
    const Str filename = stem + "_shadow_g" + std::to_string(generation) + "_" + std::to_string(unique_seq) + ext;
    const std::filesystem::path dst = std::filesystem::path(Str(private_dir)) / filename;

    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {};
    return dst.string();
}

void remove_library_file(StrView path) noexcept {
    if (path.empty()) return;
    std::error_code ec;
    std::filesystem::remove(Str(path), ec);
}

void remove_private_temp_dir(StrView dir_path) noexcept {
    if (dir_path.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(Str(dir_path), ec);
}

bool query_library_mtime(StrView path, i64& out_stamp) noexcept {
    if (path.empty()) return false;
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(Str(path), ec);
    if (ec) return false;
    // The epoch and period are platform-specific. Comparing native ticks avoids
    // overflowing nanoseconds on clocks that count from 1601.
    out_stamp = static_cast<i64>(mtime.time_since_epoch().count());
    return true;
}

Str resolve_module_path(StrView path_or_stem) {
    if (path_or_stem.empty()) return {};
    std::error_code ec;
    const std::filesystem::path exact{Str(path_or_stem)};
    if (std::filesystem::is_regular_file(exact, ec)) {
        return exact.string();
    }
    for (const Str& cand : candidate_module_paths(path_or_stem, host_module_platform())) {
        ec.clear();
        if (std::filesystem::is_regular_file(cand, ec)) {
            return cand;
        }
    }
    return {};
}

} // namespace engine::core
