#include <engine/client/draw_batcher.hpp>

#include <algorithm>
#include <limits>

namespace client {

namespace {

[[nodiscard]] bool CanMergePackets(const DrawPacket& prev, const DrawPacket& curr) noexcept {
    if (prev.key != curr.key || prev.indexed != curr.indexed) return false;
    if (prev.indexed) {
        return prev.index_count == curr.index_count && prev.first_index == curr.first_index &&
               prev.vertex_offset == curr.vertex_offset;
    }
    return prev.vertex_count == curr.vertex_count;
}

[[nodiscard]] bool HasDrawableGeometry(const DrawPacket& packet) noexcept {
    return packet.indexed ? (packet.index_count > 0u) : (packet.vertex_count > 0u);
}

} // namespace

DrawBatcher::DrawBatcher(usize initial_capacity) {
    if (initial_capacity > 0u) {
        Reserve(initial_capacity);
    }
}

void DrawBatcher::Reserve(usize packet_capacity) {
    m_packets.reserve(packet_capacity);
    m_sort_indices.reserve(packet_capacity);
    m_instances.reserve(packet_capacity);
    m_batches.reserve(packet_capacity);
    m_indirect_commands.reserve(packet_capacity);
    m_indexed_indirect_commands.reserve(packet_capacity);
}

void DrawBatcher::BeginFrame() noexcept {
    m_packets.clear();
    m_sort_indices.clear();
    m_instances.clear();
    m_batches.clear();
    m_indirect_commands.clear();
    m_indexed_indirect_commands.clear();
    m_stats = {};
}

bool DrawBatcher::Submit(const DrawPacket& packet) {
    if (!HasDrawableGeometry(packet)) return false;
    if (m_packets.size() >= std::numeric_limits<u32>::max()) return false;
    m_packets.push_back(packet);
    return true;
}

DrawBatchStats DrawBatcher::Build(const rhi::DeviceCapabilities& caps) noexcept {
    m_sort_indices.clear();
    m_instances.clear();
    m_batches.clear();
    m_indirect_commands.clear();
    m_indexed_indirect_commands.clear();
    m_stats = {};
    m_stats.indirect_first_instance_supported = caps.supports_indirect_draw_first_instance;

    const usize count = m_packets.size();
    m_stats.submitted_packets = static_cast<u32>(count);
    if (count == 0u) return m_stats;

    for (usize i = 0u; i < count; ++i) {
        m_sort_indices.push_back(static_cast<u32>(i));
    }

    // Use std::ranges::sort with original index tie-break so ordering is stable with zero heap allocation.
    std::ranges::sort(m_sort_indices, [this](u32 lhs, u32 rhs) noexcept {
        const DrawPacketKey& a = m_packets[lhs].key;
        const DrawPacketKey& b = m_packets[rhs].key;
        if (a != b) return a < b;
        return lhs < rhs;
    });

    const u32* prev_index = nullptr;
    for (const u32 idx : m_sort_indices) {
        const DrawPacket& pkt = m_packets[idx];
        const u32 inst_offset = static_cast<u32>(m_instances.size());
        m_instances.push_back(PackedDrawInstance{pkt.transform, pkt.color, pkt.uv_rect});

        if (prev_index != nullptr && CanMergePackets(m_packets[*prev_index], pkt)) {
            ++m_batches.back().instance_count;
            ++m_stats.merged_packet_count;
        } else {
            m_batches.push_back(DrawBatch{
                pkt.key,
                inst_offset,
                1u,
                pkt.index_count,
                pkt.first_index,
                pkt.vertex_offset,
                pkt.vertex_count,
                pkt.indexed,
            });
            prev_index = &m_sort_indices[inst_offset];
        }
    }

    m_stats.batch_count = static_cast<u32>(m_batches.size());

    if (caps.supports_indirect_draw_first_instance) {
        for (const DrawBatch& batch : m_batches) {
            if (batch.indexed) {
                m_indexed_indirect_commands.push_back(DrawIndexedIndirectCommand{
                    batch.index_count,
                    batch.instance_count,
                    batch.first_index,
                    batch.vertex_offset,
                    batch.first_instance,
                });
            } else {
                m_indirect_commands.push_back(DrawIndirectCommand{
                    batch.vertex_count,
                    batch.instance_count,
                    0u,
                    batch.first_instance,
                });
            }
        }
        m_stats.indirect_command_count = static_cast<u32>(m_indirect_commands.size());
        m_stats.indexed_indirect_command_count = static_cast<u32>(m_indexed_indirect_commands.size());
    }

    return m_stats;
}

Span<const PackedDrawInstance> DrawBatcher::Instances() const noexcept {
    return m_instances;
}

Span<const DrawBatch> DrawBatcher::Batches() const noexcept {
    return m_batches;
}

Span<const DrawIndirectCommand> DrawBatcher::IndirectCommands() const noexcept {
    return m_indirect_commands;
}

Span<const DrawIndexedIndirectCommand> DrawBatcher::IndexedIndirectCommands() const noexcept {
    return m_indexed_indirect_commands;
}

const DrawBatchStats& DrawBatcher::Stats() const noexcept {
    return m_stats;
}

usize DrawBatcher::Capacity() const noexcept {
    return m_packets.capacity();
}

} // namespace client
