// Real SDL3 SDL_GPU backend (Vulkan / SPIR-V hardware GPU execution & offscreen readback).
#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "draw.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

namespace engine::rhi {

namespace {

constexpr u32 kSdlMaxFragmentSamplers = 16u;
constexpr u32 kSdlMaxUniformSlots = 4u;
constexpr u32 kSdlMaxUniformBytes = 4096u;

using detail::fnv_mix_u64;

[[nodiscard]] constexpr bool is_rgba8_transfer_format(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

[[nodiscard]] SDL_GPUTextureFormat to_sdl_texture_format(TextureFormat fmt) noexcept {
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

[[nodiscard]] TextureFormat from_sdl_texture_format(SDL_GPUTextureFormat fmt) noexcept {
    switch (fmt) {
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
        return TextureFormat::BGRA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
        return TextureFormat::RGBA16Float;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        return TextureFormat::D32Float;
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
        return TextureFormat::R32Uint;
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
        return TextureFormat::R8Unorm;
    default:
        return TextureFormat::RGBA8Unorm;
    }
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

[[nodiscard]] SDL_GPUVertexElementFormat to_sdl_vertex_format(VertexFormat fmt) noexcept {
    switch (fmt) {
    case VertexFormat::Float2:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    case VertexFormat::Float3:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    case VertexFormat::Float4:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    }
    return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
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
};

struct PendingUpload {
    bool is_texture = false;
    BufferHandle buffer{};
    TextureHandle texture{};
    u32 staging_offset = 0;
    u32 byte_size = 0;
    u32 width = 0;
    u32 height = 0;
    bool cycle_dst = false;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0;
    std::vector<byte> cache_blob;
    SDL_GPUGraphicsPipeline* gpu_pipeline = nullptr;
    u32 vertex_stride = 0;
    bool is_logical = true;
    usize live_idx = 0;
};

struct SamplerRecord {
    SamplerDesc desc;
    SDL_GPUSampler* gpu_sampler = nullptr;
    usize live_idx = 0;
};

struct CommandListRecord {
    bool in_pass = false;
    bool pass_requested_native = false;
    bool has_gpu_pipeline_bound = false;
    PipelineHandle bound_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0;
    FrameStats stats{};
    SDL_GPUCommandBuffer* cmd_buf = nullptr;
    SDL_GPURenderPass* render_pass = nullptr;
    std::vector<TextureHandle> transient_swapchain_handles;
};

void invalidate_buffer_content(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void invalidate_texture_content(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

} // namespace

struct Device::Impl {
    SDL_GPUDevice* gpu = nullptr;
    Str driver;
    bool video_inited = false;
    bool ray_queries_supported = false;

    core::PoolArena<BufferRecord> buffers;
    core::PoolArena<TextureRecord> textures;
    core::PoolArena<PipelineRecord> pipelines;
    core::PoolArena<SamplerRecord> samplers;
    core::PoolArena<CommandListRecord> cmd_lists;

    std::vector<BufferHandle> live_buffers;
    std::vector<TextureHandle> live_textures;
    std::vector<PipelineHandle> live_pipelines;
    std::vector<SamplerHandle> live_samplers;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;

    // Persistent reusable staging buffer + coalesced batch upload queue (direct mapped, single CPU copy).
    static constexpr u32 kMinStagingBytes = 256u * 1024u;
    static constexpr u32 kMaxRetainedStagingBytes = 16u * 1024u * 1024u;

    SDL_GPUTransferBuffer* staging_buf = nullptr;
    u32 staging_cap = 0;
    byte* staging_mapped = nullptr;
    u32 staging_cursor = 0;
    bool upload_batch_active = false;
    std::vector<PendingUpload> pending_uploads;
    UploadStats upload_stats{};

    // Persistent reusable download transfer buffer for offscreen readback/captures.
    SDL_GPUTransferBuffer* readback_buf = nullptr;
    u32 readback_cap = 0;

    bool ensure_staging_capacity(u32 needed) {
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

    bool ensure_readback_capacity(u32 needed) {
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

    bool append_staging_bytes(ByteSpan data, u32& out_offset) {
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

    void invalidate_pending_upload_content() noexcept {
        for (const PendingUpload& op : pending_uploads) {
            if (!op.is_texture) {
                if (auto* rec =
                        buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                    invalidate_buffer_content(*rec);
                }
            } else {
                if (auto* rec = textures.get(
                        core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                    invalidate_texture_content(*rec);
                }
            }
        }
    }

    bool flush_uploads() {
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
                auto* rec =
                    buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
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
};

Device::Device() : impl_(std::make_unique<Impl>()) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) impl_->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    impl_->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    if (impl_->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(impl_->gpu);
        impl_->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
    } else {
        impl_->driver = Str("unavailable");
    }
}

Device::~Device() {
    if (impl_ == nullptr) return;
    if (impl_->gpu != nullptr) {
        if (impl_->staging_buf != nullptr) {
            if (impl_->staging_mapped != nullptr) {
                SDL_UnmapGPUTransferBuffer(impl_->gpu, impl_->staging_buf);
                impl_->staging_mapped = nullptr;
            }
            SDL_ReleaseGPUTransferBuffer(impl_->gpu, impl_->staging_buf);
            impl_->staging_buf = nullptr;
            impl_->staging_cap = 0;
        }
        if (impl_->readback_buf != nullptr) {
            SDL_ReleaseGPUTransferBuffer(impl_->gpu, impl_->readback_buf);
            impl_->readback_buf = nullptr;
            impl_->readback_cap = 0;
        }
        while (!impl_->live_pipelines.empty()) destroy_pipeline(impl_->live_pipelines.back());
        while (!impl_->live_samplers.empty()) destroy_sampler(impl_->live_samplers.back());
        while (!impl_->live_textures.empty()) destroy_texture(impl_->live_textures.back());
        while (!impl_->live_buffers.empty()) destroy_buffer(impl_->live_buffers.back());
        SDL_DestroyGPUDevice(impl_->gpu);
        impl_->gpu = nullptr;
    }
    if (impl_->video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        impl_->video_inited = false;
    }
}

RhiBackendKind Device::backend() noexcept {
    return RhiBackendKind::SdlGpu;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{
        kSdlMaxFragmentSamplers, kSdlMaxUniformSlots, kSdlMaxUniformSlots, kSdlMaxUniformBytes, true, true, true};
}

StrView Device::driver_name() const noexcept {
    return impl_->driver;
}

bool Device::is_ready() const noexcept {
    return impl_->gpu != nullptr;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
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

u64 Device::compute_pso_key(const PipelineDesc& desc, RhiBackendKind backend_kind) noexcept {
    u64 h = foundation::base::fnv1a64_offset_basis;
    fnv_mix_u64(h, desc.shader_id.hash);
    fnv_mix_u64(h, desc.shader_hash);
    fnv_mix_u64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::create_pipeline(const PipelineDesc& desc) {
    const u64 key = compute_pso_key(desc, backend());
    std::vector<byte> blob;
    if (const auto it = impl_->pso_cache.find(key); it != impl_->pso_cache.end()) {
        blob = it->second;
    } else {
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * 8u)) & 0xFFu);
        }
        impl_->pso_cache.emplace(key, blob);
    }

    const usize idx = impl_->live_pipelines.size();
    const auto raw = impl_->pipelines.create(PipelineRecord{desc, key, std::move(blob), nullptr, 0u, true, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

PipelineHandle Device::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    const DeviceCapabilities caps = capabilities();
    if (impl_->gpu == nullptr || desc.vertex_spirv.empty() || desc.fragment_spirv.empty() ||
        desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return PipelineHandle{};
    }

    SDL_GPUShaderCreateInfo vs_info{};
    vs_info.code_size = desc.vertex_spirv.size();
    vs_info.code = reinterpret_cast<const Uint8*>(desc.vertex_spirv.data());
    vs_info.entrypoint = desc.vertex_entry.empty() ? "main" : desc.vertex_entry.c_str();
    vs_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    vs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    vs_info.num_uniform_buffers = desc.num_vertex_uniform_buffers;
    SDL_GPUShader* vs = SDL_CreateGPUShader(impl_->gpu, &vs_info);
    if (vs == nullptr) return PipelineHandle{};

    SDL_GPUShaderCreateInfo fs_info{};
    fs_info.code_size = desc.fragment_spirv.size();
    fs_info.code = reinterpret_cast<const Uint8*>(desc.fragment_spirv.data());
    fs_info.entrypoint = desc.fragment_entry.empty() ? "main" : desc.fragment_entry.c_str();
    fs_info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    fs_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    fs_info.num_samplers = desc.num_fragment_samplers;
    fs_info.num_uniform_buffers = desc.num_fragment_uniform_buffers;
    SDL_GPUShader* fs = SDL_CreateGPUShader(impl_->gpu, &fs_info);
    if (fs == nullptr) {
        SDL_ReleaseGPUShader(impl_->gpu, vs);
        return PipelineHandle{};
    }

    SDL_GPUVertexBufferDescription vb_desc{};
    vb_desc.slot = 0u;
    vb_desc.pitch = desc.vertex_stride;
    vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    vb_desc.instance_step_rate = 0u;

    std::vector<SDL_GPUVertexAttribute> attrs;
    attrs.reserve(desc.vertex_attributes.size());
    for (const auto& a : desc.vertex_attributes) {
        SDL_GPUVertexAttribute sa{};
        sa.location = a.location;
        sa.buffer_slot = a.buffer_slot;
        sa.format = to_sdl_vertex_format(a.format);
        sa.offset = a.offset;
        attrs.push_back(sa);
    }

    SDL_GPUColorTargetDescription color_target{};
    color_target.format = to_sdl_texture_format(desc.color_format);
    if (desc.enable_blend) {
        color_target.blend_state.enable_blend = true;
        switch (desc.blend_state) {
        case BlendState::Alpha:
            color_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            color_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            color_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            break;
        case BlendState::Additive:
        case BlendState::QuarterAdditive:
            color_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            color_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            color_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            break;
        case BlendState::Subtractive:
            color_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            color_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
            color_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            color_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            color_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            break;
        }
    }

    SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
    pipe_info.vertex_shader = vs;
    pipe_info.fragment_shader = fs;
    if (desc.vertex_stride > 0u && !attrs.empty()) {
        pipe_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        pipe_info.vertex_input_state.num_vertex_buffers = 1u;
        pipe_info.vertex_input_state.vertex_attributes = attrs.data();
        pipe_info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attrs.size());
    }
    pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pipe_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    pipe_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    pipe_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    pipe_info.target_info.color_target_descriptions = &color_target;
    pipe_info.target_info.num_color_targets = 1u;
    pipe_info.target_info.has_depth_stencil_target = desc.has_depth_target;
    if (desc.has_depth_target) {
        pipe_info.target_info.depth_stencil_format = to_sdl_texture_format(desc.depth_format);
    }
    pipe_info.depth_stencil_state.enable_depth_test = desc.enable_depth_test;
    pipe_info.depth_stencil_state.enable_depth_write = desc.enable_depth_write;
    pipe_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;

    SDL_GPUGraphicsPipeline* gpu_pipe = SDL_CreateGPUGraphicsPipeline(impl_->gpu, &pipe_info);
    SDL_ReleaseGPUShader(impl_->gpu, fs);
    SDL_ReleaseGPUShader(impl_->gpu, vs);
    if (gpu_pipe == nullptr) return PipelineHandle{};

    PipelineDesc pd{};
    pd.shader_id = core::StrId{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = foundation::base::fnv1a64(desc.vertex_spirv);
    fnv_mix_u64(pd.shader_hash, foundation::base::fnv1a64(desc.fragment_spirv));
    fnv_mix_u64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    fnv_mix_u64(pd.shader_hash, (desc.has_depth_target ? 1u : 0u) | (desc.enable_depth_test ? 2u : 0u) |
                                    (desc.enable_depth_write ? 4u : 0u) | (static_cast<u64>(desc.depth_format) << 3u));
    pd.debug_name = desc.debug_name;
    const u64 key = compute_pso_key(pd, backend());

    const usize idx = impl_->live_pipelines.size();
    const auto raw = impl_->pipelines.create(PipelineRecord{pd, key, {}, gpu_pipe, desc.vertex_stride, false, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

void Device::destroy_pipeline(PipelineHandle h) {
    const auto raw = core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->pipelines.get(raw)) {
        if (impl_->gpu != nullptr && rec->gpu_pipeline != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(impl_->gpu, rec->gpu_pipeline);
            rec->gpu_pipeline = nullptr;
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_pipelines.size()) {
            const PipelineHandle last = impl_->live_pipelines.back();
            impl_->live_pipelines[idx] = last;
            impl_->live_pipelines.pop_back();
            if (idx < impl_->live_pipelines.size()) {
                if (auto* moved = impl_->pipelines.get(
                        core::PoolArena<PipelineRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->pipelines.destroy(raw);
}

bool Device::valid(PipelineHandle h) const noexcept {
    return impl_->pipelines.alive(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

SamplerHandle Device::create_sampler(const SamplerDesc& desc) {
    SDL_GPUSampler* gpu_sampler = nullptr;
    if (impl_->gpu != nullptr) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = desc.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mag_filter = desc.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mipmap_mode = desc.linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        const auto addr = desc.repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_u = addr;
        info.address_mode_v = addr;
        info.address_mode_w = addr;
        gpu_sampler = SDL_CreateGPUSampler(impl_->gpu, &info);
    }
    if (gpu_sampler == nullptr) return {};
    const usize idx = impl_->live_samplers.size();
    const auto raw = impl_->samplers.create(SamplerRecord{desc, gpu_sampler, idx});
    const SamplerHandle h{raw.index, raw.generation};
    impl_->live_samplers.push_back(h);
    return h;
}

void Device::destroy_sampler(SamplerHandle h) {
    const auto raw = core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->samplers.get(raw)) {
        if (impl_->gpu != nullptr && rec->gpu_sampler != nullptr) {
            SDL_ReleaseGPUSampler(impl_->gpu, rec->gpu_sampler);
            rec->gpu_sampler = nullptr;
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_samplers.size()) {
            const SamplerHandle last = impl_->live_samplers.back();
            impl_->live_samplers[idx] = last;
            impl_->live_samplers.pop_back();
            if (idx < impl_->live_samplers.size()) {
                if (auto* moved =
                        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->samplers.destroy(raw);
}

bool Device::valid(SamplerHandle h) const noexcept {
    return impl_->samplers.alive(core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation});
}

u32 Device::bind_texture_bindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

u32 Device::bind_buffer_bindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

usize Device::bindless_slot_count() const noexcept {
    return impl_->bindless_table.size();
}

bool Device::claim_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    return SDL_ClaimWindowForGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window));
}

void Device::release_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return;
    SDL_ReleaseWindowFromGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window));
}

TextureFormat Device::swapchain_format(void* sdl_window) const noexcept {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return TextureFormat::RGBA8Unorm;
    return from_sdl_texture_format(SDL_GetGPUSwapchainTextureFormat(impl_->gpu, static_cast<SDL_Window*>(sdl_window)));
}

bool Device::acquire_swapchain_texture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex, u32& out_w,
                                       u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }

    SDL_GPUTexture* swap_tex = nullptr;
    Uint32 w = 0;
    Uint32 h = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cl->cmd_buf, static_cast<SDL_Window*>(sdl_window), &swap_tex, &w, &h)) {
        return false;
    }
    // A minimized window can acquire successfully without a texture.
    if (swap_tex == nullptr || w == 0u || h == 0u) return true;

    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = swapchain_format(sdl_window);
    desc.sampled = false;
    desc.debug_name = "swapchain";
    const auto raw = impl_->textures.create(TextureRecord{desc, ResourceState::RenderTarget, swap_tex, false, 0u});
    out_tex = TextureHandle{raw.index, raw.generation};
    out_w = w;
    out_h = h;
    cl->transient_swapchain_handles.push_back(out_tex);
    return true;
}

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = foundation::base::fnv1a64_offset_basis;
    const auto raw = impl_->cmd_lists.create(std::move(rec));
    return CommandListHandle{raw.index, raw.generation};
}

void Device::cmd_barrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (auto* tex = impl_->textures.get(
            core::PoolArena<TextureRecord>::HandleType{barrier.texture.index, barrier.texture.generation})) {
        tex->state = barrier.after;
    }
    ++cl->stats.barrier_count;
    fnv_mix_u64(cl->stats.frame_hash, 0xB1u);
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.before));
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.after));
}

void Device::cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->in_pass = true;
    cl->pass_requested_native = !desc.color_targets.empty() || static_cast<bool>(desc.depth_target);
    cl->has_gpu_pipeline_bound = false;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));

