// SDL_GPU pipeline/sampler creation and PSO cache.
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <limits>
#include <utility>
#include <vector>

namespace rhi {

using namespace internal;
using internal::FnvMixU64;

namespace {

[[nodiscard]] SDL_GPUVertexElementFormat ToSdlVertexFormat(VertexFormat fmt) noexcept {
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

constexpr u32 kSampleCount4 = 4u;

[[nodiscard]] SDL_GPUSampleCount ToSdlSampleCount(u32 sample_count) noexcept {
    return sample_count == kSampleCount4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
}

[[nodiscard]] bool SupportsGraphicsPipeline(const DeviceCapabilities& caps, const GraphicsPipelineDesc& desc) noexcept {
    return ValidGraphicsPipelineTargets(desc, caps.supports_msaa_4x) &&
           desc.num_fragment_samplers <= caps.max_fragment_samplers &&
           desc.num_vertex_uniform_buffers <= caps.max_vertex_uniform_slots &&
           desc.num_fragment_uniform_buffers <= caps.max_fragment_uniform_slots;
}

[[nodiscard]] SDL_GPUShader* CreateSdlShader(SDL_GPUDevice* gpu, const SelectedShaderBlob& blob, const Str& entry,
                                             SDL_GPUShaderStage stage, u32 num_samplers, u32 num_uniform_buffers) {
    if (blob.format == SDL_GPU_SHADERFORMAT_INVALID || blob.code.empty()) return nullptr;
    SDL_GPUShaderCreateInfo info{};
    info.code_size = blob.code.size();
    info.code = reinterpret_cast<const Uint8*>(blob.code.data());
    info.entrypoint = entry.empty() ? "main" : entry.c_str();
    info.format = blob.format;
    info.stage = stage;
    info.num_samplers = num_samplers;
    info.num_uniform_buffers = num_uniform_buffers;
    return SDL_CreateGPUShader(gpu, &info);
}

void FillBlendState(SDL_GPUColorTargetBlendState& bs, BlendState blend_state, TextureFormat color_format) noexcept {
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
    case BlendState::PremultipliedAlpha:
        // Overlay documents emit premultiplied colors: out = src + (1 - src_a) * dst.
        bs.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        bs.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        bs.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        bs.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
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
    if (color_format == TextureFormat::R11G11B10Float) {
        // R11G11B10_UFLOAT has no destination alpha channel.
        bs.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        bs.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    }
}

[[nodiscard]] u64 ComputeGraphicsShaderHash(const GraphicsPipelineDesc& desc, const SelectedShaderBlob& vs,
                                            const SelectedShaderBlob& fs) noexcept {
    constexpr u64 kDepthWriteBit = 4u;
    constexpr u32 kDepthFormatShift = 3u;
    u64 h = core::Fnv1a64(vs.code);
    FnvMixU64(h, core::Fnv1a64(fs.code));
    if (desc.depth_only) {
        FnvMixU64(h, 0u);
    } else if (!desc.color_targets.empty()) {
        FnvMixU64(h, static_cast<u64>(desc.color_targets.size()));
        for (const ColorTargetDesc& ct : desc.color_targets) {
            FnvMixU64(h, static_cast<u64>(ct.format));
            FnvMixU64(h, ct.enable_blend ? (static_cast<u64>(ct.blend_state) + 1u) : 0u);
        }
    } else {
        FnvMixU64(h, 1u);
        FnvMixU64(h, static_cast<u64>(desc.color_format));
        FnvMixU64(h, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    }
    FnvMixU64(h, (desc.has_depth_target ? 1u : 0u) | (desc.enable_depth_test ? 2u : 0u) |
                     (desc.enable_depth_write ? kDepthWriteBit : 0u) |
                     (static_cast<u64>(desc.depth_format) << kDepthFormatShift));
    FnvMixU64(h, desc.instance_stride);
    FnvMixU64(h, desc.sample_count);
    return h;
}

struct VertexLayoutStorage {
    std::array<SDL_GPUVertexBufferDescription, 2> vb_descs{};
    Uint32 vb_count = 0u;
    std::vector<SDL_GPUVertexAttribute> attrs{};
};

VertexLayoutStorage BuildVertexLayout(const GraphicsPipelineDesc& desc) {
    VertexLayoutStorage out{};
    if (desc.vertex_stride > 0u) {
        out.vb_descs[out.vb_count++] =
            SDL_GPUVertexBufferDescription{0u, desc.vertex_stride, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0u};
    }
    if (desc.instance_stride > 0u) {
        out.vb_descs[out.vb_count++] =
            SDL_GPUVertexBufferDescription{1u, desc.instance_stride, SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0u};
    }
    out.attrs.reserve(desc.vertex_attributes.size());
    for (const auto& a : desc.vertex_attributes) {
        out.attrs.push_back(SDL_GPUVertexAttribute{a.location, a.buffer_slot, ToSdlVertexFormat(a.format), a.offset});
    }
    return out;
}

struct ColorTargetLayout {
    std::array<SDL_GPUColorTargetDescription, kMaxColorTargets> descs{};
    std::array<TextureFormat, kMaxColorTargets> formats{};
    u32 count = 0u;

    void Add(TextureFormat format, bool enable_blend, BlendState blend_state) noexcept {
        descs[count].format = ToSdlTextureFormat(format);
        if (enable_blend) FillBlendState(descs[count].blend_state, blend_state, format);
        formats[count] = format;
        ++count;
    }
};

[[nodiscard]] ColorTargetLayout BuildColorTargetLayout(const GraphicsPipelineDesc& desc) noexcept {
    ColorTargetLayout out{};
    if (desc.depth_only) return out;
    if (desc.color_targets.empty()) {
        out.Add(desc.color_format, desc.enable_blend, desc.blend_state);
        return out;
    }
    for (const ColorTargetDesc& ct : desc.color_targets) out.Add(ct.format, ct.enable_blend, ct.blend_state);
    return out;
}

// Native APIs bypass depth writes whenever the depth test is off, so write-only depth (painter's-order
// receivers) runs the test with an always-pass compare.
[[nodiscard]] SDL_GPUDepthStencilState BuildDepthStencilState(const GraphicsPipelineDesc& desc) noexcept {
    SDL_GPUDepthStencilState state{};
    state.enable_depth_test = desc.enable_depth_test || desc.enable_depth_write;
    state.enable_depth_write = desc.enable_depth_write;
    state.compare_op = desc.enable_depth_test ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_ALWAYS;
    return state;
}

struct GraphicsShaderPair {
    SDL_GPUShader* vs = nullptr;
    SDL_GPUShader* fs = nullptr;
};

[[nodiscard]] bool CreateGraphicsShaderPair(SDL_GPUDevice* gpu, SDL_GPUShaderFormat supported_formats,
                                            const GraphicsPipelineDesc& desc, GraphicsShaderPair& out,
                                            u64& out_shader_hash) {
    const SelectedShaderBlob vs_blob =
        IntersectShaderFormat(supported_formats, desc.vertex_spirv, desc.vertex_dxil, desc.vertex_msl);
    const SelectedShaderBlob fs_blob =
        IntersectShaderFormat(supported_formats, desc.fragment_spirv, desc.fragment_dxil, desc.fragment_msl);
    out.vs = CreateSdlShader(gpu, vs_blob, desc.vertex_entry, SDL_GPU_SHADERSTAGE_VERTEX, 0u,
                             desc.num_vertex_uniform_buffers);
    if (out.vs == nullptr) return false;
    out.fs = CreateSdlShader(gpu, fs_blob, desc.fragment_entry, SDL_GPU_SHADERSTAGE_FRAGMENT,
                             desc.num_fragment_samplers, desc.num_fragment_uniform_buffers);
    if (out.fs == nullptr) {
        SDL_ReleaseGPUShader(gpu, out.vs);
        return false;
    }
    out_shader_hash = ComputeGraphicsShaderHash(desc, vs_blob, fs_blob);
    return true;
}

// Consumes both shaders: SDL keeps its own references inside the created pipeline.
[[nodiscard]] SDL_GPUGraphicsPipeline* CreateSdlGraphicsPipeline(SDL_GPUDevice* gpu, const GraphicsPipelineDesc& desc,
                                                                 GraphicsShaderPair shaders,
                                                                 const ColorTargetLayout& colors) {
    const VertexLayoutStorage layout = BuildVertexLayout(desc);
    SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
    pipe_info.vertex_shader = shaders.vs;
    pipe_info.fragment_shader = shaders.fs;
    if (layout.vb_count > 0u && !layout.attrs.empty()) {
        pipe_info.vertex_input_state.vertex_buffer_descriptions = layout.vb_descs.data();
        pipe_info.vertex_input_state.num_vertex_buffers = layout.vb_count;
        pipe_info.vertex_input_state.vertex_attributes = layout.attrs.data();
        pipe_info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(layout.attrs.size());
    }
    pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pipe_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    pipe_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    pipe_info.rasterizer_state.enable_depth_clip = true;
    pipe_info.multisample_state.sample_count = ToSdlSampleCount(desc.sample_count);
    pipe_info.target_info.color_target_descriptions = colors.count > 0u ? colors.descs.data() : nullptr;
    pipe_info.target_info.num_color_targets = colors.count;
    pipe_info.target_info.has_depth_stencil_target = desc.has_depth_target;
    if (desc.has_depth_target) pipe_info.target_info.depth_stencil_format = ToSdlTextureFormat(desc.depth_format);
    pipe_info.depth_stencil_state = BuildDepthStencilState(desc);
    SDL_GPUGraphicsPipeline* gpu_pipe = SDL_CreateGPUGraphicsPipeline(gpu, &pipe_info);
    SDL_ReleaseGPUShader(gpu, shaders.fs);
    SDL_ReleaseGPUShader(gpu, shaders.vs);
    return gpu_pipe;
}

} // namespace

u64 Device::ComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixU64(h, desc.shader_id.hash);
    FnvMixU64(h, desc.shader_hash);
    FnvMixU64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::CreatePipeline(const PipelineDesc& desc) {
    const u64 key = ComputePsoKey(desc, Backend());
    std::vector<byte> blob;
    if (const auto it = m_impl->pso_cache.find(key); it != m_impl->pso_cache.end()) {
        blob = it->second;
    } else {
        constexpr usize kBitsPerByte = 8u;
        constexpr u64 kByteMask = 0xFFu;
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * kBitsPerByte)) & kByteMask);
        }
        m_impl->pso_cache.emplace(key, blob);
    }

    const usize idx = m_impl->live_pipelines.size();
    const auto raw = m_impl->pipelines.Create(
        PipelineRecord{desc, key, std::move(blob), nullptr, nullptr, 0u, true, false, idx, false});
    const PipelineHandle h{raw.index, raw.generation};
    m_impl->live_pipelines.push_back(h);
    return h;
}

