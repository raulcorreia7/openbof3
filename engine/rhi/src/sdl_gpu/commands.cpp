// SDL_GPU swapchain, command list recording, and submission.
#include <engine/base/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>
#include <bit>
#include <utility>

namespace rhi {

using namespace detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] TextureFormat from_sdl_texture_format(SDL_GPUTextureFormat fmt) noexcept {
    switch (fmt) {
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
        return TextureFormat::BGRA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
        return TextureFormat::RGBA16Float;
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM:
        return TextureFormat::RGB10A2Unorm;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        return TextureFormat::D32Float;
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
        return TextureFormat::R32Uint;
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
        return TextureFormat::R8Unorm;
    default:
        return TextureFormat::RGBA8Unorm;
    }
}

[[nodiscard]] SDL_GPUSwapchainComposition to_sdl_swapchain_composition(SwapchainComposition comp) noexcept {
    switch (comp) {
    case SwapchainComposition::SDR:
        return SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    case SwapchainComposition::SDRLinear:
        return SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR;
    case SwapchainComposition::HDRExtendedLinear:
        return SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
    case SwapchainComposition::HDR10ST2084:
        return SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084;
    }
    return SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
}

[[nodiscard]] SDL_GPUPresentMode to_sdl_present_mode(PresentMode mode) noexcept {
    switch (mode) {
    case PresentMode::VSync:
        return SDL_GPU_PRESENTMODE_VSYNC;
    case PresentMode::Immediate:
        return SDL_GPU_PRESENTMODE_IMMEDIATE;
    case PresentMode::Mailbox:
        return SDL_GPU_PRESENTMODE_MAILBOX;
    }
    return SDL_GPU_PRESENTMODE_VSYNC;
}

[[nodiscard]] uptr window_key(void* sdl_window) noexcept {
    return std::bit_cast<uptr>(sdl_window);
}

bool build_color_targets(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                         std::array<SDL_GPUColorTargetInfo, 8>& out, u32& out_count) {
    out_count = 0u;
    if (desc.color_targets.size() > out.size()) return false;
    for (const TextureHandle th : desc.color_targets) {
        auto* rec = textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
        if (rec == nullptr || rec->gpu_tex == nullptr || !rec->desc.render_target ||
            rec->desc.format == TextureFormat::D32Float) {
            return false;
        }
        SDL_GPUColorTargetInfo ci{};
        ci.texture = rec->gpu_tex;
        ci.clear_color = SDL_FColor{desc.clear_value.x, desc.clear_value.y, desc.clear_value.z, desc.clear_value.w};
        ci.load_op = desc.clear_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        ci.store_op = SDL_GPU_STOREOP_STORE;
        out[out_count++] = ci;
    }
    return true;
}

bool build_depth_target(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                        SDL_GPUDepthStencilTargetInfo& out, TextureRecord*& out_rec) {
    out_rec = nullptr;
    if (!desc.depth_target) return true;
    out_rec =
        textures.get(core::PoolArena<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation});
    if (out_rec == nullptr || out_rec->gpu_tex == nullptr || out_rec->desc.format != TextureFormat::D32Float) {
        return false;
    }
    out.texture = out_rec->gpu_tex;
    out.clear_depth = desc.clear_depth_value;
    out.load_op = desc.clear_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    out.store_op = SDL_GPU_STOREOP_DONT_CARE;
    out.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    out.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    return true;
}

void invalidate_pass_targets(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                             TextureRecord* depth_rec) {
    for (const TextureHandle th : desc.color_targets) {
        if (auto* rec = textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation})) {
            invalidate_texture_content(*rec);
        }
    }
    if (depth_rec != nullptr) {
        invalidate_texture_content(*depth_rec);
    }
}

[[nodiscard]] bool valid_draw_state(const CommandListRecord* cl, u32 index_count, u32 instance_count) noexcept {
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) return false;
    return !cl->pass_requested_native || cl->render_pass != nullptr;
}

[[nodiscard]] bool can_draw_gpu_indexed(const CommandListRecord& cl, const PipelineRecord& pso, const BufferRecord& vb,
                                        const BufferRecord& ib) noexcept {
    return cl.has_gpu_pipeline_bound && cl.render_pass != nullptr && pso.gpu_pipeline != nullptr &&
           vb.gpu_buf != nullptr && ib.gpu_buf != nullptr;
}

} // namespace

