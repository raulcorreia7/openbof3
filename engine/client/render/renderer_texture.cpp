#include "renderer_internal.hpp"

#include <limits>

namespace client::detail {

bool Texture::resize(Device& device, UVec2 extent, bool target) {
    if (handle && size == extent) return true;
    if (handle) device.DestroyTexture(handle);
    resident = nullptr;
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
    // Fast path: immutable host-owned asset with stable address (zero pixel hashing).
    if (!image.view.empty() && resident == data.data() && content_size == data.size()) return true;
    // Mutable frames deduplicate once inside Device::UploadTextureRgba8 (avoids hashing twice per frame).
    if (!device.UploadTextureRgba8(handle, data)) return false;
    resident = image.view.empty() ? nullptr : data.data();
    content_size = data.size();
    return true;
}

} // namespace client::detail
