// Unified software-tracked RHI implementation shared by the null and WebGL2 backends.
// Backend-specific capabilities and optional GL side effects are supplied via GetSoftwareBackendHooks().
#include "software_state.hpp"

#include <algorithm>

namespace rhi {

Device::Device() : m_impl(std::make_unique<Impl>()) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    if (hooks.init_context != nullptr) hooks.init_context(*m_impl);
    m_impl->cached_caps = Capabilities();
}

Device::~Device() {
    if (m_impl != nullptr) {
        const auto& hooks = internal::GetSoftwareBackendHooks();
        if (hooks.destroy_context != nullptr) hooks.destroy_context(*m_impl);
    }
}

void Device::ConfigureDevicePreferences(StrView /*driver*/, bool /*debug_mode*/) noexcept {}

RHIBackendKind Device::Backend() noexcept {
    return internal::GetSoftwareBackendHooks().backend;
}

DeviceCapabilities Device::Capabilities() noexcept {
    return internal::GetSoftwareBackendHooks().capabilities();
}

const DeviceCapabilities& Device::CachedCapabilities() const noexcept {
    return m_impl->cached_caps;
}

StrView Device::DriverName() const noexcept {
    if (m_impl == nullptr) return "unavailable";
    return internal::GetSoftwareBackendHooks().driver_name(*m_impl);
}

bool Device::IsReady() const noexcept {
    return m_impl != nullptr;
}

bool Device::SupportsRayQueries() const noexcept {
    return m_impl->ray_queries_supported;
}

void Device::SetRayQuerySupport(bool supported) noexcept {
    m_impl->ray_queries_supported = supported;
}

u32 Device::BindTextureBindless(TextureHandle h) {
    return internal::SoftwareBindBindless(*m_impl, h);
}

u32 Device::BindBufferBindless(BufferHandle h) {
    return internal::SoftwareBindBindless(*m_impl, h);
}

usize Device::BindlessSlotCount() const noexcept {
    return m_impl->bindless_table.size();
}

bool Device::ClaimWindow(WindowHandle /*window*/) {
    return m_impl != nullptr;
}

void Device::ReleaseWindow(WindowHandle /*window*/) {
    (void)m_impl;
}

bool Device::SupportsSwapchainComposition(WindowHandle /*window*/, SwapchainComposition composition) const noexcept {
    return m_impl != nullptr && composition == SwapchainComposition::SDR;
}

bool Device::ConfigureSwapchain(WindowHandle /*window*/, SwapchainComposition preferred, PresentMode present) {
    (void)preferred;
    (void)present;
    return m_impl != nullptr;
}

bool Device::SetAllowedFramesInFlight(u32 allowed_frames_in_flight) {
    if (m_impl == nullptr) return false;
    constexpr u32 kMinFramesInFlight = 1u;
    constexpr u32 kMaxFramesInFlight = 3u;
    (void)std::clamp(allowed_frames_in_flight, kMinFramesInFlight, kMaxFramesInFlight);
    return true;
}

SwapchainComposition Device::GetSwapchainComposition(WindowHandle /*window*/) const noexcept {
    (void)m_impl;
    return SwapchainComposition::SDR;
}

TextureFormat Device::SwapchainFormat(WindowHandle /*window*/) const noexcept {
    (void)m_impl;
    return TextureFormat::RGBA8Unorm;
}

bool Device::AcquireSwapchainTexture(CommandListHandle /*cmd*/, WindowHandle /*window*/, TextureHandle& out_tex,
                                     u32& out_w, u32& out_h) {
    (void)m_impl;
    out_tex = TextureHandle{};
    out_w = 0u;
    out_h = 0u;
    return false;
}

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareCreateBuffer<internal::BufferRecord>(*m_impl, desc, [&](internal::BufferRecord& rec) {
        if (hooks.on_create_buffer != nullptr) hooks.on_create_buffer(*m_impl, rec);
    });
}

