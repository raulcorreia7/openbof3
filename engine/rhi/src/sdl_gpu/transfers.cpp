// SDL_GPU transfer buffers, coalesced upload batching, and offscreen readback.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

namespace rhi {

using namespace detail;

namespace {

constexpr u64 kMinReadbackBytes = 65536ull;

[[nodiscard]] constexpr bool is_rgba8_transfer_format(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

bool allocate_transfer_buffer(SDL_GPUDevice* gpu, SDL_GPUTransferBuffer*& buf, u32& cap, u32 needed, u64 min_bytes,
                              SDL_GPUTransferBufferUsage usage, byte** mapped = nullptr) {
    if (needed == 0u) return true;
    if (buf != nullptr && cap >= needed) return true;
    if (buf != nullptr) {
        if (mapped != nullptr && *mapped != nullptr) {
            SDL_UnmapGPUTransferBuffer(gpu, buf);
            *mapped = nullptr;
        }
        SDL_ReleaseGPUTransferBuffer(gpu, buf);
        buf = nullptr;
        cap = 0;
    }
    const u64 ceil_sz = std::bit_ceil(static_cast<u64>(needed));
    const u32 alloc_size =
        static_cast<u32>(std::clamp<u64>(ceil_sz, min_bytes, static_cast<u64>(std::numeric_limits<Uint32>::max())));
    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = usage;
    tb_info.size = alloc_size;
    buf = SDL_CreateGPUTransferBuffer(gpu, &tb_info);
    if (buf == nullptr) return false;
    cap = alloc_size;
    return true;
}

} // namespace

bool Device::Impl::ensure_staging_capacity(u32 needed) {
    return allocate_transfer_buffer(gpu, staging_buf, staging_cap, needed, static_cast<u64>(kMinStagingBytes),
                                    SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, &staging_mapped);
}

bool Device::Impl::ensure_readback_capacity(u32 needed) {
    return allocate_transfer_buffer(gpu, readback_buf, readback_cap, needed, kMinReadbackBytes,
                                    SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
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

void Device::Impl::discard_pending_uploads() noexcept {
    invalidate_pending_upload_content();
    pending_uploads.clear();
    staging_cursor = 0;
}

void Device::Impl::encode_pending_upload(SDL_GPUCopyPass* copy_pass, const PendingUpload& op) {
    if (!op.is_texture) {
        auto* rec = buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
        if (rec == nullptr || rec->gpu_buf == nullptr) return;
        SDL_GPUTransferBufferLocation src{staging_buf, op.staging_offset};
        SDL_GPUBufferRegion dst{rec->gpu_buf, 0u, op.byte_size};
        SDL_UploadToGPUBuffer(copy_pass, &src, &dst, op.cycle_dst);
        ++upload_stats.buffer_uploads;
        upload_stats.bytes_uploaded += op.byte_size;
        return;
    }
    auto* rec = textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr) return;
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

void Device::Impl::maybe_reclaim_staging() noexcept {
    // Reclaim oversized one-shot loading spikes (> 16 MiB) once submitted.
    if (staging_cap > kMaxRetainedStagingBytes && staging_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging_buf);
        staging_buf = nullptr;
        staging_cap = 0;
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
        discard_pending_uploads();
        return false;
    }

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == nullptr) {
        discard_pending_uploads();
        return false;
    }
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass == nullptr) {
        (void)SDL_CancelGPUCommandBuffer(cmd);
        discard_pending_uploads();
        return false;
    }
    for (const PendingUpload& op : pending_uploads) {
        encode_pending_upload(copy_pass, op);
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

    maybe_reclaim_staging();
    return submitted;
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

} // namespace rhi