    if (impl_->gpu == nullptr || desc.color_targets.empty()) return;

    std::array<SDL_GPUColorTargetInfo, 8> color_infos{};
    if (desc.color_targets.size() > color_infos.size()) return;
    u32 color_count = 0u;
    for (const TextureHandle th : desc.color_targets) {
        auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
        if (rec == nullptr || rec->gpu_tex == nullptr || !rec->desc.render_target ||
            rec->desc.format == TextureFormat::D32Float)
            return;
        SDL_GPUColorTargetInfo ci{};
        ci.texture = rec->gpu_tex;
        ci.clear_color = SDL_FColor{desc.clear_value.x, desc.clear_value.y, desc.clear_value.z, desc.clear_value.w};
        ci.load_op = desc.clear_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        ci.store_op = SDL_GPU_STOREOP_STORE;
        color_infos[color_count++] = ci;
    }
    SDL_GPUDepthStencilTargetInfo depth_info{};
    const SDL_GPUDepthStencilTargetInfo* depth_ptr = nullptr;
    TextureRecord* depth_rec = nullptr;
    if (desc.depth_target) {
        depth_rec = impl_->textures.get(
            core::PoolArena<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation});
        if (depth_rec == nullptr || depth_rec->gpu_tex == nullptr ||
            depth_rec->desc.format != TextureFormat::D32Float) {
            return;
        }
        depth_info.texture = depth_rec->gpu_tex;
        depth_info.clear_depth = desc.clear_depth_value;
        depth_info.load_op = desc.clear_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        depth_info.store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth_ptr = &depth_info;
    }

    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
    }
    if (cl->cmd_buf == nullptr) return;
    cl->render_pass = SDL_BeginGPURenderPass(cl->cmd_buf, color_infos.data(), color_count, depth_ptr);
    if (cl->render_pass != nullptr) {
        for (const TextureHandle th : desc.color_targets) {
            if (auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation})) {
                invalidate_texture_content(*rec);
            }
        }
        if (depth_rec != nullptr) {
            invalidate_texture_content(*depth_rec);
        }
    }
}

