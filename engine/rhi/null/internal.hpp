#pragma once

#include <engine/rhi/rhi.hpp>

#include "../draw.hpp"
#include "../resource_pool.hpp"

#include <ankerl/unordered_dense.h>
#include <vector>

namespace rhi {} // namespace rhi

namespace rhi::internal {

inline constexpr u32 kNullMaxFragmentSamplers = 8u;
inline constexpr u32 kNullMaxUniformSlots = 4u;
inline constexpr u32 kNullMaxUniformBytes = 64u;

struct BufferRecord {
    BufferDesc desc;
    std::vector<byte> data;
    u64 content_hash = 0;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    ResourceState state = ResourceState::Undefined;
    std::vector<byte> pixels;
    u64 content_hash = 0;
    bool has_content = false;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0;
    std::vector<byte> cache_blob;
    u32 vertex_stride = 0;
    bool is_compute = false;
};

struct SamplerRecord {
    SamplerDesc desc;
};

struct CommandListRecord {
    bool in_pass = false;
    bool in_compute_pass = false;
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
};

} // namespace rhi::internal

namespace rhi {

struct Device::Impl {
    DeviceCapabilities cached_caps{};
    internal::ResourcePool<internal::BufferRecord> buffers;
    internal::ResourcePool<internal::TextureRecord> textures;
    internal::ResourcePool<internal::PipelineRecord> pipelines;
    internal::ResourcePool<internal::SamplerRecord> samplers;
    internal::ResourcePool<internal::CommandListRecord> cmd_lists;
    bool ray_queries_supported = false;
    u64 async_fence_value = 0;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;
    bool upload_batch_active = false;
    u32 batch_pending_ops = 0;
    UploadStats upload_stats{};

    void RecordUploadSubmit() noexcept {
        if (upload_batch_active) {
            ++batch_pending_ops;
        } else {
            ++upload_stats.staging_submits;
        }
    }
};

} // namespace rhi
