#pragma once

#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>

#include "../draw.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bgfx/bgfx.h>
#include <cstddef>
#include <vector>

namespace engine::rhi {

namespace bgfx_detail {

constexpr u32 kMaxSamplerSlots = 8u;
constexpr u32 kMaxUniformSlots = 4u;
constexpr u32 kVec4sPerUniformSlot = 4u;
constexpr u32 kBytesPerUniformSlot = kVec4sPerUniformSlot * 16u;
constexpr bgfx::ViewId kUploadBlitView = 0u;
constexpr bgfx::ViewId kFirstPassView = 1u;

struct NativeWindowHandles {
    void* ndt = nullptr;
    void* nwh = nullptr;
    bgfx::NativeWindowHandleType::Enum type = bgfx::NativeWindowHandleType::Default;
    u32 width = 0u;
    u32 height = 0u;
};

struct BufferRecord {
    BufferDesc desc;
    bgfx::DynamicVertexBufferHandle dvb = BGFX_INVALID_HANDLE;
    bgfx::DynamicIndexBufferHandle dib = BGFX_INVALID_HANDLE;
    usize live_idx = 0u;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    ResourceState state = ResourceState::Undefined;
    bgfx::TextureHandle gpu_tex = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle swapchain_fb = BGFX_INVALID_HANDLE;
    bool owns_gpu_tex = true;
    usize live_idx = 0u;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_content = false;
};

struct PendingUpload {
    bool is_texture = false;
    BufferHandle buffer{};
    TextureHandle texture{};
    std::vector<byte> payload;
};

struct UploadStagingTexture {
    bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
    u32 width = 0u;
    u32 height = 0u;
    bgfx::TextureFormat::Enum fmt = bgfx::TextureFormat::RGBA8;
    bool used_this_frame = false;
};

void invalidate_buffer_content(BufferRecord& rec) noexcept;
void invalidate_texture_content(TextureRecord& rec) noexcept;

inline void skip_layout_bytes(bgfx::VertexLayout& layout, u32 bytes) noexcept {
    while (bytes > 0u) {
        const u8 step = static_cast<u8>(std::min<u32>(bytes, 255u));
        layout.skip(step);
        bytes -= step;
    }
}

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0u;
    std::vector<byte> cache_blob;
    bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
    bgfx::VertexLayoutHandle layout_handle = BGFX_INVALID_HANDLE;
    u64 state = 0u;
    u32 vertex_stride = 0u;
    bool is_logical = true;
    usize live_idx = 0u;
};

struct SamplerRecord {
    SamplerDesc desc;
    u32 bgfx_flags = 0u;
    usize live_idx = 0u;
};

struct WindowSwapchain {
    bgfx::FrameBufferHandle fbh = BGFX_INVALID_HANDLE;
    NativeWindowHandles handles{};
    TextureFormat format = TextureFormat::RGBA8Unorm;
};

struct BoundSampler {
    TextureHandle texture{};
    SamplerHandle sampler{};
};

struct CommandListRecord {
    bool in_pass = false;
    bool pass_requested_native = false;
    bool has_active_view = false;
    bool has_gpu_pipeline_bound = false;
    bool has_gpu_work = false;
    bool active_view_has_clear = false;
    bool active_view_has_draws = false;
    bgfx::ViewId next_view = kFirstPassView;
    bgfx::ViewId active_view = kFirstPassView;
    bgfx::FrameBufferHandle active_fb = BGFX_INVALID_HANDLE;
    i16 active_vp_x = 0;
    i16 active_vp_y = 0;
    u16 active_vp_w = 0u;
    u16 active_vp_h = 0u;
    PipelineHandle bound_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0u;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0u;
    bool has_scissor = false;
    u16 scissor_x = 0u;
    u16 scissor_y = 0u;
    u16 scissor_w = 0u;
    u16 scissor_h = 0u;
    std::array<std::array<f32, kVec4sPerUniformSlot * 4u>, kMaxUniformSlots> vs_uniforms{};
    std::array<std::array<f32, kVec4sPerUniformSlot * 4u>, kMaxUniformSlots> fs_uniforms{};
    u8 vs_uniform_mask = 0u;
    u8 fs_uniform_mask = 0u;
    std::array<BoundSampler, kMaxSamplerSlots> bound_samplers{};
    FrameStats stats{};
    std::vector<TextureHandle> transient_swapchain_handles;
};

} // namespace bgfx_detail

struct Device::Impl {
    bgfx::ViewId readback_view{};
    bool bgfx_inited = false;
    bool video_inited = false;
    bool ray_queries_supported = false;
    Str driver;

    std::array<bgfx::UniformHandle, bgfx_detail::kMaxSamplerSlots> sampler_uniforms{};
    std::array<bgfx::UniformHandle, bgfx_detail::kMaxUniformSlots> vs_uniform_handles{};
    std::array<bgfx::UniformHandle, bgfx_detail::kMaxUniformSlots> fs_uniform_handles{};

    core::PoolArena<bgfx_detail::BufferRecord> buffers;
    core::PoolArena<bgfx_detail::TextureRecord> textures;
    core::PoolArena<bgfx_detail::PipelineRecord> pipelines;
    core::PoolArena<bgfx_detail::SamplerRecord> samplers;
    core::PoolArena<bgfx_detail::CommandListRecord> cmd_lists;

    std::vector<BufferHandle> live_buffers;
    std::vector<TextureHandle> live_textures;
    std::vector<PipelineHandle> live_pipelines;
    std::vector<SamplerHandle> live_samplers;

    ankerl::unordered_dense::map<u64, bgfx::FrameBufferHandle> fb_cache;
    ankerl::unordered_dense::map<void*, bgfx_detail::WindowSwapchain> windows;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;

    bool upload_batch_active = false;
    bool pending_upload_frame = false;
    std::vector<bgfx_detail::PendingUpload> pending_uploads;
    UploadStats upload_stats{};

    // Per-frame reusable staging pool for RT CPU uploads and offscreen GPU -> CPU readback.
    static constexpr usize kMaxRetainedUploadStaging = 8u;
    std::vector<bgfx_detail::UploadStagingTexture> upload_staging_pool;

    bgfx::TextureHandle readback_tex = BGFX_INVALID_HANDLE;
    u32 readback_w = 0u;
    u32 readback_h = 0u;
    bgfx::TextureFormat::Enum readback_fmt = bgfx::TextureFormat::RGBA8;

    bgfx::TextureHandle acquire_upload_staging(u32 w, u32 h, bgfx::TextureFormat::Enum fmt);
    void release_frame_upload_staging();
    u32 pump_frame();
    void invalidate_pending_upload_content() noexcept;
    bool ensure_readback_texture(u32 w, u32 h, bgfx::TextureFormat::Enum fmt);
    void invalidate_framebuffers_for(bgfx::TextureHandle tex) noexcept;
    bgfx::FrameBufferHandle get_or_create_fb(bgfx::TextureHandle color, bgfx::TextureHandle depth);
    bool flush_uploads();
    void submit_draw(bgfx_detail::CommandListRecord& cl, const bgfx_detail::PipelineRecord& pso, u32 instance_count);
};

} // namespace engine::rhi
