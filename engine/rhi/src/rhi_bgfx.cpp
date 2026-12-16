// Real bgfx Vulkan backend (SPIR-V hardware GPU execution, SDL3 swapchain, and offscreen readback).
#include <engine/core/arena.hpp>
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "draw.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bgfx/bgfx.h>
#include <bit>
#include <bx/bx.h>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace engine::rhi {

namespace {

constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u8 kBgfxShaderBinVersion = 14u;
constexpr u8 kSpirvBindShift = 2u;
constexpr u8 kTexCompFloat = 0x00u;
constexpr u8 kTexDim2D = 0x02u;
constexpr u32 kMaxSamplerSlots = 8u;
constexpr u32 kMaxUniformSlots = 4u;
constexpr u32 kVec4sPerUniformSlot = 4u;
constexpr u32 kBytesPerUniformSlot = kVec4sPerUniformSlot * 16u;
constexpr bgfx::ViewId kUploadBlitView = 0u;
constexpr bgfx::ViewId kFirstPassView = 1u;

constexpr u32 make_fourcc(char a, char b, char c, u8 d) noexcept {
    return u32{static_cast<u8>(a)} | (u32{static_cast<u8>(b)} << 8u) | (u32{static_cast<u8>(c)} << 16u) |
           (u32{d} << 24u);
}

constexpr u32 kMagicVsh = make_fourcc('V', 'S', 'H', kBgfxShaderBinVersion);
constexpr u32 kMagicFsh = make_fourcc('F', 'S', 'H', kBgfxShaderBinVersion);

using detail::fnv_mix_u64;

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

[[nodiscard]] constexpr bool is_rgba8_transfer_format(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

[[nodiscard]] constexpr i32 signed_frame_delta(u32 target, u32 current) noexcept {
    return static_cast<i32>(target - current);
}

[[nodiscard]] constexpr bool frame_counter_reached(u32 current, u32 target) noexcept {
    return signed_frame_delta(target, current) <= 0;
}

static_assert(!frame_counter_reached(0xffffffffu, 1u));
static_assert(frame_counter_reached(1u, 0xffffffffu));
static_assert(frame_counter_reached(0u, 0u));

[[nodiscard]] bgfx::TextureFormat::Enum to_bgfx_texture_format(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
        return bgfx::TextureFormat::RGBA8;
    case TextureFormat::RGBA16Float:
        return bgfx::TextureFormat::RGBA16F;
    case TextureFormat::D32Float:
        return bgfx::TextureFormat::D32F;
    case TextureFormat::R32Uint:
        return bgfx::TextureFormat::R32U;
    case TextureFormat::BGRA8Unorm:
        return bgfx::TextureFormat::BGRA8;
    case TextureFormat::R8Unorm:
        return bgfx::TextureFormat::R8;
    }
    return bgfx::TextureFormat::RGBA8;
}

[[nodiscard]] u32 to_bgfx_clear_rgba(Vec4 c) noexcept {
    const auto ch = [](f32 v) noexcept -> u32 {
        const f32 clamped = std::clamp(v, 0.0f, 1.0f);
        return static_cast<u32>(std::lround(clamped * 255.0f)) & 0xFFu;
    };
    return (ch(c.x) << 24u) | (ch(c.y) << 16u) | (ch(c.z) << 8u) | ch(c.w);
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

void skip_layout_bytes(bgfx::VertexLayout& layout, u32 bytes) noexcept {
    while (bytes > 0u) {
        const u8 step = static_cast<u8>(std::min<u32>(bytes, 255u));
        layout.skip(step);
        bytes -= step;
    }
}

[[nodiscard]] bgfx::VertexLayout make_byte_stride_layout(u32 stride) noexcept {
    const u32 safe_stride = std::clamp<u32>(stride == 0u ? 4u : stride, 1u, 65535u);
    bgfx::VertexLayout layout;
    layout.begin(bgfx::RendererType::Vulkan);
    if (safe_stride >= 4u) {
        layout.add(bgfx::Attrib::Position, 4u, bgfx::AttribType::Uint8);
        skip_layout_bytes(layout, safe_stride - 4u);
    } else {
        layout.add(bgfx::Attrib::Position, static_cast<u8>(safe_stride), bgfx::AttribType::Uint8);
    }
    layout.end();
    return layout;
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

struct NativeWindowHandles {
    void* ndt = nullptr;
    void* nwh = nullptr;
    bgfx::NativeWindowHandleType::Enum type = bgfx::NativeWindowHandleType::Default;
    u32 width = 0u;
    u32 height = 0u;
};

[[nodiscard]] bool extract_sdl_window_handles(SDL_Window* win, NativeWindowHandles& out) {
    if (win == nullptr) return false;
    int px_w = 0;
    int px_h = 0;
    if (!SDL_GetWindowSizeInPixels(win, &px_w, &px_h) || px_w <= 0 || px_h <= 0) {
        SDL_GetWindowSize(win, &px_w, &px_h);
    }
    out.width = px_w > 0 ? static_cast<u32>(px_w) : 1u;
    out.height = px_h > 0 ? static_cast<u32>(px_h) : 1u;

    const SDL_PropertiesID props = SDL_GetWindowProperties(win);
    if (props == 0u) return false;

    if (void* wl_surf = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr)) {
        out.ndt = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
        out.nwh = wl_surf;
        out.type = bgfx::NativeWindowHandleType::Wayland;
        return out.ndt != nullptr && out.nwh != nullptr;
    }
    if (void* x11_dpy = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr)) {
        const Sint64 x11_win = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (x11_win != 0) {
            out.ndt = x11_dpy;
            out.nwh = reinterpret_cast<void*>(static_cast<uintptr_t>(x11_win));
            out.type = bgfx::NativeWindowHandleType::Default;
            return true;
        }
    }
    if (void* hwnd = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)) {
        out.nwh = hwnd;
        out.type = bgfx::NativeWindowHandleType::Default;
        return true;
    }
    if (void* cocoa = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr)) {
        out.nwh = cocoa;
        out.type = bgfx::NativeWindowHandleType::Default;
        return true;
    }
    return false;
}

