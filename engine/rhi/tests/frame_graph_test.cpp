#include <engine/client/frame_graph.hpp>
#include <engine/client/platform.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <stdexcept>

namespace {

using namespace client;
using namespace rhi;
using namespace rhi;
using namespace core::literals;

TEST_CASE("frame_graph_test: test_shader_pso_disk_cache") {
    const fixtures::TemporaryDirectory temporary;
    const auto cache_dir = temporary.Path() / "cache";

    ShaderCompileRequest req{};
    req.shader_id = "hd2d_billboard"_id;
    req.source_path = "shaders/hd2d_billboard.slang";
    req.source_code = "float4 main(float3 pos : POSITION) : SV_Position { return float4(pos, 1.0); }";
    req.entry_point = "main";
    req.target = ShaderTarget::NullIR;

    // Cold compile: miss -> compile_count == 1, from_cache == false
    {
        ShaderCache cache{cache_dir.string()};
        auto c1 = cache.CompileOrLoad(req);
        REQUIRE_MESSAGE(c1.has_value(), "cold shader compile failed");
        REQUIRE_MESSAGE((!c1->from_cache && cache.CompileCount() == 1u && cache.CacheHitCount() == 0u),
                        "cold compile should miss cache");

        // Warm in-memory hit: compile_count stays 1, from_cache == true
        auto c2 = cache.CompileOrLoad(req);
        REQUIRE_MESSAGE((c2.has_value() && c2->from_cache && cache.CompileCount() == 1u && cache.CacheHitCount() == 1u),
                        "warm in-memory cache hit failed");
        REQUIRE_MESSAGE((c1->content_hash == c2->content_hash && c1->ir_blob == c2->ir_blob), "cached blob mismatch");
    }

    // Fresh ShaderCache instance (simulates process restart): disk cache hit with ZERO compiles!
    {
        ShaderCache warm_cache{cache_dir.string()};
        auto c3 = warm_cache.CompileOrLoad(req);
        REQUIRE_MESSAGE((c3.has_value() && c3->from_cache), "disk cache hit failed on fresh ShaderCache");
        REQUIRE_MESSAGE((warm_cache.CompileCount() == 0u && warm_cache.CacheHitCount() == 1u),
                        "disk cache hit should incur zero compiles");
    }
}

TEST_CASE("frame_graph_test: test_frame_graph_culling_aliasing_and_hd2d") {
    Device device;
    const RHIBackendKind kind = rhi::Device::Backend();
    REQUIRE_MESSAGE((kind == RHIBackendKind::Null || kind == RHIBackendKind::SDLGPU),
                    "expected null or sdl_gpu link-seam RHI backend");

    // Verify bindless descriptor table + PSO cache
    const TextureHandle atlas = device.CreateTexture(TextureDesc{2048, 2048, 1, TextureFormat::RGBA8Unorm, "atlas"});
    const u32 bindless_slot = device.BindTextureBindless(atlas);
    REQUIRE_MESSAGE((device.Valid(atlas) && device.BindlessSlotCount() == 1u), "bindless texture registration failed");

    const PipelineHandle terrain_pso = device.CreatePipeline(PipelineDesc{"terrain"_id, 0x1111u, "terrain_pso"});
    const PipelineHandle sprite_pso = device.CreatePipeline(PipelineDesc{"sprite"_id, 0x2222u, "sprite_pso"});
    const PipelineHandle agx_pso = device.CreatePipeline(PipelineDesc{"agx"_id, 0x3333u, "agx_pso"});
    const auto exported = device.ExportPsoCache(agx_pso);
    REQUIRE_MESSAGE((exported.has_value() && device.LoadPsoCache(*exported)), "PSO cache export/load failed");

    // Verify AgX tone-mapping curve maps HDR smoothly into [0, 1]
    const Vec3 ldr = AgxTonemap(Vec3{12.0f, 4.0f, 1.0f});
    REQUIRE_MESSAGE((ldr.x > 0.0f && ldr.x <= 1.0f && ldr.y > 0.0f && ldr.y <= 1.0f && ldr.z > 0.0f && ldr.z <= 1.0f),
                    "AgX tonemap out of [0, 1] range");

    // Build baseline HD-2D FrameGraph + one unreferenced dead pass + non-overlapping transient for aliasing
    FrameGraph fg;
    const FGResourceHandle dead_tex =
        fg.CreateTexture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "dead_tex"});
    fg.AddPass(
        "unused_debug_pass", {{dead_tex, FGAccess::Write}}, false,
        +[](Device&, CommandListHandle) { throw std::runtime_error("dead pass must be culled!"); });

    // Non-overlapping transient pass feeding into an early transient before HD-2D
    const FGResourceHandle shadow_tmp =
        fg.CreateTexture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "early_tmp"});
    const FGResourceHandle shadow_tmp2 =
        fg.CreateTexture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "late_tmp"});
    fg.AddPass(
        "pre_pass", {{shadow_tmp, FGAccess::Write}}, true, +[](Device& d, CommandListHandle c) {
            d.CmdBeginPass(c, RenderPassDesc{"pre_pass", {}, {}, false, Vec4{0.0f}});
            d.CmdEndPass(c);
        });
    fg.AddPass(
        "post_pass", {{shadow_tmp2, FGAccess::Write}}, true, +[](Device& d, CommandListHandle c) {
            d.CmdBeginPass(c, RenderPassDesc{"post_pass", {}, {}, false, Vec4{0.0f}});
            d.CmdEndPass(c);
        });

    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 3600u, terrain_pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{0.0f, 0.0f, 5.0f}, Vec2{1.0f, 2.0f}, 5.0f, bindless_slot});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{2.0f, 0.0f, 1.0f}, Vec2{1.0f, 2.0f}, 1.0f, bindless_slot});
    scene.sprite_pipeline = sprite_pso;
    scene.agx_pipeline = agx_pso;

    BuildHd2dPipeline(fg, scene);

    const FGCompileResult compiled = fg.Compile();
    REQUIRE_MESSAGE(compiled.culled_passes == 1u, "expected 1 dead pass culled");
    REQUIRE_MESSAGE(compiled.derived_barriers > 0u, "expected derived barriers > 0");
    REQUIRE_MESSAGE(compiled.aliased_resources >= 1u, "expected non-overlapping transient resources to alias");

    const FrameStats stats1 = fg.Execute(device);
    const FrameStats stats2 = fg.Execute(device);
    REQUIRE_MESSAGE(stats1.pass_count == 5u, "expected 5 executed passes (pre + post + 3 HD-2D)");
    REQUIRE_MESSAGE(stats1.draw_calls == 3u, "expected 3 draw calls (terrain + sprites + AgX fullscreen)");
    REQUIRE_MESSAGE(stats1.barrier_count == compiled.derived_barriers, "executed barrier count mismatch");
    if (kind == RHIBackendKind::Null) {
        REQUIRE_MESSAGE((stats1.frame_hash != 0u && stats1.frame_hash == stats2.frame_hash),
                        "frame hash must be deterministic on null backend");
    } else {
        REQUIRE_MESSAGE(stats1.frame_hash == stats2.frame_hash, "frame hash must be consistent");
    }

    // Transient textures are reused across Execute() calls without recreating on every frame.
    CHECK(fg.TransientPoolSize() == compiled.physical_slots);
    fg.ReleaseTransientTextures(device);
    CHECK(fg.TransientPoolSize() == 0u);

    device.DestroyPipeline(terrain_pso);
    device.DestroyPipeline(sprite_pso);
    device.DestroyPipeline(agx_pso);
    device.DestroyTexture(atlas);
}

