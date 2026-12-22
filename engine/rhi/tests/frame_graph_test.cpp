#include <engine/client/frame_graph.hpp>
#include <engine/client/platform.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/slang/shader_compiler.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <stdexcept>

namespace {

using namespace client;
using namespace rhi;
using namespace slang;
using namespace core::literals;

TEST_CASE("frame_graph_test: test_shader_pso_disk_cache") {
    const fixtures::TemporaryDirectory temporary;
    const auto cache_dir = temporary.path() / "cache";

    ShaderCompileRequest req{};
    req.shader_id = "hd2d_billboard"_id;
    req.source_path = "shaders/hd2d_billboard.slang";
    req.source_code = "float4 main(float3 pos : POSITION) : SV_Position { return float4(pos, 1.0); }";
    req.entry_point = "main";
    req.target = ShaderTarget::NullIR;

    // Cold compile: miss -> compile_count == 1, from_cache == false
    {
        ShaderCache cache{cache_dir.string()};
        auto c1 = cache.compile_or_load(req);
        REQUIRE_MESSAGE(c1.has_value(), "cold shader compile failed");
        REQUIRE_MESSAGE((!c1->from_cache && cache.compile_count() == 1u && cache.cache_hit_count() == 0u),
                        "cold compile should miss cache");

        // Warm in-memory hit: compile_count stays 1, from_cache == true
        auto c2 = cache.compile_or_load(req);
        REQUIRE_MESSAGE(
            (c2.has_value() && c2->from_cache && cache.compile_count() == 1u && cache.cache_hit_count() == 1u),
            "warm in-memory cache hit failed");
        REQUIRE_MESSAGE((c1->content_hash == c2->content_hash && c1->ir_blob == c2->ir_blob), "cached blob mismatch");
    }

    // Fresh ShaderCache instance (simulates process restart): disk cache hit with ZERO compiles!
    {
        ShaderCache warm_cache{cache_dir.string()};
        auto c3 = warm_cache.compile_or_load(req);
        REQUIRE_MESSAGE((c3.has_value() && c3->from_cache), "disk cache hit failed on fresh ShaderCache");
        REQUIRE_MESSAGE((warm_cache.compile_count() == 0u && warm_cache.cache_hit_count() == 1u),
                        "disk cache hit should incur zero compiles");
    }
}

TEST_CASE("frame_graph_test: test_frame_graph_culling_aliasing_and_hd2d") {
    Device device;
    const RHIBackendKind kind = rhi::Device::backend();
    REQUIRE_MESSAGE((kind == RHIBackendKind::Null || kind == RHIBackendKind::SDLGPU),
                    "expected null or sdl_gpu link-seam RHI backend");

    // Verify bindless descriptor table + PSO cache
    const TextureHandle atlas = device.create_texture(TextureDesc{2048, 2048, 1, TextureFormat::RGBA8Unorm, "atlas"});
    const u32 bindless_slot = device.bind_texture_bindless(atlas);
    REQUIRE_MESSAGE((device.valid(atlas) && device.bindless_slot_count() == 1u),
                    "bindless texture registration failed");

    const PipelineHandle terrain_pso = device.create_pipeline(PipelineDesc{"terrain"_id, 0x1111u, "terrain_pso"});
    const PipelineHandle sprite_pso = device.create_pipeline(PipelineDesc{"sprite"_id, 0x2222u, "sprite_pso"});
    const PipelineHandle agx_pso = device.create_pipeline(PipelineDesc{"agx"_id, 0x3333u, "agx_pso"});
    const auto exported = device.export_pso_cache(agx_pso);
    REQUIRE_MESSAGE((exported.has_value() && device.load_pso_cache(*exported)), "PSO cache export/load failed");

    // Verify AgX tone-mapping curve maps HDR smoothly into [0, 1]
    const Vec3 ldr = agx_tonemap(Vec3{12.0f, 4.0f, 1.0f});
    REQUIRE_MESSAGE((ldr.x > 0.0f && ldr.x <= 1.0f && ldr.y > 0.0f && ldr.y <= 1.0f && ldr.z > 0.0f && ldr.z <= 1.0f),
                    "AgX tonemap out of [0, 1] range");

    // Build baseline HD-2D FrameGraph + one unreferenced dead pass + non-overlapping transient for aliasing
    FrameGraph fg;
    const FGResourceHandle dead_tex =
        fg.create_texture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "dead_tex"});
    fg.add_pass(FGPassDesc{
        "unused_debug_pass",
        {{dead_tex, FGAccess::Write}},
        false,
        [](Device&, CommandListHandle) { throw std::runtime_error("dead pass must be culled!"); },
    });

    // Non-overlapping transient pass feeding into an early transient before HD-2D
    const FGResourceHandle shadow_tmp =
        fg.create_texture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "early_tmp"});
    const FGResourceHandle shadow_tmp2 =
        fg.create_texture(TextureDesc{1920, 1080, 1, TextureFormat::RGBA16Float, "late_tmp"});
    fg.add_pass(FGPassDesc{
        "pre_pass",
        {{shadow_tmp, FGAccess::Write}},
        true,
        [](Device& d, CommandListHandle c) {
            d.cmd_begin_pass(c, RenderPassDesc{"pre_pass", {}, {}, false, Vec4{0.0f}});
            d.cmd_end_pass(c);
        },
    });
    fg.add_pass(FGPassDesc{
        "post_pass",
        {{shadow_tmp2, FGAccess::Write}},
        true,
        [](Device& d, CommandListHandle c) {
            d.cmd_begin_pass(c, RenderPassDesc{"post_pass", {}, {}, false, Vec4{0.0f}});
            d.cmd_end_pass(c);
        },
    });

    Hd2dSceneSubmission scene{};
    scene.terrain_meshes.push_back(MeshInstance{Mat4{1.0f}, 3600u, terrain_pso});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{0.0f, 0.0f, 5.0f}, Vec2{1.0f, 2.0f}, 5.0f, bindless_slot});
    scene.billboard_sprites.push_back(SpriteInstance{Vec3{2.0f, 0.0f, 1.0f}, Vec2{1.0f, 2.0f}, 1.0f, bindless_slot});
    scene.sprite_pipeline = sprite_pso;
    scene.agx_pipeline = agx_pso;

    build_hd2d_pipeline(fg, scene);

    const FGCompileResult compiled = fg.compile();
    REQUIRE_MESSAGE(compiled.culled_passes == 1u, "expected 1 dead pass culled");
    REQUIRE_MESSAGE(compiled.derived_barriers > 0u, "expected derived barriers > 0");
    REQUIRE_MESSAGE(compiled.aliased_resources >= 1u, "expected non-overlapping transient resources to alias");

    const FrameStats stats1 = fg.execute(device);
    const FrameStats stats2 = fg.execute(device);
    REQUIRE_MESSAGE(stats1.pass_count == 5u, "expected 5 executed passes (pre + post + 3 HD-2D)");
    REQUIRE_MESSAGE(stats1.draw_calls == 3u, "expected 3 draw calls (terrain + sprites + AgX fullscreen)");
    REQUIRE_MESSAGE(stats1.barrier_count == compiled.derived_barriers, "executed barrier count mismatch");
    REQUIRE_MESSAGE((stats1.frame_hash != 0u && stats1.frame_hash == stats2.frame_hash),
                    "frame hash must be deterministic");

    device.destroy_pipeline(terrain_pso);
    device.destroy_pipeline(sprite_pso);
    device.destroy_pipeline(agx_pso);
    device.destroy_texture(atlas);
}

