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

bool AllocateTransferBuffer(SDL_GPUDevice* gpu, SDL_GPUTransferBuffer*& buf, u32& cap, u32 needed, u64 min_bytes,
                            u64 max_bytes, SDL_GPUTransferBufferUsage usage, byte** mapped = nullptr) {
    if (needed == 0u || (buf != nullptr && cap >= needed)) return true;
    if (buf != nullptr) {
        if (mapped != nullptr && *mapped != nullptr) {
            SDL_UnmapGPUTransferBuffer(gpu, buf);
            *mapped = nullptr;
        }
        SDL_ReleaseGPUTransferBuffer(gpu, buf);
        buf = nullptr;
        cap = 0u;
    }
    const u32 alloc_size =
        static_cast<u32>(std::clamp<u64>(std::bit_ceil(static_cast<u64>(needed)), min_bytes, max_bytes));
    SDL_GPUTransferBufferCreateInfo tb_info{.usage = usage, .size = alloc_size, .props = 0u};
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

void ReleaseInFlightEntry(SDL_GPUDevice* gpu, InFlightTransfer& entry, UploadStats& stats, bool wait) noexcept {
    if (entry.fence != nullptr) {
        if (wait) {
            (void)SDL_WaitForGPUFences(gpu, true, &entry.fence, 1u);
            ++stats.staging_wait_count;
        }
        SDL_ReleaseGPUFence(gpu, entry.fence);
        entry.fence = nullptr;
    }
    ReleaseTransferList(gpu, entry.transient_bufs);
    stats.in_flight_staging_bytes =
        (stats.in_flight_staging_bytes >= entry.bytes) ? (stats.in_flight_staging_bytes - entry.bytes) : 0u;
}

void ReclaimTransferBufferIfOversized(SDL_GPUDevice* gpu, SDL_GPUTransferBuffer*& buf, u32& cap,
                                      u32 max_retained) noexcept {
    if (cap > max_retained && buf != nullptr) {
        SDL_ReleaseGPUTransferBuffer(gpu, buf);
        buf = nullptr;
        cap = 0u;
    }
}

template <class EncodeFn>
bool RunOneShotCopyPass(SDL_GPUDevice* gpu, SDL_GPUCommandBuffer* existing_cmd, EncodeFn&& encode_fn,
                        bool submit_and_wait, SDL_GPUFence** out_fence = nullptr) {
    SDL_GPUCommandBuffer* cmd = existing_cmd != nullptr ? existing_cmd : SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == nullptr) return false;
    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass == nullptr) {
        if (existing_cmd == nullptr) (void)SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    encode_fn(copy_pass);
    SDL_EndGPUCopyPass(copy_pass);
    if (existing_cmd != nullptr) return true;
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) return false;
    if (submit_and_wait) {
        const bool waited = SDL_WaitForGPUFences(gpu, true, &fence, 1u);
        SDL_ReleaseGPUFence(gpu, fence);
        return waited;
    }
    if (out_fence != nullptr) {
        *out_fence = fence;
    } else {
        SDL_ReleaseGPUFence(gpu, fence);
    }
    return true;
}

template <class ImplT, class CopyFn>
bool UploadStaging(ImplT& impl, u64 total_bytes, u32& out_offset, SDL_GPUTransferBuffer*& out_buf, CopyFn&& copy_fn) {
    byte* dst = nullptr;
    SDL_GPUTransferBuffer* transient = nullptr;
    if (total_bytes > ImplT::kMaxRetainedStagingBytes) {
        impl.WaitForTransferBudget(total_bytes);
        SDL_GPUTransferBufferCreateInfo tb_info{
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = static_cast<Uint32>(total_bytes), .props = 0u};
        transient = SDL_CreateGPUTransferBuffer(impl.gpu, &tb_info);
        if (transient == nullptr) return false;
        dst = static_cast<byte*>(SDL_MapGPUTransferBuffer(impl.gpu, transient, false));
        if (dst == nullptr) {
            SDL_ReleaseGPUTransferBuffer(impl.gpu, transient);
            return false;
        }
        out_offset = 0u;
        out_buf = transient;
        impl.upload_stats.driver_managed_bytes += total_bytes;
        impl.upload_stats.peak_staging_bytes =
            std::max(impl.upload_stats.peak_staging_bytes,
                     static_cast<u64>(impl.staging_cap) + impl.upload_stats.in_flight_staging_bytes + total_bytes);
    } else {
        if (!impl.ReserveStagingRange(total_bytes, out_offset)) return false;
        dst = impl.staging_mapped + out_offset;
        out_buf = impl.staging_buf;
    }
    copy_fn(dst);
    if (transient != nullptr) {
        SDL_UnmapGPUTransferBuffer(impl.gpu, transient);
        impl.pending_transient_bufs.push_back(transient);
    }
    return true;
}

