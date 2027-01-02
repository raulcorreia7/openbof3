#include <engine/rhi/rhi.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>

namespace {

using namespace rhi;

Device& SharedDevice() {
    static Device dev;
    return dev;
}

TEST_CASE("rhi_nextgen: sampler anisotropy clamps cleanly against device capabilities") {
    Device& device = SharedDevice();
    const bool aniso = Device::Capabilities().supports_anisotropy;
    struct Case {
        SamplerDesc desc;
        bool expect_enable;
        f32 expect_max;
    };
    const std::array cases{
        Case{{true, false, false, 8.0f}, false, 1.0f},
        Case{{true, true, true, 64.0f}, aniso, aniso ? 16.0f : 1.0f},
        Case{{true, false, true, 0.25f}, aniso, 1.0f},
    };
    for (const auto& c : cases) {
        const SamplerHandle h = device.CreateSampler(c.desc);
        REQUIRE(device.Valid(h));
        const auto got = device.GetSamplerDesc(h);
        REQUIRE(got.has_value());
        CHECK(got->enable_anisotropy == c.expect_enable);
        CHECK(got->max_anisotropy == doctest::Approx(c.expect_max));
        device.DestroySampler(h);
        CHECK_FALSE(device.GetSamplerDesc(h).has_value());
    }
}

TEST_CASE("rhi_nextgen: compute pass, indirect dispatch validation, and async queue fence stats") {
    Device& device = SharedDevice();
    CHECK_FALSE(Device::Capabilities().supports_async_compute);
    const u64 base_fence = device.CompletedAsyncFence();

    const PipelineHandle pso = device.CreatePipeline(PipelineDesc{StrID{"compute_test"}, 0xC001u, "compute"});
    const BufferHandle indirect =
        device.CreateBuffer(BufferDesc{sizeof(IndirectDispatchCommand) * 2u, 4u, "indirect", BufferUsage::Indirect});
    const BufferHandle vb = device.CreateBuffer(BufferDesc{32u, 16u, "vb", BufferUsage::Vertex});
    REQUIRE((device.Valid(pso) && device.Valid(indirect) && device.Valid(vb)));

    const CommandListHandle cmd = device.BeginCommandList(QueueKind::Graphics);
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect, 0u)); // outside compute pass

    ComputePassDesc async_pass{};
    async_pass.debug_name = "async_cull";
    async_pass.queue = QueueKind::AsyncCompute;
    REQUIRE(device.CmdBeginComputePass(cmd, async_pass));
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect, 0u)); // no pipeline bound
    device.CmdBindComputePipeline(cmd, pso);
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, vb, 0u));                                         // wrong usage
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect, 2u));                                   // unaligned
    CHECK_FALSE(device.CmdDispatchIndirect(cmd, indirect, sizeof(IndirectDispatchCommand) + 4u)); // OOB

    device.CmdDispatch(cmd, 4u, 2u, 1u);
    CHECK(device.CmdDispatchIndirect(cmd, indirect, 0u));
    device.CmdEndComputePass(cmd);
    device.CmdBeginPass(cmd, RenderPassDesc{"gfx_after_async"});
    device.CmdEndPass(cmd);

    const FrameStats s = device.Submit(cmd);
    CHECK((s.compute_pass_count == 1u && s.dispatch_calls == 2u && s.indirect_dispatch_calls == 1u));
    CHECK((s.async_compute_dispatches == 2u && s.async_queue_syncs == 1u && s.async_fence_value == base_fence + 1u));
    CHECK((s.pass_count == 1u && device.CompletedAsyncFence() == base_fence + 1u));

    const CommandListHandle acmd = device.BeginCommandList(QueueKind::AsyncCompute);
    ComputePassDesc second{};
    second.debug_name = "async_particles";
    second.queue = QueueKind::AsyncCompute;
    REQUIRE(device.CmdBeginComputePass(acmd, second));
    device.CmdBindComputePipeline(acmd, pso);
    device.CmdDispatch(acmd, 8u, 1u, 1u);
    device.CmdEndComputePass(acmd);
    const FrameStats as = device.Submit(acmd);
    CHECK((as.compute_pass_count == 1u && as.async_compute_dispatches == 1u && as.async_queue_syncs == 1u));
    CHECK((as.async_fence_value == base_fence + 2u && device.CompletedAsyncFence() == base_fence + 2u));

    device.DestroyBuffer(vb);
    device.DestroyBuffer(indirect);
    device.DestroyPipeline(pso);
}

