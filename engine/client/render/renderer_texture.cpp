#include <engine/core/checked.hpp>

#include "renderer_internal.hpp"

#include <limits>

namespace client::internal {

bool Texture::Resize(Device& device, UVec2 extent, bool target, TextureFormat next_format) {
    if (handle && size == extent && format == next_format) return true;
    if (handle) device.DestroyTexture(handle);
    cached_key = {};
    handle = device.CreateTexture({extent.x, extent.y, 1, next_format, target ? "capture" : "image", target, !target});
    if (!device.Valid(handle)) {
        handle = {};
        size = {};
        format = next_format;
        return false;
    }
    size = extent;
    format = next_format;
    return true;
}

bool Texture::UploadAsset(Device& device, TextureAssetKey key, UVec2 extent, ByteSpan data, TextureFormat next_format) {
    constexpr u32 kRgbaBytesPerPixel = 4u;
    constexpr u32 kR8BytesPerPixel = 1u;
    const u32 bpp = next_format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    const auto pixels = core::CheckedMul(u64{extent.x}, u64{extent.y});
    if (!pixels || *pixels == 0u) return false;
    const auto expected = core::CheckedMul(*pixels, u64{bpp});
    if (!expected || *expected > std::numeric_limits<u32>::max() || data.size() != static_cast<usize>(*expected)) {
        return false;
    }
    if (key.Valid() && handle && size == extent && format == next_format && cached_key == key) {
        return true;
    }
    if (!Resize(device, extent, false, next_format)) return false;
    const bool ok = next_format == TextureFormat::R8Unorm ? device.UploadTextureR8(handle, data)
                                                          : device.UploadTextureRgba8(handle, data);
    if (!ok) {
        cached_key = {};
        return false;
    }
    cached_key = key;
    return true;
}

bool Texture::Upload(Device& device, const sim::RenderImage& image) {
    // RenderImage carries no explicit (asset_id, generation) key; never cache by raw pointer address.
    const ByteSpan data = image.view.empty() ? ByteSpan{image.rgba} : image.view;
    return UploadAsset(device, TextureAssetKey{}, {image.width, image.height}, data, TextureFormat::RGBA8Unorm);
}

} // namespace client::internal