struct BufferRecord {
    BufferDesc desc;
    bgfx::DynamicVertexBufferHandle dvb = BGFX_INVALID_HANDLE;
    bgfx::DynamicIndexBufferHandle dib = BGFX_INVALID_HANDLE;
    usize live_idx = 0u;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    ResourceState state = ResourceState::Undefined;
    bgfx::TextureHandle gpu_tex = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle swapchain_fb = BGFX_INVALID_HANDLE;
    bool owns_gpu_tex = true;
    usize live_idx = 0u;
    u64 content_hash = 0u;
    usize content_size = 0u;
    bool has_content = false;
};

struct PendingUpload {
    bool is_texture = false;
    BufferHandle buffer{};
    TextureHandle texture{};
    std::vector<byte> payload;
};

struct UploadStagingTexture {
    bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
    u32 width = 0u;
    u32 height = 0u;
    bgfx::TextureFormat::Enum fmt = bgfx::TextureFormat::RGBA8;
    bool used_this_frame = false;
};

void invalidate_buffer_content(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void invalidate_texture_content(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0u;
    std::vector<byte> cache_blob;
    bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
    bgfx::VertexLayoutHandle layout_handle = BGFX_INVALID_HANDLE;
    u64 state = 0u;
    u32 vertex_stride = 0u;
    bool is_logical = true;
    usize live_idx = 0u;
};

struct SamplerRecord {
    SamplerDesc desc;
    u32 bgfx_flags = 0u;
    usize live_idx = 0u;
};

struct WindowSwapchain {
    bgfx::FrameBufferHandle fbh = BGFX_INVALID_HANDLE;
    NativeWindowHandles handles{};
    TextureFormat format = TextureFormat::RGBA8Unorm;
};

struct BoundSampler {
    TextureHandle texture{};
    SamplerHandle sampler{};
};

struct CommandListRecord {
    bool in_pass = false;
    bool pass_requested_native = false;
    bool has_active_view = false;
    bool has_gpu_pipeline_bound = false;
    bool has_gpu_work = false;
    bool active_view_has_clear = false;
    bool active_view_has_draws = false;
    bgfx::ViewId next_view = kFirstPassView;
    bgfx::ViewId active_view = kFirstPassView;
    bgfx::FrameBufferHandle active_fb = BGFX_INVALID_HANDLE;
    i16 active_vp_x = 0;
    i16 active_vp_y = 0;
    u16 active_vp_w = 0u;
    u16 active_vp_h = 0u;
    PipelineHandle bound_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0u;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0u;
    bool has_scissor = false;
    u16 scissor_x = 0u;
    u16 scissor_y = 0u;
    u16 scissor_w = 0u;
    u16 scissor_h = 0u;
    std::array<std::array<f32, kVec4sPerUniformSlot * 4u>, kMaxUniformSlots> vs_uniforms{};
    std::array<std::array<f32, kVec4sPerUniformSlot * 4u>, kMaxUniformSlots> fs_uniforms{};
    u8 vs_uniform_mask = 0u;
    u8 fs_uniform_mask = 0u;
    std::array<BoundSampler, kMaxSamplerSlots> bound_samplers{};
    FrameStats stats{};
    std::vector<TextureHandle> transient_swapchain_handles;
};

} // namespace

struct Device::Impl {
    bgfx::ViewId readback_view{};
    bool bgfx_inited = false;
    bool video_inited = false;
    bool ray_queries_supported = false;
    Str driver;

    std::array<bgfx::UniformHandle, kMaxSamplerSlots> sampler_uniforms{};
    std::array<bgfx::UniformHandle, kMaxUniformSlots> vs_uniform_handles{};
    std::array<bgfx::UniformHandle, kMaxUniformSlots> fs_uniform_handles{};

    core::PoolArena<BufferRecord> buffers;
    core::PoolArena<TextureRecord> textures;
    core::PoolArena<PipelineRecord> pipelines;
    core::PoolArena<SamplerRecord> samplers;
    core::PoolArena<CommandListRecord> cmd_lists;

    std::vector<BufferHandle> live_buffers;
    std::vector<TextureHandle> live_textures;
    std::vector<PipelineHandle> live_pipelines;
    std::vector<SamplerHandle> live_samplers;

    ankerl::unordered_dense::map<u64, bgfx::FrameBufferHandle> fb_cache;
    ankerl::unordered_dense::map<void*, WindowSwapchain> windows;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;

    bool upload_batch_active = false;
    bool pending_upload_frame = false;
    std::vector<PendingUpload> pending_uploads;
    UploadStats upload_stats{};

    // Per-frame reusable staging pool for RT CPU uploads and offscreen GPU -> CPU readback.
    static constexpr usize kMaxRetainedUploadStaging = 8u;
    std::vector<UploadStagingTexture> upload_staging_pool;

    bgfx::TextureHandle readback_tex = BGFX_INVALID_HANDLE;
    u32 readback_w = 0u;
    u32 readback_h = 0u;
    bgfx::TextureFormat::Enum readback_fmt = bgfx::TextureFormat::RGBA8;