void CheckTextureTransfers(Device& device) {
    // Regions use level-local coordinates. Updating a smaller level preserves the base pixels.
    CHECK_FALSE(
        device.Valid(device.CreateTexture({4u, 4u, 4u, TextureFormat::RGBA8Unorm, "excess_levels", false, true})));
    const TextureHandle patch_tex =
        device.CreateTexture({4u, 4u, 3u, TextureFormat::RGBA8Unorm, "patch_tex", false, true});
    REQUIRE(device.Valid(patch_tex));
    const std::vector<byte> init_pixels(64u, byte{0x11u});
    REQUIRE(device.UploadTextureRgba8(patch_tex, init_pixels));
    const std::array<byte, 4> texel{byte{0xCCu}};
    CHECK_FALSE(device.UploadTextureRegionRgba8(patch_tex, {0u, 0u, 1u, 1u, 3u}, texel));
    CHECK_FALSE(device.UploadTextureRegionRgba8(patch_tex, {1u, 0u, 1u, 1u, 2u}, texel));
    REQUIRE(device.UploadTextureRegionRgba8(patch_tex, {0u, 0u, 1u, 1u, 2u}, texel));
    std::array<byte, 66> storage{};
    const auto pixels = MutByteSpan{storage}.subspan(1u, init_pixels.size());
    CHECK_FALSE(device.DownloadTextureRgba8(patch_tex, pixels.first(pixels.size() - 1u)));
    CHECK_FALSE(device.DownloadTextureRgba8(patch_tex, storage));
    CHECK(std::ranges::all_of(storage, [](byte b) { return b == byte{}; }));
    REQUIRE(device.DownloadTextureRgba8(patch_tex, pixels));
    CHECK(std::ranges::equal(pixels, init_pixels));
    CHECK((storage.front() == byte{} && storage.back() == byte{}));

    // A base-level patch changes only the requested row.
    std::array<byte, 16> row{};
    row.fill(byte{0xEEu});
    REQUIRE(device.UploadTextureRegionRgba8(patch_tex, {0u, 2u, 4u, 1u}, row));
    std::vector<byte> readback;
    REQUIRE(device.DownloadTextureRgba8(patch_tex, readback));
    auto expected = init_pixels;
    std::ranges::copy(row, expected.begin() + 2u * row.size());
    CHECK(readback == expected);
    device.DestroyTexture(patch_tex);
}

TEST_CASE("rhi_nextgen: feature_tier_hdr_format_and_max_texture_dim") {
    DeviceCapabilities hw{};
    hw.max_fragment_samplers = 16u;
    hw.supports_hdr_float = true;
    hw.supports_compute = true;
    hw.supports_depth_mrt = true;
    hw.supports_msaa_4x = true;
    CHECK(ClassifyFeatureTier(hw) == FeatureTier::Ultra);

    auto with = [&](auto fn) {
        DeviceCapabilities c = hw;
        fn(c);
        return c;
    };
    CHECK(ClassifyFeatureTier(with([](auto& c) { c.is_software_rasterizer = true; })) == FeatureTier::Basic);

    const auto handheld = with([](auto& c) { c.is_handheld_apu = c.supports_r11g11b10_float = true; });
    const auto igpu = with([](auto& c) { c.is_low_power_igpu = c.supports_r11g11b10_float = true; });
    const auto discrete = with([](auto& c) { c.supports_r11g11b10_float = true; });
    CHECK(ClassifyFeatureTier(handheld) == FeatureTier::Standard);
    CHECK(ClassifyFeatureTier(igpu) == FeatureTier::Standard);
    CHECK(SelectHdrTargetFormat(handheld) == TextureFormat::R11G11B10Float);
    CHECK(SelectHdrTargetFormat(handheld, true) == TextureFormat::RGBA16Float);
    CHECK(SelectHdrTargetFormat(igpu) == TextureFormat::R11G11B10Float);
    CHECK(SelectHdrTargetFormat(discrete) == TextureFormat::RGBA16Float);
    CHECK(SelectHdrTargetFormat(DeviceCapabilities{}) == TextureFormat::RGBA8Unorm);

    DeviceCapabilities r11_only{};
    r11_only.supports_r11g11b10_float = true;
    CHECK(HasHdrTargetSupport(r11_only));
    CHECK(SelectHdrTargetFormat(r11_only) == TextureFormat::R11G11B10Float);

    Device& device = SharedDevice();
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK(caps.max_texture_dim >= kSwiftShaderMaxTextureDim);
    if (caps.is_swiftshader) CHECK(caps.max_texture_dim == kSwiftShaderMaxTextureDim);
    TextureDesc oversized{};
    oversized.width = caps.max_texture_dim + 1u;
    oversized.height = 16u;
    oversized.format = TextureFormat::RGBA8Unorm;
    oversized.sampled = true;
    CHECK_FALSE(device.Valid(device.CreateTexture(oversized)));

    CheckTextureTransfers(device);
}