bool Device::claim_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    if (!SDL_ClaimWindowForGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window))) return false;
    impl_->window_compositions[window_key(sdl_window)] = SwapchainComposition::SDR;
    return true;
}

void Device::release_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return;
    impl_->window_compositions.erase(window_key(sdl_window));
    SDL_ReleaseWindowFromGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window));
}

bool Device::supports_swapchain_composition(void* sdl_window, SwapchainComposition composition) const noexcept {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    return SDL_WindowSupportsGPUSwapchainComposition(impl_->gpu, static_cast<SDL_Window*>(sdl_window),
                                                     to_sdl_swapchain_composition(composition));
}

bool Device::configure_swapchain(void* sdl_window, SwapchainComposition preferred, PresentMode present) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    auto* win = static_cast<SDL_Window*>(sdl_window);
    SwapchainComposition selected_comp = SwapchainComposition::SDR;
    if (SDL_WindowSupportsGPUSwapchainComposition(impl_->gpu, win, to_sdl_swapchain_composition(preferred))) {
        selected_comp = preferred;
    }
    PresentMode selected_present = PresentMode::VSync;
    if (SDL_WindowSupportsGPUPresentMode(impl_->gpu, win, to_sdl_present_mode(present))) {
        selected_present = present;
    }
    if (!SDL_SetGPUSwapchainParameters(impl_->gpu, win, to_sdl_swapchain_composition(selected_comp),
                                       to_sdl_present_mode(selected_present))) {
        if (selected_comp == SwapchainComposition::SDR && selected_present == PresentMode::VSync) return false;
        selected_comp = SwapchainComposition::SDR;
        if (!SDL_SetGPUSwapchainParameters(impl_->gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                           SDL_GPU_PRESENTMODE_VSYNC)) {
            return false;
        }
    }
    impl_->window_compositions[window_key(sdl_window)] = selected_comp;
    return true;
}

SwapchainComposition Device::swapchain_composition(void* sdl_window) const noexcept {
    if (impl_ == nullptr || sdl_window == nullptr) return SwapchainComposition::SDR;
    if (const auto it = impl_->window_compositions.find(window_key(sdl_window));
        it != impl_->window_compositions.end()) {
        return it->second;
    }
    return SwapchainComposition::SDR;
}

TextureFormat Device::swapchain_format(void* sdl_window) const noexcept {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return TextureFormat::RGBA8Unorm;
    return from_sdl_texture_format(SDL_GetGPUSwapchainTextureFormat(impl_->gpu, static_cast<SDL_Window*>(sdl_window)));
}

bool Device::acquire_swapchain_texture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex, u32& out_w,
                                       u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }

    SDL_GPUTexture* swap_tex = nullptr;
    Uint32 w = 0;
    Uint32 h = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cl->cmd_buf, static_cast<SDL_Window*>(sdl_window), &swap_tex, &w, &h)) {
        return false;
    }
    // A minimized window can acquire successfully without a texture.
    if (swap_tex == nullptr || w == 0u || h == 0u) return true;

    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = swapchain_format(sdl_window);
    desc.sampled = false;
    desc.debug_name = "swapchain";
    const auto raw = impl_->textures.create(TextureRecord{desc, ResourceState::RenderTarget, swap_tex, false, 0u});
    out_tex = TextureHandle{raw.index, raw.generation};
    out_w = w;
    out_h = h;
    cl->transient_swapchain_handles.push_back(out_tex);
    return true;
}

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = core::fnv1a64_offset_basis;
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
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->in_pass = true;
    cl->pass_requested_native = !desc.color_targets.empty() || static_cast<bool>(desc.depth_target);
    cl->has_gpu_pipeline_bound = false;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));

    if (impl_->gpu == nullptr || desc.color_targets.empty()) return;

    std::array<SDL_GPUColorTargetInfo, 8> color_infos{};
    u32 color_count = 0u;
    if (!build_color_targets(impl_->textures, desc, color_infos, color_count)) return;
    SDL_GPUDepthStencilTargetInfo depth_info{};
    TextureRecord* depth_rec = nullptr;
    if (!build_depth_target(impl_->textures, desc, depth_info, depth_rec)) return;
    const SDL_GPUDepthStencilTargetInfo* depth_ptr = depth_rec != nullptr ? &depth_info : nullptr;

    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
    }
    if (cl->cmd_buf == nullptr) return;
    cl->render_pass = SDL_BeginGPURenderPass(cl->cmd_buf, color_infos.data(), color_count, depth_ptr);
    if (cl->render_pass != nullptr) {
        invalidate_pass_targets(impl_->textures, desc, depth_rec);
    }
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
    if (cl->render_pass != nullptr) {
        const SDL_GPUViewport vp{viewport.x,      viewport.y,         viewport.width,
                                 viewport.height, viewport.min_depth, viewport.max_depth};
        SDL_SetGPUViewport(cl->render_pass, &vp);
    }
}