void Device::DestroyBuffer(BufferHandle h) {
    const auto ph = internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation};
    const auto& hooks = internal::GetSoftwareBackendHooks();
    if (hooks.on_destroy_buffer != nullptr) {
        if (const auto* rec = m_impl->buffers.get(ph)) hooks.on_destroy_buffer(*m_impl, *rec);
    }
    (void)m_impl->buffers.destroy(ph);
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareUploadBuffer<internal::BufferRecord>(
        *m_impl, h, data, [&](const internal::BufferRecord& rec, ByteSpan bytes) {
            if (hooks.on_upload_buffer != nullptr) hooks.on_upload_buffer(*m_impl, rec, bytes);
        });
}

void Device::BeginUploadBatch() {
    internal::SoftwareBeginUploadBatch(*m_impl);
}

void Device::BeginUploadBatch(CommandListHandle /*cmd*/) {
    internal::SoftwareBeginUploadBatch(*m_impl);
}

bool Device::EndUploadBatch() {
    return internal::SoftwareEndUploadBatch(*m_impl);
}

bool Device::EndUploadBatch(CommandListHandle cmd) {
    return internal::SoftwareEndUploadBatch<internal::CommandListRecord>(*m_impl, cmd);
}

UploadStats Device::GetUploadStats() const noexcept {
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    m_impl->upload_stats = {};
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    constexpr u32 kSampleCount1 = 1u;
    constexpr u32 kSampleCount4 = 4u;
    if (desc.sample_count != kSampleCount1 &&
        (desc.sample_count != kSampleCount4 || !m_impl->cached_caps.supports_msaa_4x)) {
        return {};
    }
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareCreateTexture<internal::TextureRecord>(*m_impl, desc, [&](internal::TextureRecord& rec) {
        if (hooks.on_create_texture != nullptr) hooks.on_create_texture(*m_impl, rec);
    });
}

void Device::DestroyTexture(TextureHandle h) {
    const auto ph = internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation};
    const auto& hooks = internal::GetSoftwareBackendHooks();
    if (hooks.on_destroy_texture != nullptr) {
        if (const auto* rec = m_impl->textures.get(ph)) hooks.on_destroy_texture(*m_impl, *rec);
    }
    (void)m_impl->textures.destroy(ph);
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareUploadPixels<internal::TextureRecord>(
        *m_impl, h, format, bytes, [&](const internal::TextureRecord& rec, TextureFormat fmt, ByteSpan data) {
            if (hooks.on_upload_pixels != nullptr) hooks.on_upload_pixels(*m_impl, rec, fmt, data);
        });
}

bool Device::UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region,
                               ByteSpan bytes) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareUploadPixelRegion<internal::TextureRecord>(
        *m_impl, h, format, region, bytes,
        [&](const internal::TextureRecord& rec, TextureFormat fmt, const TextureRegionUpload& reg, ByteSpan data) {
            if (hooks.on_upload_pixel_region != nullptr) hooks.on_upload_pixel_region(*m_impl, rec, fmt, reg, data);
        });
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    return m_impl->DownloadTextureRgba8(h, out_rgba);
}

bool Device::DownloadTextureRgba8(TextureHandle h, MutByteSpan out_rgba) {
    return m_impl->DownloadTextureRgba8(h, out_rgba);
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    internal::SamplerRecord rec{internal::ResolveSamplerDesc(desc, m_impl->cached_caps.supports_anisotropy)};
    if (const auto create = internal::GetSoftwareBackendHooks().on_create_sampler) create(*m_impl, rec);
    const auto raw = m_impl->samplers.Create(rec);
    return {raw.index, raw.generation};
}

void Device::DestroySampler(SamplerHandle h) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    const auto* rec = m_impl->samplers.get({h.index, h.generation});
    if (rec && hooks.on_destroy_sampler) hooks.on_destroy_sampler(*m_impl, *rec);
    internal::SoftwareDestroyHandle(m_impl->samplers, h);
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(internal::ResourcePool<internal::SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    return internal::SoftwareGetSamplerDesc<internal::SamplerRecord>(*m_impl, h);
}

