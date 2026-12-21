#include "internal.hpp"

#include <ankerl/unordered_dense.h>
#include <limits>
#include <string_view>

namespace engine::client::detail {

bool Texture::resize(Device& device, UVec2 extent, bool target) {
    if (handle && size == extent) return true;
    if (handle) device.destroy_texture(handle);
    resident = nullptr;
    has_hash = false;
    content_hash = 0u;
    content_size = 0u;
    size = extent;
    handle = device.create_texture(
        {size.x, size.y, 1, TextureFormat::RGBA8Unorm, target ? "capture" : "image", target, !target});
    return device.valid(handle);
}

bool Texture::upload(Device& device, const sim::RenderImage& image) {
    const auto data = image.view.empty() ? ByteSpan{image.rgba} : image.view;
    if (image.width == 0 || image.height == 0 ||
        static_cast<u64>(image.width) * image.height > std::numeric_limits<u32>::max() / 4 ||
        image.width * image.height * 4 != data.size())
        return false;
    if (!resize(device, {image.width, image.height}, false)) return false;
    // Fast path: immutable host-owned asset with stable address.
    if (!image.view.empty() && resident == data.data() && content_size == data.size()) return true;
    // This cache key lives only on the current GPU device. Hash whole
    // words to avoid a serial dependency for every byte of a moving frame.
    const std::string_view bytes{reinterpret_cast<const char*>(data.data()), data.size()};
    const u64 h = ankerl::unordered_dense::hash<std::string_view>{}(bytes);
    if (has_hash && content_size == data.size() && content_hash == h) return true;
    if (!device.upload_texture_rgba8(handle, data)) return false;
    resident = image.view.empty() ? nullptr : data.data();
    content_hash = h;
    content_size = data.size();
    has_hash = true;
    return true;
}

} // namespace engine::client::detail
