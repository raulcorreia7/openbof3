#include "internal.hpp"

#include <cstring>
#include <limits>

namespace rhi {

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    if (desc.size == 0u) return {};
    constexpr u32 kIndexStride32Bytes = 4u;
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != 2u && desc.stride != kIndexStride32Bytes) || (desc.size % desc.stride) != 0u)) {
        return {};
    }
    const auto raw = m_impl->buffers.Create(internal::BufferRecord{desc, {}});
    return BufferHandle{raw.index, raw.generation};
}

void Device::DestroyBuffer(BufferHandle h) {
    (void)m_impl->buffers.destroy(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    auto* rec = m_impl->buffers.get(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = internal::ContentHash64(data);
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

void Device::BeginUploadBatch(CommandListHandle /*cmd*/) {
    BeginUploadBatch();
}

bool Device::EndUploadBatch() {
    m_impl->upload_batch_active = false;
    if (m_impl->batch_pending_ops > 0u) {
        ++m_impl->upload_stats.staging_submits;
        m_impl->batch_pending_ops = 0u;
    }
    return true;
}

bool Device::EndUploadBatch(CommandListHandle cmd) {
    const auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || cl->in_pass || cl->in_compute_pass || cl->stats.pass_count > 0u ||
        cl->stats.compute_pass_count > 0u) {
        m_impl->upload_batch_active = false;
        m_impl->batch_pending_ops = 0u;
        return false;
    }
    return EndUploadBatch();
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
    if (!IsDepthTextureFormat(desc.format) && desc.sampled && desc.storage_read) {
        return {};
    }
    const auto raw = m_impl->textures.Create(internal::TextureRecord{desc, ResourceState::Undefined, {}});
    return TextureHandle{raw.index, raw.generation};
}

void Device::DestroyTexture(TextureHandle h) {
    (void)m_impl->textures.destroy(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? internal::kR8BytesPerPixel : internal::kRgbaBytesPerPixel;
    const TextureRegionUpload full{0u, 0u, rec->desc.width, rec->desc.height};
    if (!internal::ValidTextureRegion(rec->desc, full, bpp, bytes.size())) return false;

    const u64 hash = internal::ContentHash64(bytes);
    if (rec->has_content && rec->pixels.size() == bytes.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    ++m_impl->upload_stats.texture_uploads;
    m_impl->upload_stats.bytes_uploaded += bytes.size();
    m_impl->RecordUploadSubmit();
    return true;
}

bool Device::UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region,
                               ByteSpan bytes) {
    auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? internal::kR8BytesPerPixel : internal::kRgbaBytesPerPixel;
    if (!internal::ValidTextureRegion(rec->desc, region, bpp, bytes.size())) return false;

    const usize total_size = static_cast<usize>(rec->desc.width) * rec->desc.height * bpp;
    if (rec->pixels.size() != total_size) {
        rec->pixels.assign(total_size, byte{0});
    }
    const usize dst_row_stride = static_cast<usize>(rec->desc.width) * bpp;
    const usize src_row_stride = static_cast<usize>(region.width) * bpp;
    for (u32 y = 0u; y < region.height; ++y) {
        const usize dst_off =
            (static_cast<usize>(region.dst_y + y) * dst_row_stride) + (static_cast<usize>(region.dst_x) * bpp);
        std::memcpy(rec->pixels.data() + dst_off, bytes.data() + (static_cast<usize>(y) * src_row_stride),
                    src_row_stride);
    }
    rec->has_content = false;
    rec->content_hash = 0u;
    ++m_impl->upload_stats.texture_uploads;
    m_impl->upload_stats.bytes_uploaded += bytes.size();
    m_impl->RecordUploadSubmit();
    return true;
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    const auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * internal::kRgbaBytesPerPixel;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    const SamplerDesc resolved = internal::ResolveSamplerDesc(desc, m_impl->cached_caps.supports_anisotropy);
    const auto raw = m_impl->samplers.Create(internal::SamplerRecord{resolved});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::DestroySampler(SamplerHandle h) {
    (void)m_impl->samplers.destroy(internal::ResourcePool<internal::SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(internal::ResourcePool<internal::SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    const auto* rec =
        m_impl->samplers.get(internal::ResourcePool<internal::SamplerRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr) return std::nullopt;
    return rec->desc;
}

} // namespace rhi
