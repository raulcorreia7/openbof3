#include <engine/core/format_adapters.hpp>
#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/image_io.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

#include <filesystem>
#include <fstream>
#include <limits>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace platform {

namespace {

using core::ByteSpan;
using core::cstr;
using core::MutByteSpan;
using core::PathFromUtf8;
using core::PathToUtf8;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;

constexpr u32 kRgbaBytesPerPixel = 4u;

bool WriteBytesFile(cstr path, ByteSpan bytes) {
    const auto fs_path = PathFromUtf8(path);
    if (fs_path.empty()) return false;
    std::error_code ec;
    if (const auto parent = fs_path.parent_path(); !parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream out(fs_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

} // namespace

bool SavePngRgba8(cstr path, u32 width, u32 height, MutByteSpan pixels) {
    if (path == nullptr || path[0] == '\0' || width == 0u || height == 0u ||
        static_cast<u64>(width) * height * kRgbaBytesPerPixel != pixels.size()) {
        return false;
    }
#if defined(ENGINE_HAS_SDL3)
  #if SDL_VERSION_ATLEAST(3, 4, 0)
    if (width <= static_cast<u32>(std::numeric_limits<int>::max()) / kRgbaBytesPerPixel &&
        height <= static_cast<u32>(std::numeric_limits<int>::max())) {
        auto surface = core::raii::MakeUniqueResourceChecked(
            SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                  pixels.data(), static_cast<int>(width * kRgbaBytesPerPixel)),
            static_cast<SDL_Surface*>(nullptr), [](SDL_Surface* s) noexcept { SDL_DestroySurface(s); });
        if (surface && SDL_SavePNG(surface.Get(), path)) return true;
    }
  #endif
#endif
    const auto encoded = core::EncodePNG(width, height, ByteSpan{pixels});
    return encoded && WriteBytesFile(path, ByteSpan{*encoded});
}

u64 QuerySystemRamMb() noexcept {
    if (const u64 ram_mb = os::QueryHostRamMb(); ram_mb > 0u) return ram_mb;
#if defined(ENGINE_HAS_SDL3)
    const int ram_mb = SDL_GetSystemRAM();
    return ram_mb > 0 ? static_cast<u64>(ram_mb) : 0u;
#else
    return 0u;
#endif
}

Str ResolveDefaultModulePath(StrView compiled, StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = PathFromUtf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return Str{compiled};

    fs::path base;
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir != nullptr && *dir != '\0') base = PathFromUtf8(dir);
#endif
    if (base.empty()) {
        const fs::path argv_path = PathFromUtf8(argv0.empty() ? StrView{"engine"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return Str{compiled};
    }
    return PathToUtf8((base / ".." / "lib" / module).lexically_normal());
}

} // namespace platform
