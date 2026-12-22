#pragma once

// Non-virtual link-seam Render Hardware Interface (RHI).
// Backend is selected at link time (null | sdl_gpu).

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <memory>
#include <vector>

namespace rhi {

using namespace core;
using core::Str;
using core::StrID;
using core::StrView;

struct BufferTag {};
struct TextureTag {};
struct PipelineTag {};
struct SamplerTag {};
struct CommandListTag {};

using BufferHandle = Handle<BufferTag>;
using TextureHandle = Handle<TextureTag>;
using PipelineHandle = Handle<PipelineTag>;
using SamplerHandle = Handle<SamplerTag>;
using CommandListHandle = Handle<CommandListTag>;

enum class RHIBackendKind : u8 {
    Null = 0,
    SDLGPU,
    Vulkan,
    Dx12,
    WebGL2,
};

enum class ResourceState : u8 {
    Undefined = 0,
    Common,
    RenderTarget,
    DepthWrite,
    ShaderResource,
    UnorderedAccess,
    CopySrc,
    CopyDst,
    Present,
};

enum class TextureFormat : u8 {
    RGBA8Unorm = 0,
    RGBA16Float,
    RGB10A2Unorm,
    D32Float,
    R32Uint,
    BGRA8Unorm,
    R8Unorm,
};

enum class SwapchainComposition : u8 {
    SDR = 0,
    SDRLinear,
    HDRExtendedLinear,
    HDR10ST2084,
};

enum class PresentMode : u8 {
    VSync = 0,
    Immediate,
    Mailbox,
};

enum class IndexFormat : u8 {
    Uint16 = 0,
    Uint32 = 1,
};

struct ScissorRect {
    i32 x = 0;
    i32 y = 0;
    u32 width = 0;
    u32 height = 0;
};

struct DeviceCapabilities {
    u32 max_fragment_samplers = 0;
    u32 max_vertex_uniform_slots = 0;
    u32 max_fragment_uniform_slots = 0;
    u32 max_uniform_slot_bytes = 0;
    bool supports_instanced_draw = false;
    bool supports_negative_vertex_offset = false;
    bool supports_r8_textures = false;
};

enum class BufferUsage : u8 {
    Vertex = 0,
    Index,
    Uniform,
};

struct BufferDesc {
    u64 size = 0;
    u32 stride = 0;
    Str debug_name;
    BufferUsage usage = BufferUsage::Vertex;
};

struct TextureDesc {
    u32 width = 1;
    u32 height = 1;
    u32 mip_levels = 1;
    TextureFormat format = TextureFormat::RGBA8Unorm;
    Str debug_name;
    bool render_target = true;
    bool sampled = true;
};

struct PipelineDesc {
    StrID shader_id{};
    u64 shader_hash = 0;
    Str debug_name;
};

enum class VertexFormat : u8 {
    Float2 = 0,
    Float3,
    Float4,
};

struct VertexAttributeDesc {
    u32 location = 0;
    u32 buffer_slot = 0;
    VertexFormat format = VertexFormat::Float2;
    u32 offset = 0;
};

enum class BlendState : u8 {
    Alpha = 0,
    Additive = 1,
    Subtractive = 2,
    QuarterAdditive = 3,
};

struct GraphicsPipelineDesc {
    ByteSpan vertex_spirv{};
    ByteSpan fragment_spirv{};
    Str vertex_entry = "main";
    Str fragment_entry = "main";
    u32 vertex_stride = 0;
    Span<const VertexAttributeDesc> vertex_attributes{};
    TextureFormat color_format = TextureFormat::RGBA8Unorm;
    bool enable_blend = false;
    u32 num_fragment_samplers = 0;
    u32 num_vertex_uniform_buffers = 0;
    u32 num_fragment_uniform_buffers = 0;
    Str debug_name;
    BlendState blend_state = BlendState::Alpha;
    bool enable_depth_test = false;
    bool enable_depth_write = false;
    bool has_depth_target = false;
    TextureFormat depth_format = TextureFormat::D32Float;
};

struct SamplerDesc {
    bool linear = true;
    bool repeat = false;
};

struct Barrier {
    TextureHandle texture{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Common;
};

struct RenderPassDesc {
    core::StrView debug_name;
    Span<const TextureHandle> color_targets{};
    TextureHandle depth_target{};
    bool clear_color = false;
    Vec4 clear_value{0.0f, 0.0f, 0.0f, 1.0f};
    bool clear_depth = false;
    f32 clear_depth_value = 1.0f;
};

struct Viewport {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 0.0f;
    f32 height = 0.0f;
    f32 min_depth = 0.0f;
    f32 max_depth = 1.0f;
};

struct FrameStats {
    u32 pass_count = 0;
    u32 draw_calls = 0;
    u32 dispatch_calls = 0;
    u32 barrier_count = 0;
    u64 frame_hash = 0;
};

struct UploadStats {
    u64 buffer_uploads = 0;
    u64 texture_uploads = 0;
    u64 uploads_skipped_dedup = 0;
    u64 staging_submits = 0;
    u64 bytes_uploaded = 0;
};

struct PsoCacheEntry {
    u64 key_hash = 0;
    std::vector<byte> blob;
};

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