u64 Device::ComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    return internal::SoftwareComputePsoKey(desc, backend_kind);
}

PipelineHandle Device::CreatePipeline(const PipelineDesc& desc) {
    return internal::SoftwareCreatePipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

PipelineHandle Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) {
    if (!internal::ValidGraphicsPipelineTargets(desc, m_impl->cached_caps.supports_msaa_4x)) return {};
    return internal::SoftwareCreateGraphicsPipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

PipelineHandle Device::CreateComputePipeline(const ComputePipelineDesc& desc) {
    return internal::SoftwareCreateComputePipeline<internal::PipelineRecord>(*m_impl, desc, Backend());
}

void Device::DestroyPipeline(PipelineHandle h) {
    internal::SoftwareDestroyHandle(m_impl->pipelines, h);
}

bool Device::Valid(PipelineHandle h) const noexcept {
    return m_impl->pipelines.Alive(internal::ResourcePool<internal::PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::LoadPsoCache(const PsoCacheEntry& entry) {
    return internal::SoftwareLoadPsoCache(*m_impl, entry);
}

Opt<PsoCacheEntry> Device::ExportPsoCache(PipelineHandle pso) const {
    return internal::SoftwareExportPsoCache<internal::PipelineRecord>(*m_impl, pso);
}

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    return internal::SoftwareBeginCommandList<internal::CommandListRecord>(*m_impl, queue);
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    internal::ValidateAndRecordBarrier(cl, m_impl->textures, barrier, true);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    internal::SoftwareBeginPass<internal::CommandListRecord>(*m_impl, cmd, desc, [&](const RenderPassDesc& rp) {
        if (hooks.on_begin_pass != nullptr) hooks.on_begin_pass(*m_impl, rp);
    });
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    internal::SoftwareSetViewport<internal::CommandListRecord>(*m_impl, cmd, viewport, [&](const Viewport& vp) {
        if (hooks.on_set_viewport != nullptr) hooks.on_set_viewport(*m_impl, vp);
    });
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareSetScissor<internal::CommandListRecord>(*m_impl, cmd, scissor, [&](const ScissorRect& sc) {
        if (hooks.on_set_scissor != nullptr) hooks.on_set_scissor(*m_impl, sc);
    });
}

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    internal::SoftwareBindPipeline<internal::CommandListRecord, internal::PipelineRecord>(
        *m_impl, cmd, pso, [&](const internal::PipelineRecord& rec) {
            if (hooks.on_bind_pipeline != nullptr) hooks.on_bind_pipeline(*m_impl, rec);
        });
}

void Device::CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = internal::ValidateBindVertexBuffer(cl, m_impl->buffers, buf, slot, offset, true);
    if (rec == nullptr) {
        if (cl != nullptr && slot == 1u) {
            cl->bound_instance_vb = {};
            cl->bound_instance_vb_offset = 0u;
        }
        return;
    }
    if (slot == 1u) {
        cl->bound_instance_vb = buf;
        cl->bound_instance_vb_offset = offset;
    }
    const auto& hooks = internal::GetSoftwareBackendHooks();
    if (hooks.on_bind_vertex_buffer != nullptr) {
        hooks.on_bind_vertex_buffer(*m_impl, *cl, *rec, slot, offset);
    }
}

bool Device::CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = internal::ValidateBindIndexBuffer(
        cl, m_impl->buffers, buf, format, offset, [](const internal::BufferRecord&) noexcept { return true; }, true);
    if (rec == nullptr) return false;
    const auto& hooks = internal::GetSoftwareBackendHooks();
    if (hooks.on_bind_index_buffer != nullptr) hooks.on_bind_index_buffer(*m_impl, *rec);
    return true;
}

bool Device::CmdPushVertexUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return internal::SoftwarePushUniform(cl, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes,
                                         internal::kVertexUniformTag, slot, data);
}