template <class ImplT, class RecordDownloadFn>
bool ReadbackStaging(ImplT& impl, MutByteSpan out_bytes, RecordDownloadFn&& record_download) {
    const usize byte_size = out_bytes.size();
    if (!impl.EnsureReadbackCapacity(static_cast<u32>(byte_size))) return false;
    SDL_GPUTransferBuffer* transfer = impl.readback_buf;
    if (!RunOneShotCopyPass(impl.gpu, nullptr, [&](SDL_GPUCopyPass* cp) { record_download(cp, transfer); }, true)) {
        return false;
    }
    const void* mapped = SDL_MapGPUTransferBuffer(impl.gpu, transfer, false);
    if (mapped == nullptr) return false;
    std::memcpy(out_bytes.data(), mapped, byte_size);
    SDL_UnmapGPUTransferBuffer(impl.gpu, transfer);
    ReclaimTransferBufferIfOversized(impl.gpu, impl.readback_buf, impl.readback_cap, ImplT::kMaxRetainedStagingBytes);
    return true;
}

} // namespace

void Device::Impl::RetireCompletedTransfers() noexcept {
    if (gpu == nullptr || in_flight_transfers.empty()) return;
    usize write_idx = 0u;
    for (usize i = 0u; i < in_flight_transfers.size(); ++i) {
        InFlightTransfer& entry = in_flight_transfers[i];
        if (entry.fence == nullptr || SDL_QueryGPUFence(gpu, entry.fence)) {
            ReleaseInFlightEntry(gpu, entry, upload_stats, false);
            continue;
        }
        if (write_idx != i) in_flight_transfers[write_idx] = std::move(entry);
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
        ReleaseInFlightEntry(gpu, oldest, upload_stats, true);
        RetireCompletedTransfers();
    }
    UpdateStagingCounters();
}

void Device::Impl::DrainAllInFlightTransfers() noexcept {
    if (gpu != nullptr) {
        for (InFlightTransfer& entry : in_flight_transfers) {
            if (entry.fence != nullptr) {
                (void)SDL_WaitForGPUFences(gpu, true, &entry.fence, 1u);
                SDL_ReleaseGPUFence(gpu, entry.fence);
            }
            ReleaseTransferList(gpu, entry.transient_bufs);
        }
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
        if (cycle_driver) upload_stats.driver_managed_bytes += staging_cap;
    }

    out_offset = static_cast<u32>(aligned_off);
    staging_cursor = static_cast<u32>(aligned_off + byte_len);
    UpdateStagingCounters();
    return true;
}

bool Device::Impl::AppendStagingBytes(ByteSpan data, u32& out_offset, SDL_GPUTransferBuffer*& out_buf) {
    if (data.empty()) return false;
    return UploadStaging(*this, data.size(), out_offset, out_buf,
                         [&](byte* dst) { std::memcpy(dst, data.data(), data.size()); });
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
    if (bytes.size() != static_cast<usize>(row_bytes * height)) return false;

    const u64 pad_bytes = aligned_row_bytes - row_bytes;
    const bool ok = UploadStaging(*this, *total_opt, out_offset, out_buf, [&](byte* dst) {
        const byte* src = bytes.data();
        for (u32 y = 0u; y < height; ++y) {
            std::memcpy(dst, src, static_cast<usize>(row_bytes));
            if (pad_bytes > 0u) std::memset(dst + row_bytes, 0, static_cast<usize>(pad_bytes));
            src += row_bytes;
            dst += aligned_row_bytes;
        }
    });
    if (!ok) return false;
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
        } else if (auto* rec = textures.get(
                       internal::ResourcePool<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
            InvalidateTextureContent(*rec);
        }
    }
}

void Device::Impl::DiscardPendingUploads() noexcept {
    InvalidatePendingUploadContent();
    pending_uploads.clear();
    staging_cursor = 0u;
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
    } else {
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
        dst.mip_level = op.mip_level;
        dst.x = op.dst_x;
        dst.y = op.dst_y;
        dst.w = op.width;
        dst.h = op.height;
        dst.d = 1u;
        SDL_UploadToGPUTexture(copy_pass, &src, &dst, op.cycle_dst);
        ++upload_stats.texture_uploads;
    }
    upload_stats.bytes_uploaded += op.byte_size;
}