    bgfx::TextureHandle acquire_upload_staging(u32 w, u32 h, bgfx::TextureFormat::Enum fmt) {
        for (UploadStagingTexture& entry : upload_staging_pool) {
            if (!entry.used_this_frame && bgfx::isValid(entry.tex) && entry.width == w && entry.height == h &&
                entry.fmt == fmt) {
                entry.used_this_frame = true;
                return entry.tex;
            }
        }
        const bgfx::TextureHandle tex =
            bgfx::createTexture2D(static_cast<u16>(w), static_cast<u16>(h), false, 1u, fmt,
                                  BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        if (!bgfx::isValid(tex)) return BGFX_INVALID_HANDLE;
        upload_staging_pool.push_back(UploadStagingTexture{tex, w, h, fmt, true});
        return tex;
    }

    void release_frame_upload_staging() {
        std::ranges::partition(upload_staging_pool,
                               [](const UploadStagingTexture& entry) noexcept { return entry.used_this_frame; });
        usize write = 0u;
        for (UploadStagingTexture& entry : upload_staging_pool) {
            if (write < kMaxRetainedUploadStaging && bgfx::isValid(entry.tex)) {
                entry.used_this_frame = false;
                upload_staging_pool[write++] = entry;
            } else if (bgfx::isValid(entry.tex)) {
                bgfx::destroy(entry.tex);
            }
        }
        upload_staging_pool.resize(write);
    }

    u32 pump_frame() {
        const u32 cur_frame = bgfx::frame();
        pending_upload_frame = false;
        release_frame_upload_staging();
        return cur_frame;
    }

    void invalidate_pending_upload_content() noexcept {
        for (const PendingUpload& op : pending_uploads) {
            if (!op.is_texture) {
                if (auto* rec =
                        buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                    invalidate_buffer_content(*rec);
                }
            } else {
                if (auto* rec = textures.get(
                        core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                    invalidate_texture_content(*rec);
                }
            }
        }
    }

    bool ensure_readback_texture(u32 w, u32 h, bgfx::TextureFormat::Enum fmt) {
        if (bgfx::isValid(readback_tex) && readback_w == w && readback_h == h && readback_fmt == fmt) {
            return true;
        }
        if (bgfx::isValid(readback_tex)) {
            bgfx::destroy(readback_tex);
            readback_tex = BGFX_INVALID_HANDLE;
        }
        readback_tex = bgfx::createTexture2D(static_cast<u16>(w), static_cast<u16>(h), false, 1u, fmt,
                                             BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK | BGFX_SAMPLER_POINT);
        if (!bgfx::isValid(readback_tex)) return false;
        readback_w = w;
        readback_h = h;
        readback_fmt = fmt;
        return true;
    }

    void invalidate_framebuffers_for(bgfx::TextureHandle tex) noexcept {
        if (!bgfx::isValid(tex)) return;
        for (auto it = fb_cache.begin(); it != fb_cache.end();) {
            const u64 key = it->first;
            const u16 c_idx = static_cast<u16>(key & 0xFFFFu);
            const u16 d_idx = static_cast<u16>((key >> 16u) & 0xFFFFu);
            if (c_idx == tex.idx || d_idx == tex.idx) {
                if (bgfx::isValid(it->second)) bgfx::destroy(it->second);
                it = fb_cache.erase(it);
            } else {
                ++it;
            }
        }
    }

    bgfx::FrameBufferHandle get_or_create_fb(bgfx::TextureHandle color, bgfx::TextureHandle depth) {
        if (!bgfx::isValid(color)) return BGFX_INVALID_HANDLE;
        const u64 key = static_cast<u64>(color.idx) |
                        (static_cast<u64>(bgfx::isValid(depth) ? depth.idx : bgfx::kInvalidHandle) << 16u);
        if (const auto it = fb_cache.find(key); it != fb_cache.end()) {
            return it->second;
        }
        std::array<bgfx::TextureHandle, 2> attachments{color, depth};
        const u8 count = bgfx::isValid(depth) ? 2u : 1u;
        const bgfx::FrameBufferHandle fbh = bgfx::createFrameBuffer(count, attachments.data(), false);
        if (bgfx::isValid(fbh)) {
            fb_cache.emplace(key, fbh);
        }
        return fbh;
    }

    bool flush_uploads() {
        if (pending_uploads.empty()) return true;
        if (!bgfx_inited) {
            invalidate_pending_upload_content();
            pending_uploads.clear();
            return false;
        }

        bool any_submitted = false;
        bool all_ok = true;
        for (const PendingUpload& op : pending_uploads) {
            if (!op.is_texture) {
                auto* rec =
                    buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
                if (rec == nullptr || op.payload.empty()) continue;
                const bool has_dvb = bgfx::isValid(rec->dvb);
                const bool has_dib = !has_dvb && bgfx::isValid(rec->dib);
                if (!has_dvb && !has_dib) {
                    invalidate_buffer_content(*rec);
                    all_ok = false;
                    continue;
                }
                const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
                if (has_dvb) {
                    bgfx::update(rec->dvb, 0u, mem);
                } else {
                    bgfx::update(rec->dib, 0u, mem);
                }
                ++upload_stats.buffer_uploads;
                upload_stats.bytes_uploaded += op.payload.size();
                any_submitted = true;
            } else {
                auto* rec =
                    textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
                if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || op.payload.empty()) continue;
                if (!rec->desc.render_target) {
                    const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
                    bgfx::updateTexture2D(rec->gpu_tex, 0u, 0u, 0u, 0u, static_cast<u16>(rec->desc.width),
                                          static_cast<u16>(rec->desc.height), mem);
                } else {
                    const auto fmt = to_bgfx_texture_format(rec->desc.format);
                    const bgfx::TextureHandle staging = acquire_upload_staging(rec->desc.width, rec->desc.height, fmt);
                    if (!bgfx::isValid(staging)) {
                        invalidate_texture_content(*rec);
                        all_ok = false;
                        continue;
                    }
                    const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
                    bgfx::updateTexture2D(staging, 0u, 0u, 0u, 0u, static_cast<u16>(rec->desc.width),
                                          static_cast<u16>(rec->desc.height), mem);
                    bgfx::TextureRegion dst_reg{};
                    dst_reg.init(rec->gpu_tex, 0u, 0u, static_cast<u16>(rec->desc.width),
                                 static_cast<u16>(rec->desc.height));
                    bgfx::TextureRegion src_reg{};
                    src_reg.init(staging, 0u, 0u, static_cast<u16>(rec->desc.width),
                                 static_cast<u16>(rec->desc.height));
                    bgfx::blit(kUploadBlitView, dst_reg, src_reg);
                    pending_upload_frame = true;
                }
                ++upload_stats.texture_uploads;
                upload_stats.bytes_uploaded += op.payload.size();
                any_submitted = true;
            }
        }
        if (any_submitted) {
            ++upload_stats.staging_submits;
        }
        pending_uploads.clear();
        return all_ok;
    }

    void submit_draw(CommandListRecord& cl, const PipelineRecord& pso, u32 instance_count) {
        for (u32 slot = 0u; slot < kMaxSamplerSlots; ++slot) {
            const BoundSampler& bs = cl.bound_samplers[slot];
            if (!bs.texture || !bs.sampler) continue;
            const auto* tex =
                textures.get(core::PoolArena<TextureRecord>::HandleType{bs.texture.index, bs.texture.generation});
            const auto* smp =
                samplers.get(core::PoolArena<SamplerRecord>::HandleType{bs.sampler.index, bs.sampler.generation});
            if (tex != nullptr && bgfx::isValid(tex->gpu_tex) && smp != nullptr) {
                bgfx::setTexture(static_cast<u8>(slot), sampler_uniforms[slot], tex->gpu_tex, smp->bgfx_flags);
            }
        }
        if (cl.has_scissor) {
            bgfx::setScissor(cl.scissor_x, cl.scissor_y, cl.scissor_w, cl.scissor_h);
        }
        for (u32 slot = 0u; slot < kMaxUniformSlots; ++slot) {
            if ((cl.vs_uniform_mask & (1u << slot)) != 0u && bgfx::isValid(vs_uniform_handles[slot])) {
                bgfx::setUniform(vs_uniform_handles[slot], cl.vs_uniforms[slot].data(),
                                 static_cast<u16>(kVec4sPerUniformSlot));
            }
            if ((cl.fs_uniform_mask & (1u << slot)) != 0u && bgfx::isValid(fs_uniform_handles[slot])) {
                bgfx::setUniform(fs_uniform_handles[slot], cl.fs_uniforms[slot].data(),
                                 static_cast<u16>(kVec4sPerUniformSlot));
            }
        }

        bgfx::setInstanceCount(instance_count);
        bgfx::setState(pso.state);
        bgfx::submit(cl.active_view, pso.program);
        cl.active_view_has_draws = true;
    }
};

Device::Device() : impl_(std::make_unique<Impl>()) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) impl_->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);

    bgfx::Init init{};
    init.type = bgfx::RendererType::Vulkan;
    init.fallback = false;
    const char* video_drv = SDL_GetCurrentVideoDriver();
    if (video_drv != nullptr && std::strcmp(video_drv, "wayland") == 0) {
        init.platformData.type = bgfx::NativeWindowHandleType::Wayland;
    }
    init.swapChain.nwh = nullptr;
    init.swapChain.ndt = nullptr;
    init.swapChain.width = 0u;
    init.swapChain.height = 0u;
    init.debug = false;

    // Offscreen capture must finish renderer work on the calling thread. This keeps
    // startup allocations and debug output out of subsequent simulation records.
    if (video_drv && (std::strcmp(video_drv, "offscreen") == 0 || std::strcmp(video_drv, "dummy") == 0)) {
        (void)bgfx::renderFrame();
    }
    if (bgfx::init(init)) {
        impl_->bgfx_inited = true;
        const bgfx::Caps* caps = bgfx::getCaps();
        impl_->readback_view = static_cast<bgfx::ViewId>(caps->limits.maxViews - 1u);
        const char* name = bgfx::getRendererName(caps->rendererType);
        impl_->driver = name != nullptr ? Str(name) : Str("vulkan");
        for (u32 slot = 0u; slot < kMaxSamplerSlots; ++slot) {
            const std::array<char, 7> uname{'s', '_', 't', 'e', 'x', static_cast<char>('0' + slot), '\0'};
            impl_->sampler_uniforms[slot] = bgfx::createUniform(uname.data(), bgfx::UniformType::Sampler);
        }
        for (u32 slot = 0u; slot < kMaxUniformSlots; ++slot) {
            const std::array<char, 6> vname{'u', '_', 'v', 's', static_cast<char>('0' + slot), '\0'};
            const std::array<char, 6> fname{'u', '_', 'f', 's', static_cast<char>('0' + slot), '\0'};
            impl_->vs_uniform_handles[slot] =
                bgfx::createUniform(vname.data(), bgfx::UniformType::Vec4, static_cast<u16>(kVec4sPerUniformSlot));
            impl_->fs_uniform_handles[slot] =
                bgfx::createUniform(fname.data(), bgfx::UniformType::Vec4, static_cast<u16>(kVec4sPerUniformSlot));
        }
        // Finish the renderer's startup staging allocations before simulation begins.
        (void)bgfx::frame();
    } else {
        impl_->driver = Str("unavailable");
    }
}

