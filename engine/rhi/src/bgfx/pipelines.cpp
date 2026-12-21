// bgfx pipeline/sampler creation, shader container packing, and PSO cache.
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>
#include <vector>

namespace engine::rhi {

using namespace bgfx_detail;
using detail::fnv_mix_u64;

namespace {

constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u8 kBgfxShaderBinVersion = 14u;
constexpr u8 kSpirvBindShift = 2u;
constexpr u8 kTexCompFloat = 0x00u;
constexpr u8 kTexDim2D = 0x02u;

constexpr u32 make_fourcc(char a, char b, char c, u8 d) noexcept {
    return u32{static_cast<u8>(a)} | (u32{static_cast<u8>(b)} << 8u) | (u32{static_cast<u8>(c)} << 16u) |
           (u32{d} << 24u);
}

constexpr u32 kMagicVsh = make_fourcc('V', 'S', 'H', kBgfxShaderBinVersion);
constexpr u32 kMagicFsh = make_fourcc('F', 'S', 'H', kBgfxShaderBinVersion);

template <typename T> void append_pod(std::vector<u8>& out, const T& v) {
    const usize pos = out.size();
    out.resize(pos + sizeof(T));
    std::memcpy(out.data() + pos, &v, sizeof(T));
}

[[nodiscard]] bool is_raw_spirv(ByteSpan bytes) noexcept {
    if (bytes.size() < sizeof(u32) || (bytes.size() % sizeof(u32)) != 0u) return false;
    u32 magic = 0u;
    std::memcpy(&magic, bytes.data(), sizeof(u32));
    return magic == kSpirvMagic;
}

struct AttribMapping {
    bgfx::Attrib::Enum attrib;
    u16 id;
};

// Deterministic mapping from GLSL layout(location = N) to bgfx Attrib::Enum & binary shader IDs.
constexpr std::array<AttribMapping, 8> kLocationAttribs{{
    {bgfx::Attrib::Position, 0x0001u},
    {bgfx::Attrib::TexCoord0, 0x0010u},
    {bgfx::Attrib::Color0, 0x0005u},
    {bgfx::Attrib::TexCoord1, 0x0011u},
    {bgfx::Attrib::TexCoord2, 0x0012u},
    {bgfx::Attrib::TexCoord3, 0x0013u},
    {bgfx::Attrib::TexCoord4, 0x0014u},
    {bgfx::Attrib::TexCoord5, 0x0015u},
}};

[[nodiscard]] u8 vertex_format_components(VertexFormat fmt) noexcept {
    switch (fmt) {
    case VertexFormat::Float2:
        return 2u;
    case VertexFormat::Float3:
        return 3u;
    case VertexFormat::Float4:
        return 4u;
    }
    return 2u;
}

[[nodiscard]] u32 vertex_format_bytes(VertexFormat fmt) noexcept {
    return static_cast<u32>(vertex_format_components(fmt)) * sizeof(f32);
}

[[nodiscard]] bgfx::VertexLayout build_vertex_layout(Span<const VertexAttributeDesc> attrs, u32 vertex_stride) {
    std::vector<VertexAttributeDesc> sorted(attrs.begin(), attrs.end());
    std::ranges::sort(sorted, {}, &VertexAttributeDesc::offset);

    bgfx::VertexLayout layout;
    layout.begin(bgfx::RendererType::Vulkan);
    u32 cursor = 0u;
    for (const VertexAttributeDesc& a : sorted) {
        if (a.location >= kLocationAttribs.size()) continue;
        if (a.offset > cursor) {
            skip_layout_bytes(layout, a.offset - cursor);
            cursor = a.offset;
        }
        layout.add(kLocationAttribs[a.location].attrib, vertex_format_components(a.format), bgfx::AttribType::Float);
        cursor += vertex_format_bytes(a.format);
    }
    if (vertex_stride > cursor) {
        skip_layout_bytes(layout, vertex_stride - cursor);
    }
    layout.end();
    return layout;
}

// Wraps raw Vulkan SPIR-V bytecode into bgfx v14 shader container format (VSH/FSH).
[[nodiscard]] std::vector<u8> pack_spirv_to_bgfx_v14(bool is_fragment, ByteSpan spirv,
                                                     Span<const VertexAttributeDesc> attrs, u32 num_samplers,
                                                     u32 num_uniform_slots, u32 hash_in, u32 hash_out) {
    std::vector<u8> buf;
    buf.reserve(spirv.size() + 192u);
    append_pod<u32>(buf, is_fragment ? kMagicFsh : kMagicVsh);
    append_pod<u32>(buf, hash_in);
    append_pod<u32>(buf, hash_out);
    // rawSrvMask, rawUavMask
    append_pod<u32>(buf, 0u);
    append_pod<u32>(buf, 0u);

    const u32 sampler_count = is_fragment ? num_samplers : 0u;
    const u32 uniform_count = num_uniform_slots;
    append_pod<u16>(buf, static_cast<u16>(sampler_count + uniform_count));
    for (u32 slot = 0u; slot < sampler_count; ++slot) {
        const std::array<char, 6> name{'s', '_', 't', 'e', 'x', static_cast<char>('0' + slot)};
        append_pod<u8>(buf, static_cast<u8>(name.size()));
        buf.insert(buf.end(), name.begin(), name.end());
        append_pod<u8>(buf, static_cast<u8>(bgfx::UniformType::Sampler));
        append_pod<u16>(buf, 1u);
        append_pod<u16>(buf, static_cast<u16>(kSpirvBindShift + slot));
        append_pod<u16>(buf, 1u);
        append_pod<u8>(buf, kTexCompFloat);
        append_pod<u8>(buf, kTexDim2D);
        append_pod<u16>(buf, 0u);
    }
    for (u32 slot = 0u; slot < uniform_count; ++slot) {
        const std::array<char, 5> name{'u', '_', is_fragment ? 'f' : 'v', 's', static_cast<char>('0' + slot)};
        append_pod<u8>(buf, static_cast<u8>(name.size()));
        buf.insert(buf.end(), name.begin(), name.end());
        append_pod<u8>(buf, static_cast<u8>(bgfx::UniformType::Vec4));
        append_pod<u16>(buf, static_cast<u16>(kVec4sPerUniformSlot));
        append_pod<u16>(buf, static_cast<u16>(slot * kBytesPerUniformSlot));
        append_pod<u16>(buf, static_cast<u16>(kVec4sPerUniformSlot));
        append_pod<u8>(buf, 0u);
        append_pod<u8>(buf, 0u);
        append_pod<u16>(buf, 0u);
    }

    const u32 spirv_bytes = static_cast<u32>(spirv.size());
    append_pod<u32>(buf, spirv_bytes);
    const usize code_pos = buf.size();
    buf.resize(code_pos + spirv_bytes + 1u, 0u);
    std::memcpy(buf.data() + code_pos, spirv.data(), spirv_bytes);

    std::vector<u16> attrib_ids;
    if (!is_fragment && !attrs.empty()) {
        std::vector<VertexAttributeDesc> by_loc(attrs.begin(), attrs.end());
        std::ranges::sort(by_loc, {}, &VertexAttributeDesc::location);
        attrib_ids.reserve(by_loc.size());
        for (const VertexAttributeDesc& a : by_loc) {
            if (a.location < kLocationAttribs.size()) {
                attrib_ids.push_back(kLocationAttribs[a.location].id);
            }
        }
    }
    append_pod<u8>(buf, static_cast<u8>(attrib_ids.size()));
    for (const u16 id : attrib_ids) {
        append_pod<u16>(buf, id);
    }

    append_pod<u16>(buf, static_cast<u16>(uniform_count * kBytesPerUniformSlot));
    return buf;
}

[[nodiscard]] u32 to_bgfx_sampler_flags(const SamplerDesc& desc) noexcept {
    u32 flags = 0u;
    if (!desc.linear) {
        flags |= BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
    }
    if (!desc.repeat) {
        flags |= BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_W_CLAMP;
    }
    return flags;
}

[[nodiscard]] u64 to_bgfx_pipeline_state(const GraphicsPipelineDesc& desc) noexcept {
    u64 state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
    if (desc.enable_depth_test) {
        state |= BGFX_STATE_DEPTH_TEST_LEQUAL;
    }
    if (desc.enable_depth_write) {
        state |= BGFX_STATE_WRITE_Z;
    }
    if (desc.enable_blend) {
        switch (desc.blend_state) {
        case BlendState::Alpha:
            state |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA,
                                                    BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);
            break;
        case BlendState::Additive:
        case BlendState::QuarterAdditive:
            state |= BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE,
                                                    BGFX_STATE_BLEND_ZERO, BGFX_STATE_BLEND_ONE);
            break;
        case BlendState::Subtractive:
            state |=
                BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ZERO,
                                               BGFX_STATE_BLEND_ONE) |
                BGFX_STATE_BLEND_EQUATION_SEPARATE(BGFX_STATE_BLEND_EQUATION_REVSUB, BGFX_STATE_BLEND_EQUATION_ADD);
            break;
        }
    }
    return state;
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
    const auto raw = impl_->pipelines.create(
        PipelineRecord{desc, key, std::move(blob), BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, 0u, 0u, true, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

PipelineHandle Device::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    const DeviceCapabilities caps = capabilities();
    if (!impl_->bgfx_inited || desc.vertex_spirv.empty() || desc.fragment_spirv.empty() ||
        desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return PipelineHandle{};
    }

    const u32 vs_hash = static_cast<u32>(foundation::base::fnv1a64(desc.vertex_spirv) & 0xFFFFFFFFu);
    const u32 fs_hash = static_cast<u32>(foundation::base::fnv1a64(desc.fragment_spirv) & 0xFFFFFFFFu);

    std::vector<u8> vs_packed;
    const bgfx::Memory* vs_mem = nullptr;
    if (is_raw_spirv(desc.vertex_spirv)) {
        vs_packed = pack_spirv_to_bgfx_v14(false, desc.vertex_spirv, desc.vertex_attributes, 0u,
                                           desc.num_vertex_uniform_buffers, vs_hash, fs_hash);
        vs_mem = bgfx::copy(vs_packed.data(), static_cast<u32>(vs_packed.size()));
    } else {
        vs_mem = bgfx::copy(desc.vertex_spirv.data(), static_cast<u32>(desc.vertex_spirv.size()));
    }
    const bgfx::ShaderHandle vsh = bgfx::createShader(vs_mem);
    if (!bgfx::isValid(vsh)) return PipelineHandle{};

    std::vector<u8> fs_packed;
    const bgfx::Memory* fs_mem = nullptr;
    if (is_raw_spirv(desc.fragment_spirv)) {
        fs_packed = pack_spirv_to_bgfx_v14(true, desc.fragment_spirv, {}, desc.num_fragment_samplers,
                                           desc.num_fragment_uniform_buffers, fs_hash, fs_hash ^ 0x9E3779B9u);
        fs_mem = bgfx::copy(fs_packed.data(), static_cast<u32>(fs_packed.size()));
    } else {
        fs_mem = bgfx::copy(desc.fragment_spirv.data(), static_cast<u32>(desc.fragment_spirv.size()));
    }
    const bgfx::ShaderHandle fsh = bgfx::createShader(fs_mem);
    if (!bgfx::isValid(fsh)) {
        bgfx::destroy(vsh);
        return PipelineHandle{};
    }
    const bgfx::ProgramHandle prog = bgfx::createProgram(vsh, fsh, true);
    if (!bgfx::isValid(prog)) return PipelineHandle{};

    bgfx::VertexLayoutHandle layout_handle = BGFX_INVALID_HANDLE;
    if (desc.vertex_stride > 0u && !desc.vertex_attributes.empty()) {
        const bgfx::VertexLayout layout = build_vertex_layout(desc.vertex_attributes, desc.vertex_stride);
        layout_handle = bgfx::createVertexLayout(layout);
    }

    PipelineDesc pd{};
    pd.shader_id = core::StrId{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = foundation::base::fnv1a64(desc.vertex_spirv);
    fnv_mix_u64(pd.shader_hash, foundation::base::fnv1a64(desc.fragment_spirv));
    fnv_mix_u64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    fnv_mix_u64(pd.shader_hash, (desc.has_depth_target ? 1u : 0u) | (desc.enable_depth_test ? 2u : 0u) |
                                    (desc.enable_depth_write ? 4u : 0u) | (static_cast<u64>(desc.depth_format) << 3u));
    pd.debug_name = desc.debug_name;
    const u64 key = compute_pso_key(pd, backend());

    const usize idx = impl_->live_pipelines.size();
    const auto raw = impl_->pipelines.create(
        PipelineRecord{pd, key, {}, prog, layout_handle, to_bgfx_pipeline_state(desc), desc.vertex_stride, false, idx});
    const PipelineHandle h{raw.index, raw.generation};
    impl_->live_pipelines.push_back(h);
    return h;
}

void Device::destroy_pipeline(PipelineHandle h) {
    const auto raw = core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->pipelines.get(raw)) {
        if (impl_->bgfx_inited) {
            if (bgfx::isValid(rec->program)) {
                bgfx::destroy(rec->program);
                rec->program = BGFX_INVALID_HANDLE;
            }
            if (bgfx::isValid(rec->layout_handle)) {
                bgfx::destroy(rec->layout_handle);
                rec->layout_handle = BGFX_INVALID_HANDLE;
            }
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
    if (!impl_->bgfx_inited) return {};
    const usize idx = impl_->live_samplers.size();
    const auto raw = impl_->samplers.create(SamplerRecord{desc, to_bgfx_sampler_flags(desc), idx});
    const SamplerHandle h{raw.index, raw.generation};
    impl_->live_samplers.push_back(h);
    return h;
}

void Device::destroy_sampler(SamplerHandle h) {
    const auto raw = core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->samplers.get(raw)) {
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
