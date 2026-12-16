#include <engine/rhi/rhi.hpp>
#include <engine/slang/shader_compiler.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <doctest/doctest.h>
#include <iostream>
#include <vector>

namespace {

using namespace engine::rhi;
using namespace engine::slang;
using namespace engine::core::literals;

struct ColorVertex {
    f32 x;
    f32 y;
    f32 r;
    f32 g;
    f32 b;
    f32 a;
};

[[nodiscard]] bool approx_u8(byte actual, u8 expected, int tol = 2) noexcept {
    return std::abs(static_cast<int>(actual) - static_cast<int>(expected)) <= tol;
}

[[nodiscard]] std::vector<byte> make_rgba8_pattern(u32 w, u32 h, u8 r_base, u8 g_base, u8 b_base) {
    std::vector<byte> out(static_cast<usize>(w) * h * 4u);
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const usize off = (static_cast<usize>(y) * w + x) * 4u;
            out[off + 0u] = static_cast<byte>((r_base + x * 7u) & 0xFFu);
            out[off + 1u] = static_cast<byte>((g_base + y * 11u) & 0xFFu);
            out[off + 2u] = static_cast<byte>((b_base + (x ^ y) * 5u) & 0xFFu);
            out[off + 3u] = byte{0xFFu};
        }
    }
    return out;
}