TEST_CASE("rhi_nextgen: cycling_defaults_format_probing_shader_intersection_and_compute_samplers") {
    CHECK_FALSE(ColorAttachmentDesc{}.cycle);
    CHECK_FALSE(DepthAttachmentDesc{}.cycle);
    const std::array cycle_cases{
        std::tuple{false, LoadOp::Clear, false, false}, std::tuple{true, LoadOp::Load, false, false},
        std::tuple{true, LoadOp::Clear, true, false},   std::tuple{true, LoadOp::DontCare, true, false},
        std::tuple{true, LoadOp::Clear, false, true},   std::tuple{true, LoadOp::DontCare, false, true},
    };
    for (const auto& [req, op, swap, exp] : cycle_cases) CHECK(ResolveAttachmentCycle(req, op, swap) == exp);

    CHECK((IsDepthTextureFormat(TextureFormat::D32Float) && IsDepthTextureFormat(TextureFormat::D24Unorm)));
    CHECK_FALSE(IsDepthTextureFormat(TextureFormat::RGBA8Unorm));
    CHECK((IsSrgbTextureFormat(TextureFormat::RGBA8UnormSrgb) && IsSrgbTextureFormat(TextureFormat::BGRA8UnormSrgb)));
    CHECK_FALSE(IsSrgbTextureFormat(TextureFormat::RGBA8Unorm));
    CHECK((NeedsShaderSrgbEncode(TextureFormat::RGBA8Unorm) && NeedsShaderSrgbEncode(TextureFormat::BGRA8Unorm)));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::RGBA8UnormSrgb));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::BGRA8UnormSrgb));
    CHECK_FALSE(NeedsShaderSrgbEncode(TextureFormat::RGBA16Float));

    constexpr u32 kSpirv = DeviceCapabilities::kShaderFormatSpirv;
    constexpr u32 kDxil = DeviceCapabilities::kShaderFormatDxil;
    constexpr u32 kMsl = DeviceCapabilities::kShaderFormatMsl;
    CHECK(SelectShaderFormatMask(kMsl, kSpirv) == 0u);
    CHECK(SelectShaderFormatMask(kDxil, kSpirv) == 0u);
    CHECK(SelectShaderFormatMask(kSpirv | kDxil, kDxil) == kDxil);
    CHECK(SelectShaderFormatMask(kMsl, kSpirv | kMsl) == kMsl);

    Device& device = SharedDevice();
    CHECK(device.CachedCapabilities().max_fragment_samplers == Device::Capabilities().max_fragment_samplers);

    // SDL_GPU forbids combining SAMPLER with COMPUTE_STORAGE_READ.
    TextureDesc desc{8u, 8u, 1u, TextureFormat::RGBA8Unorm, {}, false, true, true, true};
    CHECK_FALSE(device.Valid(device.CreateTexture(desc)));
    desc.storage_read = false;
    const TextureHandle sw_tex = device.CreateTexture(desc);
    const SamplerHandle smp = device.CreateSampler(SamplerDesc{false, false});
    REQUIRE((device.Valid(sw_tex) && device.Valid(smp)));

    const CommandListHandle cmd = device.BeginCommandList();
    CHECK_FALSE(device.CmdBindComputeSampler(cmd, sw_tex, smp, 0u));
    REQUIRE(device.CmdBeginComputePass(cmd, ComputePassDesc{"compute_sampler_pass"}));
    if (Device::Backend() == RHIBackendKind::Null) {
        CHECK(device.CmdBindComputeSampler(cmd, sw_tex, smp, 0u));
        const std::array<byte, 16> udata{};
        CHECK(device.CmdPushComputeUniform(cmd, 0u, udata));
    }
    device.CmdEndComputePass(cmd);
    (void)device.Submit(cmd);

    device.DestroySampler(smp);
    device.DestroyTexture(sw_tex);
}

} // namespace
