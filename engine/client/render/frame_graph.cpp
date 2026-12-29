#include <engine/client/render/frame_graph.hpp>
#include <engine/core/profile.hpp>

#include <cstring>
#include <utility>

namespace client {

namespace {

constexpr u64 kTransientIdleEvictFrames = 4u;

[[nodiscard]] rhi::ResourceState StateForAccess(FGAccess access, rhi::TextureFormat fmt) noexcept {
    if (access == FGAccess::Read) return rhi::ResourceState::ShaderResource;
    if (rhi::IsDepthTextureFormat(fmt)) return rhi::ResourceState::DepthWrite;
    return rhi::ResourceState::RenderTarget;
}

struct TextureKey {
    u32 width = 1;
    u32 height = 1;
    u32 mip_levels = 1;
    rhi::TextureFormat format = rhi::TextureFormat::RGBA8Unorm;
    bool render_target = true;
    bool sampled = true;
    bool storage = false;
    bool storage_read = false;

    constexpr bool operator==(const TextureKey&) const noexcept = default;
};

[[nodiscard]] constexpr TextureKey MakeTextureKey(const rhi::TextureDesc& d) noexcept {
    return TextureKey{d.width, d.height, d.mip_levels, d.format, d.render_target, d.sampled, d.storage, d.storage_read};
}

[[nodiscard]] constexpr bool FormatsCompatible(const TextureKey& a, const TextureKey& b) noexcept {
    return a == b;
}

[[nodiscard]] u64 BytesPerPixel(rhi::TextureFormat fmt) noexcept {
    constexpr u64 kFourBytes = 4u;
    constexpr u64 kEightBytes = 8u;
    if (fmt == rhi::TextureFormat::R8Unorm) return 1u;
    if (fmt == rhi::TextureFormat::RGBA16Float) return kEightBytes;
    return kFourBytes;
}

[[nodiscard]] u64 EstimateTextureBytes(const TextureKey& desc) noexcept {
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

[[nodiscard]] StrView CloneString(core::VirtualArena& arena, StrView src) noexcept {
    if (src.empty()) return {};
    char* dst = arena.AllocNoZero<char>(src.size());
    if (dst == nullptr) return {};
    std::memcpy(dst, src.data(), src.size());
    return StrView{dst, src.size()};
}

struct LifetimeInterval {
    TextureKey key{};
    u32 first_pass = ~0u;
    u32 last_pass = 0;
    u32 physical_slot = ~0u;
};

struct ProducerEdge {
    u32 producer = 0;
    u32 next_edge = ~0u;
};

struct ProducerGraph {
    MutSpan<u32> head;
    MutSpan<ProducerEdge> edges;
    u32 edge_count = 0;
};

void RecordPassAccess(ProducerGraph& graph, MutSpan<u32> last_writer, u32 pass_idx, u32 num_res,
                      const FGResourceAccess& entry) noexcept {
    if (!entry.resource.Valid() || entry.resource.index >= num_res) return;
    const u32 res_idx = entry.resource.index;
    const bool reads = entry.access == FGAccess::Read || entry.access == FGAccess::ReadWrite;
    const u32 writer = last_writer[res_idx];
    if (reads && writer != ~0u && writer != pass_idx && graph.edge_count < graph.edges.size()) {
        const u32 edge_idx = graph.edge_count++;
        graph.edges[edge_idx] = ProducerEdge{writer, graph.head[pass_idx]};
        graph.head[pass_idx] = edge_idx;
    }
    if (entry.access == FGAccess::Write || entry.access == FGAccess::ReadWrite) {
        last_writer[res_idx] = pass_idx;
    }
}

[[nodiscard]] ProducerGraph BuildProducers(core::VirtualArena& scratch, Span<const FGPassDesc> passes, u32 num_res) {
    const u32 num_passes = static_cast<u32>(passes.size());
    ProducerGraph graph{};
    graph.head = scratch.AllocSpanNoZero<u32>(num_passes);
    for (u32& h : graph.head) h = ~0u;

    usize max_edges = 0u;
    for (const FGPassDesc& pass : passes) max_edges += pass.accesses.size();
    graph.edges = max_edges > 0u ? scratch.AllocSpanNoZero<ProducerEdge>(max_edges) : MutSpan<ProducerEdge>{};

    MutSpan<u32> last_writer = num_res > 0u ? scratch.AllocSpanNoZero<u32>(num_res) : MutSpan<u32>{};
    for (u32& w : last_writer) w = ~0u;

    for (u32 p = 0u; p < num_passes; ++p) {
        for (const FGResourceAccess& entry : passes[p].accesses) {
            RecordPassAccess(graph, last_writer, p, num_res, entry);
        }
    }
    return graph;
}

void CullDeadPasses(core::VirtualArena& scratch, Span<const FGPassDesc> passes, const ProducerGraph& producers,
                    std::vector<u32>& execution_order, u32& culled_passes) {
    const u32 num_passes = static_cast<u32>(passes.size());
    MutSpan<u8> alive = scratch.AllocSpan<u8>(num_passes);
    MutSpan<u32> queue = scratch.AllocSpanNoZero<u32>(num_passes);
    u32 q_head = 0u;
    u32 q_tail = 0u;

    for (u32 p = 0u; p < num_passes; ++p) {
        if (passes[p].side_effect) {
            alive[p] = 1u;
            queue[q_tail++] = p;
        }
    }
    while (q_head < q_tail) {
        const u32 cur = queue[q_head++];
        for (u32 e = producers.head[cur]; e != ~0u; e = producers.edges[e].next_edge) {
            const u32 prod = producers.edges[e].producer;
            if (alive[prod] == 0u) {
                alive[prod] = 1u;
                queue[q_tail++] = prod;
            }
        }
    }

    execution_order.clear();
    for (u32 p = 0u; p < num_passes; ++p) {
        if (alive[p] != 0u) {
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

[[nodiscard]] AliasTelemetry AssignPhysicalSlots(core::VirtualArena& scratch, MutSpan<LifetimeInterval> intervals) {
    struct PhysicalSlot {
        TextureKey key{};
        u32 free_after_pass = 0;
        u64 slot_bytes = 0u;
    };
    MutSpan<PhysicalSlot> slots =
        !intervals.empty() ? scratch.AllocSpanNoZero<PhysicalSlot>(intervals.size()) : MutSpan<PhysicalSlot>{};
    u32 slot_count = 0u;
    AliasTelemetry telemetry{};

    for (LifetimeInterval& iv : intervals) {
        if (iv.first_pass == ~0u) continue;
        const u64 res_bytes = EstimateTextureBytes(iv.key);
        telemetry.logical_bytes += res_bytes;

        u32 chosen_slot = ~0u;
        for (u32 s = 0u; s < slot_count; ++s) {
            if (slots[s].free_after_pass < iv.first_pass && FormatsCompatible(slots[s].key, iv.key)) {
                chosen_slot = s;
                slots[s].free_after_pass = iv.last_pass;
                ++telemetry.aliased_resources;
                break;
            }
        }
        if (chosen_slot == ~0u) {
            chosen_slot = slot_count++;
            slots[chosen_slot] = PhysicalSlot{iv.key, iv.last_pass, res_bytes};
        }
        iv.physical_slot = chosen_slot;
    }

    telemetry.physical_slots = slot_count;
    for (u32 s = 0u; s < slot_count; ++s) {
        telemetry.aliased_bytes += slots[s].slot_bytes;
    }
    telemetry.saved_bytes =
        telemetry.logical_bytes >= telemetry.aliased_bytes ? (telemetry.logical_bytes - telemetry.aliased_bytes) : 0u;
    return telemetry;
}

} // namespace

FGResourceHandle FrameGraph::CreateTexture(const rhi::TextureDesc& desc) {
    const u32 idx = static_cast<u32>(m_resources.size());
    m_resources.push_back(ResourceNode{desc, ~0u, 0u, ~0u, rhi::ResourceState::Undefined, rhi::ResourceState::Undefined,
                                       rhi::TextureHandle{}});
    m_is_compiled = false;
    return FGResourceHandle{idx};
}

FGResourceHandle FrameGraph::ImportTexture(rhi::TextureHandle external, const rhi::TextureDesc& desc,
                                           rhi::ResourceState initial_state) {
    const u32 idx = static_cast<u32>(m_resources.size());
    m_resources.push_back(ResourceNode{desc, ~0u, 0u, ~0u, initial_state, initial_state, external});
    m_is_compiled = false;
    return FGResourceHandle{idx};
}

void FrameGraph::AddPass(const FGPassDesc& pass) {
    core::VirtualArena& arena = ActiveArena();
    FGPassDesc stored{};
    stored.name = CloneString(arena, pass.name);
    if (!pass.accesses.empty()) {
        stored.accesses = arena.Clone(pass.accesses);
    }
    stored.side_effect = pass.side_effect;
    stored.execute = pass.execute;
    m_passes.push_back(stored);
    m_is_compiled = false;
}

void FrameGraph::AddPass(StrView name, std::initializer_list<FGResourceAccess> accesses, bool side_effect,
                         FGExecuteFn execute) {
    AddPass(FGPassDesc{name, Span<const FGResourceAccess>{accesses.begin(), accesses.size()}, side_effect, execute});
}

FGCompileResult FrameGraph::Compile() {
    m_compiled = FGCompileResult{};
    m_execution_order.clear();
    m_barriers.clear();

    const u32 num_res = static_cast<u32>(m_resources.size());
    if (m_passes.empty()) {
        m_is_compiled = true;
        return m_compiled;
    }

    const core::VirtualArena* conflict = &ActiveArena();
    core::ScratchGuard scratch_guard = core::AcquireScratch(Span<const core::VirtualArena*>{&conflict, 1u});
    core::VirtualArena& scratch = scratch_guard.Arena();

    const ProducerGraph producers = BuildProducers(scratch, m_passes, num_res);
    CullDeadPasses(scratch, m_passes, producers, m_execution_order, m_compiled.culled_passes);
    m_compiled.execution_order = Span<const u32>{m_execution_order.data(), m_execution_order.size()};

    for (ResourceNode& r : m_resources) {
        r.first_pass = ~0u;
        r.last_pass = 0;
        r.physical_slot = ~0u;
        r.tracked_state = r.initial_state;
    }

    for (u32 order_idx = 0u; order_idx < static_cast<u32>(m_execution_order.size()); ++order_idx) {
        const u32 p = m_execution_order[order_idx];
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

    MutSpan<LifetimeInterval> intervals =
        num_res > 0u ? scratch.AllocSpanNoZero<LifetimeInterval>(num_res) : MutSpan<LifetimeInterval>{};
    for (u32 r = 0u; r < num_res; ++r) {
        const u32 first = m_resources[r].imported_texture.Valid() ? ~0u : m_resources[r].first_pass;
        intervals[r] = LifetimeInterval{MakeTextureKey(m_resources[r].desc), first, m_resources[r].last_pass, ~0u};
    }
    const AliasTelemetry telemetry = AssignPhysicalSlots(scratch, intervals);
    m_compiled.total_passes = static_cast<u32>(m_passes.size());
    m_compiled.alive_passes = static_cast<u32>(m_execution_order.size());
    m_compiled.aliased_resources = telemetry.aliased_resources;
    m_compiled.physical_slots = telemetry.physical_slots;
    m_compiled.logical_bytes = telemetry.logical_bytes;
    m_compiled.aliased_bytes = telemetry.aliased_bytes;
    m_compiled.saved_bytes = telemetry.saved_bytes;
    for (u32 r = 0u; r < num_res; ++r) {
        m_resources[r].physical_slot = intervals[r].physical_slot;
    }

    m_is_compiled = true;
    return m_compiled;
}

void FrameGraph::AcquirePhysicalTextures(rhi::Device& device) {
    if (m_pool_device != &device) {
        m_transient_pool.clear();
        m_pool_device = &device;
    }
    ++m_execute_frame;

    u32 max_slots = 0u;
    for (const ResourceNode& r : m_resources) {
        if (r.physical_slot != ~0u && r.physical_slot + 1u > max_slots) {
            max_slots = r.physical_slot + 1u;
        }
    }
    m_physical_textures.assign(max_slots, rhi::TextureHandle{});

    for (const ResourceNode& r : m_resources) {
        if (r.physical_slot == ~0u || m_physical_textures[r.physical_slot].Valid()) continue;
        const TexturePoolKey key{r.desc.width,         r.desc.height,  r.desc.mip_levels, r.desc.format,
                                 r.desc.render_target, r.desc.sampled, r.desc.storage,    r.desc.storage_read};
        rhi::TextureHandle reused{};
        for (PooledTexture& entry : m_transient_pool) {
            if (!entry.in_use && entry.key == key && device.Valid(entry.handle)) {
                entry.in_use = true;
                entry.last_used_frame = m_execute_frame;
                reused = entry.handle;
                break;
            }
        }
        if (!reused.Valid()) {
            reused = device.CreateTexture(r.desc);
            if (reused.Valid()) {
                m_transient_pool.push_back(PooledTexture{key, reused, m_execute_frame, true});
            }
        }
        m_physical_textures[r.physical_slot] = reused;
    }
}

void FrameGraph::ReleaseSlotReservations(rhi::Device& device) noexcept {
    usize write_idx = 0u;
    for (usize i = 0u; i < m_transient_pool.size(); ++i) {
        PooledTexture& entry = m_transient_pool[i];
        entry.in_use = false;
        const bool invalid = !device.Valid(entry.handle);
        const bool stale = (m_execute_frame > entry.last_used_frame) &&
                           (m_execute_frame - entry.last_used_frame > kTransientIdleEvictFrames);
        if (invalid || stale) {
            if (!invalid) device.DestroyTexture(entry.handle);
            continue;
        }
        if (write_idx != i) {
            m_transient_pool[write_idx] = entry;
        }
        ++write_idx;
    }
    m_transient_pool.resize(write_idx);
    m_physical_textures.clear();
}

void FrameGraph::ExecuteInto(rhi::Device& device, rhi::CommandListHandle cmd) {
    ENGINE_PROFILE_ZONE_NAMED("frame_graph_execute");
    if (!m_is_compiled) {
        (void)Compile();
    }
    AcquirePhysicalTextures(device);
    for (const u32 p : m_execution_order) {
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
    ReleaseSlotReservations(device);
}

rhi::FrameStats FrameGraph::Execute(rhi::Device& device) {
    const rhi::CommandListHandle cmd = device.BeginCommandList();
    ExecuteInto(device, cmd);
    return device.Submit(cmd);
}

void FrameGraph::ReleaseTransientTextures(rhi::Device& device) noexcept {
    if (m_pool_device == &device) {
        for (const PooledTexture& entry : m_transient_pool) {
            if (device.Valid(entry.handle)) {
                device.DestroyTexture(entry.handle);
            }
        }
    }
    m_transient_pool.clear();
    m_pool_device = nullptr;
}

rhi::TextureHandle FrameGraph::PhysicalTexture(FGResourceHandle h) const noexcept {
    if (!h.Valid() || h.index >= m_resources.size()) return {};
    if (m_resources[h.index].imported_texture.Valid()) return m_resources[h.index].imported_texture;
    const u32 slot = m_resources[h.index].physical_slot;
    if (slot == ~0u || slot >= m_physical_textures.size()) return {};
    return m_physical_textures[slot];
}

void FrameGraph::Reset() {
    m_resources.clear();
    m_passes.clear();
    m_execution_order.clear();
    m_barriers.clear();
    m_physical_textures.clear();
    m_compiled = FGCompileResult{};
    m_is_compiled = false;
    if (m_bound_arena == nullptr) {
        m_owned_arena.Reset();
    }
}

} // namespace client
