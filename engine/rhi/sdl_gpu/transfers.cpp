// SDL_GPU transfer buffers, fence-bounded UMA staging, single-CB upload recording, and readback.
#include <engine/core/checked.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace rhi {

using namespace internal;

namespace {

constexpr u64 kMinReadbackBytes = 65536ull;

[[nodiscard]] constexpr u64 AlignUp(u64 value, u64 alignment) noexcept {
    return (value + (alignment - 1ull)) & ~(alignment - 1ull);
}

[[nodiscard]] constexpr bool IsRgba8TransferFormat(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

bool AllocateTransferBuffer(SDL_GPUDevice* gpu, SDL_GPUTransferBuffer*& buf, u32& cap, u32 needed, u64 min_bytes,
                            u64 max_bytes, SDL_GPUTransferBufferUsage usage, byte** mapped = nullptr) {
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
    const u32 alloc_size = static_cast<u32>(std::clamp<u64>(ceil_sz, min_bytes, max_bytes));
    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = usage;
    tb_info.size = alloc_size;
    buf = SDL_CreateGPUTransferBuffer(gpu, &tb_info);
    if (buf == nullptr) return false;
    cap = alloc_size;
    return true;
}

void ReleaseTransferList(SDL_GPUDevice* gpu, std::vector<SDL_GPUTransferBuffer*>& bufs) noexcept {
    if (gpu != nullptr) {
        for (SDL_GPUTransferBuffer* tb : bufs) {
            if (tb != nullptr) SDL_ReleaseGPUTransferBuffer(gpu, tb);
        }
    }
    bufs.clear();
}

} // namespace

void Device::Impl::RetireCompletedTransfers() noexcept {
    if (gpu == nullptr || in_flight_transfers.empty()) return;
    usize write_idx = 0u;
    for (usize i = 0u; i < in_flight_transfers.size(); ++i) {
        InFlightTransfer& entry = in_flight_transfers[i];
        if (entry.fence == nullptr || SDL_QueryGPUFence(gpu, entry.fence)) {
            if (entry.fence != nullptr) SDL_ReleaseGPUFence(gpu, entry.fence);
            ReleaseTransferList(gpu, entry.transient_bufs);
            if (upload_stats.in_flight_staging_bytes >= entry.bytes) {
                upload_stats.in_flight_staging_bytes -= entry.bytes;
            } else {
                upload_stats.in_flight_staging_bytes = 0u;
            }
            continue;
        }
        if (write_idx != i) {
            in_flight_transfers[write_idx] = std::move(entry);
        }
        ++write_idx;
    }
    in_flight_transfers.resize(write_idx);
    UpdateStagingCounters();
}

void Device::Impl::WaitForTransferBudget(u64 needed_bytes) noexcept {
    if (gpu == nullptr) return;
    RetireCompletedTransfers();
    while (!in_flight_transfers.empty() &&
           (in_flight_transfers.size() >= kMaxInFlightTransferPages ||
            upload_stats.in_flight_staging_bytes + needed_bytes > kMaxInFlightStagingBytes)) {
        InFlightTransfer oldest = std::move(in_flight_transfers.front());
        in_flight_transfers.erase(in_flight_transfers.begin());
        if (oldest.fence != nullptr) {
            (void)SDL_WaitForGPUFences(gpu, true, &oldest.fence, 1u);
            SDL_ReleaseGPUFence(gpu, oldest.fence);
            ++upload_stats.staging_wait_count;
        }
        ReleaseTransferList(gpu, oldest.transient_bufs);
        if (upload_stats.in_flight_staging_bytes >= oldest.bytes) {
            upload_stats.in_flight_staging_bytes -= oldest.bytes;
        } else {
            upload_stats.in_flight_staging_bytes = 0u;
        }
        RetireCompletedTransfers();
    }
    UpdateStagingCounters();
}

void Device::Impl::DrainAllInFlightTransfers() noexcept {
    if (gpu == nullptr) {
        in_flight_transfers.clear();
        upload_stats.in_flight_staging_bytes = 0u;
        return;
    }
    for (InFlightTransfer& entry : in_flight_transfers) {
        if (entry.fence != nullptr) {
            (void)SDL_WaitForGPUFences(gpu, true, &entry.fence, 1u);
            SDL_ReleaseGPUFence(gpu, entry.fence);
        }
        ReleaseTransferList(gpu, entry.transient_bufs);
    }
    in_flight_transfers.clear();
    upload_stats.in_flight_staging_bytes = 0u;
    UpdateStagingCounters();
}

void Device::Impl::UpdateStagingCounters() noexcept {
    upload_stats.retained_staging_bytes = staging_cap;
    const u64 active_total = static_cast<u64>(staging_cap) + upload_stats.in_flight_staging_bytes;
    upload_stats.peak_staging_bytes = std::max(upload_stats.peak_staging_bytes, active_total);
}

void Device::Impl::TrackSubmittedTransferFence(SDL_GPUFence* fence, std::vector<SDL_GPUTransferBuffer*>&& transients,
                                               u32 bytes) {
    if (fence == nullptr) {
        ReleaseTransferList(gpu, transients);
        return;
    }
    upload_stats.in_flight_staging_bytes += bytes;
    in_flight_transfers.push_back(InFlightTransfer{fence, std::move(transients), bytes});
    UpdateStagingCounters();
}

bool Device::Impl::EnsureStagingCapacity(u32 needed) {
    const bool ok = AllocateTransferBuffer(gpu, staging_buf, staging_cap, needed, static_cast<u64>(kMinStagingBytes),
                                           static_cast<u64>(kMaxRetainedStagingBytes),
                                           SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, &staging_mapped);
    UpdateStagingCounters();
    return ok;
}

bool Device::Impl::EnsureReadbackCapacity(u32 needed) {
    return AllocateTransferBuffer(gpu, readback_buf, readback_cap, needed, kMinReadbackBytes,
                                  static_cast<u64>(std::numeric_limits<Uint32>::max()),
                                  SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
}

bool Device::Impl::ReserveStagingRange(u64 byte_len, u32& out_offset) {
    if (gpu == nullptr || byte_len == 0u || byte_len > kMaxRetainedStagingBytes) return false;
    WaitForTransferBudget(byte_len);

    u64 aligned_off = AlignUp(static_cast<u64>(staging_cursor), kTransferBufferOffsetAlign);
    if (staging_buf == nullptr || aligned_off + byte_len > staging_cap) {
        const u64 desired =
            std::min<u64>(static_cast<u64>(kMaxRetainedStagingBytes),
                          pending_uploads.empty() ? byte_len : std::max<u64>(byte_len, aligned_off + byte_len));
        if (!pending_uploads.empty()) {
            if (auto* cl = cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{
                    bound_upload_cmd.index, bound_upload_cmd.generation})) {
                if (!RecordUploadsIntoCommandList(*cl)) return false;
            } else if (!FlushUploads()) {
                return false;
            }
            aligned_off = 0u;
        }
        if (!EnsureStagingCapacity(static_cast<u32>(desired))) return false;
    }

    if (staging_mapped == nullptr) {
        const bool cycle_driver = !in_flight_transfers.empty();
        staging_mapped = static_cast<byte*>(SDL_MapGPUTransferBuffer(gpu, staging_buf, cycle_driver));
        if (staging_mapped == nullptr) return false;
        if (cycle_driver) {
            upload_stats.driver_managed_bytes += staging_cap;
        }
    }

    out_offset = static_cast<u32>(aligned_off);
    staging_cursor = static_cast<u32>(aligned_off + byte_len);
    UpdateStagingCounters();
    return true;
}

bool Device::Impl::AppendStagingBytes(ByteSpan data, u32& out_offset, SDL_GPUTransferBuffer*& out_buf) {
    if (data.empty() || !ReserveStagingRange(data.size(), out_offset)) return false;
    std::memcpy(staging_mapped + out_offset, data.data(), data.size());
    out_buf = staging_buf;
    return true;
}

bool Device::Impl::AppendStagingTexture(ByteSpan bytes, u32 width, u32 height, u32 bytes_per_pixel, u32& out_offset,
                                        u32& out_pixels_per_row, SDL_GPUTransferBuffer*& out_buf) {
    if (width == 0u || height == 0u || bytes_per_pixel == 0u) return false;
    const u64 row_bytes = static_cast<u64>(width) * bytes_per_pixel;
    const u64 aligned_row_bytes = AlignUp(row_bytes, kTextureRowPitchAlign);
    if ((aligned_row_bytes % bytes_per_pixel) != 0u) return false;
    const auto total_opt = core::CheckedMul(aligned_row_bytes, u64{height});
    if (!total_opt || *total_opt > kMaxSingleUploadBytes || *total_opt > std::numeric_limits<Uint32>::max()) {
        ++upload_stats.uploads_rejected;
        return false;
    }
    const u64 total_staged_bytes = *total_opt;
    if (bytes.size() != static_cast<usize>(row_bytes * height)) return false;

    byte* dst = nullptr;
    SDL_GPUTransferBuffer* transient = nullptr;
    if (total_staged_bytes > kMaxRetainedStagingBytes) {
        WaitForTransferBudget(total_staged_bytes);
        SDL_GPUTransferBufferCreateInfo tb_info{};
        tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tb_info.size = static_cast<Uint32>(total_staged_bytes);
        transient = SDL_CreateGPUTransferBuffer(gpu, &tb_info);
        if (transient == nullptr) return false;
        dst = static_cast<byte*>(SDL_MapGPUTransferBuffer(gpu, transient, false));
        if (dst == nullptr) {
            SDL_ReleaseGPUTransferBuffer(gpu, transient);
            return false;
        }
        out_offset = 0u;
        out_buf = transient;
        upload_stats.driver_managed_bytes += total_staged_bytes;
        upload_stats.peak_staging_bytes =
            std::max(upload_stats.peak_staging_bytes,
                     static_cast<u64>(staging_cap) + upload_stats.in_flight_staging_bytes + total_staged_bytes);
    } else {
        if (!ReserveStagingRange(total_staged_bytes, out_offset)) return false;
        dst = staging_mapped + out_offset;
        out_buf = staging_buf;
    }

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
    if (transient != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, transient);
        pending_transient_bufs.push_back(transient);
    }
    out_pixels_per_row = static_cast<u32>(aligned_row_bytes / bytes_per_pixel);
    return true;
}