TEST_CASE("frame_graph_test: test_headless_platform") {
    HeadlessPlatform plat;
    REQUIRE_MESSAGE(plat.initialize(WindowDesc{"HeadlessTest", 1920, 1080, true}), "HeadlessPlatform init failed");
    REQUIRE_MESSAGE((plat.framebuffer_size() == UVec2(1920, 1080) && !plat.should_close()),
                    "HeadlessPlatform state wrong");
    plat.poll_events();
    plat.shutdown();
    REQUIRE_MESSAGE(plat.should_close(), "HeadlessPlatform shutdown did not mark closed");
}

TEST_CASE("frame_graph_test: rhi_capabilities_and_strict_contract_validation") {
    Device device;
    const DeviceCapabilities caps = Device::capabilities();
    CHECK(caps.max_fragment_samplers >= 8u);
    CHECK(caps.max_vertex_uniform_slots >= 4u);
    CHECK(caps.max_fragment_uniform_slots >= 4u);
    CHECK(caps.max_uniform_slot_bytes >= 64u);
    CHECK(caps.supports_instanced_draw);
    CHECK(caps.supports_r8_textures);

    // R8Unorm accepts upload_texture_r8, and rejects RGBA8 upload/download without touching caller buffer.
    const TextureHandle r8 = device.create_texture({4u, 4u, 1u, TextureFormat::R8Unorm, "r8_tex", false, true});
    const TextureHandle rgba = device.create_texture({4u, 4u, 1u, TextureFormat::RGBA8Unorm, "rgba_tex", true, true});
    REQUIRE(device.valid(r8));
    REQUIRE(device.valid(rgba));

    const std::vector<byte> r8_data(16u, byte{0x7Fu});
    const std::vector<byte> rgba_data(64u, byte{0x44u});
    const std::vector<byte> sentinel{byte{0xDEu}, byte{0xADu}};
    CHECK(device.upload_texture_r8(r8, r8_data));
    CHECK_FALSE(device.upload_texture_r8(rgba, r8_data));
    CHECK_FALSE(device.upload_texture_rgba8(r8, rgba_data));
    std::vector<byte> dst = sentinel;
    CHECK_FALSE(device.download_texture_rgba8(r8, dst));
    CHECK(dst == sentinel);

    // Index buffer stride & format validation.
    CHECK_FALSE(device.valid(device.create_buffer({12u, 3u, "bad_ib_stride", BufferUsage::Index})));
    CHECK_FALSE(device.valid(device.create_buffer({10u, 4u, "bad_ib_align", BufferUsage::Index})));
    const BufferHandle vb = device.create_buffer({64u, 16u, "vb", BufferUsage::Vertex});
    const BufferHandle ib16 = device.create_buffer({12u, 2u, "ib16", BufferUsage::Index});
    const PipelineHandle pso = device.create_pipeline(PipelineDesc{"idx"_id, 0x42u, "idx"});
    REQUIRE(device.valid(vb));
    REQUIRE(device.valid(ib16));

    const CommandListHandle cmd = device.begin_command_list();
    const std::array<TextureHandle, 1> targets{rgba};
    device.cmd_begin_pass(cmd, RenderPassDesc{"contract_pass", targets, {}, false, Vec4{0.0f}});
    device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
    REQUIRE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));
    // Drawing before binding a pipeline must fail cleanly on all backends.
    CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 0));

    device.cmd_bind_pipeline(cmd, pso);

    // Scissor rejects negative coordinates; accepts valid rect.
    CHECK_FALSE(device.cmd_set_scissor(cmd, ScissorRect{-1, 0, 4u, 4u}));
    CHECK(device.cmd_set_scissor(cmd, ScissorRect{0, 0, 4u, 4u}));

    // Uniform push rejects oversized payload and out-of-range slot (zero silent clipping).
    const std::vector<byte> ok_u(caps.max_uniform_slot_bytes, byte{1u});
    const std::vector<byte> big_u(static_cast<usize>(caps.max_uniform_slot_bytes) + 4u, byte{1u});
    CHECK(device.cmd_push_vertex_uniform(cmd, 0u, ok_u));
    CHECK(device.cmd_push_fragment_uniform(cmd, 0u, ok_u));
    CHECK_FALSE(device.cmd_push_vertex_uniform(cmd, 0u, big_u));
    CHECK_FALSE(device.cmd_push_fragment_uniform(cmd, 0u, big_u));
    CHECK_FALSE(device.cmd_push_vertex_uniform(cmd, caps.max_vertex_uniform_slots, ok_u));
    CHECK_FALSE(device.cmd_push_fragment_uniform(cmd, caps.max_fragment_uniform_slots, ok_u));

    // IB format mismatch & misaligned offset rejected; matching Uint16 accepted.
    CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint32, 0u));
    CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 1u));
    CHECK_FALSE(device.cmd_bind_index_buffer(cmd, vb, IndexFormat::Uint16, 0u));
    CHECK(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));

    // Binding an index buffer as a vertex buffer must be rejected on all backends (never passed to GPU VB bind).
    device.cmd_bind_vertex_buffer(cmd, ib16, 0u, 0u);
    CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 0));
    device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);

    // Out-of-bounds index range, zero instances, positive-base out-of-range, and unsupported negative base vertex.
    CHECK_FALSE(device.cmd_draw_indexed(cmd, 7u, 1u, 0u, 0));
    CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 0u, 0u, 0));
    CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 4)); // vb has 4 vertices (64 / 16)
    if (!caps.supports_negative_vertex_offset) {
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, -1));
    }
    CHECK(device.cmd_draw_indexed(cmd, 6u, 2u, 0u, 0));

    device.cmd_end_pass(cmd);
    const FrameStats stats = device.submit(cmd);
    CHECK(stats.draw_calls == 1u);

    device.destroy_pipeline(pso);
    device.destroy_buffer(ib16);
    device.destroy_buffer(vb);
    device.destroy_texture(rgba);
    device.destroy_texture(r8);
}

