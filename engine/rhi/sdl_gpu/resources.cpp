// SDL_GPU buffer and texture resource creation, destruction, and upload enqueue.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <limits>

namespace rhi {

using namespace detail;

namespace {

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

} // namespace

SDL_GPUTextureFormat detail::ToSdlTextureFormat(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    case TextureFormat::RGBA16Float:
        return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    case TextureFormat::RGB10A2Unorm:
        return SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM;
    case TextureFormat::D32Float:
        return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    case TextureFormat::R32Uint:
        return SDL_GPU_TEXTUREFORMAT_R32_UINT;
    case TextureFormat::BGRA8Unorm:
        return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    case TextureFormat::R8Unorm:
        return SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    case TextureFormat::R11G11B10Float:
        return SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT;
    }
    return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}

void detail::InvalidateBufferContent(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void detail::InvalidateTextureContent(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    if (desc.usage == BufferUsage::Index) {
        constexpr u32 kIndexStride32Bytes = 4u;
        if ((desc.stride != 2u && desc.stride != kIndexStride32Bytes) || desc.size == 0u ||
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
    return m_impl->buffers.Alive(detail::ResourcePool<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    if (m_impl->gpu == nullptr || data.empty()) return false;
    auto* rec = m_impl->buffers.get(detail::ResourcePool<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || data.size() > rec->desc.size) return false;

    const u64 hash = detail::ContentHash64(data);
    if (rec->has_content && rec->content_size == data.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }

    u32 off = 0u;
    if (!m_impl->AppendStagingBytes(data, off)) return false;
    rec->content_hash = hash;
    rec->content_size = data.size();
    rec->has_content = true;

    m_impl->pending_uploads.push_back(PendingUpload{false, h, {}, off, static_cast<u32>(data.size()), 0u, 0u, true});
    if (m_impl->upload_batch_active) return true;
    return m_impl->FlushUploads();
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    if (desc.width == 0u || desc.height == 0u || desc.width > m_impl->max_texture_dim ||
        desc.height > m_impl->max_texture_dim) {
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
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        if (desc.format == TextureFormat::D32Float) {
            info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        } else {
            SDL_GPUTextureUsageFlags usage = 0u;
            if (desc.render_target) usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            if (desc.sampled) usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;
            if (desc.storage) {
                usage |= SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
            }
            if (usage == 0u) usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.usage = usage;
        }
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
    const auto raw = detail::ResourcePool<TextureRecord>::HandleType{h.index, h.generation};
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
    return m_impl->textures.Alive(detail::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec = m_impl->textures.get(detail::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    if (m_impl->gpu == nullptr) return false;
    auto* rec = m_impl->textures.get(detail::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = detail::ContentHash64(bytes);
    if (rec->has_content && rec->content_size == expected && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }

    u32 off = 0u;
    u32 pixels_per_row = rec->desc.width;
    if (!m_impl->AppendStagingTexture(bytes, rec->desc.width, rec->desc.height, bytes_per_pixel, off, pixels_per_row)) {
        return false;
    }
    rec->content_hash = hash;
    rec->content_size = expected;
    rec->has_content = true;

    m_impl->pending_uploads.push_back(PendingUpload{true,
                                                    {},
                                                    h,
                                                    off,
                                                    static_cast<u32>(expected),
                                                    rec->desc.width,
                                                    rec->desc.height,
                                                    rec->desc.mip_levels == 1u,
                                                    pixels_per_row});
    if (m_impl->upload_batch_active) return true;
    return m_impl->FlushUploads();
}

} // namespace rhi
