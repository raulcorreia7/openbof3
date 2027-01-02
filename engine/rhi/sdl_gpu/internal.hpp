#pragma once

#include <engine/rhi/rhi.hpp>

#include "../draw.hpp"
#include "../resource_pool.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstddef>
#include <vector>

namespace rhi {} // namespace rhi

namespace rhi::internal {

constexpr u32 kSdlMaxFragmentSamplers = 16u;
constexpr u32 kSdlMaxUniformSlots = 4u;
constexpr u32 kSdlMaxUniformBytes = 4096u;
constexpr u32 kMaxInFlightTransferPages = 4u;
constexpr u64 kMaxInFlightStagingBytes = 32ull * 1024ull * 1024ull;
constexpr u64 kMaxSingleUploadBytes = 64ull * 1024ull * 1024ull;

struct SelectedShaderBlob {
    SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_INVALID;
    ByteSpan code{};
};

[[nodiscard]] inline SelectedShaderBlob IntersectShaderFormat(SDL_GPUShaderFormat device_formats, ByteSpan spirv,
                                                              ByteSpan dxil, ByteSpan msl) noexcept {
    if ((device_formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0u && !spirv.empty()) {
        return {SDL_GPU_SHADERFORMAT_SPIRV, spirv};
    }
    if ((device_formats & SDL_GPU_SHADERFORMAT_DXIL) != 0u && !dxil.empty()) {
        return {SDL_GPU_SHADERFORMAT_DXIL, dxil};
    }
    if ((device_formats & SDL_GPU_SHADERFORMAT_MSL) != 0u && !msl.empty()) {
        return {SDL_GPU_SHADERFORMAT_MSL, msl};
    }
    return {};
}

struct BufferRecord {
    BufferDesc desc;
    SDL_GPUBuffer* gpu_buf = nullptr;
    usize live_idx = 0;
    u64 content_hash = 0;
    usize content_size = 0;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    ResourceState state = ResourceState::Undefined;
    SDL_GPUTexture* gpu_tex = nullptr;
    bool owns_gpu_tex = true;
    usize live_idx = 0;
    u64 content_hash = 0;
    usize content_size = 0;
    bool has_content = false;
    bool is_swapchain = false;
};

struct PendingUpload {
    SDL_GPUTransferBuffer* transfer_buf = nullptr;
    BufferHandle buffer{};
    TextureHandle texture{};
    u32 staging_offset = 0;
    u32 byte_size = 0;
    u32 dst_offset = 0;
    u32 dst_x = 0;
    u32 dst_y = 0;
    u32 width = 0;
    u32 height = 0;
    u32 mip_level = 0;
    u32 pixels_per_row = 0;
    bool is_texture = false;
    bool cycle_dst = false;
};

struct InFlightTransfer {
    SDL_GPUFence* fence = nullptr;
    std::vector<SDL_GPUTransferBuffer*> transient_bufs;
    u32 bytes = 0;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0;
    std::vector<byte> cache_blob;
    SDL_GPUGraphicsPipeline* gpu_pipeline = nullptr;
    SDL_GPUComputePipeline* gpu_compute_pipeline = nullptr;
    u32 vertex_stride = 0;
    bool is_logical = true;
    bool is_compute = false;
    usize live_idx = 0;
    bool has_depth_target = false;
    u32 color_target_count = 1u;
    std::array<TextureFormat, kMaxColorTargets> color_formats{};
    u32 sample_count = 1u;
};

struct SamplerRecord {
    SamplerDesc desc;
    SDL_GPUSampler* gpu_sampler = nullptr;
    usize live_idx = 0;
};

struct CommandListRecord {
    bool in_pass = false;
    bool in_compute_pass = false;
    bool pass_requested_native = false;
    bool pass_has_depth_target = false;
    u32 pass_color_target_count = 0u;
    std::array<TextureFormat, kMaxColorTargets> pass_color_formats{};
    bool has_gpu_pipeline_bound = false;
    bool has_gpu_compute_pipeline_bound = false;
    bool acquired_swapchain = false;
    bool track_frame_hash = false;
    bool has_staged_uploads = false;
    u32 staged_bytes = 0;
    QueueKind queue = QueueKind::Graphics;
    QueueKind compute_queue = QueueKind::Graphics;
    bool async_work_pending = false;
    PipelineHandle bound_pipeline{};
    PipelineHandle bound_compute_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0;
    FrameStats stats{};
    SDL_GPUCommandBuffer* cmd_buf = nullptr;
    SDL_GPURenderPass* render_pass = nullptr;
    SDL_GPUComputePass* compute_pass = nullptr;
    std::vector<TextureHandle> transient_swapchain_handles;
    std::vector<SDL_GPUTransferBuffer*> transient_transfer_bufs;
};

[[nodiscard]] SDL_GPUTextureFormat ToSdlTextureFormat(TextureFormat fmt) noexcept;
void InvalidateBufferContent(BufferRecord& rec) noexcept;
void InvalidateTextureContent(TextureRecord& rec) noexcept;

template <class HandleT, class RecordT>
inline void SwapRemoveLiveHandle(internal::ResourcePool<RecordT>& pool, std::vector<HandleT>& live, usize idx) {
    using RawHandle = typename internal::ResourcePool<RecordT>::HandleType;
    if (idx >= live.size()) return;
    const HandleT last = live.back();
    live[idx] = last;
    live.pop_back();
    if (idx < live.size()) {
        if (auto* moved = pool.get(RawHandle{last.index, last.generation})) {
            moved->live_idx = idx;
        }
    }
}

template <class HandleT, class RecordT, class ReleaseFn>
inline void DestroyTrackedResource(SDL_GPUDevice* gpu, internal::ResourcePool<RecordT>& pool,
                                   std::vector<HandleT>& live, HandleT h, ReleaseFn&& release_gpu) {
    using RawHandle = typename internal::ResourcePool<RecordT>::HandleType;
    const RawHandle raw{h.index, h.generation};
    if (auto* rec = pool.get(raw)) {
        release_gpu(gpu, *rec);
        SwapRemoveLiveHandle(pool, live, rec->live_idx);
    }
    (void)pool.destroy(raw);
}

} // namespace rhi::internal

namespace rhi {

struct Device::Impl {
    SDL_GPUDevice* gpu = nullptr;
    Str driver;
    bool video_inited = false;
    bool ray_queries_supported = false;
    bool track_frame_hash = internal::kDefaultSdlGpuTrackFrameHash;
    SDL_GPUShaderFormat supported_sdl_shader_formats = SDL_GPU_SHADERFORMAT_INVALID;
    DeviceCapabilities cached_caps{};
    u32 api_major = 0;
    u32 api_minor = 0;
    bool anisotropy_supported = false;
    bool depth_clamping_supported = false;
    bool clip_distance_supported = false;
    bool indirect_draw_first_instance_supported = false;
    u32 max_texture_dim = kDefaultMaxTextureDim;
    u32 allowed_frames_in_flight = 2u;
    u64 async_fence_value = 0;