PipelineHandle Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    if (m_impl->gpu == nullptr || !SupportsGraphicsPipeline(m_impl->cached_caps, desc)) return PipelineHandle{};
    GraphicsShaderPair shaders{};
    u64 shader_hash = 0u;
    if (!CreateGraphicsShaderPair(m_impl->gpu, m_impl->supported_sdl_shader_formats, desc, shaders, shader_hash)) {
        return PipelineHandle{};
    }
    const ColorTargetLayout colors = BuildColorTargetLayout(desc);
    SDL_GPUGraphicsPipeline* gpu_pipe = CreateSdlGraphicsPipeline(m_impl->gpu, desc, shaders, colors);
    if (gpu_pipe == nullptr) return PipelineHandle{};

    PipelineDesc pd{core::StrID{desc.debug_name.empty() ? "graphics" : desc.debug_name}, shader_hash, desc.debug_name};
    const usize idx = m_impl->live_pipelines.size();
    const auto raw = m_impl->pipelines.Create(PipelineRecord{pd,
                                                             ComputePsoKey(pd, Backend()),
                                                             {},
                                                             gpu_pipe,
                                                             nullptr,
                                                             desc.vertex_stride,
                                                             false,
                                                             false,
                                                             idx,
                                                             desc.has_depth_target,
                                                             colors.count,
                                                             colors.formats,
                                                             desc.sample_count});
    const PipelineHandle h{raw.index, raw.generation};
    m_impl->live_pipelines.push_back(h);
    return h;
}

