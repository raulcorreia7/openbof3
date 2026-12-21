// bgfx swapchain, command list recording, and submission.
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace engine::rhi {

using namespace bgfx_detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] u32 to_bgfx_clear_rgba(Vec4 c) noexcept {
    const auto ch = [](f32 v) noexcept -> u32 {
        const f32 clamped = std::clamp(v, 0.0f, 1.0f);
        return static_cast<u32>(std::lround(clamped * 255.0f)) & 0xFFu;
    };
    return (ch(c.x) << 24u) | (ch(c.y) << 16u) | (ch(c.z) << 8u) | ch(c.w);
}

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
            out.nwh = reinterpret_cast<void*>(static_cast<uptr>(x11_win));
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

} // namespace

void Device::Impl::submit_draw(CommandListRecord& cl, const PipelineRecord& pso, u32 instance_count) {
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

} // namespace engine::rhi
