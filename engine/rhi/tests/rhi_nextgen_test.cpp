#include <engine/rhi/rhi.hpp>

#include <doctest/doctest.h>

namespace {

using namespace rhi;

TEST_CASE("rhi_nextgen: sampler anisotropy clamps cleanly against device capabilities") {
    Device device;
    const DeviceCapabilities caps = Device::Capabilities();

    const SamplerHandle disabled = device.CreateSampler(SamplerDesc{true, false, false, 8.0f});
    REQUIRE(device.Valid(disabled));
    const Opt<SamplerDesc> disabled_desc = device.GetSamplerDesc(disabled);
    REQUIRE(disabled_desc.has_value());
    CHECK_FALSE(disabled_desc->enable_anisotropy);
    CHECK(disabled_desc->max_anisotropy == doctest::Approx(1.0f));

    const SamplerHandle high = device.CreateSampler(SamplerDesc{true, true, true, 64.0f});
    REQUIRE(device.Valid(high));
    const Opt<SamplerDesc> high_desc = device.GetSamplerDesc(high);
    REQUIRE(high_desc.has_value());

    const SamplerHandle low = device.CreateSampler(SamplerDesc{true, false, true, 0.25f});
    REQUIRE(device.Valid(low));
    const Opt<SamplerDesc> low_desc = device.GetSamplerDesc(low);
    REQUIRE(low_desc.has_value());

    if (caps.supports_anisotropy) {
        CHECK(high_desc->enable_anisotropy);
        CHECK(high_desc->max_anisotropy == doctest::Approx(16.0f));
        CHECK(low_desc->enable_anisotropy);
        CHECK(low_desc->max_anisotropy == doctest::Approx(1.0f));
    } else {
        CHECK_FALSE(high_desc->enable_anisotropy);
        CHECK(high_desc->max_anisotropy == doctest::Approx(1.0f));
        CHECK_FALSE(low_desc->enable_anisotropy);
        CHECK(low_desc->max_anisotropy == doctest::Approx(1.0f));
    }

    device.DestroySampler(low);
    device.DestroySampler(high);
    device.DestroySampler(disabled);
    CHECK_FALSE(device.GetSamplerDesc(disabled).has_value());
}

TEST_CASE("rhi_nextgen: compute pass, indirect dispatch validation, and async queue fence stats") {
    Device device;
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK_FALSE(caps.supports_async_compute);
    CHECK(device.CompletedAsyncFence() == 0u);

    const PipelineHandle compute_pso = device.CreatePipeline(PipelineDesc{StrID{"compute_test"}, 0xC001u, "compute"});
    REQUIRE(device.Valid(compute_pso));

    const BufferHandle indirect_buf =
        device.CreateBuffer(BufferDesc{sizeof(IndirectDispatchCommand) * 2u, 4u, "indirect", BufferUsage::Indirect});
    const BufferHandle vertex_buf = device.CreateBuffer(BufferDesc{32u, 16u, "vb", BufferUsage::Vertex});
    REQUIRE(device.Valid(indirect_buf));
    REQUIRE(device.Valid(vertex_buf));

    const CommandListHandle cmd = device.BeginCommandList(QueueKind::Graphics);
    // Indirect dispatch outside a compute pass must fail.
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect_buf, 0u));

    ComputePassDesc async_pass{};
    async_pass.debug_name = "async_cull";
    async_pass.queue = QueueKind::AsyncCompute;
    REQUIRE(device.CmdBeginComputePass(cmd, async_pass));

    // Must bind a compute pipeline before indirect dispatch.
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect_buf, 0u));
    device.CmdBindComputePipeline(cmd, compute_pso);

    // Reject wrong usage, unaligned offset, and out-of-bounds offset.
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, vertex_buf, 0u));
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect_buf, 2u));
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect_buf, sizeof(IndirectDispatchCommand) + 4u));

    device.CmdDispatch(cmd, 4u, 2u, 1u);
    CHECK(device.CmdDispatchIndirect(cmd, indirect_buf, 0u));
    device.CmdEndComputePass(cmd);

    // Transitioning into a graphics pass after async compute increments sync counter.
    device.CmdBeginPass(cmd, RenderPassDesc{"gfx_after_async"});
    device.CmdEndPass(cmd);

    const FrameStats stats = device.Submit(cmd);
    CHECK(stats.compute_pass_count == 1u);
    CHECK(stats.dispatch_calls == 2u);
    CHECK(stats.indirect_dispatch_calls == 1u);
    CHECK(stats.async_compute_dispatches == 2u);
    CHECK(stats.async_queue_syncs == 1u);
    CHECK(stats.async_fence_value == 1u);
    CHECK(stats.pass_count == 1u);
    CHECK(device.CompletedAsyncFence() == 1u);

    // A dedicated async compute command list also advances the monotonic fence on submit.
    const CommandListHandle async_cmd = device.BeginCommandList(QueueKind::AsyncCompute);
    ComputePassDesc second_async{};
    second_async.debug_name = "async_particles";
    second_async.queue = QueueKind::AsyncCompute;
    REQUIRE(device.CmdBeginComputePass(async_cmd, second_async));
    device.CmdBindComputePipeline(async_cmd, compute_pso);
    device.CmdDispatch(async_cmd, 8u, 1u, 1u);
    device.CmdEndComputePass(async_cmd);
    const FrameStats async_stats = device.Submit(async_cmd);

    CHECK(async_stats.compute_pass_count == 1u);
    CHECK(async_stats.async_compute_dispatches == 1u);
    CHECK(async_stats.async_queue_syncs == 1u);
    CHECK(async_stats.async_fence_value == 2u);
    CHECK(device.CompletedAsyncFence() == 2u);

    device.DestroyBuffer(vertex_buf);
    device.DestroyBuffer(indirect_buf);
    device.DestroyPipeline(compute_pso);
}

