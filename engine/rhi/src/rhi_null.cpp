// Deterministic headless CI test seam ONLY (OPENBOF3_RHI_BACKEND=null).
// Does NOT execute Vulkan/DX12/RTX hardware GPU work.
#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>

#include <unordered_map>

namespace engine::rhi {

namespace {

constexpr void fnv_mix_u64(u64& h, u64 v) noexcept {
    for (u32 i = 0; i < 8u; ++i) {
        h ^= static_cast<u8>((v >> (i * 8u)) & 0xFFu);
        h *= 1099511628211ULL;
    }
}

struct BufferRecord {
    BufferDesc desc;
};

struct TextureRecord {
    TextureDesc desc;
    ResourceState state = ResourceState::Undefined;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0;
    std::vector<byte> cache_blob;
};

struct SamplerRecord {
    SamplerDesc desc;
};

struct CommandListRecord {
    bool in_pass = false;
    PipelineHandle bound_pipeline{};
    FrameStats stats{};
};

} // namespace

struct Device::Impl {
    core::PoolArena<BufferRecord> buffers;
    core::PoolArena<TextureRecord> textures;
    core::PoolArena<PipelineRecord> pipelines;
    core::PoolArena<SamplerRecord> samplers;
    core::PoolArena<CommandListRecord> cmd_lists;
    bool ray_queries_supported = false;

    std::vector<u64> bindless_table;
    std::unordered_map<u64, std::vector<byte>> pso_cache;
};

Device::Device() : impl_(std::make_unique<Impl>()) {}

Device::~Device() = default;

RhiBackendKind Device::backend() noexcept {
    return RhiBackendKind::Null;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    const auto raw = impl_->buffers.create(BufferRecord{desc});
    return BufferHandle{raw.index, raw.generation};
}

void Device::destroy_buffer(BufferHandle h) {
    (void)impl_->buffers.destroy(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    const auto raw = impl_->textures.create(TextureRecord{desc, ResourceState::Undefined});
    return TextureHandle{raw.index, raw.generation};
}

void Device::destroy_texture(TextureHandle h) {
    (void)impl_->textures.destroy(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

u64 Device::compute_pso_key(const PipelineDesc& desc, RhiBackendKind backend_kind) noexcept {
    u64 h = 14695981039346656037ULL;
    fnv_mix_u64(h, desc.shader_id.hash);
    fnv_mix_u64(h, desc.shader_hash);
    fnv_mix_u64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::create_pipeline(const PipelineDesc& desc) {
    const u64 key = compute_pso_key(desc, backend());
    std::vector<byte> blob;
    if (const auto it = impl_->pso_cache.find(key); it != impl_->pso_cache.end()) {
        blob = it->second;
    } else {
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * 8)) & 0xFFu);
        }
        impl_->pso_cache.emplace(key, blob);
    }

    const auto raw = impl_->pipelines.create(PipelineRecord{desc, key, std::move(blob)});
    return PipelineHandle{raw.index, raw.generation};
}

void Device::destroy_pipeline(PipelineHandle h) {
    (void)impl_->pipelines.destroy(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(PipelineHandle h) const noexcept {
    return impl_->pipelines.alive(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

SamplerHandle Device::create_sampler(const SamplerDesc& desc) {
    const auto raw = impl_->samplers.create(SamplerRecord{desc});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::destroy_sampler(SamplerHandle h) {
    (void)impl_->samplers.destroy(core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(SamplerHandle h) const noexcept {
    return impl_->samplers.alive(core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation});
}

u32 Device::bind_texture_bindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

u32 Device::bind_buffer_bindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

usize Device::bindless_slot_count() const noexcept {
    return impl_->bindless_table.size();
}

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = 14695981039346656037ULL;
    const auto raw = impl_->cmd_lists.create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

void Device::cmd_barrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (auto* tex = impl_->textures.get(
            core::PoolArena<TextureRecord>::HandleType{barrier.texture.index, barrier.texture.generation})) {
        tex->state = barrier.after;
    }
    ++cl->stats.barrier_count;
    fnv_mix_u64(cl->stats.frame_hash, 0xB1u);
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.before));
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.after));
}

void Device::cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = true;
    ++cl->stats.pass_count;
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));
}

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
    }
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
}

void Device::cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    fnv_mix_u64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << 21u) ^ (u64{group_z} << 42u));
}

void Device::cmd_end_pass(CommandListHandle cmd) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        out = cl->stats;
    }
    (void)impl_->cmd_lists.destroy(h);
    return out;
}

bool Device::load_pso_cache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0 || entry.blob.empty()) return false;
    impl_->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::export_pso_cache(PipelineHandle pso) const {
    const auto* rec = impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace engine::rhi
