#include "renderer_internal.hpp"

#include <ankerl/unordered_dense.h>
#include <limits>
#include <string_view>

namespace client::detail {

bool Texture::resize(Device& device, UVec2 extent, bool target) {
    if (handle && size == extent) return true;
    if (handle) device.DestroyTexture(handle);
    resident = nullptr;
    has_hash = false;
    content_hash = 0u;
    content_size = 0u;
    handle = device.CreateTexture(
        {extent.x, extent.y, 1, TextureFormat::RGBA8Unorm, target ? "capture" : "image", target, !target});
    if (!device.Valid(handle)) {
        handle = {};
        size = {};
        return false;
    }
    size = extent;
    return true;
}

bool Texture::Upload(Device& device, const sim::RenderImage& image) {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    const auto data = image.view.empty() ? ByteSpan{image.rgba} : image.view;
    if (image.width == 0 || image.height == 0 ||
        static_cast<u64>(image.width) * image.height > std::numeric_limits<u32>::max() / kRgbaBytesPerPixel ||
        image.width * image.height * kRgbaBytesPerPixel != data.size())
        return false;
    if (!resize(device, {image.width, image.height}, false)) return false;
    // Fast path: immutable host-owned asset with stable address.
    if (!image.view.empty() && resident == data.data() && content_size == data.size()) return true;
    // This cache key lives only on the current GPU device. Hash whole
    // words to avoid a serial dependency for every byte of a moving frame.
    const std::string_view bytes{reinterpret_cast<const char*>(data.data()), data.size()};
    const u64 h = ankerl::unordered_dense::hash<std::string_view>{}(bytes);
    if (has_hash && content_size == data.size() && content_hash == h) return true;
    if (!device.UploadTextureRgba8(handle, data)) return false;
    resident = image.view.empty() ? nullptr : data.data();
    content_hash = h;
    content_size = data.size();
    has_hash = true;
    return true;
}

} // namespace client::detail