TEST_CASE("rhi_nextgen: software_rasterizer_clamps_feature_tier_to_basic") {
    DeviceCapabilities hw{};
    hw.max_fragment_samplers = 16u;
    hw.supports_hdr_float = true;
    hw.supports_compute = true;
    hw.supports_depth_mrt = true;
    hw.supports_msaa_4x = true;
    CHECK(ClassifyFeatureTier(hw) == FeatureTier::Ultra);

    DeviceCapabilities sw = hw;
    sw.is_software_rasterizer = true;
    CHECK(ClassifyFeatureTier(sw) == FeatureTier::Basic);

    DeviceCapabilities handheld = hw;
    handheld.is_handheld_apu = true;
    handheld.supports_r11g11b10_float = true;
    CHECK(ClassifyFeatureTier(handheld) == FeatureTier::Standard);
    CHECK(SelectHdrTargetFormat(handheld) == TextureFormat::R11G11B10Float);

    DeviceCapabilities igpu = hw;
    igpu.is_low_power_igpu = true;
    igpu.supports_r11g11b10_float = true;
    CHECK(ClassifyFeatureTier(igpu) == FeatureTier::Standard);
    CHECK(SelectHdrTargetFormat(igpu) == TextureFormat::R11G11B10Float);

    DeviceCapabilities discrete = hw;
    discrete.supports_r11g11b10_float = true;
    CHECK(SelectHdrTargetFormat(discrete) == TextureFormat::RGBA16Float);

    DeviceCapabilities r11_only{};
    r11_only.supports_r11g11b10_float = true;
    CHECK(HasHdrTargetSupport(r11_only));
    CHECK(SelectHdrTargetFormat(r11_only) == TextureFormat::R11G11B10Float);
}

TEST_CASE("rhi_nextgen: max_texture_dim guard rejects oversized textures") {
    Device device;
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK(caps.max_texture_dim >= kSwiftShaderMaxTextureDim);
    if (caps.is_swiftshader) {
        CHECK(caps.max_texture_dim == kSwiftShaderMaxTextureDim);
    }

    TextureDesc oversized_desc{};
    oversized_desc.width = caps.max_texture_dim + 1u;
    oversized_desc.height = 16u;
    oversized_desc.format = TextureFormat::RGBA8Unorm;
    oversized_desc.render_target = false;
    oversized_desc.sampled = true;
    const TextureHandle oversized = device.CreateTexture(oversized_desc);
    CHECK_FALSE(device.Valid(oversized));
}