Device::~Device() {
    if (impl_ == nullptr) return;
    if (impl_->bgfx_inited) {
        for (auto& [win, sc] : impl_->windows) {
            (void)win;
            if (bgfx::isValid(sc.fbh)) bgfx::destroy(sc.fbh);
        }
        impl_->windows.clear();

        for (auto& [key, fbh] : impl_->fb_cache) {
            (void)key;
            if (bgfx::isValid(fbh)) bgfx::destroy(fbh);
        }
        impl_->fb_cache.clear();

        for (UploadStagingTexture& staging : impl_->upload_staging_pool) {
            if (bgfx::isValid(staging.tex)) bgfx::destroy(staging.tex);
        }
        impl_->upload_staging_pool.clear();
        if (bgfx::isValid(impl_->readback_tex)) {
            bgfx::destroy(impl_->readback_tex);
            impl_->readback_tex = BGFX_INVALID_HANDLE;
        }
        while (!impl_->live_pipelines.empty()) destroy_pipeline(impl_->live_pipelines.back());
        while (!impl_->live_samplers.empty()) destroy_sampler(impl_->live_samplers.back());
        while (!impl_->live_textures.empty()) destroy_texture(impl_->live_textures.back());
        while (!impl_->live_buffers.empty()) destroy_buffer(impl_->live_buffers.back());
        for (bgfx::UniformHandle& uh : impl_->sampler_uniforms) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        for (bgfx::UniformHandle& uh : impl_->vs_uniform_handles) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        for (bgfx::UniformHandle& uh : impl_->fs_uniform_handles) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        bgfx::shutdown();
        impl_->bgfx_inited = false;
    }
    if (impl_->video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        impl_->video_inited = false;
    }
}

