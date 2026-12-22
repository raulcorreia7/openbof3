#pragma once

// Non-virtual link-seam Render Hardware Interface (RHI).
// Backend is selected at link time (null | sdl_gpu | webgl2).

#include <engine/rhi/descriptors.hpp>
#include <engine/rhi/types.hpp>

#include <memory>
#include <vector>

namespace rhi {

// Non-virtual link-seam GPU device (uncapped dynamic resource pools & bindless descriptor table).
// - RHIBackendKind::SDLGPU executes real GPU work via SDL3 SDL_GPU (Vulkan/SPIR-V).
// - RHIBackendKind::Null is a deterministic headless CI test seam ONLY.
class Device {
public:
    Device();
    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] static RHIBackendKind backend() noexcept;
    [[nodiscard]] static DeviceCapabilities capabilities() noexcept;
    [[nodiscard]] StrView driver_name() const noexcept;
    [[nodiscard]] bool is_ready() const noexcept;
    [[nodiscard]] bool supports_ray_queries() const noexcept;
    void set_ray_query_support(bool supported) noexcept;

    [[nodiscard]] BufferHandle create_buffer(const BufferDesc& desc);
    void destroy_buffer(BufferHandle h);
    [[nodiscard]] bool valid(BufferHandle h) const noexcept;
    [[nodiscard]] bool upload_buffer(BufferHandle h, ByteSpan data);

    // Coalesced staging upload batching (single staging buffer + single GPU copy pass per frame).
    void begin_upload_batch();
    [[nodiscard]] bool end_upload_batch();
    [[nodiscard]] UploadStats upload_stats() const noexcept;
    void reset_upload_stats() noexcept;

    [[nodiscard]] TextureHandle create_texture(const TextureDesc& desc);
    void destroy_texture(TextureHandle h);
    [[nodiscard]] bool valid(TextureHandle h) const noexcept;
    [[nodiscard]] ResourceState texture_state(TextureHandle h) const noexcept;
    [[nodiscard]] bool upload_texture_rgba8(TextureHandle h, ByteSpan bytes) {
        return upload_pixels(h, TextureFormat::RGBA8Unorm, bytes);
    }
    [[nodiscard]] bool upload_texture_r8(TextureHandle h, ByteSpan bytes) {
        return upload_pixels(h, TextureFormat::R8Unorm, bytes);
    }
    [[nodiscard]] bool download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba);

    [[nodiscard]] PipelineHandle create_pipeline(const PipelineDesc& desc);
    [[nodiscard]] PipelineHandle create_graphics_pipeline(const GraphicsPipelineDesc& desc);
    void destroy_pipeline(PipelineHandle h);
    [[nodiscard]] bool valid(PipelineHandle h) const noexcept;

    [[nodiscard]] SamplerHandle create_sampler(const SamplerDesc& desc);
    void destroy_sampler(SamplerHandle h);
    [[nodiscard]] bool valid(SamplerHandle h) const noexcept;

    // Uncapped dynamic bindless descriptor table
    [[nodiscard]] u32 bind_texture_bindless(TextureHandle h);
    [[nodiscard]] u32 bind_buffer_bindless(BufferHandle h);
    [[nodiscard]] usize bindless_slot_count() const noexcept;

    // Window swapchain seam (opaque SDL_Window* passed as void* so rhi.hpp stays SDL-free)
    [[nodiscard]] bool claim_window(void* sdl_window);
    void release_window(void* sdl_window);
    [[nodiscard]] bool supports_swapchain_composition(void* sdl_window,
                                                      SwapchainComposition composition) const noexcept;
    [[nodiscard]] bool configure_swapchain(void* sdl_window, SwapchainComposition preferred,
                                           PresentMode present = PresentMode::VSync);
    [[nodiscard]] SwapchainComposition swapchain_composition(void* sdl_window) const noexcept;
    [[nodiscard]] TextureFormat swapchain_format(void* sdl_window) const noexcept;
    [[nodiscard]] bool acquire_swapchain_texture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex,
                                                 u32& out_w, u32& out_h);

    // Command list recording & submission
    [[nodiscard]] CommandListHandle begin_command_list();
    void cmd_barrier(CommandListHandle cmd, const Barrier& barrier);
    void cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc);
    void cmd_set_viewport(CommandListHandle cmd, const Viewport& viewport);
    [[nodiscard]] bool cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor);
    void cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso);
    void cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot = 0, u32 offset = 0);
    [[nodiscard]] bool cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf,
                                             IndexFormat format = IndexFormat::Uint32, u32 offset = 0);
    [[nodiscard]] bool cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data);
    [[nodiscard]] bool cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data);
    [[nodiscard]] bool cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler,
                                                 u32 slot = 0);
    void cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count = 1);
    [[nodiscard]] bool cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count = 1,
                                        u32 first_index = 0, i32 vertex_offset = 0);
    void cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z);
    void cmd_end_pass(CommandListHandle cmd);
    [[nodiscard]] FrameStats submit(CommandListHandle cmd);

    // PSO disk cache key/blob interface
    [[nodiscard]] static u64 compute_pso_key(const PipelineDesc& desc, RHIBackendKind backend) noexcept;
    bool load_pso_cache(const PsoCacheEntry& entry);
    [[nodiscard]] Opt<PsoCacheEntry> export_pso_cache(PipelineHandle pso) const;

private:
    bool upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace rhi