TEST_CASE("frame_graph_test: swapchain_composition_query_and_fallback") {
    Device device;
    if (Device::backend() == RHIBackendKind::Null) {
        CHECK(device.supports_swapchain_composition(nullptr, SwapchainComposition::SDR));
        CHECK_FALSE(device.supports_swapchain_composition(nullptr, SwapchainComposition::SDRLinear));
        CHECK_FALSE(device.supports_swapchain_composition(nullptr, SwapchainComposition::HDRExtendedLinear));
        CHECK_FALSE(device.supports_swapchain_composition(nullptr, SwapchainComposition::HDR10ST2084));
        CHECK(device.configure_swapchain(nullptr, SwapchainComposition::HDR10ST2084, PresentMode::Mailbox));
        CHECK(device.swapchain_composition(nullptr) == SwapchainComposition::SDR);
    } else {
        CHECK_FALSE(device.supports_swapchain_composition(nullptr, SwapchainComposition::SDR));
        CHECK_FALSE(device.supports_swapchain_composition(nullptr, SwapchainComposition::HDR10ST2084));
        CHECK_FALSE(device.configure_swapchain(nullptr, SwapchainComposition::HDR10ST2084, PresentMode::Mailbox));
        CHECK(device.swapchain_composition(nullptr) == SwapchainComposition::SDR);
    }
}
} // namespace