RhiBackendKind Device::backend() noexcept {
    return RhiBackendKind::Bgfx;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{
        kMaxSamplerSlots, kMaxUniformSlots, kMaxUniformSlots, kBytesPerUniformSlot, true, false, true};
}

StrView Device::driver_name() const noexcept {
    return impl_->driver;
}

bool Device::is_ready() const noexcept {
    return impl_->bgfx_inited;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    if (!impl_->bgfx_inited || desc.size == 0u || desc.size > std::numeric_limits<u32>::max()) {
        return {};
    }
    bgfx::DynamicVertexBufferHandle dvb = BGFX_INVALID_HANDLE;
    bgfx::DynamicIndexBufferHandle dib = BGFX_INVALID_HANDLE;
    if (desc.usage == BufferUsage::Index) {
        if ((desc.stride != 2u && desc.stride != 4u) || (desc.size % desc.stride) != 0u) {
            return {};
        }
        const u16 flags =
            desc.stride == 4u ? (BGFX_BUFFER_ALLOW_RESIZE | BGFX_BUFFER_INDEX32) : BGFX_BUFFER_ALLOW_RESIZE;
        const u32 count = static_cast<u32>(desc.size / desc.stride);
        dib = bgfx::createDynamicIndexBuffer(std::max<u32>(1u, count), flags);
        if (!bgfx::isValid(dib)) return {};
    } else {
        const bgfx::VertexLayout layout = make_byte_stride_layout(desc.stride);
        const u32 stride = std::max<u32>(1u, layout.getStride());
        const u32 num_verts = static_cast<u32>((desc.size + stride - 1u) / stride);
        dvb = bgfx::createDynamicVertexBuffer(std::max<u32>(1u, num_verts), layout, BGFX_BUFFER_ALLOW_RESIZE);
        if (!bgfx::isValid(dvb)) return {};
    }

    const usize idx = impl_->live_buffers.size();
    const auto raw = impl_->buffers.create(BufferRecord{desc, dvb, dib, idx});
    const BufferHandle h{raw.index, raw.generation};
    impl_->live_buffers.push_back(h);
    return h;
}

