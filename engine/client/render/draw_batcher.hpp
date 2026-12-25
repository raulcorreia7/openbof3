#pragma once

#include <engine/core/math.hpp>
#include <engine/rhi/types.hpp>

#include <compare>
#include <vector>

namespace client {

using core::i32;
using core::Mat4;
using core::Span;
using core::u32;
using core::u64;
using core::usize;
using core::Vec4;

struct DrawPacketKey {
    u64 pipeline_id = 0;
    u64 material_id = 0;
    u64 atlas_id = 0;
    u32 depth_bucket = 0;

    [[nodiscard]] constexpr bool operator==(const DrawPacketKey& other) const noexcept = default;
    [[nodiscard]] constexpr auto operator<=>(const DrawPacketKey& other) const noexcept = default;
};

struct DrawPacket {
    DrawPacketKey key{};
    u32 index_count = 0;
    u32 first_index = 0;
    i32 vertex_offset = 0;
    u32 vertex_count = 0;
    bool indexed = true;
    Mat4 transform{1.0f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec4 uv_rect{0.0f, 0.0f, 1.0f, 1.0f};
};

struct PackedDrawInstance {
    Mat4 transform{1.0f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec4 uv_rect{0.0f, 0.0f, 1.0f, 1.0f};
};

struct DrawBatch {
    DrawPacketKey key{};
    u32 first_instance = 0;
    u32 instance_count = 0;
    u32 index_count = 0;
    u32 first_index = 0;
    i32 vertex_offset = 0;
    u32 vertex_count = 0;
    bool indexed = true;
};

// Matches SDL_GPUIndirectDrawCommand / VkDrawIndirectCommand layout (16 bytes).
struct DrawIndirectCommand {
    u32 vertex_count = 0;
    u32 instance_count = 0;
    u32 first_vertex = 0;
    u32 first_instance = 0;
};

// Matches SDL_GPUIndexedIndirectDrawCommand / VkDrawIndexedIndirectCommand layout (20 bytes).
struct DrawIndexedIndirectCommand {
    u32 index_count = 0;
    u32 instance_count = 0;
    u32 first_index = 0;
    i32 vertex_offset = 0;
    u32 first_instance = 0;
};

struct DrawBatchStats {
    u32 submitted_packets = 0;
    u32 batch_count = 0;
    u32 merged_packet_count = 0;
    u32 indirect_command_count = 0;
    u32 indexed_indirect_command_count = 0;
    bool indirect_first_instance_supported = false;
};

// Sorts submitted draw packets by (pipeline_id, material_id, atlas_id, depth_bucket),
// packs contiguous per-instance payloads, merges compatible adjacent packets into
// instanced batches, and emits indirect draw commands when supported by device caps.
class DrawBatcher {
public:
    explicit DrawBatcher(usize initial_capacity = 0);

    void Reserve(usize packet_capacity);
    void BeginFrame() noexcept;
    bool Submit(const DrawPacket& packet);
    DrawBatchStats Build(const rhi::DeviceCapabilities& caps) noexcept;

    [[nodiscard]] Span<const PackedDrawInstance> Instances() const noexcept;
    [[nodiscard]] Span<const DrawBatch> Batches() const noexcept;
    [[nodiscard]] Span<const DrawIndirectCommand> IndirectCommands() const noexcept;
    [[nodiscard]] Span<const DrawIndexedIndirectCommand> IndexedIndirectCommands() const noexcept;
    [[nodiscard]] const DrawBatchStats& Stats() const noexcept;
    [[nodiscard]] usize Capacity() const noexcept;

private:
    std::vector<DrawPacket> m_packets;
    std::vector<u32> m_sort_indices;
    std::vector<PackedDrawInstance> m_instances;
    std::vector<DrawBatch> m_batches;
    std::vector<DrawIndirectCommand> m_indirect_commands;
    std::vector<DrawIndexedIndirectCommand> m_indexed_indirect_commands;
    DrawBatchStats m_stats{};
};

} // namespace client