void Device::DestroyPipeline(PipelineHandle h) {
    DestroyTrackedResource(m_impl->gpu, m_impl->pipelines, m_impl->live_pipelines, h,
                           [](SDL_GPUDevice* gpu, PipelineRecord& rec) {
                               if (gpu != nullptr && rec.gpu_pipeline != nullptr) {
                                   SDL_ReleaseGPUGraphicsPipeline(gpu, rec.gpu_pipeline);
                                   rec.gpu_pipeline = nullptr;
                               }
                               if (gpu != nullptr && rec.gpu_compute_pipeline != nullptr) {
                                   SDL_ReleaseGPUComputePipeline(gpu, rec.gpu_compute_pipeline);
                                   rec.gpu_compute_pipeline = nullptr;
                               }
                           });
}

bool Device::Valid(PipelineHandle h) const noexcept {
    return m_impl->pipelines.Alive(internal::ResourcePool<PipelineRecord>::HandleType{h.index, h.generation});
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    const SamplerDesc resolved = ResolveSamplerDesc(desc, m_impl->anisotropy_supported);
    SDL_GPUSampler* gpu_sampler = nullptr;
    if (m_impl->gpu != nullptr) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = resolved.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mag_filter = resolved.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        info.mipmap_mode = resolved.linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        // A zero-initialized sampler clamps all minification to level zero.
        info.max_lod = static_cast<f32>(std::numeric_limits<u32>::digits - 1);
        const auto addr =
            resolved.repeat ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_u = addr;
        info.address_mode_v = addr;
        info.address_mode_w = addr;
        info.enable_anisotropy = resolved.enable_anisotropy;
        info.max_anisotropy = resolved.max_anisotropy;
        info.enable_compare = resolved.enable_compare;
        info.compare_op = resolved.enable_compare ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_INVALID;
        gpu_sampler = SDL_CreateGPUSampler(m_impl->gpu, &info);
    }
    if (gpu_sampler == nullptr) return {};
    const usize idx = m_impl->live_samplers.size();
    const auto raw = m_impl->samplers.Create(SamplerRecord{resolved, gpu_sampler, idx});
    const SamplerHandle h{raw.index, raw.generation};
    m_impl->live_samplers.push_back(h);
    return h;
}