void Device::Impl::MaybeReclaimStaging() noexcept {
    ReclaimTransferBufferIfOversized(gpu, staging_buf, staging_cap, kMaxRetainedStagingBytes);
    UpdateStagingCounters();
}

bool Device::Impl::RecordUploadsIntoCommandList(CommandListRecord& cl) {
    if (staging_mapped != nullptr && gpu != nullptr && staging_buf != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
        staging_mapped = nullptr;
    }
    if (pending_uploads.empty()) {
        staging_cursor = 0u;
        return true;
    }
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
    u32 recorded_bytes = 0u;
    const bool ok = RunOneShotCopyPass(
        gpu, cl.cmd_buf,
        [&](SDL_GPUCopyPass* cp) {
            for (const PendingUpload& op : pending_uploads) {
                EncodePendingUpload(cp, op);
                recorded_bytes += op.byte_size;
            }
        },
        false);
    if (!ok) {
        DiscardPendingUploads();
        return false;
    }
    ++upload_stats.staging_submits;
    cl.has_staged_uploads = true;
    cl.staged_bytes += recorded_bytes;
    cl.transient_transfer_bufs.insert(cl.transient_transfer_bufs.end(), pending_transient_bufs.begin(),
                                      pending_transient_bufs.end());
    pending_transient_bufs.clear();
    pending_uploads.clear();
    staging_cursor = 0u;
    MaybeReclaimStaging();
    return true;
}

bool Device::Impl::FlushUploads() {
    if (staging_mapped != nullptr && gpu != nullptr && staging_buf != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu, staging_buf);
        staging_mapped = nullptr;
    }
    if (pending_uploads.empty()) {
        staging_cursor = 0u;
        return true;
    }
    if (gpu == nullptr) {
        DiscardPendingUploads();
        return false;
    }
    u32 total_bytes = 0u;
    SDL_GPUFence* fence = nullptr;
    const bool submitted = RunOneShotCopyPass(
        gpu, nullptr,
        [&](SDL_GPUCopyPass* cp) {
            for (const PendingUpload& op : pending_uploads) {
                EncodePendingUpload(cp, op);
                total_bytes += op.byte_size;
            }
        },
        false, &fence);
    if (submitted && fence != nullptr) {
        ++upload_stats.staging_submits;
        TrackSubmittedTransferFence(fence, std::move(pending_transient_bufs), total_bytes);
        pending_transient_bufs.clear();
    } else {
        InvalidatePendingUploadContent();
        ReleaseTransferList(gpu, pending_transient_bufs);
    }
    pending_uploads.clear();
    staging_cursor = 0u;
    MaybeReclaimStaging();
    return submitted && fence != nullptr;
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

namespace {

bool ReadRgba8(auto& impl, TextureHandle h, auto& out_rgba) {
    if (impl.gpu == nullptr) return false;
    auto* rec = impl.textures.get(internal::ResourcePool<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const u64 pixel_count = static_cast<u64>(rec->desc.width) * static_cast<u64>(rec->desc.height);
    if (pixel_count == 0u || pixel_count > std::numeric_limits<Uint32>::max() / kRgbaBytesPerPixel) return false;
    const auto byte_size = static_cast<usize>(pixel_count * kRgbaBytesPerPixel);
    if constexpr (requires { out_rgba.resize(byte_size); }) out_rgba.resize(byte_size);
    if (out_rgba.size() != byte_size) return false;

    return ReadbackStaging(impl, out_rgba, [&](SDL_GPUCopyPass* cp, SDL_GPUTransferBuffer* transfer) {
        SDL_GPUTextureRegion src{.texture = rec->gpu_tex,
                                 .mip_level = 0u,
                                 .layer = 0u,
                                 .x = 0u,
                                 .y = 0u,
                                 .z = 0u,
                                 .w = rec->desc.width,
                                 .h = rec->desc.height,
                                 .d = 1u};
        SDL_GPUTextureTransferInfo dst{.transfer_buffer = transfer,
                                       .offset = 0u,
                                       .pixels_per_row = rec->desc.width,
                                       .rows_per_layer = rec->desc.height};
        SDL_DownloadFromGPUTexture(cp, &src, &dst);
    });
}

} // namespace

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    return ReadRgba8(*m_impl, h, out_rgba);
}

bool Device::DownloadTextureRgba8(TextureHandle h, MutByteSpan out_rgba) {
    return ReadRgba8(*m_impl, h, out_rgba);
}

} // namespace rhi