void Device::cmd_set_viewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
    if (cl->render_pass != nullptr) {
        const SDL_GPUViewport vp{viewport.x,      viewport.y,         viewport.width,
                                 viewport.height, viewport.min_depth, viewport.max_depth};
        SDL_SetGPUViewport(cl->render_pass, &vp);
    }
}

bool Device::cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) return false;
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x5C15u);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    if (cl->render_pass != nullptr) {
        const SDL_Rect rect{scissor.x, scissor.y, static_cast<int>(scissor.width), static_cast<int>(scissor.height)};
        SDL_SetGPUScissor(cl->render_pass, &rect);
    }
    return true;
}

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    cl->has_gpu_pipeline_bound = false;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
        if (cl->render_pass != nullptr && !rec->is_logical && rec->gpu_pipeline != nullptr) {
            SDL_BindGPUGraphicsPipeline(cl->render_pass, rec->gpu_pipeline);
            cl->has_gpu_pipeline_bound = true;
        }
    }
}

void Device::cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || rec->desc.usage != BufferUsage::Vertex || offset >= rec->desc.size) {
        if (slot == 0u) {
            cl->bound_vb = {};
            cl->bound_vb_offset = 0u;
        }
        return;
    }
    fnv_mix_u64(cl->stats.frame_hash, buf.packed() ^ (u64{slot} << 32u) ^ u64{offset});
    if (slot == 0u) {
        cl->bound_vb = buf;
        cl->bound_vb_offset = offset;
    }
    if (cl->render_pass == nullptr || rec->gpu_buf == nullptr) return;
    SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
    SDL_BindGPUVertexBuffers(cl->render_pass, slot, &binding, 1u);
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || !detail::valid_index_binding(rec->desc, format, offset)) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    cl->bound_ib = buf;
    cl->bound_ib_format = format;
    cl->bound_ib_offset = offset;
    fnv_mix_u64(cl->stats.frame_hash, 0x1D3Cu ^ buf.packed() ^ (static_cast<u64>(format) << 40u) ^ u64{offset});
    if (cl->render_pass != nullptr) {
        const SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
        const SDL_GPUIndexElementSize elem_size =
            format == IndexFormat::Uint16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT;
        SDL_BindGPUIndexBuffer(cl->render_pass, &binding, elem_size);
    }
    return true;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || impl_->gpu == nullptr || data.empty() || slot >= caps.max_vertex_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    SDL_PushGPUVertexUniformData(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    fnv_mix_u64(cl->stats.frame_hash, 0x7655u ^ (u64{slot} << 32u) ^ foundation::base::fnv1a64(data));
    return true;
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || impl_->gpu == nullptr || data.empty() || slot >= caps.max_fragment_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    SDL_PushGPUFragmentUniformData(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    fnv_mix_u64(cl->stats.frame_hash, 0x6655u ^ (u64{slot} << 32u) ^ foundation::base::fnv1a64(data));
    return true;
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->has_gpu_pipeline_bound || cl->render_pass == nullptr || slot >= kSdlMaxFragmentSamplers) {
        return false;
    }
    const auto* tex =
        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{texture.index, texture.generation});
    const auto* smp =
        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{sampler.index, sampler.generation});
    if (tex == nullptr || !tex->desc.sampled || tex->gpu_tex == nullptr || smp == nullptr ||
        smp->gpu_sampler == nullptr)
        return false;
    SDL_GPUTextureSamplerBinding binding{tex->gpu_tex, smp->gpu_sampler};
    SDL_BindGPUFragmentSamplers(cl->render_pass, slot, &binding, 1u);
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
    if (cl->render_pass != nullptr && cl->has_gpu_pipeline_bound) {
        SDL_DrawGPUPrimitives(cl->render_pass, vertex_count, instance_count, 0u, 0u);
    }
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) {
        return false;
    }
    if (cl->pass_requested_native && cl->render_pass == nullptr) {
        return false;
    }
    const auto* pso = impl_->pipelines.get(
        core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
    const auto* vb =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_vb.index, cl->bound_vb.generation});
    const auto* ib =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_ib.index, cl->bound_ib.generation});
    if (!pso || !vb || !ib) return false;
    const auto range = detail::indexed_range(vb->desc, pso->vertex_stride, cl->bound_vb_offset, vertex_offset, ib->desc,
                                             cl->bound_ib_format, cl->bound_ib_offset, first_index, index_count);
    if (!range) return false;
    if (!pso->is_logical) {
        if (!cl->has_gpu_pipeline_bound || cl->render_pass == nullptr || pso->gpu_pipeline == nullptr ||
            vb->gpu_buf == nullptr || ib->gpu_buf == nullptr) {
            return false;
        }
        SDL_DrawGPUIndexedPrimitives(cl->render_pass, index_count, instance_count, first_index, vertex_offset, 0u);
    }

    detail::record_indexed_draw(cl->stats, index_count, instance_count, first_index, vertex_offset);
    return true;
}

void Device::cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    fnv_mix_u64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << 21u) ^ (u64{group_z} << 42u));
}

void Device::cmd_end_pass(CommandListHandle cmd) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->has_gpu_pipeline_bound = false;
    cl->pass_requested_native = false;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        if (cl->render_pass != nullptr) {
            SDL_EndGPURenderPass(cl->render_pass);
            cl->render_pass = nullptr;
        }
        if (cl->cmd_buf != nullptr) {
            if (!SDL_SubmitGPUCommandBuffer(cl->cmd_buf)) cl->stats = {};
            cl->cmd_buf = nullptr;
        }
        for (const TextureHandle th : cl->transient_swapchain_handles) {
            (void)impl_->textures.destroy(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
        }
        cl->transient_swapchain_handles.clear();
        out = cl->stats;
    }
    (void)impl_->cmd_lists.destroy(h);
    return out;
}

bool Device::load_pso_cache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0u || entry.blob.empty()) return false;
    impl_->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::export_pso_cache(PipelineHandle pso) const {
    const auto* rec = impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace engine::rhi
