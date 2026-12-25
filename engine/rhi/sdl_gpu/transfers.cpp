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

[[nodiscard]] constexpr u64 AlignUp(u64 value, u64 alignment) noexcept {
    return (value + (alignment - 1ull)) & ~(alignment - 1ull);
}

[[nodiscard]] constexpr bool IsRgba8TransferFormat(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

bool AllocateTransferBuffer(SDL_GPUDevice* gpu, SDL_GPUTransferBuffer*& buf, u32& cap, u32 needed, u64 min_bytes,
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

bool Device::Impl::EnsureStagingCapacity(u32 needed) {
    return AllocateTransferBuffer(gpu, staging_buf, staging_cap, needed, static_cast<u64>(kMinStagingBytes),
                                  SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, &staging_mapped);
}

bool Device::Impl::EnsureReadbackCapacity(u32 needed) {
    return AllocateTransferBuffer(gpu, readback_buf, readback_cap, needed, kMinReadbackBytes,
                                  SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
}

bool Device::Impl::ReserveStagingRange(u64 byte_len, u32& out_offset) {
    if (gpu == nullptr || byte_len == 0u || byte_len > std::numeric_limits<Uint32>::max()) return false;
    u64 aligned_off = AlignUp(static_cast<u64>(staging_cursor), kTransferBufferOffsetAlign);

    if (staging_buf == nullptr || aligned_off + byte_len > staging_cap) {
        u64 target_cap = byte_len;
        if (!pending_uploads.empty()) {
            // Flush queued uploads first, then grow so subsequent frames coalesce into a single copy pass.
            target_cap = std::max<u64>(byte_len, std::min<u64>(aligned_off + byte_len, kMaxRetainedStagingBytes));
            if (!FlushUploads()) return false;
            aligned_off = 0u;
        }
        const u32 capped =
            static_cast<u32>(std::min<u64>(target_cap, static_cast<u64>(std::numeric_limits<Uint32>::max())));
        if (!EnsureStagingCapacity(capped)) return false;
    }

    if (staging_mapped == nullptr) {
        staging_mapped = static_cast<byte*>(SDL_MapGPUTransferBuffer(gpu, staging_buf, true));
        if (staging_mapped == nullptr) return false;
    }

    out_offset = static_cast<u32>(aligned_off);
    staging_cursor = static_cast<u32>(aligned_off + byte_len);
    return true;
}

bool Device::Impl::AppendStagingBytes(ByteSpan data, u32& out_offset) {
    if (data.empty() || !ReserveStagingRange(data.size(), out_offset)) return false;
    std::memcpy(staging_mapped + out_offset, data.data(), data.size());
    return true;
}

bool Device::Impl::AppendStagingTexture(ByteSpan bytes, u32 width, u32 height, u32 bytes_per_pixel, u32& out_offset,
                                        u32& out_pixels_per_row) {
    if (width == 0u || height == 0u || bytes_per_pixel == 0u) return false;
    const u64 row_bytes = static_cast<u64>(width) * bytes_per_pixel;
    const u64 aligned_row_bytes = AlignUp(row_bytes, kTextureRowPitchAlign);
    if ((aligned_row_bytes % bytes_per_pixel) != 0u) return false;
    const u64 total_staged_bytes = aligned_row_bytes * height;
    if (total_staged_bytes > std::numeric_limits<Uint32>::max()) return false;
    if (bytes.size() != static_cast<usize>(row_bytes * height)) return false;

    if (!ReserveStagingRange(total_staged_bytes, out_offset)) return false;
    byte* dst = staging_mapped + out_offset;
    const byte* src = bytes.data();
    const u64 pad_bytes = aligned_row_bytes - row_bytes;
    for (u32 y = 0u; y < height; ++y) {
        std::memcpy(dst, src, static_cast<usize>(row_bytes));
        if (pad_bytes > 0u) {
            std::memset(dst + row_bytes, 0, static_cast<usize>(pad_bytes));
        }
        src += row_bytes;
        dst += aligned_row_bytes;
    }
    out_pixels_per_row = static_cast<u32>(aligned_row_bytes / bytes_per_pixel);
    return true;
}

void Device::Impl::InvalidatePendingUploadContent() noexcept {
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            if (auto* rec = buffers.get(
                    detail::ResourcePool<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                InvalidateBufferContent(*rec);
            }
        } else {
            if (auto* rec = textures.get(
                    detail::ResourcePool<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                InvalidateTextureContent(*rec);
            }
        }
    }
}

void Device::Impl::DiscardPendingUploads() noexcept {
    InvalidatePendingUploadContent();
    pending_uploads.clear();
    staging_cursor = 0;
}

void Device::Impl::EncodePendingUpload(SDL_GPUCopyPass* copy_pass, const PendingUpload& op) {
    if (!op.is_texture) {
        auto* rec = buffers.get(detail::ResourcePool<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
        if (rec == nullptr || rec->gpu_buf == nullptr) return;
        SDL_GPUTransferBufferLocation src{staging_buf, op.staging_offset};
        SDL_GPUBufferRegion dst{rec->gpu_buf, 0u, op.byte_size};
        SDL_UploadToGPUBuffer(copy_pass, &src, &dst, op.cycle_dst);
        ++upload_stats.buffer_uploads;
        upload_stats.bytes_uploaded += op.byte_size;
        return;
    }
    auto* rec = textures.get(detail::ResourcePool<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr) return;
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = staging_buf;
    src.offset = op.staging_offset;
    src.pixels_per_row = op.pixels_per_row > 0u ? op.pixels_per_row : op.width;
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

void Device::Impl::MaybeReclaimStaging() noexcept {
    // Reclaim oversized one-shot loading spikes (> 16 MiB) once submitted.
    if (staging_cap > kMaxRetainedStagingBytes && staging_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging_buf);
        staging_buf = nullptr;
        staging_cap = 0;
    }
}

bool Device::Impl::FlushUploads() {
    if (staging_mapped != nullptr && gpu != nullptr && staging_buf != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
        staging_mapped = nullptr;
    }
    if (pending_uploads.empty()) {
        staging_cursor = 0;
        return true;
    }
    if (gpu == nullptr || staging_buf == nullptr) {
        DiscardPendingUploads();
        return false;
    }

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == nullptr) {
        DiscardPendingUploads();
        return false;
    }
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass == nullptr) {
        (void)SDL_CancelGPUCommandBuffer(cmd);
        DiscardPendingUploads();
        return false;
    }
    for (const PendingUpload& op : pending_uploads) {
        EncodePendingUpload(copy_pass, op);
    }
    SDL_EndGPUCopyPass(copy_pass);
    const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
    if (submitted) {
        ++upload_stats.staging_submits;
    } else {
        InvalidatePendingUploadContent();
    }
    pending_uploads.clear();
    staging_cursor = 0;

    MaybeReclaimStaging();
    return submitted;
}

void Device::BeginUploadBatch() {
    m_impl->upload_batch_active = true;
}

bool Device::EndUploadBatch() {
    m_impl->upload_batch_active = false;
    return m_impl->FlushUploads();
}

UploadStats Device::GetUploadStats() const noexcept {
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    m_impl->upload_stats = {};
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    if (m_impl->gpu == nullptr) return false;
    auto* rec = m_impl->textures.get(detail::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || !IsRgba8TransferFormat(rec->desc.format)) return false;
    constexpr u32 kRgbaBytesPerPixel = 4u;
    const u64 pixel_count = static_cast<u64>(rec->desc.width) * static_cast<u64>(rec->desc.height);
    if (pixel_count == 0u || pixel_count > std::numeric_limits<Uint32>::max() / kRgbaBytesPerPixel) return false;
    const auto byte_size = static_cast<usize>(pixel_count * kRgbaBytesPerPixel);

    if (!m_impl->EnsureReadbackCapacity(static_cast<u32>(byte_size))) return false;
    SDL_GPUTransferBuffer* transfer = m_impl->readback_buf;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(m_impl->gpu);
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
    const bool waited = SDL_WaitForGPUFences(m_impl->gpu, true, &fence, 1u);
    SDL_ReleaseGPUFence(m_impl->gpu, fence);
    if (!waited) return false;

    const void* mapped = SDL_MapGPUTransferBuffer(m_impl->gpu, transfer, false);
    if (mapped == nullptr) return false;
    out_rgba.resize(byte_size);
    std::memcpy(out_rgba.data(), mapped, byte_size);
    SDL_UnmapGPUTransferBuffer(m_impl->gpu, transfer);

    if (m_impl->readback_cap > Impl::kMaxRetainedStagingBytes && m_impl->readback_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(m_impl->gpu, m_impl->readback_buf);
        m_impl->readback_buf = nullptr;
        m_impl->readback_cap = 0;
    }
    return true;
}

} // namespace rhi