void Device::Impl::InvalidatePendingUploadContent() noexcept {
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            if (auto* rec = buffers.get(
                    internal::ResourcePool<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                InvalidateBufferContent(*rec);
            }
        } else {
            if (auto* rec = textures.get(
                    internal::ResourcePool<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                InvalidateTextureContent(*rec);
            }
        }
    }
}

void Device::Impl::DiscardPendingUploads() noexcept {
    InvalidatePendingUploadContent();
    pending_uploads.clear();
    staging_cursor = 0;
    ReleaseTransferList(gpu, pending_transient_bufs);
}

void Device::Impl::EncodePendingUpload(SDL_GPUCopyPass* copy_pass, const PendingUpload& op) {
    SDL_GPUTransferBuffer* src_tb = op.transfer_buf != nullptr ? op.transfer_buf : staging_buf;
    if (src_tb == nullptr) return;
    if (!op.is_texture) {
        auto* rec =
            buffers.get(internal::ResourcePool<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
        if (rec == nullptr || rec->gpu_buf == nullptr) return;
        SDL_GPUTransferBufferLocation src{src_tb, op.staging_offset};
        SDL_GPUBufferRegion dst{rec->gpu_buf, op.dst_offset, op.byte_size};
        SDL_UploadToGPUBuffer(copy_pass, &src, &dst, op.cycle_dst);
        ++upload_stats.buffer_uploads;
        upload_stats.bytes_uploaded += op.byte_size;
        return;
    }
    auto* rec =
        textures.get(internal::ResourcePool<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr) return;
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = src_tb;
    src.offset = op.staging_offset;
    src.pixels_per_row = op.pixels_per_row > 0u ? op.pixels_per_row : op.width;
    src.rows_per_layer = op.height;
    SDL_GPUTextureRegion dst{};
    dst.texture = rec->gpu_tex;
    dst.x = op.dst_x;
    dst.y = op.dst_y;
    dst.w = op.width;
    dst.h = op.height;
    dst.d = 1u;
    SDL_UploadToGPUTexture(copy_pass, &src, &dst, op.cycle_dst);
    ++upload_stats.texture_uploads;
    upload_stats.bytes_uploaded += op.byte_size;
}

void Device::Impl::MaybeReclaimStaging() noexcept {
    if (staging_cap > kMaxRetainedStagingBytes && staging_buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging_buf);
        staging_buf = nullptr;
        staging_cap = 0;
    }
    UpdateStagingCounters();
}

