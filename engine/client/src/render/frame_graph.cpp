#include <engine/base/profile.hpp>
#include <engine/client/frame_graph.hpp>

#include <queue>
#include <utility>
#include <vector>

namespace client {

namespace {

[[nodiscard]] rhi::ResourceState StateForAccess(FGAccess access, rhi::TextureFormat fmt) noexcept {
    if (access == FGAccess::Read) return rhi::ResourceState::ShaderResource;
    if (fmt == rhi::TextureFormat::D32Float) return rhi::ResourceState::DepthWrite;
    return rhi::ResourceState::RenderTarget;
}

[[nodiscard]] bool FormatsCompatible(const rhi::TextureDesc& a, const rhi::TextureDesc& b) noexcept {
    return a.width == b.width && a.height == b.height && a.format == b.format && a.mip_levels == b.mip_levels;
}

[[nodiscard]] u64 BytesPerPixel(rhi::TextureFormat fmt) noexcept {
    constexpr u64 kFourBytes = 4u;
    constexpr u64 kEightBytes = 8u;
    if (fmt == rhi::TextureFormat::R8Unorm) return 1u;
    if (fmt == rhi::TextureFormat::RGBA16Float) return kEightBytes;
    return kFourBytes;
}

[[nodiscard]] u64 EstimateTextureBytes(const rhi::TextureDesc& desc) noexcept {
    const u64 bpp = BytesPerPixel(desc.format);
    const u32 mips = desc.mip_levels > 0u ? desc.mip_levels : 1u;
    u64 w = desc.width;
    u64 h = desc.height;
    u64 total = 0u;
    for (u32 m = 0u; m < mips; ++m) {
        total += w * h * bpp;
        w = w > 1u ? (w / 2u) : 1u;
        h = h > 1u ? (h / 2u) : 1u;
    }
    return total;
}

struct LifetimeInterval {
    rhi::TextureDesc desc{};
    u32 first_pass = ~0u;
    u32 last_pass = 0;
    u32 physical_slot = ~0u;
};

[[nodiscard]] std::vector<std::vector<u32>> BuildProducers(const std::vector<FGPassDesc>& passes, u32 num_res) {
    const u32 num_passes = static_cast<u32>(passes.size());
    std::vector<std::vector<u32>> producers(num_passes);
    std::vector<u32> last_writer(num_res, ~0u);

    for (u32 p = 0; p < num_passes; ++p) {
        for (const auto& [res, access] : passes[p].accesses) {
            if (!res.Valid() || res.index >= num_res) continue;
            const bool reads = access == FGAccess::Read || access == FGAccess::ReadWrite;
            if (reads && last_writer[res.index] != ~0u && last_writer[res.index] != p) {
                producers[p].push_back(last_writer[res.index]);
            }
            if (access == FGAccess::Write || access == FGAccess::ReadWrite) {
                last_writer[res.index] = p;
            }
        }
    }
    return producers;
}

void CullDeadPasses(const std::vector<FGPassDesc>& passes, const std::vector<std::vector<u32>>& producers,
                    std::vector<u32>& execution_order, u32& culled_passes) {
    const u32 num_passes = static_cast<u32>(passes.size());
    std::vector<bool> alive(num_passes, false);
    std::queue<u32> q;
    for (u32 p = 0; p < num_passes; ++p) {
        if (passes[p].side_effect) {
            alive[p] = true;
            q.push(p);
        }
    }
    while (!q.empty()) {
        const u32 cur = q.front();
        q.pop();
        for (const u32 prod : producers[cur]) {
            if (!alive[prod]) {
                alive[prod] = true;
                q.push(prod);
            }
        }
    }

    for (u32 p = 0; p < num_passes; ++p) {
        if (alive[p]) {
            execution_order.push_back(p);
        } else {
            ++culled_passes;
        }
    }
}

struct AliasTelemetry {
    u32 aliased_resources = 0u;
    u32 physical_slots = 0u;
    u64 logical_bytes = 0u;
    u64 aliased_bytes = 0u;
    u64 saved_bytes = 0u;
};

[[nodiscard]] AliasTelemetry AssignPhysicalSlots(std::vector<LifetimeInterval>& intervals) {
    struct PhysicalSlot {
        rhi::TextureDesc desc;
        u32 free_after_pass = 0;
        u64 slot_bytes = 0u;
    };
    std::vector<PhysicalSlot> slots;
    AliasTelemetry telemetry{};

    for (LifetimeInterval& iv : intervals) {
        if (iv.first_pass == ~0u) continue; // unused resource
        const u64 res_bytes = EstimateTextureBytes(iv.desc);
        telemetry.logical_bytes += res_bytes;

        u32 chosen_slot = ~0u;
        for (u32 s = 0; s < static_cast<u32>(slots.size()); ++s) {
            if (slots[s].free_after_pass < iv.first_pass && FormatsCompatible(slots[s].desc, iv.desc)) {
                chosen_slot = s;
                slots[s].free_after_pass = iv.last_pass;
                ++telemetry.aliased_resources;
                break;
            }
        }
        if (chosen_slot == ~0u) {
            chosen_slot = static_cast<u32>(slots.size());
            slots.push_back(PhysicalSlot{iv.desc, iv.last_pass, res_bytes});
        }
        iv.physical_slot = chosen_slot;
    }

    telemetry.physical_slots = static_cast<u32>(slots.size());
    for (const PhysicalSlot& slot : slots) {
        telemetry.aliased_bytes += slot.slot_bytes;
    }
    telemetry.saved_bytes =
        telemetry.logical_bytes >= telemetry.aliased_bytes ? (telemetry.logical_bytes - telemetry.aliased_bytes) : 0u;
    return telemetry;
}

} // namespace

FGResourceHandle FrameGraph::CreateTexture(const rhi::TextureDesc& desc) {
    const u32 idx = static_cast<u32>(m_resources.size());
    m_resources.push_back(ResourceNode{desc, ~0u, 0u, ~0u, rhi::ResourceState::Undefined});
    m_is_compiled = false;
    return FGResourceHandle{idx};
}

void FrameGraph::AddPass(FGPassDesc pass) {
    m_passes.push_back(std::move(pass));
    m_is_compiled = false;
}

FGCompileResult FrameGraph::Compile() {
    m_compiled = FGCompileResult{};
    m_barriers.clear();

    const u32 num_res = static_cast<u32>(m_resources.size());
    if (m_passes.empty()) {
        m_is_compiled = true;
        return m_compiled;
    }

    // 1. Track latest writer for each resource to build producer -> consumer dependency edges.
    const auto producers = BuildProducers(m_passes, num_res);

    // 2. Dead-pass culling via backward reachability from side-effect passes.
    CullDeadPasses(m_passes, producers, m_compiled.execution_order, m_compiled.culled_passes);

    // 3. Compute resource lifetimes [first_pass, last_pass] and derive automatic barriers.
    for (ResourceNode& r : m_resources) {
        r.first_pass = ~0u;
        r.last_pass = 0;
        r.physical_slot = ~0u;
        r.tracked_state = rhi::ResourceState::Undefined;
    }

    for (u32 order_idx = 0; order_idx < static_cast<u32>(m_compiled.execution_order.size()); ++order_idx) {
        const u32 p = m_compiled.execution_order[order_idx];
        for (const auto& [res, access] : m_passes[p].accesses) {
            if (!res.Valid() || res.index >= num_res) continue;
            ResourceNode& node = m_resources[res.index];
            if (node.first_pass == ~0u) node.first_pass = order_idx;
            node.last_pass = order_idx;

            const rhi::ResourceState target_state = StateForAccess(access, node.desc.format);
            if (node.tracked_state != target_state) {
                m_barriers.push_back(PassBarrier{p, res.index, node.tracked_state, target_state});
                node.tracked_state = target_state;
                ++m_compiled.derived_barriers;
            }
        }
    }

    // 4. Lifetime interval aliasing for non-overlapping transient textures with matching descriptors.
    std::vector<LifetimeInterval> intervals;
    intervals.reserve(num_res);
    for (const ResourceNode& node : m_resources) {
        intervals.push_back(LifetimeInterval{node.desc, node.first_pass, node.last_pass, ~0u});
    }
    const AliasTelemetry telemetry = AssignPhysicalSlots(intervals);
    m_compiled.total_passes = static_cast<u32>(m_passes.size());
    m_compiled.alive_passes = static_cast<u32>(m_compiled.execution_order.size());
    m_compiled.aliased_resources = telemetry.aliased_resources;
    m_compiled.physical_slots = telemetry.physical_slots;
    m_compiled.logical_bytes = telemetry.logical_bytes;
    m_compiled.aliased_bytes = telemetry.aliased_bytes;
    m_compiled.saved_bytes = telemetry.saved_bytes;
    for (u32 r = 0; r < num_res; ++r) {
        m_resources[r].physical_slot = intervals[r].physical_slot;
    }

    m_is_compiled = true;
    return m_compiled;
}

rhi::FrameStats FrameGraph::Execute(rhi::Device& device) {
    ENGINE_PROFILE_ZONE_NAMED("frame_graph_execute");
    if (!m_is_compiled) {
        (void)Compile();
    }

    // Allocate physical RHI textures for aliased slots.
    u32 max_slots = 0;
    for (const ResourceNode& r : m_resources) {
        if (r.physical_slot != ~0u && r.physical_slot + 1u > max_slots) {
            max_slots = r.physical_slot + 1u;
        }
    }

    m_physical_textures.assign(max_slots, rhi::TextureHandle{});
    for (const ResourceNode& r : m_resources) {
        if (r.physical_slot != ~0u && !m_physical_textures[r.physical_slot].Valid()) {
            m_physical_textures[r.physical_slot] = device.CreateTexture(r.desc);
        }
    }

    const rhi::CommandListHandle cmd = device.BeginCommandList();

    for (const u32 p : m_compiled.execution_order) {
        for (const PassBarrier& b : m_barriers) {
            if (b.pass_idx == p) {
                const rhi::TextureHandle phys = PhysicalTexture(FGResourceHandle{b.resource_idx});
                if (phys.Valid()) {
                    device.CmdBarrier(cmd, rhi::Barrier{phys, b.before, b.after});
                }
            }
        }

        if (m_passes[p].execute) {
            m_passes[p].execute(device, cmd);
        }
    }

    rhi::FrameStats stats = device.Submit(cmd);

    // Release transient physical textures.
    for (const rhi::TextureHandle h : m_physical_textures) {
        if (h.Valid()) device.DestroyTexture(h);
    }
    m_physical_textures.clear();

    return stats;
}

rhi::TextureHandle FrameGraph::PhysicalTexture(FGResourceHandle h) const noexcept {
    if (!h.Valid() || h.index >= m_resources.size()) return {};
    const u32 slot = m_resources[h.index].physical_slot;
    if (slot == ~0u || slot >= m_physical_textures.size()) return {};
    return m_physical_textures[slot];
}

void FrameGraph::Reset() {
    m_resources.clear();
    m_passes.clear();
    m_barriers.clear();
    m_physical_textures.clear();
    m_compiled = FGCompileResult{};
    m_is_compiled = false;
}

} // namespace client