TEST_CASE("GPU: real_spirv_offscreen_triangle_render_and_pixel_readback") {
    const RhiBackendKind backend_kind = Device::backend();
    REQUIRE((backend_kind == RhiBackendKind::SdlGpu || backend_kind == RhiBackendKind::Bgfx));

    Device device;
    REQUIRE_MESSAGE(device.is_ready(), "GPU device initialization failed on this host");

    const Str vs_glsl = R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 out_color;
void main() {
    gl_Position = vec4(in_pos, 0.0, 1.0);
    out_color = in_color;
}
)";
    const Str fs_glsl = backend_kind == RhiBackendKind::Bgfx ? Str{R"(#version 450
layout(set = 0, binding = 2) uniform texture2D atlas_tex;
layout(set = 0, binding = 18) uniform sampler atlas_smp;
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = in_color * texture(sampler2D(atlas_tex, atlas_smp), vec2(0.75, 0.5));
}
)"}
                                                             : Str{R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = in_color * texture(atlas, vec2(0.75, 0.5));
}
)"};

    ShaderCache shader_cache;
    const auto t_spv0 = std::chrono::steady_clock::now();
    const auto vs = shader_cache.compile_or_load(ShaderCompileRequest{"sdl_gpu.tri.vs"_id, "tri.vert", vs_glsl, "main",
                                                                      ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs = shader_cache.compile_or_load(ShaderCompileRequest{"sdl_gpu.tri.fs"_id, "tri.frag", fs_glsl, "main",
                                                                      ShaderTarget::SpirV, ShaderStage::Fragment});
    const auto t_spv1 = std::chrono::steady_clock::now();
    const f64 spv_ms = std::chrono::duration<f64, std::milli>(t_spv1 - t_spv0).count();
    REQUIRE_MESSAGE(vs.has_value(), (vs.has_value() ? "" : vs.error().c_str()));
    REQUIRE_MESSAGE(fs.has_value(), (fs.has_value() ? "" : fs.error().c_str()));

    constexpr u32 kWidth = 64u;
    constexpr u32 kHeight = 64u;
    const TextureHandle rt = device.create_texture(TextureDesc{kWidth, kHeight, 1u, TextureFormat::RGBA8Unorm, "rt"});
    REQUIRE(device.valid(rt));

    // The sample must select the second texel and modulate it by the vertex color.
    const auto atlas = device.create_texture({2, 1, 1, TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto nearest = device.create_sampler({false, false});
    const std::array<u8, 8> texels{255, 0, 0, 255, 255, 96, 255, 255};
    REQUIRE(device.upload_texture_rgba8(atlas, std::as_bytes(std::span{texels})));

    // Centered triangle covering center (32, 32) while leaving corners (0, 0) untouched.
    constexpr f32 kTriR = 240.0f / 255.0f;
    constexpr f32 kTriG = 1.0f;
    constexpr f32 kTriB = 32.0f / 255.0f;
    const std::array<ColorVertex, 3> verts{{
        {0.0f, 0.65f, kTriR, kTriG, kTriB, 1.0f},
        {-0.65f, -0.65f, kTriR, kTriG, kTriB, 1.0f},
        {0.65f, -0.65f, kTriR, kTriG, kTriB, 1.0f},
    }};

    const BufferHandle vb =
        device.create_buffer(BufferDesc{sizeof(verts), sizeof(ColorVertex), "tri_vb", BufferUsage::Vertex});
    REQUIRE(device.valid(vb));
    REQUIRE(device.upload_buffer(vb, ByteSpan{reinterpret_cast<const byte*>(verts.data()), sizeof(verts)}));

    const std::array<VertexAttributeDesc, 2> attrs{{
        {0u, 0u, VertexFormat::Float2, 0u},
        {1u, 0u, VertexFormat::Float4, sizeof(f32) * 2u},
    }};
    GraphicsPipelineDesc pipe_desc{};
    pipe_desc.vertex_spirv = ByteSpan{vs->ir_blob.data(), vs->ir_blob.size()};
    pipe_desc.fragment_spirv = ByteSpan{fs->ir_blob.data(), fs->ir_blob.size()};
    pipe_desc.vertex_stride = sizeof(ColorVertex);
    pipe_desc.vertex_attributes = Span<const VertexAttributeDesc>{attrs.data(), attrs.size()};
    pipe_desc.color_format = TextureFormat::RGBA8Unorm;
    pipe_desc.num_fragment_samplers = 1;
    pipe_desc.debug_name = "tri_pso";

    const PipelineHandle pso = device.create_graphics_pipeline(pipe_desc);
    REQUIRE(device.valid(pso));

    const auto t_gpu0 = std::chrono::steady_clock::now();
    const CommandListHandle cmd = device.begin_command_list();
    const std::array<TextureHandle, 1> color_targets{rt};
    RenderPassDesc pass{};
    pass.debug_name = "tri_pass";
    pass.color_targets = Span<const TextureHandle>{color_targets.data(), color_targets.size()};
    pass.clear_color = true;
    pass.clear_value = Vec4{16.0f / 255.0f, 24.0f / 255.0f, 48.0f / 255.0f, 1.0f};
    device.cmd_begin_pass(cmd, pass);
    device.cmd_bind_pipeline(cmd, pso);
    CHECK_FALSE(device.cmd_bind_fragment_sampler(cmd, {}, nearest));
    REQUIRE(device.cmd_bind_fragment_sampler(cmd, atlas, nearest));
    device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
    device.cmd_draw(cmd, 3u, 1u);
    device.cmd_end_pass(cmd);
    const FrameStats stats = device.submit(cmd);
    CHECK(stats.pass_count == 1u);
    CHECK(stats.draw_calls == 1u);

    std::vector<byte> rgba;
    REQUIRE(device.download_texture_rgba8(rt, rgba));
    const auto t_gpu1 = std::chrono::steady_clock::now();
    const f64 gpu_ms = std::chrono::duration<f64, std::milli>(t_gpu1 - t_gpu0).count();

    REQUIRE(rgba.size() == static_cast<usize>(kWidth) * kHeight * 4u);

    const usize corner_off = 0u;
    const usize center_off = (static_cast<usize>(kHeight / 2u) * kWidth + static_cast<usize>(kWidth / 2u)) * 4u;

    const cstr tag =
        backend_kind == RhiBackendKind::Bgfx ? "[engine_rhi_bgfx] driver=" : "[engine_rhi_sdl_gpu] driver=";
    std::cout << tag << device.driver_name() << " shaderc_ms=" << spv_ms << " render_readback_ms=" << gpu_ms
              << " corner=(" << static_cast<int>(rgba[corner_off + 0u]) << ","
              << static_cast<int>(rgba[corner_off + 1u]) << "," << static_cast<int>(rgba[corner_off + 2u]) << ","
              << static_cast<int>(rgba[corner_off + 3u]) << ") center=(" << static_cast<int>(rgba[center_off + 0u])
              << "," << static_cast<int>(rgba[center_off + 1u]) << "," << static_cast<int>(rgba[center_off + 2u]) << ","
              << static_cast<int>(rgba[center_off + 3u]) << ")\n";

    // Corner pixel matches clear color (16, 24, 48, 255)
    CHECK(approx_u8(rgba[corner_off + 0u], 16u));
    CHECK(approx_u8(rgba[corner_off + 1u], 24u));
    CHECK(approx_u8(rgba[corner_off + 2u], 48u));
    CHECK(approx_u8(rgba[corner_off + 3u], 255u));

    // Center pixel matches drawn triangle color (240, 96, 32, 255)
    CHECK(approx_u8(rgba[center_off + 0u], 240u));
    CHECK(approx_u8(rgba[center_off + 1u], 96u));
    CHECK(approx_u8(rgba[center_off + 2u], 32u));
    CHECK(approx_u8(rgba[center_off + 3u], 255u));

    device.destroy_sampler(nearest);
    device.destroy_texture(atlas);
    device.destroy_pipeline(pso);
    device.destroy_buffer(vb);
    device.destroy_texture(rt);
}

TEST_CASE("GPU: direct_mapped_upload_batch_dedup_and_reused_readback") {
    const RhiBackendKind backend_kind = Device::backend();
    REQUIRE((backend_kind == RhiBackendKind::SdlGpu || backend_kind == RhiBackendKind::Bgfx));
    Device device;
    REQUIRE_MESSAGE(device.is_ready(), "GPU device initialization failed on this host");

    const TextureHandle tex = device.create_texture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "batch_tex", true, true});
    const BufferHandle vb = device.create_buffer({1024u, 16u, "batch_vb", BufferUsage::Vertex});
    REQUIRE(device.valid(tex));
    REQUIRE(device.valid(vb));

    std::vector<byte> pixels(16u * 16u * 4u, byte{0x5Au});
    std::vector<byte> verts(512u, byte{0xA5u});

    device.reset_upload_stats();
    device.begin_upload_batch();
    REQUIRE(device.upload_texture_rgba8(tex, ByteSpan{pixels}));
    REQUIRE(device.upload_buffer(vb, ByteSpan{verts}));
    REQUIRE(device.end_upload_batch());

    const auto st1 = device.upload_stats();
    CHECK(st1.texture_uploads == 1u);
    CHECK(st1.buffer_uploads == 1u);
    CHECK(st1.staging_submits == 1u);
    CHECK(st1.bytes_uploaded == pixels.size() + verts.size());

    // Identical uploads in a second batch must deduplicate without any GPU submit.
    device.begin_upload_batch();
    REQUIRE(device.upload_texture_rgba8(tex, ByteSpan{pixels}));
    REQUIRE(device.upload_buffer(vb, ByteSpan{verts}));
    REQUIRE(device.end_upload_batch());
    const auto st2 = device.upload_stats();
    CHECK(st2.staging_submits == 1u);
    CHECK(st2.uploads_skipped_dedup == 2u);

    // Repeated readbacks reuse the cached download transfer buffer cleanly.
    std::vector<byte> out1;
    std::vector<byte> out2;
    REQUIRE(device.download_texture_rgba8(tex, out1));
    REQUIRE(device.download_texture_rgba8(tex, out2));
    CHECK(out1 == pixels);
    CHECK(out2 == pixels);

    device.destroy_buffer(vb);
    device.destroy_texture(tex);
}

TEST_CASE("GPU: render targets keep distinct uploads and invalidate cached bytes after a clear") {
    const RhiBackendKind backend_kind = Device::backend();
    REQUIRE((backend_kind == RhiBackendKind::SdlGpu || backend_kind == RhiBackendKind::Bgfx));
    Device device;
    REQUIRE_MESSAGE(device.is_ready(), "GPU device initialization failed on this host");

    // 1. Same-size mixed render target and non-RT uploads in one batch must not alias staging.
    const TextureHandle rt_a = device.create_texture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_a", true, true});
    const TextureHandle rt_b = device.create_texture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_b", true, true});
    const TextureHandle tex_c = device.create_texture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "tex_c", false, true});
    const TextureHandle rt_d = device.create_texture({8u, 8u, 1u, TextureFormat::RGBA8Unorm, "rt_d", true, true});
    REQUIRE(device.valid(rt_a));
    REQUIRE(device.valid(rt_b));
    REQUIRE(device.valid(tex_c));
    REQUIRE(device.valid(rt_d));

    const std::vector<byte> pat_a = make_rgba8_pattern(16u, 16u, 10u, 40u, 80u);
    const std::vector<byte> pat_b = make_rgba8_pattern(16u, 16u, 120u, 20u, 200u);
    const std::vector<byte> pat_c = make_rgba8_pattern(16u, 16u, 200u, 150u, 30u);
    const std::vector<byte> pat_d = make_rgba8_pattern(8u, 8u, 55u, 210u, 110u);

    device.reset_upload_stats();
    device.begin_upload_batch();
    REQUIRE(device.upload_texture_rgba8(rt_a, ByteSpan{pat_a}));
    REQUIRE(device.upload_texture_rgba8(rt_b, ByteSpan{pat_b}));
    REQUIRE(device.upload_texture_rgba8(tex_c, ByteSpan{pat_c}));
    REQUIRE(device.upload_texture_rgba8(rt_d, ByteSpan{pat_d}));
    REQUIRE(device.end_upload_batch());

    const UploadStats batch_st = device.upload_stats();
    CHECK(batch_st.texture_uploads == 4u);
    CHECK(batch_st.staging_submits == 1u);
    CHECK(batch_st.bytes_uploaded == pat_a.size() + pat_b.size() + pat_c.size() + pat_d.size());

    std::vector<byte> read_a;
    std::vector<byte> read_b;
    std::vector<byte> read_c;
    std::vector<byte> read_d;
    REQUIRE(device.download_texture_rgba8(rt_a, read_a));
    REQUIRE(device.download_texture_rgba8(rt_b, read_b));
    REQUIRE(device.download_texture_rgba8(tex_c, read_c));
    REQUIRE(device.download_texture_rgba8(rt_d, read_d));
    CHECK(read_a == pat_a);
    CHECK(read_b == pat_b);
    CHECK(read_c == pat_c);
    CHECK(read_d == pat_d);

    // Back-to-back unbatched same-size RT uploads before any submit/readback must also stay isolated.
    const std::vector<byte> pat_a2 = make_rgba8_pattern(16u, 16u, 91u, 13u, 177u);
    const std::vector<byte> pat_b2 = make_rgba8_pattern(16u, 16u, 23u, 222u, 64u);
    REQUIRE(device.upload_texture_rgba8(rt_a, ByteSpan{pat_a2}));
    REQUIRE(device.upload_texture_rgba8(rt_b, ByteSpan{pat_b2}));
    REQUIRE(device.download_texture_rgba8(rt_a, read_a));
    REQUIRE(device.download_texture_rgba8(rt_b, read_b));
    CHECK(read_a == pat_a2);
    CHECK(read_b == pat_b2);

    // 2. Render pass clear must invalidate texture upload dedup state so identical bytes re-upload.
    const CommandListHandle clear_cmd = device.begin_command_list();
    const std::array<TextureHandle, 1> clear_targets{rt_a};
    RenderPassDesc clear_pass{};
    clear_pass.debug_name = "clear_rt_a";
    clear_pass.color_targets = Span<const TextureHandle>{clear_targets.data(), clear_targets.size()};
    clear_pass.clear_color = true;
    clear_pass.clear_value = Vec4{16.0f / 255.0f, 32.0f / 255.0f, 64.0f / 255.0f, 1.0f};
    device.cmd_begin_pass(clear_cmd, clear_pass);
    device.cmd_end_pass(clear_cmd);
    (void)device.submit(clear_cmd);

    std::vector<byte> cleared_a;
    REQUIRE(device.download_texture_rgba8(rt_a, cleared_a));
    REQUIRE(cleared_a.size() == pat_a2.size());
    CHECK(approx_u8(cleared_a[0u], 16u));
    CHECK(approx_u8(cleared_a[1u], 32u));
    CHECK(approx_u8(cleared_a[2u], 64u));
    CHECK(approx_u8(cleared_a[3u], 255u));

    device.reset_upload_stats();
    REQUIRE(device.upload_texture_rgba8(rt_a, ByteSpan{pat_a2}));
    const UploadStats after_clear_st = device.upload_stats();
    CHECK(after_clear_st.texture_uploads == 1u);
    CHECK(after_clear_st.uploads_skipped_dedup == 0u);
    CHECK(after_clear_st.staging_submits == 1u);

    REQUIRE(device.download_texture_rgba8(rt_a, read_a));
    CHECK(read_a == pat_a2);

    // Immediate identical re-upload without an intervening clear still deduplicates.
    REQUIRE(device.upload_texture_rgba8(rt_a, ByteSpan{pat_a2}));
    const UploadStats dedup_st = device.upload_stats();
    CHECK(dedup_st.texture_uploads == 1u);
    CHECK(dedup_st.uploads_skipped_dedup == 1u);
    CHECK(dedup_st.staging_submits == 1u);

    // 3. Upload and download reject unsupported texture formats and leave caller destination untouched.
    const std::vector<byte> sentinel{byte{0xDEu}, byte{0xADu}, byte{0xBEu}, byte{0xEFu}};
    const std::vector<byte> rgba4x4(4u * 4u * 4u, byte{0x42u});
    struct UnsupportedCase {
        TextureFormat fmt;
        bool rt;
        bool sampled;
        const char* name;
    };
    const std::array<UnsupportedCase, 4> unsupported{{
        {TextureFormat::RGBA16Float, true, true, "fmt_rgba16f"},
        {TextureFormat::D32Float, false, false, "fmt_d32f"},
        {TextureFormat::R32Uint, false, true, "fmt_r32u"},
        {TextureFormat::BGRA8Unorm, true, true, "fmt_bgra8"},
    }};
    for (const UnsupportedCase& tc : unsupported) {
        const TextureHandle bad = device.create_texture({4u, 4u, 1u, tc.fmt, tc.name, tc.rt, tc.sampled});
        REQUIRE(device.valid(bad));
        device.reset_upload_stats();
        CHECK_FALSE(device.upload_texture_rgba8(bad, ByteSpan{rgba4x4}));
        const UploadStats bad_st = device.upload_stats();
        CHECK(bad_st.texture_uploads == 0u);
        CHECK(bad_st.staging_submits == 0u);
        CHECK(bad_st.uploads_skipped_dedup == 0u);

        std::vector<byte> dst = sentinel;
        CHECK_FALSE(device.download_texture_rgba8(bad, dst));
        CHECK(dst == sentinel);
        device.destroy_texture(bad);
    }

    std::vector<byte> invalid_dst = sentinel;
    CHECK_FALSE(device.download_texture_rgba8(TextureHandle{}, invalid_dst));
    CHECK(invalid_dst == sentinel);

    device.destroy_texture(rt_d);
    device.destroy_texture(tex_c);
    device.destroy_texture(rt_b);
    device.destroy_texture(rt_a);
}

} // namespace
