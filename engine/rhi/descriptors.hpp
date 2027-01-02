#pragma once

#include <engine/core/math/vector.hpp>
#include <engine/rhi/types.hpp>

#include <vector>

namespace rhi {

using core::Vec4;

inline constexpr u32 kMaxColorTargets = 4u;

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
    bool storage = false;
    // SDL_GPU forbids combining sampled with compute storage read; keep mutually exclusive.
    bool storage_read = false;
    u32 sample_count = 1u;
};

struct TextureRegionUpload {
    u32 dst_x = 0;
    u32 dst_y = 0;
    u32 width = 0;
    u32 height = 0;
    u32 mip_level = 0;
};

struct PipelineDesc {
    StrID shader_id{};
    u64 shader_hash = 0;
    Str debug_name;
};

struct VertexAttributeDesc {
    u32 location = 0;
    u32 buffer_slot = 0;
    VertexFormat format = VertexFormat::Float2;
    u32 offset = 0;
    bool instanced = false;
};

struct ColorTargetDesc {
    TextureFormat format = TextureFormat::RGBA8Unorm;
    bool enable_blend = false;
    BlendState blend_state = BlendState::Alpha;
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
    u32 instance_stride = 0;
    ByteSpan vertex_dxil{};
    ByteSpan fragment_dxil{};
    ByteSpan vertex_msl{};
    ByteSpan fragment_msl{};
    Span<const ColorTargetDesc> color_targets{};
    u32 sample_count = 1u;
    bool depth_only = false;
};

struct SamplerDesc {
    bool linear = true;
    bool repeat = false;
    bool enable_anisotropy = false;
    f32 max_anisotropy = 1.0f;
    bool enable_compare = false;
};

struct ComputePipelineDesc {
    ByteSpan spirv{};
    Str entry = "main";
    u32 num_samplers = 0;
    u32 num_readonly_storage_textures = 0;
    u32 num_readonly_storage_buffers = 0;
    u32 num_readwrite_storage_textures = 0;
    u32 num_readwrite_storage_buffers = 0;
    u32 num_uniform_buffers = 0;
    u32 threadcount_x = 1;
    u32 threadcount_y = 1;
    u32 threadcount_z = 1;
    Str debug_name;
    ByteSpan dxil{};
    ByteSpan msl{};
};

struct StorageTextureBinding {
    TextureHandle texture{};
    u32 mip_level = 0;
    u32 layer = 0;
    bool cycle = false;
};

struct StorageBufferBinding {
    BufferHandle buffer{};
    bool cycle = false;
};

struct ComputePassDesc {
    core::StrView debug_name;
    QueueKind queue = QueueKind::Graphics;
    Span<const StorageTextureBinding> storage_textures{};
    Span<const StorageBufferBinding> storage_buffers{};
};

struct Barrier {
    TextureHandle texture{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Common;
};

struct ColorAttachmentDesc {
    TextureHandle texture{};
    LoadOp load_op = LoadOp::Load;
    StoreOp store_op = StoreOp::Store;
    Vec4 clear_value{0.0f, 0.0f, 0.0f, 1.0f};
    bool cycle = false;
};

struct DepthAttachmentDesc {
    TextureHandle texture{};
    LoadOp load_op = LoadOp::Load;
    StoreOp store_op = StoreOp::DontCare;
    f32 clear_depth = 1.0f;
    bool cycle = false;
};

struct RenderPassDesc {
    core::StrView debug_name;
    Span<const TextureHandle> color_targets{};
    TextureHandle depth_target{};
    bool clear_color = false;
    Vec4 clear_value{0.0f, 0.0f, 0.0f, 1.0f};
    bool clear_depth = false;
    f32 clear_depth_value = 1.0f;
    Span<const ColorAttachmentDesc> color_attachments{};
    Opt<DepthAttachmentDesc> depth_attachment{};
};

struct PsoCacheEntry {
    u64 key_hash = 0;
    std::vector<byte> blob;
};

} // namespace rhi
