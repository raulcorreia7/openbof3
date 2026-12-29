#include <engine/core/format_adapters.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/image_io.hpp>

#include <filesystem>
#include <fstream>

namespace platform {

namespace {

constexpr core::u32 kRgbaBytesPerPixel = 4u;

bool WriteBytesFile(core::cstr path, core::ByteSpan bytes) {
    const auto fs_path = core::PathFromUtf8(path);
    if (fs_path.empty()) return false;
    std::error_code ec;
    if (const auto parent = fs_path.parent_path(); !parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream out(fs_path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

} // namespace

bool SavePngRgba8(core::cstr path, core::u32 width, core::u32 height, core::MutByteSpan pixels) {
    if (path == nullptr || path[0] == '\0' || width == 0u || height == 0u ||
        static_cast<core::u64>(width) * height * kRgbaBytesPerPixel != pixels.size()) {
        return false;
    }
    const auto encoded = core::EncodePNG(width, height, core::ByteSpan{pixels});
    return encoded && WriteBytesFile(path, core::ByteSpan{*encoded});
}

} // namespace platform
