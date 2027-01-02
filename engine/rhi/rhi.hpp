#pragma once

// Non-virtual link-seam Render Hardware Interface (RHI).
// Backend is selected at link time (null | sdl_gpu | webgl2).

#include <engine/rhi/descriptors.hpp>
#include <engine/rhi/types.hpp>

#include <memory>
#include <vector>

namespace rhi {

// Non-virtual link-seam GPU device (uncapped dynamic resource pools & bindless descriptor table).
// - RHIBackendKind::SDLGPU executes real GPU work via SDL3 SDL_GPU (Vulkan/SPIR-V).
// - RHIBackendKind::Null is a deterministic headless CI test seam ONLY.
class Device {
public:
    Device();
    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] static RHIBackendKind Backend() noexcept;
    [[nodiscard]] static DeviceCapabilities Capabilities() noexcept;
    [[nodiscard]] const DeviceCapabilities& CachedCapabilities() const noexcept;
    static void ConfigureDevicePreferences(StrView driver, bool debug_mode) noexcept;
    [[nodiscard]] StrView DriverName() const noexcept;
    [[nodiscard]] bool IsReady() const noexcept;
    [[nodiscard]] bool SupportsRayQueries() const noexcept;
    void SetRayQuerySupport(bool supported) noexcept;

    [[nodiscard]] BufferHandle CreateBuffer(const BufferDesc& desc);
    void DestroyBuffer(BufferHandle h);
    [[nodiscard]] bool Valid(BufferHandle h) const noexcept;
    [[nodiscard]] bool UploadBuffer(BufferHandle h, ByteSpan data);

    // Coalesced staging upload batching (single staging buffer + single GPU copy pass per frame).
    // Passing a CommandListHandle records uploads into that command buffer strictly before its first render pass.
    void BeginUploadBatch();
    void BeginUploadBatch(CommandListHandle cmd);
    [[nodiscard]] bool EndUploadBatch();
    [[nodiscard]] bool EndUploadBatch(CommandListHandle cmd);
    [[nodiscard]] UploadStats GetUploadStats() const noexcept;
    void ResetUploadStats() noexcept;

    [[nodiscard]] TextureHandle CreateTexture(const TextureDesc& desc);
    void DestroyTexture(TextureHandle h);
    [[nodiscard]] bool Valid(TextureHandle h) const noexcept;
    [[nodiscard]] ResourceState TextureState(TextureHandle h) const noexcept;
    [[nodiscard]] bool UploadTextureRgba8(TextureHandle h, ByteSpan bytes) {
        return UploadPixels(h, TextureFormat::RGBA8Unorm, bytes);
    }
    [[nodiscard]] bool UploadTextureR8(TextureHandle h, ByteSpan bytes) {
        return UploadPixels(h, TextureFormat::R8Unorm, bytes);
    }
    [[nodiscard]] bool UploadTextureRegionRgba8(TextureHandle h, const TextureRegionUpload& region, ByteSpan bytes) {
        return UploadPixelRegion(h, TextureFormat::RGBA8Unorm, region, bytes);
    }
    [[nodiscard]] bool UploadTextureRegionR8(TextureHandle h, const TextureRegionUpload& region, ByteSpan bytes) {
        return UploadPixelRegion(h, TextureFormat::R8Unorm, region, bytes);
    }
    [[nodiscard]] bool DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba);
    // The destination covers exactly the tightly packed base mip. A size mismatch leaves it untouched.
    [[nodiscard]] bool DownloadTextureRgba8(TextureHandle h, MutByteSpan out_rgba);

    [[nodiscard]] PipelineHandle CreatePipeline(const PipelineDesc& desc);
    [[nodiscard]] PipelineHandle CreateGraphicsPipeline(const GraphicsPipelineDesc& desc);
    [[nodiscard]] PipelineHandle CreateComputePipeline(const ComputePipelineDesc& desc);
    void DestroyPipeline(PipelineHandle h);
    [[nodiscard]] bool Valid(PipelineHandle h) const noexcept;

    [[nodiscard]] SamplerHandle CreateSampler(const SamplerDesc& desc);
    void DestroySampler(SamplerHandle h);
    [[nodiscard]] bool Valid(SamplerHandle h) const noexcept;
    [[nodiscard]] Opt<SamplerDesc> GetSamplerDesc(SamplerHandle h) const noexcept;

    // Uncapped dynamic bindless descriptor table
    [[nodiscard]] u32 BindTextureBindless(TextureHandle h);
    [[nodiscard]] u32 BindBufferBindless(BufferHandle h);
    [[nodiscard]] usize BindlessSlotCount() const noexcept;

    // Window swapchain seam (strongly typed opaque native window handle so rhi.hpp stays backend-free)
    [[nodiscard]] bool ClaimWindow(WindowHandle window);
    void ReleaseWindow(WindowHandle window);
    [[nodiscard]] bool SupportsSwapchainComposition(WindowHandle window,
                                                    SwapchainComposition composition) const noexcept;
    [[nodiscard]] bool ConfigureSwapchain(WindowHandle window, SwapchainComposition preferred,
                                          PresentMode present = PresentMode::VSync);
    [[nodiscard]] bool SetAllowedFramesInFlight(u32 allowed_frames_in_flight);
    [[nodiscard]] SwapchainComposition GetSwapchainComposition(WindowHandle window) const noexcept;
    [[nodiscard]] TextureFormat SwapchainFormat(WindowHandle window) const noexcept;
    [[nodiscard]] bool AcquireSwapchainTexture(CommandListHandle cmd, WindowHandle window, TextureHandle& out_tex,
                                               u32& out_w, u32& out_h);

    // Command list recording & submission
    [[nodiscard]] CommandListHandle BeginCommandList(QueueKind queue = QueueKind::Graphics);
    void CmdBarrier(CommandListHandle cmd, const Barrier& barrier);
    void CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc);
    void CmdSetViewport(CommandListHandle cmd, const Viewport& viewport);
    [[nodiscard]] bool CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor);
    void CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso);
    void CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot = 0, u32 offset = 0);
    [[nodiscard]] bool CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf,
                                          IndexFormat format = IndexFormat::Uint32, u32 offset = 0);
    [[nodiscard]] bool CmdPushVertexUniform(CommandListHandle cmd, u32 slot, ByteSpan data);
    [[nodiscard]] bool CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data);
    [[nodiscard]] bool CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler,
                                              u32 slot = 0);
    void CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count = 1);
    [[nodiscard]] bool CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count = 1,
                                      u32 first_index = 0, i32 vertex_offset = 0);
    [[nodiscard]] bool CmdBeginComputePass(CommandListHandle cmd, const ComputePassDesc& desc);
    void CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso);
    [[nodiscard]] bool CmdBindComputeSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler,
                                             u32 slot = 0);
    [[nodiscard]] bool CmdPushComputeUniform(CommandListHandle cmd, u32 slot, ByteSpan data);
    void CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z);
    [[nodiscard]] bool CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset = 0);
    void CmdEndComputePass(CommandListHandle cmd);
    void CmdEndPass(CommandListHandle cmd);
    [[nodiscard]] FrameStats Submit(CommandListHandle cmd);
    [[nodiscard]] u64 CompletedAsyncFence() const noexcept;

    // PSO disk cache key/blob interface
    [[nodiscard]] static u64 ComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend) noexcept;
    bool LoadPsoCache(const PsoCacheEntry& entry);
    [[nodiscard]] Opt<PsoCacheEntry> ExportPsoCache(PipelineHandle pso) const;

private:
    bool UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes);
    bool UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region, ByteSpan bytes);
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace rhi