bool Device::Impl::RecordUploadsIntoCommandList(CommandListRecord& cl) {
    if (staging_mapped != nullptr && gpu != nullptr && staging_buf != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
        staging_mapped = nullptr;
    }
    if (pending_uploads.empty()) {
        staging_cursor = 0;
        return true;
    }
    // Uploads must be recorded into the caller's command buffer strictly before the first render/compute pass.
    if (gpu == nullptr || cl.in_pass || cl.in_compute_pass || cl.stats.pass_count > 0u ||
        cl.stats.compute_pass_count > 0u) {
        DiscardPendingUploads();
        return false;
    }
    if (cl.cmd_buf == nullptr) {
        cl.cmd_buf = SDL_AcquireGPUCommandBuffer(gpu);
        if (cl.cmd_buf == nullptr) {
            DiscardPendingUploads();
            return false;
        }
    }
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cl.cmd_buf);
    if (copy_pass == nullptr) {
        DiscardPendingUploads();
        return false;
    }
    u32 recorded_bytes = 0u;
    for (const PendingUpload& op : pending_uploads) {
        EncodePendingUpload(copy_pass, op);
        recorded_bytes += op.byte_size;
    }
    SDL_EndGPUCopyPass(copy_pass);
    ++upload_stats.staging_submits;
    cl.has_staged_uploads = true;
    cl.staged_bytes += recorded_bytes;
    for (SDL_GPUTransferBuffer* tb : pending_transient_bufs) {
        cl.transient_transfer_bufs.push_back(tb);
    }
    pending_transient_bufs.clear();
    pending_uploads.clear();
    staging_cursor = 0;
    MaybeReclaimStaging();
    return true;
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
    if (gpu == nullptr) {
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
    u32 total_bytes = 0u;
    for (const PendingUpload& op : pending_uploads) {
        EncodePendingUpload(copy_pass, op);
        total_bytes += op.byte_size;
    }
    SDL_EndGPUCopyPass(copy_pass);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    const bool submitted = (fence != nullptr);
    if (submitted) {
        ++upload_stats.staging_submits;
        TrackSubmittedTransferFence(fence, std::move(pending_transient_bufs), total_bytes);
        pending_transient_bufs.clear();
    } else {
        InvalidatePendingUploadContent();
        ReleaseTransferList(gpu, pending_transient_bufs);
    }
    pending_uploads.clear();
    staging_cursor = 0;
    MaybeReclaimStaging();
    return submitted;
}