void Device::destroy_buffer(BufferHandle h) {
    const auto raw = core::PoolArena<BufferRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->buffers.get(raw)) {
        if (impl_->bgfx_inited) {
            if (bgfx::isValid(rec->dvb)) {
                bgfx::destroy(rec->dvb);
                rec->dvb = BGFX_INVALID_HANDLE;
            }
            if (bgfx::isValid(rec->dib)) {
                bgfx::destroy(rec->dib);
                rec->dib = BGFX_INVALID_HANDLE;
            }
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_buffers.size()) {
            const BufferHandle last = impl_->live_buffers.back();
            impl_->live_buffers[idx] = last;
            impl_->live_buffers.pop_back();
            if (idx < impl_->live_buffers.size()) {
                if (auto* moved =
                        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->buffers.destroy(raw);
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    if (!impl_->bgfx_inited || data.empty()) return false;
    auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    if (!bgfx::isValid(rec->dvb) && !bgfx::isValid(rec->dib)) return false;

    const u64 hash = foundation::base::fnv1a64(data);
    if (rec->has_content && rec->content_size == data.size() && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    rec->content_hash = hash;
    rec->content_size = data.size();
    rec->has_content = true;

    PendingUpload op{};
    op.is_texture = false;
    op.buffer = h;
    op.payload.assign(data.begin(), data.end());
    impl_->pending_uploads.push_back(std::move(op));
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

void Device::begin_upload_batch() {
    impl_->upload_batch_active = true;
}

bool Device::end_upload_batch() {
    impl_->upload_batch_active = false;
    return impl_->flush_uploads();
}

UploadStats Device::upload_stats() const noexcept {
    return impl_->upload_stats;
}

void Device::reset_upload_stats() noexcept {
    impl_->upload_stats = {};
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    if (!impl_->bgfx_inited || desc.width == 0u || desc.height == 0u || desc.width > 65535u || desc.height > 65535u) {
        return {};
    }
    const bgfx::TextureFormat::Enum fmt = to_bgfx_texture_format(desc.format);
    u64 flags = BGFX_TEXTURE_NONE;
    if (desc.format == TextureFormat::D32Float) {
        flags = BGFX_TEXTURE_RT_WRITE_ONLY;
    } else if (desc.render_target) {
        flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_BLIT_DST;
    }

    const bool has_mips = desc.mip_levels > 1u;
    const bgfx::TextureHandle tex =
        bgfx::createTexture2D(static_cast<u16>(desc.width), static_cast<u16>(desc.height), has_mips, 1u, fmt, flags);
    if (!bgfx::isValid(tex)) return {};

    const usize idx = impl_->live_textures.size();
    const auto raw =
        impl_->textures.create(TextureRecord{desc, ResourceState::Undefined, tex, BGFX_INVALID_HANDLE, true, idx});
    const TextureHandle h{raw.index, raw.generation};
    impl_->live_textures.push_back(h);
    return h;
}

void Device::destroy_texture(TextureHandle h) {
    const auto raw = core::PoolArena<TextureRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->textures.get(raw)) {
        if (impl_->bgfx_inited && rec->owns_gpu_tex && bgfx::isValid(rec->gpu_tex)) {
            impl_->invalidate_framebuffers_for(rec->gpu_tex);
            bgfx::destroy(rec->gpu_tex);
            rec->gpu_tex = BGFX_INVALID_HANDLE;
        }
        if (rec->owns_gpu_tex && rec->live_idx < impl_->live_textures.size()) {
            const usize idx = rec->live_idx;
            const TextureHandle last = impl_->live_textures.back();
            impl_->live_textures[idx] = last;
            impl_->live_textures.pop_back();
            if (idx < impl_->live_textures.size()) {
                if (auto* moved =
                        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->textures.destroy(raw);
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    if (!impl_->bgfx_inited) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = foundation::base::fnv1a64(bytes);
    if (rec->has_content && rec->content_size == expected && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    rec->content_hash = hash;
    rec->content_size = expected;
    rec->has_content = true;

    PendingUpload op{};
    op.is_texture = true;
    op.texture = h;
    op.payload.assign(bytes.begin(), bytes.end());
    impl_->pending_uploads.push_back(std::move(op));
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

bool Device::download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    if (!impl_->bgfx_inited) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || !is_rgba8_transfer_format(rec->desc.format)) return false;
    const u64 pixel_count = static_cast<u64>(rec->desc.width) * static_cast<u64>(rec->desc.height);
    if (pixel_count == 0u || pixel_count > std::numeric_limits<u32>::max() / 4u) return false;
    const auto byte_size = static_cast<usize>(pixel_count * 4u);

    const auto fmt = to_bgfx_texture_format(rec->desc.format);
    if (!impl_->ensure_readback_texture(rec->desc.width, rec->desc.height, fmt)) return false;

    if (impl_->pending_upload_frame) {
        (void)impl_->pump_frame();
    }

    bgfx::TextureRegion dst_reg{};
    dst_reg.init(impl_->readback_tex, 0u, 0u, static_cast<u16>(rec->desc.width), static_cast<u16>(rec->desc.height));
    bgfx::TextureRegion src_reg{};
    src_reg.init(rec->gpu_tex, 0u, 0u, static_cast<u16>(rec->desc.width), static_cast<u16>(rec->desc.height));
    bgfx::blit(impl_->readback_view, dst_reg, src_reg);

    // bgfx owns the write until the reported frame, even across a counter wrap.
    out_rgba.resize(byte_size);
    const u32 ready = bgfx::read(dst_reg, out_rgba.data());
    while (!frame_counter_reached(impl_->pump_frame(), ready)) {
    }
    return true;
}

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

bool Device::claim_window(void* sdl_window) {
    if (!impl_->bgfx_inited || sdl_window == nullptr) return false;
    if (impl_->windows.contains(sdl_window)) return true;

    const bgfx::Caps* caps = bgfx::getCaps();
    if (caps == nullptr || (caps->supported & BGFX_CAPS_SWAP_CHAIN) == 0u) return false;

    NativeWindowHandles native{};
    if (!extract_sdl_window_handles(static_cast<SDL_Window*>(sdl_window), native)) return false;

    bgfx::SwapChain sc{};
    sc.nwh = native.nwh;
    sc.ndt = native.ndt;
    sc.width = native.width;
    sc.height = native.height;
    sc.formatColor = bgfx::TextureFormat::BGRA8;
    sc.formatDepthStencil = bgfx::TextureFormat::D32F;
    sc.flags = BGFX_SWAP_CHAIN_NONE;

    const bgfx::FrameBufferHandle fbh = bgfx::createFrameBuffer(sc);
    if (!bgfx::isValid(fbh)) return false;
    impl_->windows.emplace(sdl_window, WindowSwapchain{fbh, native, TextureFormat::BGRA8Unorm});
    return true;
}

void Device::release_window(void* sdl_window) {
    if (!impl_->bgfx_inited || sdl_window == nullptr) return;
    if (const auto it = impl_->windows.find(sdl_window); it != impl_->windows.end()) {
        if (bgfx::isValid(it->second.fbh)) {
            bgfx::destroy(it->second.fbh);
        }
        impl_->windows.erase(it);
    }
}

TextureFormat Device::swapchain_format(void* sdl_window) const noexcept {
    if (!impl_->bgfx_inited || sdl_window == nullptr) return TextureFormat::RGBA8Unorm;
    if (const auto it = impl_->windows.find(sdl_window); it != impl_->windows.end()) {
        return it->second.format;
    }
    return TextureFormat::RGBA8Unorm;
}

bool Device::acquire_swapchain_texture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex, u32& out_w,
                                       u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0u;
    out_h = 0u;
    if (!impl_->bgfx_inited || sdl_window == nullptr) return false;
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto it = impl_->windows.find(sdl_window);
    if (cl == nullptr || it == impl_->windows.end() || !bgfx::isValid(it->second.fbh)) return false;

    int px_w = 0;
    int px_h = 0;
    if (!SDL_GetWindowSizeInPixels(static_cast<SDL_Window*>(sdl_window), &px_w, &px_h) || px_w <= 0 || px_h <= 0) {
        return true;
    }
    const u32 w = static_cast<u32>(px_w);
    const u32 h = static_cast<u32>(px_h);
    if (w != it->second.handles.width || h != it->second.handles.height) {
        it->second.handles.width = w;
        it->second.handles.height = h;
        bgfx::SwapChain sc{};
        sc.nwh = it->second.handles.nwh;
        sc.ndt = it->second.handles.ndt;
        sc.width = w;
        sc.height = h;
        sc.formatColor = bgfx::TextureFormat::BGRA8;
        sc.formatDepthStencil = bgfx::TextureFormat::D32F;
        sc.flags = BGFX_SWAP_CHAIN_NONE;
        bgfx::updateSwapChain(it->second.fbh, sc);
    }

    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = it->second.format;
    desc.render_target = true;
    desc.sampled = false;
    desc.debug_name = "swapchain";
    const auto raw = impl_->textures.create(
        TextureRecord{desc, ResourceState::RenderTarget, BGFX_INVALID_HANDLE, it->second.fbh, false, 0u});
    out_tex = TextureHandle{raw.index, raw.generation};
    out_w = w;
    out_h = h;
    cl->transient_swapchain_handles.push_back(out_tex);
    return true;
}

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = foundation::base::fnv1a64_offset_basis;
    const auto raw = impl_->cmd_lists.create(std::move(rec));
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
    cl->pass_requested_native = !desc.color_targets.empty() || static_cast<bool>(desc.depth_target);
    cl->has_active_view = false;
    cl->active_fb = BGFX_INVALID_HANDLE;
    cl->active_view = kFirstPassView;
    cl->active_view_has_clear = false;
    cl->active_view_has_draws = false;
    cl->active_vp_x = 0;
    cl->active_vp_y = 0;
    cl->active_vp_w = 0u;
    cl->active_vp_h = 0u;
    cl->has_gpu_pipeline_bound = false;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    cl->has_scissor = false;
    cl->bound_samplers.fill({});
    ++cl->stats.pass_count;
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));

    if (!impl_->bgfx_inited || desc.color_targets.size() != 1u) return;

    const TextureHandle color_h = desc.color_targets[0];
    auto* color_rec =
        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{color_h.index, color_h.generation});
    if (color_rec == nullptr || color_rec->desc.format == TextureFormat::D32Float) return;

    bgfx::FrameBufferHandle fbh = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(color_rec->swapchain_fb)) {
        fbh = color_rec->swapchain_fb;
    } else if (bgfx::isValid(color_rec->gpu_tex) && color_rec->desc.render_target) {
        bgfx::TextureHandle depth_tex = BGFX_INVALID_HANDLE;
        if (desc.depth_target) {
            auto* drec = impl_->textures.get(
                core::PoolArena<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation});
            if (drec == nullptr || !bgfx::isValid(drec->gpu_tex) || drec->desc.format != TextureFormat::D32Float) {
                return;
            }
            depth_tex = drec->gpu_tex;
        }
        fbh = impl_->get_or_create_fb(color_rec->gpu_tex, depth_tex);
    }
    if (!bgfx::isValid(fbh) || cl->next_view >= impl_->readback_view) return;

    // A render pass can clear or render into bound targets, invalidating cached CPU upload hashes.
    for (const TextureHandle th : desc.color_targets) {
        if (auto* trec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation})) {
            invalidate_texture_content(*trec);
        }
    }
    if (desc.depth_target) {
        if (auto* drec = impl_->textures.get(
                core::PoolArena<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation})) {
            invalidate_texture_content(*drec);
        }
    }

    const bgfx::ViewId view = cl->next_view++;
    cl->active_view = view;
    cl->active_fb = fbh;
    cl->has_active_view = true;
    cl->active_vp_x = 0;
    cl->active_vp_y = 0;
    cl->active_vp_w = static_cast<u16>(color_rec->desc.width);
    cl->active_vp_h = static_cast<u16>(color_rec->desc.height);
    cl->has_gpu_work = true;

    bgfx::setViewFrameBuffer(view, fbh);
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    bgfx::setViewRect(view, cl->active_vp_x, cl->active_vp_y, cl->active_vp_w, cl->active_vp_h);

    u16 clear_flags = BGFX_CLEAR_NONE;
    if (desc.clear_color) clear_flags |= BGFX_CLEAR_COLOR;
    if (desc.clear_depth) clear_flags |= BGFX_CLEAR_DEPTH;
    cl->active_view_has_clear = clear_flags != BGFX_CLEAR_NONE;
    cl->active_view_has_draws = false;
    bgfx::setViewClear(view, clear_flags, to_bgfx_clear_rgba(desc.clear_value), desc.clear_depth_value, 0u);
    bgfx::touch(view);
}

