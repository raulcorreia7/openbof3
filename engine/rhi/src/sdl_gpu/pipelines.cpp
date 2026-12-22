// SDL_GPU pipeline/sampler creation and PSO cache.
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <utility>
#include <vector>

namespace engine::rhi {

using namespace sdl_gpu_detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] SDL_GPUVertexElementFormat to_sdl_vertex_format(VertexFormat fmt) noexcept {
    switch (fmt) {
    case VertexFormat::Float2:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    case VertexFormat::Float3:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    case VertexFormat::Float4:
        return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    }
    return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
}

[[nodiscard]] bool supports_graphics_pipeline(const DeviceCapabilities& caps, const GraphicsPipelineDesc& desc) noexcept {
    return !desc.vertex_spirv.empty() && !desc.fragment_spirv.empty() &&
           desc.num_fragment_samplers <= caps.max_fragment_samplers &&
           desc.num_vertex_uniform_buffers <= caps.max_vertex_uniform_slots &&
           desc.num_fragment_uniform_buffers <= caps.max_fragment_uniform_slots;
}

[[nodiscard]] SDL_GPUShader* create_sdl_shader(SDL_GPUDevice* gpu, ByteSpan spirv, const Str& entry,
                                               SDL_GPUShaderStage stage, u32 num_samplers, u32 num_uniform_buffers) {
    SDL_GPUShaderCreateInfo info{};
    info.code_size = spirv.size();
    info.code = reinterpret_cast<const Uint8*>(spirv.data());
    info.entrypoint = entry.empty() ? "main" : entry.c_str();
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_samplers = num_samplers;
    info.num_uniform_buffers = num_uniform_buffers;
    return SDL_CreateGPUShader(gpu, &info);
}

void fill_blend_state(SDL_GPUColorTargetBlendState& bs, BlendState blend_state) noexcept {
    bs.enable_blend = true;
    bs.color_blend_op = SDL_GPU_BLENDOP_ADD;
    bs.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    bs.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    bs.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    switch (blend_state) {
    case BlendState::Alpha:
        bs.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        bs.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        bs.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        bs.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        bs.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        break;
    case BlendState::Subtractive:
        bs.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        bs.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        bs.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        bs.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        break;
    }
}

[[nodiscard]] u64 compute_graphics_shader_hash(const GraphicsPipelineDesc& desc) noexcept {
    u64 h = foundation::base::fnv1a64(desc.vertex_spirv);
    fnv_mix_u64(h, foundation::base::fnv1a64(desc.fragment_spirv));
    fnv_mix_u64(h, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    fnv_mix_u64(h, (desc.has_depth_target ? 1u : 0u) | (desc.enable_depth_test ? 2u : 0u) |
                       (desc.enable_depth_write ? 4u : 0u) | (static_cast<u64>(desc.depth_format) << 3u));
    return h;
}

} // namespace