bool Device::cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) return false;
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x5C15u);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    if (cl->render_pass != nullptr) {
        const SDL_Rect rect{scissor.x, scissor.y, static_cast<int>(scissor.width), static_cast<int>(scissor.height)};
        SDL_SetGPUScissor(cl->render_pass, &rect);
    }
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
        if (cl->render_pass != nullptr && !rec->is_logical && rec->gpu_pipeline != nullptr) {
            SDL_BindGPUGraphicsPipeline(cl->render_pass, rec->gpu_pipeline);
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
    if (cl->render_pass == nullptr || rec->gpu_buf == nullptr) return;
    SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
    SDL_BindGPUVertexBuffers(cl->render_pass, slot, &binding, 1u);
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || rec->gpu_buf == nullptr || !detail::valid_index_binding(rec->desc, format, offset)) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    cl->bound_ib = buf;
    cl->bound_ib_format = format;
    cl->bound_ib_offset = offset;
    fnv_mix_u64(cl->stats.frame_hash, 0x1D3Cu ^ buf.packed() ^ (static_cast<u64>(format) << 40u) ^ u64{offset});
    if (cl->render_pass != nullptr) {
        const SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
        const SDL_GPUIndexElementSize elem_size =
            format == IndexFormat::Uint16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT;
        SDL_BindGPUIndexBuffer(cl->render_pass, &binding, elem_size);
    }
    return true;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || impl_->gpu == nullptr || data.empty() || slot >= caps.max_vertex_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    SDL_PushGPUVertexUniformData(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    fnv_mix_u64(cl->stats.frame_hash, 0x7655u ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || impl_->gpu == nullptr || data.empty() || slot >= caps.max_fragment_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    SDL_PushGPUFragmentUniformData(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    fnv_mix_u64(cl->stats.frame_hash, 0x6655u ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->has_gpu_pipeline_bound || cl->render_pass == nullptr || slot >= kSdlMaxFragmentSamplers) {
        return false;
    }
    const auto* tex =
        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{texture.index, texture.generation});
    const auto* smp =
        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{sampler.index, sampler.generation});
    if (tex == nullptr || !tex->desc.sampled || tex->gpu_tex == nullptr || smp == nullptr ||
        smp->gpu_sampler == nullptr)
        return false;
    SDL_GPUTextureSamplerBinding binding{tex->gpu_tex, smp->gpu_sampler};
    SDL_BindGPUFragmentSamplers(cl->render_pass, slot, &binding, 1u);
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
    if (cl->render_pass != nullptr && cl->has_gpu_pipeline_bound) {
        SDL_DrawGPUPrimitives(cl->render_pass, vertex_count, instance_count, 0u, 0u);
    }
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (!valid_draw_state(cl, index_count, instance_count)) return false;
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
        if (!can_draw_gpu_indexed(*cl, *pso, *vb, *ib)) return false;
        SDL_DrawGPUIndexedPrimitives(cl->render_pass, index_count, instance_count, first_index, vertex_offset, 0u);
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
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->has_gpu_pipeline_bound = false;
    cl->pass_requested_native = false;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        if (cl->render_pass != nullptr) {
            SDL_EndGPURenderPass(cl->render_pass);
            cl->render_pass = nullptr;
        }
        if (cl->cmd_buf != nullptr) {
            if (!SDL_SubmitGPUCommandBuffer(cl->cmd_buf)) cl->stats = {};
            cl->cmd_buf = nullptr;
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

} // namespace rhi
