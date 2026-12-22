// SDL_GPU buffer and texture resource creation, destruction, and upload enqueue.
#include <engine/base/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <limits>

namespace rhi {

using namespace detail;

namespace {

[[nodiscard]] SDL_GPUBufferUsageFlags to_sdl_buffer_usage(BufferUsage usage) noexcept {
    switch (usage) {
    case BufferUsage::Vertex:
        return SDL_GPU_BUFFERUSAGE_VERTEX;
    case BufferUsage::Index:
        return SDL_GPU_BUFFERUSAGE_INDEX;
    case BufferUsage::Uniform:
        return SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    }
    return SDL_GPU_BUFFERUSAGE_VERTEX;
}

} // namespace

SDL_GPUTextureFormat detail::to_sdl_texture_format(TextureFormat fmt) noexcept {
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
    }
    return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
}

void detail::invalidate_buffer_content(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void detail::invalidate_texture_content(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    if (desc.usage == BufferUsage::Index) {
        if ((desc.stride != 2u && desc.stride != 4u) || desc.size == 0u || (desc.size % desc.stride) != 0u) {
            return {};
        }
    }
    SDL_GPUBuffer* gpu_buf = nullptr;
    if (impl_->gpu != nullptr && desc.size > 0u && desc.size <= std::numeric_limits<Uint32>::max()) {
        SDL_GPUBufferCreateInfo info{};
        info.usage = to_sdl_buffer_usage(desc.usage);
        info.size = static_cast<Uint32>(desc.size);
        gpu_buf = SDL_CreateGPUBuffer(impl_->gpu, &info);
    }
    if (gpu_buf == nullptr) return {};
    const usize idx = impl_->live_buffers.size();
    const auto raw = impl_->buffers.create(BufferRecord{desc, gpu_buf, idx});
    const BufferHandle h{raw.index, raw.generation};
    impl_->live_buffers.push_back(h);
    return h;
}

void Device::destroy_buffer(BufferHandle h) {
    destroy_tracked_resource(impl_->gpu, impl_->buffers, impl_->live_buffers, h,
                             [](SDL_GPUDevice* gpu, BufferRecord& rec) {
                                 if (gpu != nullptr && rec.gpu_buf != nullptr) {
                                     SDL_ReleaseGPUBuffer(gpu, rec.gpu_buf);
                                     rec.gpu_buf = nullptr;
                                 }
                             });
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    if (impl_->gpu == nullptr || data.empty()) return false;
    auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || data.size() > rec->desc.size) return false;

    const u64 hash = core::fnv1a64(data);
    if (rec->has_content && rec->content_size == data.size() && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    u32 off = 0u;
    if (!impl_->append_staging_bytes(data, off)) return false;
    rec->content_hash = hash;
    rec->content_size = data.size();
    rec->has_content = true;

    impl_->pending_uploads.push_back(
        PendingUpload{false, h, {}, off, static_cast<u32>(data.size()), 0u, 0u, data.size() == rec->desc.size});
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    SDL_GPUTexture* gpu_tex = nullptr;
    if (impl_->gpu != nullptr && desc.width > 0u && desc.height > 0u) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = to_sdl_texture_format(desc.format);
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
            if (usage == 0u) usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            info.usage = usage;
        }
        gpu_tex = SDL_CreateGPUTexture(impl_->gpu, &info);
    }
    if (gpu_tex == nullptr) return {};
    const usize idx = impl_->live_textures.size();
    const auto raw = impl_->textures.create(TextureRecord{desc, ResourceState::Undefined, gpu_tex, true, idx});
    const TextureHandle h{raw.index, raw.generation};
    impl_->live_textures.push_back(h);
    return h;
}

void Device::destroy_texture(TextureHandle h) {
    const auto raw = core::PoolArena<TextureRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->textures.get(raw)) {
        if (rec->owns_gpu_tex) {
            if (impl_->gpu != nullptr && rec->gpu_tex != nullptr) {
                SDL_ReleaseGPUTexture(impl_->gpu, rec->gpu_tex);
                rec->gpu_tex = nullptr;
            }
            swap_remove_live_handle(impl_->textures, impl_->live_textures, rec->live_idx);
        }
    }
    (void)impl_->textures.destroy(raw);
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    if (impl_->gpu == nullptr) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = core::fnv1a64(bytes);
    if (rec->has_content && rec->content_size == expected && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    u32 off = 0u;
    if (!impl_->append_staging_bytes(bytes, off)) return false;
    rec->content_hash = hash;
    rec->content_size = expected;
    rec->has_content = true;

    impl_->pending_uploads.push_back(PendingUpload{
        true, {}, h, off, static_cast<u32>(expected), rec->desc.width, rec->desc.height, rec->desc.mip_levels == 1u});
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

} // namespace rhi