u64 Device::compute_pso_key(const PipelineDesc& desc, RhiBackendKind backend_kind) noexcept {
    u64 h = foundation::base::fnv1a64_offset_basis;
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
            blob[i] = static_cast<byte>((key >> (i * 8u)) & 0xFFu);
        }
        impl_->pso_cache.emplace(key, blob);
    }

    const usize idx = impl_->live_pipelines.size();
    const auto raw = impl_->pipelines.create(PipelineRecord{desc, key, std::move(blob), nullptr, 0u, true, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

PipelineHandle Device::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    if (impl_->gpu == nullptr || !supports_graphics_pipeline(capabilities(), desc)) {
        return PipelineHandle{};
    }

    SDL_GPUShader* vs = create_sdl_shader(impl_->gpu, desc.vertex_spirv, desc.vertex_entry, SDL_GPU_SHADERSTAGE_VERTEX,
                                          0u, desc.num_vertex_uniform_buffers);
    if (vs == nullptr) return PipelineHandle{};

    SDL_GPUShader* fs = create_sdl_shader(impl_->gpu, desc.fragment_spirv, desc.fragment_entry,
                                          SDL_GPU_SHADERSTAGE_FRAGMENT, desc.num_fragment_samplers,
                                          desc.num_fragment_uniform_buffers);
    if (fs == nullptr) {
        SDL_ReleaseGPUShader(impl_->gpu, vs);
        return PipelineHandle{};
    }

    SDL_GPUVertexBufferDescription vb_desc{};
    vb_desc.slot = 0u;
    vb_desc.pitch = desc.vertex_stride;
    vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    vb_desc.instance_step_rate = 0u;

    std::vector<SDL_GPUVertexAttribute> attrs;
    attrs.reserve(desc.vertex_attributes.size());
    for (const auto& a : desc.vertex_attributes) {
        attrs.push_back(SDL_GPUVertexAttribute{a.location, a.buffer_slot, to_sdl_vertex_format(a.format), a.offset});
    }

    SDL_GPUColorTargetDescription color_target{};
    color_target.format = to_sdl_texture_format(desc.color_format);
    if (desc.enable_blend) {
        fill_blend_state(color_target.blend_state, desc.blend_state);
    }

    SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
    pipe_info.vertex_shader = vs;
    pipe_info.fragment_shader = fs;
    if (desc.vertex_stride > 0u && !attrs.empty()) {
        pipe_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        pipe_info.vertex_input_state.num_vertex_buffers = 1u;
        pipe_info.vertex_input_state.vertex_attributes = attrs.data();
        pipe_info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attrs.size());
    }
    pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pipe_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    pipe_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    pipe_info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    pipe_info.target_info.color_target_descriptions = &color_target;
    pipe_info.target_info.num_color_targets = 1u;
    pipe_info.target_info.has_depth_stencil_target = desc.has_depth_target;
    if (desc.has_depth_target) {
        pipe_info.target_info.depth_stencil_format = to_sdl_texture_format(desc.depth_format);
    }
    pipe_info.depth_stencil_state.enable_depth_test = desc.enable_depth_test;
    pipe_info.depth_stencil_state.enable_depth_write = desc.enable_depth_write;
    pipe_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;

    SDL_GPUGraphicsPipeline* gpu_pipe = SDL_CreateGPUGraphicsPipeline(impl_->gpu, &pipe_info);
    SDL_ReleaseGPUShader(impl_->gpu, fs);
    SDL_ReleaseGPUShader(impl_->gpu, vs);
    if (gpu_pipe == nullptr) return PipelineHandle{};

    PipelineDesc pd{};
    pd.shader_id = core::StrId{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = compute_graphics_shader_hash(desc);
    pd.debug_name = desc.debug_name;
    const u64 key = compute_pso_key(pd, backend());

    const usize idx = impl_->live_pipelines.size();
    const auto raw = impl_->pipelines.create(PipelineRecord{pd, key, {}, gpu_pipe, desc.vertex_stride, false, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

void Device::destroy_pipeline(PipelineHandle h) {
    const auto raw = core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->pipelines.get(raw)) {
        if (impl_->gpu != nullptr && rec->gpu_pipeline != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(impl_->gpu, rec->gpu_pipeline);
            rec->gpu_pipeline = nullptr;
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_pipelines.size()) {
            const PipelineHandle last = impl_->live_pipelines.back();
            impl_->live_pipelines[idx] = last;
            impl_->live_pipelines.pop_back();
            if (idx < impl_->live_pipelines.size()) {
                if (auto* moved = impl_->pipelines.get(
                        core::PoolArena<PipelineRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->pipelines.destroy(raw);
}

bool Device::valid(PipelineHandle h) const noexcept {
    return impl_->pipelines.alive(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

SamplerHandle Device::create_sampler(const SamplerDesc& desc) {
    SDL_GPUSampler* gpu_sampler = nullptr;
    if (impl_->gpu != nullptr) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = desc.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mag_filter = desc.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mipmap_mode = desc.linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        const auto addr = desc.repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_u = addr;
        info.address_mode_v = addr;
        info.address_mode_w = addr;
        gpu_sampler = SDL_CreateGPUSampler(impl_->gpu, &info);
    }
    if (gpu_sampler == nullptr) return {};
    const usize idx = impl_->live_samplers.size();
    const auto raw = impl_->samplers.create(SamplerRecord{desc, gpu_sampler, idx});
    const SamplerHandle h{raw.index, raw.generation};
    impl_->live_samplers.push_back(h);
    return h;
}

void Device::destroy_sampler(SamplerHandle h) {
    const auto raw = core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->samplers.get(raw)) {
        if (impl_->gpu != nullptr && rec->gpu_sampler != nullptr) {
            SDL_ReleaseGPUSampler(impl_->gpu, rec->gpu_sampler);
            rec->gpu_sampler = nullptr;
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_samplers.size()) {
            const SamplerHandle last = impl_->live_samplers.back();
            impl_->live_samplers[idx] = last;
            impl_->live_samplers.pop_back();
            if (idx < impl_->live_samplers.size()) {
                if (auto* moved =
                        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->samplers.destroy(raw);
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

bool Device::load_pso_cache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0u || entry.blob.empty()) return false;
    impl_->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::export_pso_cache(PipelineHandle pso) const {
    const auto* rec = impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace engine::rhi
