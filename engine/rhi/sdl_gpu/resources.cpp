// SDL_GPU buffer and texture resource creation, destruction, and upload enqueue.
#include <engine/core/checked.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <algorithm>
#include <limits>

namespace rhi {

using namespace internal;

namespace {

constexpr u32 kIndexStride16Bytes = 2u;
constexpr u32 kIndexStride32Bytes = 4u;

[[nodiscard]] SDL_GPUBufferUsageFlags ToSdlBufferUsage(BufferUsage usage) noexcept {
    switch (usage) {
    case BufferUsage::Vertex:
        return SDL_GPU_BUFFERUSAGE_VERTEX;
    case BufferUsage::Index:
        return SDL_GPU_BUFFERUSAGE_INDEX;
    case BufferUsage::Uniform:
        return SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    case BufferUsage::Indirect:
        return SDL_GPU_BUFFERUSAGE_INDIRECT;
    case BufferUsage::StorageRead:
        return SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    case BufferUsage::StorageWrite:
        return SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
               SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    }
    return SDL_GPU_BUFFERUSAGE_VERTEX;
}

[[nodiscard]] SDL_GPUTextureUsageFlags BuildSdlTextureUsage(const TextureDesc& desc) noexcept {
    if (IsDepthTextureFormat(desc.format)) {
        SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        if (desc.sampled) usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
        return usage;
    }
    SDL_GPUTextureUsageFlags usage = 0u;
    if (desc.render_target) usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    if (desc.sampled) usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (desc.storage) usage |= SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    if (desc.storage_read) usage |= SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ;
    if (usage == 0u) usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    return usage;
}

} // namespace

SDL_GPUTextureFormat internal::ToSdlTextureFormat(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    case TextureFormat::RGBA8UnormSrgb:
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    case TextureFormat::RGBA16Float:
        return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    case TextureFormat::RGB10A2Unorm:
        return SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
    case TextureFormat::D32Float:
        return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    case TextureFormat::D24Unorm:
        return SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    case TextureFormat::R32Uint:
        return SDL_GPU_TEXTUREFORMAT_R32_UINT;
    case TextureFormat::R32Float:
        return SDL_GPU_TEXTUREFORMAT_R32_FLOAT;
    case TextureFormat::BGRA8Unorm:
        return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    case TextureFormat::BGRA8UnormSrgb:
        return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
    case TextureFormat::R8Unorm:
        return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    case TextureFormat::R11G11B10Float:
        return SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
    }
    return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}

void internal::InvalidateBufferContent(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void internal::InvalidateTextureContent(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    if (desc.usage == BufferUsage::Index) {
        if ((desc.stride != kIndexStride16Bytes && desc.stride != kIndexStride32Bytes) || desc.size == 0u ||
            (desc.size % desc.stride) != 0u) {
            return {};
        }
    }
    SDL_GPUBuffer* gpu_buf = nullptr;
    if (m_impl->gpu != nullptr && desc.size > 0u && desc.size <= std::numeric_limits<Uint32>::max()) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = ToSdlBufferUsage(desc.usage);
        info.size = static_cast<Uint32>(desc.size);
        gpu_buf = SDL_CreateGPUBuffer(m_impl->gpu, &info);
    }
    if (gpu_buf == nullptr) return {};
    const usize idx = m_impl->live_buffers.size();
    const auto raw = m_impl->buffers.Create(BufferRecord{desc, gpu_buf, idx});
    const BufferHandle h{raw.index, raw.generation};
    m_impl->live_buffers.push_back(h);
    return h;
}

void Device::DestroyBuffer(BufferHandle h) {
    DestroyTrackedResource(m_impl->gpu, m_impl->buffers, m_impl->live_buffers, h,
                           [](SDL_GPUDevice* gpu, BufferRecord& rec) {
                               if (gpu != nullptr && rec.gpu_buf != nullptr) {
                                   SDL_ReleaseGPUBuffer(gpu, rec.gpu_buf);
                                   rec.gpu_buf = nullptr;
                               }
                           });
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(internal::ResourcePool<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    if (m_impl->gpu == nullptr || data.empty()) return false;
    if (data.size() > kMaxSingleUploadBytes) {
        ++m_impl->upload_stats.uploads_rejected;
        return false;
    }
    auto* rec = m_impl->buffers.get(internal::ResourcePool<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || data.size() > rec->desc.size) return false;

    const u64 hash = internal::ContentHash64(data);
    if (rec->has_content && rec->content_size == data.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }

    // Chunk oversized buffer uploads to stay within the 16 MiB retained staging cap.
    usize offset = 0u;
    while (offset < data.size()) {
        const usize chunk_len = std::min<usize>(data.size() - offset, Impl::kMaxRetainedStagingBytes);
        u32 staging_off = 0u;
        SDL_GPUTransferBuffer* src_buf = nullptr;
        if (!m_impl->AppendStagingBytes(data.subspan(offset, chunk_len), staging_off, src_buf)) {
            InvalidateBufferContent(*rec);
            return false;
        }
        const bool cycle_dst = (offset == 0u && chunk_len == data.size());
        m_impl->pending_uploads.push_back(PendingUpload{.transfer_buf = src_buf,
                                                        .buffer = h,
                                                        .staging_offset = staging_off,
                                                        .byte_size = static_cast<u32>(chunk_len),
                                                        .dst_offset = static_cast<u32>(offset),
                                                        .is_texture = false,
                                                        .cycle_dst = cycle_dst});
        offset += chunk_len;
    }
    rec->content_hash = hash;
    rec->content_size = data.size();
    rec->has_content = true;

    if (m_impl->upload_batch_active) return true;
    return m_impl->FlushUploads();
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    if (!ValidTextureMipLevels(desc)) return {};
    constexpr u32 kSampleCount1 = 1u;
    constexpr u32 kSampleCount4 = 4u;
    if (desc.width == 0u || desc.height == 0u || desc.width > m_impl->max_texture_dim ||
        desc.height > m_impl->max_texture_dim) {
        return {};
    }
    if (desc.sample_count != kSampleCount1 &&
        (desc.sample_count != kSampleCount4 || !m_impl->cached_caps.supports_msaa_4x)) {
        return {};
    }
    // SDL_GPUTextureUsageFlags explicitly forbids combining SAMPLER with COMPUTE_STORAGE_READ.
    if (!IsDepthTextureFormat(desc.format) && desc.sampled && desc.storage_read) {
        return {};
    }
    SDL_GPUTexture* gpu_tex = nullptr;
    if (m_impl->gpu != nullptr) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = ToSdlTextureFormat(desc.format);
        info.width = desc.width;
        info.height = desc.height;
        info.layer_count_or_depth = 1u;
        info.num_levels = desc.mip_levels > 0u ? desc.mip_levels : 1u;
        info.sample_count = desc.sample_count == kSampleCount4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
        info.usage = BuildSdlTextureUsage(desc);
        gpu_tex = SDL_CreateGPUTexture(m_impl->gpu, &info);
    }
    if (gpu_tex == nullptr) return {};
    const usize idx = m_impl->live_textures.size();
    const auto raw = m_impl->textures.Create(TextureRecord{desc, ResourceState::Undefined, gpu_tex, true, idx});
    const TextureHandle h{raw.index, raw.generation};
    m_impl->live_textures.push_back(h);
    return h;
}