TEST_CASE("rhi_nextgen: cycling_defaults_format_probing_shader_intersection_and_compute_samplers") {
    // ColorAttachmentDesc / DepthAttachmentDesc default cycle = false; safe cycling only when dead & non-swapchain.
    const ColorAttachmentDesc default_color{};
    const DepthAttachmentDesc default_depth{};
    CHECK_FALSE(default_color.cycle);
    CHECK_FALSE(default_depth.cycle);
    CHECK_FALSE(ResolveAttachmentCycle(false, LoadOp::Clear, false));
    CHECK_FALSE(ResolveAttachmentCycle(true, LoadOp::Load, false));
    CHECK_FALSE(ResolveAttachmentCycle(true, LoadOp::Clear, true));
    CHECK_FALSE(ResolveAttachmentCycle(true, LoadOp::DontCare, true));
    CHECK(ResolveAttachmentCycle(true, LoadOp::Clear, false));
    CHECK(ResolveAttachmentCycle(true, LoadOp::DontCare, false));

    // Depth, sRGB, and HDR target format helpers.
    CHECK(IsDepthTextureFormat(TextureFormat::D32Float));
    CHECK(IsDepthTextureFormat(TextureFormat::D24Unorm));
    CHECK_FALSE(IsDepthTextureFormat(TextureFormat::RGBA8Unorm));
    CHECK(IsSrgbTextureFormat(TextureFormat::RGBA8UnormSrgb));
    CHECK(IsSrgbTextureFormat(TextureFormat::BGRA8UnormSrgb));
    CHECK_FALSE(IsSrgbTextureFormat(TextureFormat::RGBA8Unorm));
    CHECK(NeedsShaderSrgbEncode(TextureFormat::RGBA8Unorm));
    CHECK(NeedsShaderSrgbEncode(TextureFormat::BGRA8Unorm));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::RGBA8UnormSrgb));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::BGRA8UnormSrgb));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::RGBA16Float));

    DeviceCapabilities no_hdr{};
    CHECK(SelectHdrTargetFormat(no_hdr) == TextureFormat::RGBA8Unorm);
    DeviceCapabilities r11_with_rgba16{};
    r11_with_rgba16.supports_r11g11b10_float = true;
    r11_with_rgba16.supports_hdr_float = true;
    r11_with_rgba16.is_handheld_apu = true;
    CHECK(SelectHdrTargetFormat(r11_with_rgba16, false) == TextureFormat::R11G11B10Float);
    CHECK(SelectHdrTargetFormat(r11_with_rgba16, true) == TextureFormat::RGBA16Float);

    // Backend shader format intersection fails cleanly when disjoint.
    CHECK(SelectShaderFormatMask(DeviceCapabilities::kShaderFormatMsl, DeviceCapabilities::kShaderFormatSpirv) == 0u);
    CHECK(SelectShaderFormatMask(DeviceCapabilities::kShaderFormatDxil, DeviceCapabilities::kShaderFormatSpirv) == 0u);
    CHECK(SelectShaderFormatMask(DeviceCapabilities::kShaderFormatSpirv | DeviceCapabilities::kShaderFormatDxil,
                                 DeviceCapabilities::kShaderFormatDxil) == DeviceCapabilities::kShaderFormatDxil);
    CHECK(SelectShaderFormatMask(DeviceCapabilities::kShaderFormatMsl,
                                 DeviceCapabilities::kShaderFormatSpirv | DeviceCapabilities::kShaderFormatMsl) ==
          DeviceCapabilities::kShaderFormatMsl);

    Device device;
    CHECK(device.CachedCapabilities().max_fragment_samplers == Device::Capabilities().max_fragment_samplers);

    // SDL_GPU forbids combining SAMPLER with COMPUTE_STORAGE_READ.
    TextureDesc invalid_storage{};
    invalid_storage.width = 8u;
    invalid_storage.height = 8u;
    invalid_storage.format = TextureFormat::RGBA8Unorm;
    invalid_storage.render_target = false;
    invalid_storage.sampled = true;
    invalid_storage.storage = true;
    invalid_storage.storage_read = true;
    CHECK_FALSE(device.Valid(device.CreateTexture(invalid_storage)));

    TextureDesc valid_sampled_write = invalid_storage;
    valid_sampled_write.storage_read = false;
    const TextureHandle sw_tex = device.CreateTexture(valid_sampled_write);
    REQUIRE(device.Valid(sw_tex));

    const SamplerHandle smp = device.CreateSampler(SamplerDesc{false, false});
    REQUIRE(device.Valid(smp));

    // Compute sampler binding & compute uniform validation.
    const CommandListHandle cmd = device.BeginCommandList();
    CHECK_FALSE(device.CmdBindComputeSampler(cmd, sw_tex, smp, 0u)); // outside compute pass
    REQUIRE(device.CmdBeginComputePass(cmd, ComputePassDesc{"compute_sampler_pass"}));
    if (Device::Backend() == RHIBackendKind::Null) {
        CHECK(device.CmdBindComputeSampler(cmd, sw_tex, smp, 0u));
        const std::array<byte, 16> udata{};
        CHECK(device.CmdPushComputeUniform(cmd, 0u, udata));
    }
    device.CmdEndComputePass(cmd);
    (void)device.Submit(cmd);

    // Destination-offset dirty-row upload retains unchanged pixels.
    const TextureHandle patch_tex =
        device.CreateTexture({4u, 4u, 1u, TextureFormat::RGBA8Unorm, "patch_tex", false, true});
    REQUIRE(device.Valid(patch_tex));
    const std::vector<byte> init_pixels(4u * 4u * 4u, byte{0x11u});
    REQUIRE(device.UploadTextureRgba8(patch_tex, init_pixels));
    const std::vector<byte> dirty_row(4u * 1u * 4u, byte{0xEEu});
    REQUIRE(device.UploadTextureRegionRgba8(patch_tex, TextureRegionUpload{0u, 2u, 4u, 1u}, dirty_row));
    std::vector<byte> readback;
    REQUIRE(device.DownloadTextureRgba8(patch_tex, readback));
    REQUIRE(readback.size() == init_pixels.size());
    CHECK(readback[0u] == byte{0x11u});           // row 0 retained
    CHECK(readback[1u * 4u * 4u] == byte{0x11u}); // row 1 retained
    CHECK(readback[2u * 4u * 4u] == byte{0xEEu}); // row 2 updated
    CHECK(readback[3u * 4u * 4u] == byte{0x11u}); // row 3 retained

    device.DestroyTexture(patch_tex);
    device.DestroySampler(smp);
    device.DestroyTexture(sw_tex);
}

} // namespace