    internal::ResourcePool<internal::BufferRecord> buffers;
    internal::ResourcePool<internal::TextureRecord> textures;
    internal::ResourcePool<internal::PipelineRecord> pipelines;
    internal::ResourcePool<internal::SamplerRecord> samplers;
    internal::ResourcePool<internal::CommandListRecord> cmd_lists;

    std::vector<BufferHandle> live_buffers;
    std::vector<TextureHandle> live_textures;
    std::vector<PipelineHandle> live_pipelines;
    std::vector<SamplerHandle> live_samplers;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;
    ankerl::unordered_dense::map<uptr, SwapchainComposition> window_compositions;

    // Persistent reusable staging buffer + coalesced batch upload queue (16 MiB retention cap).
    static constexpr u32 kMinStagingBytes = 256u * 1024u;
    static constexpr u32 kMaxRetainedStagingBytes = 16u * 1024u * 1024u;
    static constexpr u64 kTransferBufferOffsetAlign = 512u;
    static constexpr u64 kTextureRowPitchAlign = 256u;

    SDL_GPUTransferBuffer* staging_buf = nullptr;
    u32 staging_cap = 0;
    byte* staging_mapped = nullptr;
    u32 staging_cursor = 0;
    bool upload_batch_active = false;
    CommandListHandle bound_upload_cmd{};
    std::vector<internal::PendingUpload> pending_uploads;
    std::vector<SDL_GPUTransferBuffer*> pending_transient_bufs;
    std::vector<internal::InFlightTransfer> in_flight_transfers;
    UploadStats upload_stats{};

    // Persistent reusable download transfer buffer for offscreen readback/captures.
    SDL_GPUTransferBuffer* readback_buf = nullptr;
    u32 readback_cap = 0;

    void RetireCompletedTransfers() noexcept;
    void WaitForTransferBudget(u64 needed_bytes) noexcept;
    void DrainAllInFlightTransfers() noexcept;
    void UpdateStagingCounters() noexcept;
    bool EnsureStagingCapacity(u32 needed);
    bool EnsureReadbackCapacity(u32 needed);
    bool ReserveStagingRange(u64 byte_len, u32& out_offset);
    bool AppendStagingBytes(ByteSpan data, u32& out_offset, SDL_GPUTransferBuffer*& out_buf);
    bool AppendStagingTexture(ByteSpan bytes, u32 width, u32 height, u32 bytes_per_pixel, u32& out_offset,
                              u32& out_pixels_per_row, SDL_GPUTransferBuffer*& out_buf);
    void InvalidatePendingUploadContent() noexcept;
    void DiscardPendingUploads() noexcept;
    void EncodePendingUpload(SDL_GPUCopyPass* copy_pass, const internal::PendingUpload& op);
    void MaybeReclaimStaging() noexcept;
    bool RecordUploadsIntoCommandList(internal::CommandListRecord& cl);
    bool FlushUploads();
    void TrackSubmittedTransferFence(SDL_GPUFence* fence, std::vector<SDL_GPUTransferBuffer*>&& transients, u32 bytes);
};

} // namespace rhi