void Device::DestroyTexture(TextureHandle h) {
    const auto raw = internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation};
    if (auto* rec = m_impl->textures.get(raw)) {
        if (rec->owns_gpu_tex) {
            if (m_impl->gpu != nullptr && rec->gpu_tex != nullptr) {
                SDL_ReleaseGPUTexture(m_impl->gpu, rec->gpu_tex);
                rec->gpu_tex = nullptr;
            }
            SwapRemoveLiveHandle(m_impl->textures, m_impl->live_textures, rec->live_idx);
        }
    }
    (void)m_impl->textures.destroy(raw);
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec = m_impl->textures.get(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    if (m_impl->gpu == nullptr) return false;
    auto* rec = m_impl->textures.get(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    const TextureRegionUpload full{0u, 0u, rec->desc.width, rec->desc.height};
    if (!ValidTextureRegion(rec->desc, full, bpp, bytes.size())) return false;
    if (bytes.size() > kMaxSingleUploadBytes) {
        ++m_impl->upload_stats.uploads_rejected;
        return false;
    }

    const u64 hash = internal::ContentHash64(bytes);
    if (rec->has_content && rec->content_size == bytes.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }

    u32 off = 0u;
    u32 pixels_per_row = rec->desc.width;
    SDL_GPUTransferBuffer* src_buf = nullptr;
    if (!m_impl->AppendStagingTexture(bytes, rec->desc.width, rec->desc.height, bpp, off, pixels_per_row, src_buf)) {
        return false;
    }
    rec->content_hash = hash;
    rec->content_size = bytes.size();
    rec->has_content = true;

    m_impl->pending_uploads.push_back(PendingUpload{.transfer_buf = src_buf,
                                                    .texture = h,
                                                    .staging_offset = off,
                                                    .byte_size = static_cast<u32>(bytes.size()),
                                                    .width = rec->desc.width,
                                                    .height = rec->desc.height,
                                                    .pixels_per_row = pixels_per_row,
                                                    .is_texture = true,
                                                    .cycle_dst = rec->desc.mip_levels == 1u});
    if (m_impl->upload_batch_active) return true;
    return m_impl->FlushUploads();
}

bool Device::UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region,
                               ByteSpan bytes) {
    if (m_impl->gpu == nullptr) return false;
    auto* rec = m_impl->textures.get(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    if (!ValidTextureRegion(rec->desc, region, bpp, bytes.size())) return false;
    if (bytes.size() > kMaxSingleUploadBytes) {
        ++m_impl->upload_stats.uploads_rejected;
        return false;
    }

    u32 off = 0u;
    u32 pixels_per_row = region.width;
    SDL_GPUTransferBuffer* src_buf = nullptr;
    if (!m_impl->AppendStagingTexture(bytes, region.width, region.height, bpp, off, pixels_per_row, src_buf)) {
        return false;
    }
    // The full-image deduplication hash covers only level zero.
    if (region.mip_level == 0u) InvalidateTextureContent(*rec);
    m_impl->pending_uploads.push_back(PendingUpload{.transfer_buf = src_buf,
                                                    .texture = h,
                                                    .staging_offset = off,
                                                    .byte_size = static_cast<u32>(bytes.size()),
                                                    .dst_x = region.dst_x,
                                                    .dst_y = region.dst_y,
                                                    .width = region.width,
                                                    .height = region.height,
                                                    .mip_level = region.mip_level,
                                                    .pixels_per_row = pixels_per_row,
                                                    .is_texture = true,
                                                    .cycle_dst = false});
    if (m_impl->upload_batch_active) return true;
    return m_impl->FlushUploads();
}

} // namespace rhi