void Device::cmd_set_viewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
    if (!impl_->bgfx_inited || !cl->has_active_view || !bgfx::isValid(cl->active_fb)) return;

    const auto to_i16 = [](f32 v) noexcept -> i16 {
        const f32 clamped = std::clamp(std::round(v), static_cast<f32>(std::numeric_limits<i16>::min()),
                                       static_cast<f32>(std::numeric_limits<i16>::max()));
        return static_cast<i16>(clamped);
    };
    const auto to_u16 = [](f32 v) noexcept -> u16 {
        const f32 clamped = std::clamp(std::round(v), 0.0f, static_cast<f32>(std::numeric_limits<u16>::max()));
        return static_cast<u16>(clamped);
    };
    const i16 x = to_i16(viewport.x);
    const i16 y = to_i16(viewport.y);
    const u16 w = to_u16(viewport.width);
    const u16 h = to_u16(viewport.height);
    if (x == cl->active_vp_x && y == cl->active_vp_y && w == cl->active_vp_w && h == cl->active_vp_h) return;

    // Preserve any prior view's clear or submitted draws by advancing to a fresh sequential view on the same FB.
    if (cl->active_view_has_clear || cl->active_view_has_draws) {
        if (cl->next_view >= impl_->readback_view) return;
        const bgfx::ViewId view = cl->next_view++;
        cl->active_view = view;
        cl->active_view_has_clear = false;
        cl->active_view_has_draws = false;
        bgfx::setViewFrameBuffer(view, cl->active_fb);
        bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
        bgfx::setViewClear(view, BGFX_CLEAR_NONE, 0u, 1.0f, 0u);
    }
    cl->active_vp_x = x;
    cl->active_vp_y = y;
    cl->active_vp_w = w;
    cl->active_vp_h = h;
    bgfx::setViewRect(cl->active_view, x, y, w, h);
}

bool Device::cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    const bool has_native_pass = impl_->bgfx_inited && cl->has_active_view && bgfx::isValid(cl->active_fb);
    if (cl->pass_requested_native && !has_native_pass) return false;
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && !has_native_pass) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x5C15u);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    cl->has_scissor = true;
    cl->scissor_x = static_cast<u16>(scissor.x);
    cl->scissor_y = static_cast<u16>(scissor.y);
    cl->scissor_w = static_cast<u16>(scissor.width);
    cl->scissor_h = static_cast<u16>(scissor.height);
    return true;
}

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    cl->has_gpu_pipeline_bound = false;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
        const bool has_native_pass = impl_->bgfx_inited && cl->has_active_view && bgfx::isValid(cl->active_fb);
        if (cl->in_pass && has_native_pass && !rec->is_logical && bgfx::isValid(rec->program)) {
            cl->has_gpu_pipeline_bound = true;
        }
    }
}

