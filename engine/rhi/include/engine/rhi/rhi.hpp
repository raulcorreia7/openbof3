#pragma once

// Non-virtual link-seam Render Hardware Interface (RHI).
// Backend is selected at link time (null | vulkan | dx12).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <memory>
#include <vector>

namespace engine::rhi {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;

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

enum class RhiBackendKind : u8 {
    Null = 0,
    Vulkan,
    Dx12,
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
    D32Float,
    R32Uint,
};

struct BufferDesc {
    u64 size = 0;
    u32 stride = 0;
    Str debug_name;
};

struct TextureDesc {
    u32 width = 1;
    u32 height = 1;
    u32 mip_levels = 1;
    TextureFormat format = TextureFormat::RGBA8Unorm;
    Str debug_name;
};

struct PipelineDesc {
    StrId shader_id{};
    u64 shader_hash = 0;
    Str debug_name;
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
};

struct FrameStats {
    u32 pass_count = 0;
    u32 draw_calls = 0;
    u32 dispatch_calls = 0;
    u32 barrier_count = 0;
    u64 frame_hash = 0;
};

struct PsoCacheEntry {
    u64 key_hash = 0;
    std::vector<byte> blob;
};

// Non-virtual link-seam GPU device (uncapped dynamic resource pools & bindless descriptor table).
// NOTE: RhiBackendKind::Null is a deterministic headless CI test seam ONLY (never Vulkan/DX12/RTX hardware).
class Device {
public:
    Device();
    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] static RhiBackendKind backend() noexcept;
    [[nodiscard]] bool supports_ray_queries() const noexcept;
    void set_ray_query_support(bool supported) noexcept;

    [[nodiscard]] BufferHandle create_buffer(const BufferDesc& desc);
    void destroy_buffer(BufferHandle h);
    [[nodiscard]] bool valid(BufferHandle h) const noexcept;

    [[nodiscard]] TextureHandle create_texture(const TextureDesc& desc);
    void destroy_texture(TextureHandle h);
    [[nodiscard]] bool valid(TextureHandle h) const noexcept;
    [[nodiscard]] ResourceState texture_state(TextureHandle h) const noexcept;

    [[nodiscard]] PipelineHandle create_pipeline(const PipelineDesc& desc);
    void destroy_pipeline(PipelineHandle h);
    [[nodiscard]] bool valid(PipelineHandle h) const noexcept;

    [[nodiscard]] SamplerHandle create_sampler(const SamplerDesc& desc);
    void destroy_sampler(SamplerHandle h);
    [[nodiscard]] bool valid(SamplerHandle h) const noexcept;

    // Uncapped dynamic bindless descriptor table
    [[nodiscard]] u32 bind_texture_bindless(TextureHandle h);
    [[nodiscard]] u32 bind_buffer_bindless(BufferHandle h);
    [[nodiscard]] usize bindless_slot_count() const noexcept;

    // Command list recording & submission
    [[nodiscard]] CommandListHandle begin_command_list();
    void cmd_barrier(CommandListHandle cmd, const Barrier& barrier);
    void cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc);
    void cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso);
    void cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count = 1);
    void cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z);
    void cmd_end_pass(CommandListHandle cmd);
    [[nodiscard]] FrameStats submit(CommandListHandle cmd);

    // PSO disk cache key/blob interface
    [[nodiscard]] static u64 compute_pso_key(const PipelineDesc& desc, RhiBackendKind backend) noexcept;
    bool load_pso_cache(const PsoCacheEntry& entry);
    [[nodiscard]] Opt<PsoCacheEntry> export_pso_cache(PipelineHandle pso) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::rhi