void Device::BeginUploadBatch() {
    m_impl->upload_batch_active = true;
    m_impl->bound_upload_cmd = {};
}

void Device::BeginUploadBatch(CommandListHandle cmd) {
    m_impl->upload_batch_active = true;
    m_impl->bound_upload_cmd = cmd;
}

bool Device::EndUploadBatch() {
    m_impl->upload_batch_active = false;
    m_impl->bound_upload_cmd = {};
    return m_impl->FlushUploads();
}

bool Device::EndUploadBatch(CommandListHandle cmd) {
    m_impl->upload_batch_active = false;
    m_impl->bound_upload_cmd = {};
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) {
        m_impl->DiscardPendingUploads();
        return false;
    }
    return m_impl->RecordUploadsIntoCommandList(*cl);
}

UploadStats Device::GetUploadStats() const noexcept {
    m_impl->RetireCompletedTransfers();
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    const u64 in_flight = m_impl->upload_stats.in_flight_staging_bytes;
    m_impl->upload_stats = {};
    m_impl->upload_stats.in_flight_staging_bytes = in_flight;
    m_impl->UpdateStagingCounters();
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    if (m_impl->gpu == nullptr) return false;
    auto* rec = m_impl->textures.get(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || !IsRgba8TransferFormat(rec->desc.format)) return false;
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