void Device::cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || rec->desc.usage != BufferUsage::Vertex || offset >= rec->desc.size) {
        if (slot == 0u) {
            cl->bound_vb = {};
            cl->bound_vb_offset = 0u;
        }
        return;
    }
    fnv_mix_u64(cl->stats.frame_hash, buf.packed() ^ (u64{slot} << 32u) ^ u64{offset});
    if (slot == 0u) {
        cl->bound_vb = buf;
        cl->bound_vb_offset = offset;
    }
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    const bool has_native_pass = impl_->bgfx_inited && cl->has_active_view && bgfx::isValid(cl->active_fb);
    if (cl->pass_requested_native && !has_native_pass) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && !has_native_pass) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || !bgfx::isValid(rec->dib) || !detail::valid_index_binding(rec->desc, format, offset)) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    cl->bound_ib = buf;
    cl->bound_ib_format = format;
    cl->bound_ib_offset = offset;
    fnv_mix_u64(cl->stats.frame_hash, 0x1D3Cu ^ buf.packed() ^ (static_cast<u64>(format) << 40u) ^ u64{offset});
    return true;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || !impl_->bgfx_inited || data.empty() || slot >= caps.max_vertex_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x7655u ^ (u64{slot} << 32u) ^ foundation::base::fnv1a64(data));
    cl->vs_uniforms[slot].fill(0.0f);
    std::memcpy(cl->vs_uniforms[slot].data(), data.data(), data.size());
    cl->vs_uniform_mask |= static_cast<u8>(1u << slot);
    return true;
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || !impl_->bgfx_inited || data.empty() || slot >= caps.max_fragment_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x6655u ^ (u64{slot} << 32u) ^ foundation::base::fnv1a64(data));
    cl->fs_uniforms[slot].fill(0.0f);
    std::memcpy(cl->fs_uniforms[slot].data(), data.data(), data.size());
    cl->fs_uniform_mask |= static_cast<u8>(1u << slot);
    return true;
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->has_gpu_pipeline_bound || slot >= kMaxSamplerSlots) return false;
    const auto* tex =
        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{texture.index, texture.generation});
    const auto* smp =
        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{sampler.index, sampler.generation});
    if (tex == nullptr || !tex->desc.sampled || !bgfx::isValid(tex->gpu_tex) || smp == nullptr) return false;
    cl->bound_samplers[slot] = BoundSampler{texture, sampler};
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
    if (!impl_->bgfx_inited || !cl->has_active_view || !bgfx::isValid(cl->active_fb) || !cl->has_gpu_pipeline_bound) {
        return;
    }

    const auto* pso = impl_->pipelines.get(
        core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
    const auto* vb =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_vb.index, cl->bound_vb.generation});
    if (pso == nullptr || !bgfx::isValid(pso->program) || vb == nullptr || !bgfx::isValid(vb->dvb)) return;

    const u32 stride = pso->vertex_stride > 0u ? pso->vertex_stride : std::max<u32>(1u, vb->desc.stride);
    if ((cl->bound_vb_offset % stride) != 0u) return;
    const u32 start_vertex = cl->bound_vb_offset / stride;
    bgfx::setVertexBuffer(0u, vb->dvb, start_vertex, vertex_count, pso->layout_handle);

    impl_->submit_draw(*cl, *pso, instance_count);
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u || vertex_offset < 0) {
        return false;
    }
    const bool has_native_pass = impl_->bgfx_inited && cl->has_active_view && bgfx::isValid(cl->active_fb);
    if (cl->pass_requested_native && !has_native_pass) {
        return false;
    }

    const auto* pso = impl_->pipelines.get(
        core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
    const auto* vb =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_vb.index, cl->bound_vb.generation});
    const auto* ib =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_ib.index, cl->bound_ib.generation});
    if (!pso || !vb || !ib) return false;
    const auto range = detail::indexed_range(vb->desc, pso->vertex_stride, cl->bound_vb_offset, vertex_offset, ib->desc,
                                             cl->bound_ib_format, cl->bound_ib_offset, first_index, index_count);
    if (!range) return false;
    if (!pso->is_logical) {
        if (!has_native_pass || !cl->has_gpu_pipeline_bound || !bgfx::isValid(pso->program) ||
            !bgfx::isValid(vb->dvb) || !bgfx::isValid(ib->dib)) {
            return false;
        }
        bgfx::setVertexBuffer(0u, vb->dvb, range->first_vertex, range->available_vertices, pso->layout_handle);
        bgfx::setIndexBuffer(ib->dib, range->first_index, index_count);

        impl_->submit_draw(*cl, *pso, instance_count);
    }

    detail::record_indexed_draw(cl->stats, index_count, instance_count, first_index, vertex_offset);
    return true;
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
    cl->has_gpu_pipeline_bound = false;
    cl->has_active_view = false;
    cl->pass_requested_native = false;
    cl->active_fb = BGFX_INVALID_HANDLE;
    cl->active_view_has_clear = false;
    cl->active_view_has_draws = false;
    cl->has_scissor = false;
    cl->vs_uniform_mask = 0u;
    cl->fs_uniform_mask = 0u;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        if (impl_->bgfx_inited && (cl->has_gpu_work || impl_->pending_upload_frame)) {
            (void)impl_->pump_frame();
        }
        for (const TextureHandle th : cl->transient_swapchain_handles) {
            (void)impl_->textures.destroy(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
        }
        cl->transient_swapchain_handles.clear();
        out = cl->stats;
    }
    (void)impl_->cmd_lists.destroy(h);
    return out;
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
