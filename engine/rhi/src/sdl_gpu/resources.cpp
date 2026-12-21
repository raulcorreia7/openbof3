// SDL_GPU buffer/texture resources, coalesced uploads, and offscreen readback.
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

namespace engine::rhi {

using namespace sdl_gpu_detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] constexpr bool is_rgba8_transfer_format(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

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

SDL_GPUTextureFormat sdl_gpu_detail::to_sdl_texture_format(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
        return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    case TextureFormat::RGBA16Float:
        return SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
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

void sdl_gpu_detail::invalidate_buffer_content(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void sdl_gpu_detail::invalidate_texture_content(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

bool Device::Impl::ensure_staging_capacity(u32 needed) {
    if (needed == 0u) return true;
    if (staging_buf != nullptr && staging_cap >= needed) return true;
    if (staging_buf != nullptr) {
        if (staging_mapped != nullptr) {
            SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
            staging_mapped = nullptr;
        }
        SDL_ReleaseGPUTransferBuffer(gpu, staging_buf);
        staging_buf = nullptr;
        staging_cap = 0;
    }
    const u64 ceil_sz = std::bit_ceil(static_cast<u64>(needed));
    const u32 alloc_size = static_cast<u32>(std::clamp<u64>(ceil_sz, static_cast<u64>(kMinStagingBytes),
                                                            static_cast<u64>(std::numeric_limits<Uint32>::max())));
    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tb_info.size = alloc_size;
    staging_buf = SDL_CreateGPUTransferBuffer(gpu, &tb_info);
    if (staging_buf == nullptr) return false;
    staging_cap = alloc_size;
    return true;
}

bool Device::Impl::ensure_readback_capacity(u32 needed) {
    if (needed == 0u) return true;
    if (readback_buf != nullptr && readback_cap >= needed) return true;
    if (readback_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, readback_buf);
        readback_buf = nullptr;
        readback_cap = 0;
    }
    const u64 ceil_sz = std::bit_ceil(static_cast<u64>(needed));
    const u32 alloc_size =
        static_cast<u32>(std::clamp<u64>(ceil_sz, 65536ull, static_cast<u64>(std::numeric_limits<Uint32>::max())));
    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    tb_info.size = alloc_size;
    readback_buf = SDL_CreateGPUTransferBuffer(gpu, &tb_info);
    if (readback_buf == nullptr) return false;
    readback_cap = alloc_size;
    return true;
}

bool Device::Impl::append_staging_bytes(ByteSpan data, u32& out_offset) {
    if (gpu == nullptr || data.size() > std::numeric_limits<Uint32>::max()) return false;
    const u32 data_len = static_cast<u32>(data.size());
    u64 aligned_off = (static_cast<u64>(staging_cursor) + 15ull) & ~15ull;

    if (staging_buf == nullptr || aligned_off + data_len > staging_cap) {
        u64 target_cap = data_len;
        if (!pending_uploads.empty()) {
            // Flush queued uploads first, then grow so subsequent frames coalesce into a single copy pass.
            target_cap = std::max<u64>(data_len, std::min<u64>(aligned_off + data_len, kMaxRetainedStagingBytes));
            if (!flush_uploads()) return false;
            aligned_off = 0u;
        }
        const u32 capped =
            static_cast<u32>(std::min<u64>(target_cap, static_cast<u64>(std::numeric_limits<Uint32>::max())));
        if (!ensure_staging_capacity(capped)) return false;
    }

    if (staging_mapped == nullptr) {
        staging_mapped = static_cast<byte*>(SDL_MapGPUTransferBuffer(gpu, staging_buf, true));
        if (staging_mapped == nullptr) return false;
    }

    std::memcpy(staging_mapped + aligned_off, data.data(), data_len);
    out_offset = static_cast<u32>(aligned_off);
    staging_cursor = static_cast<u32>(aligned_off + data_len);
    return true;
}

void Device::Impl::invalidate_pending_upload_content() noexcept {
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            if (auto* rec =
                    buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                invalidate_buffer_content(*rec);
            }
        } else {
            if (auto* rec =
                    textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                invalidate_texture_content(*rec);
            }
        }
    }
}

bool Device::Impl::flush_uploads() {
    if (staging_mapped != nullptr && gpu != nullptr && staging_buf != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
        staging_mapped = nullptr;
    }
    if (pending_uploads.empty()) {
        staging_cursor = 0;
        return true;
    }
    if (gpu == nullptr || staging_buf == nullptr) {
        invalidate_pending_upload_content();
        pending_uploads.clear();
        staging_cursor = 0;
        return false;
    }

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == nullptr) {
        invalidate_pending_upload_content();
        pending_uploads.clear();
        staging_cursor = 0;
        return false;
    }
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass == nullptr) {
        (void)SDL_CancelGPUCommandBuffer(cmd);
        invalidate_pending_upload_content();
        pending_uploads.clear();
        staging_cursor = 0;
        return false;
    }
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            auto* rec = buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
            if (rec == nullptr || rec->gpu_buf == nullptr) continue;
            SDL_GPUTransferBufferLocation src{staging_buf, op.staging_offset};
            SDL_GPUBufferRegion dst{rec->gpu_buf, 0u, op.byte_size};
            SDL_UploadToGPUBuffer(copy_pass, &src, &dst, op.cycle_dst);
            ++upload_stats.buffer_uploads;
            upload_stats.bytes_uploaded += op.byte_size;
        } else {
            auto* rec =
                textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
            if (rec == nullptr || rec->gpu_tex == nullptr) continue;
            SDL_GPUTextureTransferInfo src{};
            src.transfer_buffer = staging_buf;
            src.offset = op.staging_offset;
            src.pixels_per_row = op.width;
            src.rows_per_layer = op.height;
            SDL_GPUTextureRegion dst{};
            dst.texture = rec->gpu_tex;
            dst.w = op.width;
            dst.h = op.height;
            dst.d = 1u;
            SDL_UploadToGPUTexture(copy_pass, &src, &dst, op.cycle_dst);
            ++upload_stats.texture_uploads;
            upload_stats.bytes_uploaded += op.byte_size;
        }
    }
    SDL_EndGPUCopyPass(copy_pass);
    const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
    if (submitted) {
        ++upload_stats.staging_submits;
    } else {
        invalidate_pending_upload_content();
    }
    pending_uploads.clear();
    staging_cursor = 0;

    // Reclaim oversized one-shot loading spikes (> 16 MiB) once submitted.
    if (staging_cap > kMaxRetainedStagingBytes && staging_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging_buf);
        staging_buf = nullptr;
        staging_cap = 0;
    }
    return submitted;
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
    const auto raw = core::PoolArena<BufferRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->buffers.get(raw)) {
        if (impl_->gpu != nullptr && rec->gpu_buf != nullptr) {
            SDL_ReleaseGPUBuffer(impl_->gpu, rec->gpu_buf);
            rec->gpu_buf = nullptr;
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_buffers.size()) {
            const BufferHandle last = impl_->live_buffers.back();
            impl_->live_buffers[idx] = last;
            impl_->live_buffers.pop_back();
            if (idx < impl_->live_buffers.size()) {
                if (auto* moved =
                        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->buffers.destroy(raw);
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    if (impl_->gpu == nullptr || data.empty()) return false;
    auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || data.size() > rec->desc.size) return false;

    const u64 hash = foundation::base::fnv1a64(data);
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

void Device::begin_upload_batch() {
    impl_->upload_batch_active = true;
}

bool Device::end_upload_batch() {
    impl_->upload_batch_active = false;
    return impl_->flush_uploads();
}

UploadStats Device::upload_stats() const noexcept {
    return impl_->upload_stats;
}

void Device::reset_upload_stats() noexcept {
    impl_->upload_stats = {};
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
        if (impl_->gpu != nullptr && rec->owns_gpu_tex && rec->gpu_tex != nullptr) {
            SDL_ReleaseGPUTexture(impl_->gpu, rec->gpu_tex);
            rec->gpu_tex = nullptr;
        }
        if (rec->owns_gpu_tex && rec->live_idx < impl_->live_textures.size()) {
            const usize idx = rec->live_idx;
            const TextureHandle last = impl_->live_textures.back();
            impl_->live_textures[idx] = last;
            impl_->live_textures.pop_back();
            if (idx < impl_->live_textures.size()) {
                if (auto* moved =
                        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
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

    const u64 hash = foundation::base::fnv1a64(bytes);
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

bool Device::download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    if (impl_->gpu == nullptr) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || !is_rgba8_transfer_format(rec->desc.format)) return false;
    const u64 pixel_count = static_cast<u64>(rec->desc.width) * static_cast<u64>(rec->desc.height);
    if (pixel_count == 0u || pixel_count > std::numeric_limits<Uint32>::max() / 4u) return false;
    const auto byte_size = static_cast<usize>(pixel_count * 4u);

    if (!impl_->ensure_readback_capacity(static_cast<u32>(byte_size))) return false;
    SDL_GPUTransferBuffer* transfer = impl_->readback_buf;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(impl_->gpu);
    if (cmd == nullptr) return false;
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass == nullptr) {
        (void)SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    SDL_GPUTextureRegion src{};
    src.texture = rec->gpu_tex;
    src.w = rec->desc.width;
    src.h = rec->desc.height;
    src.d = 1u;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = transfer;
    dst.offset = 0u;
    dst.pixels_per_row = rec->desc.width;
    dst.rows_per_layer = rec->desc.height;
    SDL_DownloadFromGPUTexture(copy_pass, &src, &dst);
    SDL_EndGPUCopyPass(copy_pass);

    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) return false;
    const bool waited = SDL_WaitForGPUFences(impl_->gpu, true, &fence, 1u);
    SDL_ReleaseGPUFence(impl_->gpu, fence);
    if (!waited) return false;

    const void* mapped = SDL_MapGPUTransferBuffer(impl_->gpu, transfer, false);
    if (mapped == nullptr) return false;
    out_rgba.resize(byte_size);
    std::memcpy(out_rgba.data(), mapped, byte_size);
    SDL_UnmapGPUTransferBuffer(impl_->gpu, transfer);

    if (impl_->readback_cap > Impl::kMaxRetainedStagingBytes && impl_->readback_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(impl_->gpu, impl_->readback_buf);
        impl_->readback_buf = nullptr;
        impl_->readback_cap = 0;
    }
    return true;
}

} // namespace engine::rhi