void Device::DestroySampler(SamplerHandle h) {
    DestroyTrackedResource(m_impl->gpu, m_impl->samplers, m_impl->live_samplers, h,
                           [](SDL_GPUDevice* gpu, SamplerRecord& rec) {
                               if (gpu != nullptr && rec.gpu_sampler != nullptr) {
                                   SDL_ReleaseGPUSampler(gpu, rec.gpu_sampler);
                                   rec.gpu_sampler = nullptr;
                               }
                           });
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(internal::ResourcePool<SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    const auto* rec = m_impl->samplers.get(internal::ResourcePool<SamplerRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr) return std::nullopt;
    return rec->desc;
}

u32 Device::BindTextureBindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(m_impl->bindless_table.size());
    m_impl->bindless_table.push_back(h.Packed());
    return slot;
}

u32 Device::BindBufferBindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(m_impl->bindless_table.size());
    m_impl->bindless_table.push_back(h.Packed());
    return slot;
}

usize Device::BindlessSlotCount() const noexcept {
    return m_impl->bindless_table.size();
}

bool Device::LoadPsoCache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0u || entry.blob.empty()) return false;
    m_impl->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::ExportPsoCache(PipelineHandle pso) const {
    const auto* rec =
        m_impl->pipelines.get(internal::ResourcePool<PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace rhi