bool Device::CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    if (!internal::SoftwarePushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes,
                                       internal::kFragmentUniformTag, slot, data))
        return false;
    if (const auto push = internal::GetSoftwareBackendHooks().on_push_fragment_uniform) push(*m_impl, slot, data);
    return true;
}

bool Device::CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = m_impl->cmd_lists.get({cmd.index, cmd.generation});
    if (!cl || !cl->in_pass || slot >= m_impl->cached_caps.max_fragment_samplers) return false;
    const auto* tex = m_impl->textures.get({texture.index, texture.generation});
    const auto* smp = m_impl->samplers.get({sampler.index, sampler.generation});
    if (!tex || !smp) return false;
    if (const auto bind = internal::GetSoftwareBackendHooks().on_bind_fragment_sampler) {
        bind(*m_impl, *tex, *smp, slot);
    }
    internal::FnvMixU64(cl->stats.frame_hash, texture.Packed());
    internal::FnvMixU64(cl->stats.frame_hash, sampler.Packed());
    internal::FnvMixU64(cl->stats.frame_hash, slot);
    return true;
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    internal::SoftwareDraw<internal::CommandListRecord>(*m_impl, cmd, vertex_count, instance_count,
                                                        [&](u32 vcount, u32 icount) {
                                                            if (hooks.on_draw != nullptr) {
                                                                hooks.on_draw(*m_impl, vcount, icount);
                                                            }
                                                        });
}

bool Device::CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                            i32 vertex_offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::ValidateAndRecordIndexedDraw(
        cl, m_impl->pipelines, m_impl->buffers, index_count, instance_count, first_index, vertex_offset,
        [&](const internal::PipelineRecord&, const internal::BufferRecord&, const internal::BufferRecord& ib,
            const internal::IndexedRange&) noexcept {
            if (hooks.on_draw_indexed != nullptr) {
                hooks.on_draw_indexed(*m_impl, *cl, ib, index_count, instance_count, first_index);
            }
            return true;
        },
        true);
}

bool Device::CmdBeginComputePass(CommandListHandle cmd, const ComputePassDesc& desc) {
    return internal::SoftwareBeginComputePass<internal::CommandListRecord>(*m_impl, cmd, desc);
}

void Device::CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso) {
    internal::SoftwareBindComputePipeline<internal::CommandListRecord, internal::PipelineRecord>(*m_impl, cmd, pso);
}

bool Device::CmdBindComputeSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    return internal::SoftwareBindComputeSampler<internal::CommandListRecord, internal::TextureRecord,
                                                internal::SamplerRecord>(*m_impl, cmd, texture, sampler, slot,
                                                                         m_impl->cached_caps.max_fragment_samplers);
}

bool Device::CmdPushComputeUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return internal::SoftwarePushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes,
                                         internal::kComputeUniformHashTag, slot, data);
}

void Device::CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    internal::SoftwareDispatch<internal::CommandListRecord>(*m_impl, cmd, group_x, group_y, group_z);
}

bool Device::CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset) {
    return internal::SoftwareDispatchIndirect<internal::CommandListRecord, internal::PipelineRecord,
                                              internal::BufferRecord>(*m_impl, cmd, buffer, offset);
}

void Device::CmdEndComputePass(CommandListHandle cmd) {
    internal::SoftwareEndComputePass<internal::CommandListRecord>(*m_impl, cmd);
}

void Device::CmdEndPass(CommandListHandle cmd) {
    internal::SoftwareEndPass<internal::CommandListRecord>(*m_impl, cmd);
}

FrameStats Device::Submit(CommandListHandle cmd) {
    const auto& hooks = internal::GetSoftwareBackendHooks();
    return internal::SoftwareSubmitCommandList<internal::CommandListRecord>(*m_impl, cmd, [&] {
        if (hooks.on_submit != nullptr) hooks.on_submit(*m_impl);
    });
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
