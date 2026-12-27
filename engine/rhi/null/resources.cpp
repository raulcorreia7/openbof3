#include "internal.hpp"

#include <limits>

namespace rhi {

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    if (desc.size == 0u) return {};
    constexpr u32 kIndexStride32Bytes = 4u;
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != 2u && desc.stride != kIndexStride32Bytes) || (desc.size % desc.stride) != 0u)) {
        return {};
    }
    const auto raw = m_impl->buffers.Create(detail::BufferRecord{desc, {}});
    return BufferHandle{raw.index, raw.generation};
}

void Device::DestroyBuffer(BufferHandle h) {
    (void)m_impl->buffers.destroy(detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    auto* rec = m_impl->buffers.get(detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = detail::ContentHash64(data);
    if (rec->has_content && rec->data.size() == data.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->data.assign(data.begin(), data.end());
    rec->content_hash = hash;
    rec->has_content = true;
    ++m_impl->upload_stats.buffer_uploads;
    m_impl->upload_stats.bytes_uploaded += data.size();
    m_impl->RecordUploadSubmit();
    return true;
}

void Device::BeginUploadBatch() {
    m_impl->upload_batch_active = true;
    m_impl->batch_pending_ops = 0u;
}

bool Device::EndUploadBatch() {
    m_impl->upload_batch_active = false;
    if (m_impl->batch_pending_ops > 0u) {
        ++m_impl->upload_stats.staging_submits;
        m_impl->batch_pending_ops = 0u;
    }
    return true;
}

UploadStats Device::GetUploadStats() const noexcept {
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    m_impl->upload_stats = {};
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    if (desc.width == 0u || desc.height == 0u || desc.width > kDefaultMaxTextureDim ||
        desc.height > kDefaultMaxTextureDim) {
        return {};
    }
    const auto raw = m_impl->textures.Create(detail::TextureRecord{desc, ResourceState::Undefined, {}});
    return TextureHandle{raw.index, raw.generation};
}

void Device::DestroyTexture(TextureHandle h) {
    (void)m_impl->textures.destroy(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec =
        m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    auto* rec = m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = detail::ContentHash64(bytes);
    if (rec->has_content && rec->pixels.size() == expected && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    ++m_impl->upload_stats.texture_uploads;
    m_impl->upload_stats.bytes_uploaded += expected;
    m_impl->RecordUploadSubmit();
    return true;
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    const auto* rec =
        m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * 4u;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    const SamplerDesc resolved = detail::ResolveSamplerDesc(desc, Capabilities().supports_anisotropy);
    const auto raw = m_impl->samplers.Create(detail::SamplerRecord{resolved});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::DestroySampler(SamplerHandle h) {
    (void)m_impl->samplers.destroy(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    const auto* rec =
        m_impl->samplers.get(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr) return std::nullopt;
    return rec->desc;
}

} // namespace rhi