TEST_CASE("frame_graph_test: usage_key_isolation_and_5stage_sampleable_intermediate") {
    Device device;
    FrameGraph fg;

    // Non-overlapping textures with different usage flags (sampled=false vs sampled=true) MUST NOT alias.
    const FGResourceHandle write_only =
        fg.CreateTexture(TextureDesc{256, 256, 1, TextureFormat::RGBA8Unorm, "write_only", true, false});
    const FGResourceHandle sampleable =
        fg.CreateTexture(TextureDesc{256, 256, 1, TextureFormat::RGBA8Unorm, "sampleable", true, true});
    fg.AddPass("p0", {{write_only, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    fg.AddPass("p1", {{sampleable, FGAccess::Write}}, true, +[](Device&, CommandListHandle) {});
    const FGCompileResult usage_res = fg.Compile();
    CHECK(usage_res.aliased_resources == 0u);
    CHECK(usage_res.physical_slots == 2u);

    // Full 5-stage executable HD-2D pipeline: terrain -> sprites -> tonemap(sampleable) -> mod_post -> write-only
    // swapchain.
    fg.Reset();
    const PipelineHandle pso = device.CreatePipeline(PipelineDesc{"stage"_id, 0x5555u, "stage"});
    const TextureHandle fake_swap =
        device.CreateTexture(TextureDesc{320, 240, 1, TextureFormat::RGBA8Unorm, "fake_swap", true, false});
    Hd2dSceneSubmission scene{};
    scene.target_width = 320u;
    scene.target_height = 240u;
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 300u, pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{0.0f}, Vec2{1.0f}, 2.0f, 0u});
    scene.sprite_pipeline = pso;
    scene.agx_pipeline = pso;
    scene.mod_post_pipeline = pso;
    scene.present_pipeline = pso;
    scene.swapchain_target = fake_swap;
    BuildHd2dPipeline(fg, scene);

    const FGCompileResult compiled5 = fg.Compile();
    CHECK(compiled5.alive_passes == 5u);
    CHECK(compiled5.culled_passes == 0u);
    const FrameStats stats = fg.Execute(device);
    CHECK(stats.pass_count == 5u);
    CHECK(stats.draw_calls == 5u);

    fg.ReleaseTransientTextures(device);
    device.DestroyTexture(fake_swap);
    device.DestroyPipeline(pso);
}

TEST_CASE("frame_graph_test: test_headless_platform") {
    HeadlessPlatform plat;
    REQUIRE_MESSAGE(plat.Initialize(WindowDesc{"HeadlessTest", 1920, 1080, true}), "HeadlessPlatform init failed");
    REQUIRE_MESSAGE((plat.FramebufferSize() == UVec2(1920, 1080) && !plat.ShouldClose()),
                    "HeadlessPlatform state wrong");
    plat.PollEvents();
    plat.Shutdown();
    REQUIRE_MESSAGE(plat.ShouldClose(), "HeadlessPlatform shutdown did not mark closed");
}

TEST_CASE("frame_graph_test: rhi_capabilities_and_strict_contract_validation") {
    Device device;
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK(caps.max_fragment_samplers >= 8u);
    CHECK(caps.max_vertex_uniform_slots >= 4u);
    CHECK(caps.max_fragment_uniform_slots >= 4u);
    CHECK(caps.max_uniform_slot_bytes >= 64u);
    CHECK(caps.supports_instanced_draw);
    CHECK(caps.supports_r8_textures);
    CHECK(MakeVulkanApiVersion(1u, 3u) == 0x00403000u);
    CHECK(MakeVulkanApiVersion(1u, 1u) == 0x00401000u);
    CHECK(MakeVulkanApiVersion(1u, 0u) == 0x00400000u);
    CHECK_FALSE(caps.supports_depth_clamping);
    CHECK_FALSE(caps.supports_clip_distance);
    CHECK_FALSE(caps.supports_indirect_draw_first_instance);

    // R8Unorm accepts upload_texture_r8, and rejects RGBA8 upload/download without touching caller buffer.
    const TextureHandle r8 = device.CreateTexture({4u, 4u, 1u, TextureFormat::R8Unorm, "r8_tex", false, true});
    const TextureHandle rgba = device.CreateTexture({4u, 4u, 1u, TextureFormat::RGBA8Unorm, "rgba_tex", true, true});
    REQUIRE(device.Valid(r8));
    REQUIRE(device.Valid(rgba));

    const std::vector<byte> r8_data(16u, byte{0x7Fu});
    const std::vector<byte> rgba_data(64u, byte{0x44u});
    const std::vector<byte> sentinel{byte{0xDEu}, byte{0xADu}};
    CHECK(device.UploadTextureR8(r8, r8_data));
    CHECK_FALSE(device.UploadTextureR8(rgba, r8_data));
    CHECK_FALSE(device.UploadTextureRgba8(r8, rgba_data));
    std::vector<byte> dst = sentinel;
    CHECK_FALSE(device.DownloadTextureRgba8(r8, dst));
    CHECK(dst == sentinel);

    // Index buffer stride & format validation.
    CHECK_FALSE(device.Valid(device.CreateBuffer({12u, 3u, "bad_ib_stride", BufferUsage::Index})));
    CHECK_FALSE(device.Valid(device.CreateBuffer({10u, 4u, "bad_ib_align", BufferUsage::Index})));
    const BufferHandle vb = device.CreateBuffer({64u, 16u, "vb", BufferUsage::Vertex});
    const BufferHandle ib16 = device.CreateBuffer({12u, 2u, "ib16", BufferUsage::Index});
    const PipelineHandle pso = device.CreatePipeline(PipelineDesc{"idx"_id, 0x42u, "idx"});
    REQUIRE(device.Valid(vb));
    REQUIRE(device.Valid(ib16));

    const CommandListHandle cmd = device.BeginCommandList();
    const std::array<TextureHandle, 1> targets{rgba};
    device.CmdBeginPass(cmd, RenderPassDesc{"contract_pass", targets, {}, false, Vec4{0.0f}});
    device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    REQUIRE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
    // Drawing before binding a pipeline must fail cleanly on all backends.
    CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));

    device.CmdBindPipeline(cmd, pso);

    // Scissor rejects negative coordinates; accepts valid rect.
    CHECK_FALSE(device.CmdSetScissor(cmd, ScissorRect{-1, 0, 4u, 4u}));
    CHECK(device.CmdSetScissor(cmd, ScissorRect{0, 0, 4u, 4u}));

    // Uniform push rejects oversized payload and out-of-range slot (zero silent clipping).
    const std::vector<byte> ok_u(caps.max_uniform_slot_bytes, byte{1u});
    const std::vector<byte> big_u(static_cast<usize>(caps.max_uniform_slot_bytes) + 4u, byte{1u});
    CHECK(device.CmdPushVertexUniform(cmd, 0u, ok_u));
    CHECK(device.CmdPushFragmentUniform(cmd, 0u, ok_u));
    CHECK_FALSE(device.CmdPushVertexUniform(cmd, 0u, big_u));
    CHECK_FALSE(device.CmdPushFragmentUniform(cmd, 0u, big_u));
    CHECK_FALSE(device.CmdPushVertexUniform(cmd, caps.max_vertex_uniform_slots, ok_u));
    CHECK_FALSE(device.CmdPushFragmentUniform(cmd, caps.max_fragment_uniform_slots, ok_u));

    // IB format mismatch & misaligned offset rejected; matching Uint16 accepted.
    CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint32, 0u));
    CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 1u));
    CHECK_FALSE(device.CmdBindIndexBuffer(cmd, vb, IndexFormat::Uint16, 0u));
    CHECK(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));

    // Binding an index buffer as a vertex buffer must be rejected on all backends (never passed to GPU VB bind).
    device.CmdBindVertexBuffer(cmd, ib16, 0u, 0u);
    CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
    device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);

    // Out-of-bounds index range, zero instances, positive-base out-of-range, and unsupported negative base vertex.
    CHECK_FALSE(device.CmdDrawIndexed(cmd, 7u, 1u, 0u, 0));
    CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 0u, 0u, 0));
    CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 4)); // vb has 4 vertices (64 / 16)
    if (!caps.supports_negative_vertex_offset) {
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, -1));
    }
    CHECK(device.CmdDrawIndexed(cmd, 6u, 2u, 0u, 0));

    device.CmdEndPass(cmd);
    const FrameStats stats = device.Submit(cmd);
    CHECK(stats.draw_calls == 1u);

    device.DestroyPipeline(pso);
    device.DestroyBuffer(ib16);
    device.DestroyBuffer(vb);
    device.DestroyTexture(rgba);
    device.DestroyTexture(r8);
}
} // namespace
