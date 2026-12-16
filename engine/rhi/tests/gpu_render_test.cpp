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

TEST_CASE("GPU: textured_indexed_draw_vs_fs_uniforms_r8_scissor_and_capabilities") {
    const RhiBackendKind backend_kind = Device::backend();
    REQUIRE((backend_kind == RhiBackendKind::SdlGpu || backend_kind == RhiBackendKind::Bgfx));
    Device device;
    REQUIRE_MESSAGE(device.is_ready(), "GPU device initialization failed on this host");

    const DeviceCapabilities caps = Device::capabilities();
    CHECK(caps.max_fragment_samplers >= 8u);
    CHECK(caps.max_vertex_uniform_slots >= 4u);
    CHECK(caps.max_fragment_uniform_slots >= 4u);
    CHECK(caps.max_uniform_slot_bytes >= 64u);
    CHECK(caps.supports_instanced_draw);
    CHECK(caps.supports_r8_textures);
    if (backend_kind == RhiBackendKind::Bgfx) {
        CHECK_FALSE(caps.supports_negative_vertex_offset);
        CHECK(caps.max_uniform_slot_bytes == 64u);
    } else {
        CHECK(caps.supports_negative_vertex_offset);
    }

    // Vertex shader consumes u_vs0[0].xy offset + per-instance u_vs1[1].x step via gl_InstanceIndex;
    // fragment shader samples R8 mask (slot 0) + RGBA8 palette (slot 1) and modulates by u_fs0[0].rgb * u_fs1[0].rgb.
    const Str vs_glsl = backend_kind == RhiBackendKind::Bgfx ? Str{R"(#version 450
layout(set = 0, binding = 0) uniform VsParams { vec4 u_vs0[4]; vec4 u_vs1[4]; };
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 inst_shift = vec2(float(gl_InstanceIndex) * u_vs1[1].x, 0.0);
    gl_Position = vec4(in_pos + u_vs0[0].xy + inst_shift, 0.0, 1.0);
    v_uv = in_uv;
}
)"}
                                                             : Str{R"(#version 450
layout(set = 1, binding = 0) uniform VsParams { vec4 u_vs0[4]; };
layout(set = 1, binding = 1) uniform VsStep { vec4 u_vs1[4]; };
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 inst_shift = vec2(float(gl_InstanceIndex) * u_vs1[1].x, 0.0);
    gl_Position = vec4(in_pos + u_vs0[0].xy + inst_shift, 0.0, 1.0);
    v_uv = in_uv;
}
)"};

    const Str fs_glsl = backend_kind == RhiBackendKind::Bgfx ? Str{R"(#version 450
layout(set = 0, binding = 1) uniform FsParams { vec4 u_fs0[4]; vec4 u_fs1[4]; };
layout(set = 0, binding = 2) uniform texture2D r8_tex;
layout(set = 0, binding = 18) uniform sampler r8_smp;
layout(set = 0, binding = 3) uniform texture2D rgba_tex;
layout(set = 0, binding = 19) uniform sampler rgba_smp;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag_color;
void main() {
    float mask = texture(sampler2D(r8_tex, r8_smp), v_uv).r;
    vec4 base = texture(sampler2D(rgba_tex, rgba_smp), vec2(mask, 0.5));
    frag_color = vec4(base.rgb * u_fs0[0].rgb * u_fs1[0].rgb, 1.0);
}
)"}
                                                             : Str{R"(#version 450
layout(set = 3, binding = 0) uniform FsParams { vec4 u_fs0[4]; };
layout(set = 3, binding = 1) uniform FsTint { vec4 u_fs1[4]; };
layout(set = 2, binding = 0) uniform sampler2D r8_tex;
layout(set = 2, binding = 1) uniform sampler2D rgba_tex;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag_color;
void main() {
    float mask = texture(r8_tex, v_uv).r;
    vec4 base = texture(rgba_tex, vec2(mask, 0.5));
    frag_color = vec4(base.rgb * u_fs0[0].rgb * u_fs1[0].rgb, 1.0);
}
)"};

    ShaderCache cache;
    const auto vs =
        cache.compile_or_load({"gpu.idx.vs"_id, "idx.vert", vs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs = cache.compile_or_load(
        {"gpu.idx.fs"_id, "idx.frag", fs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Fragment});
    REQUIRE_MESSAGE(vs.has_value(), (vs.has_value() ? "" : vs.error().c_str()));
    REQUIRE_MESSAGE(fs.has_value(), (fs.has_value() ? "" : fs.error().c_str()));

    struct PosUv {
        f32 x;
        f32 y;
        f32 u;
        f32 v;
    };
    // 2 dummy lead vertices + 4 quad vertices in [-1, 0] x [-1, 1]; VS uniform shifts +1.0 in X to [0, 1] x [-1, 1]
    // (right half of 32x32 RT). Exercises positive vertex_offset=2 and VS uniform translation simultaneously.
    const std::array<PosUv, 6> verts{{
        {0.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 0.0f},
        {-1.0f, -1.0f, 0.0f, 1.0f},
        {0.0f, -1.0f, 1.0f, 1.0f},
        {0.0f, 1.0f, 1.0f, 0.0f},
        {-1.0f, 1.0f, 0.0f, 0.0f},
    }};
    const std::array<u16, 6> idx16{0u, 1u, 2u, 0u, 2u, 3u};
    const std::array<u32, 6> idx32{0u, 1u, 2u, 0u, 2u, 3u};

    CHECK_FALSE(device.valid(device.create_buffer({12u, 3u, "bad_ib", BufferUsage::Index})));
    const BufferHandle vb = device.create_buffer({sizeof(verts), sizeof(PosUv), "idx_vb", BufferUsage::Vertex});
    const BufferHandle ib16 = device.create_buffer({sizeof(idx16), sizeof(u16), "idx_ib16", BufferUsage::Index});
    const BufferHandle ib32 = device.create_buffer({sizeof(idx32), sizeof(u32), "idx_ib32", BufferUsage::Index});
    REQUIRE(device.valid(vb));
    REQUIRE(device.valid(ib16));
    REQUIRE(device.valid(ib32));
    REQUIRE(device.upload_buffer(vb, std::as_bytes(std::span{verts})));
    REQUIRE(device.upload_buffer(ib16, std::as_bytes(std::span{idx16})));
    REQUIRE(device.upload_buffer(ib32, std::as_bytes(std::span{idx32})));

    const TextureHandle r8_tex = device.create_texture({4u, 4u, 1u, TextureFormat::R8Unorm, "r8_mask", false, true});
    const TextureHandle pal_tex = device.create_texture({4u, 1u, 1u, TextureFormat::RGBA8Unorm, "pal4", false, true});
    const TextureHandle rt = device.create_texture({32u, 32u, 1u, TextureFormat::RGBA8Unorm, "idx_rt", true, true});
    const SamplerHandle nearest = device.create_sampler({false, false});
    REQUIRE(device.valid(r8_tex));
    REQUIRE(device.valid(pal_tex));
    REQUIRE(device.valid(rt));
    REQUIRE(device.valid(nearest));

    // Verify R8 format boundaries on real GPU backends.
    const std::vector<byte> r8_bytes(16u, byte{200u}); // ~0.784 -> texel 3 of 4-texel palette
    const std::vector<byte> sentinel{byte{0xAAu}, byte{0x55u}};
    std::vector<byte> read_r8 = sentinel;
    REQUIRE(device.upload_texture_r8(r8_tex, r8_bytes));
    CHECK_FALSE(device.upload_texture_r8(pal_tex, r8_bytes));
    CHECK_FALSE(device.upload_texture_rgba8(r8_tex, std::vector<byte>(64u, byte{1u})));
    CHECK_FALSE(device.download_texture_rgba8(r8_tex, read_r8));
    CHECK(read_r8 == sentinel);

    // 4-texel RGBA8 palette; texel 3 = (200, 160, 80, 255).
    const std::array<u8, 16> pal_pixels{
        10u, 10u, 10u, 255u, 20u, 20u, 20u, 255u, 40u, 40u, 40u, 255u, 200u, 160u, 80u, 255u,
    };
    REQUIRE(device.upload_texture_rgba8(pal_tex, std::as_bytes(std::span{pal_pixels})));

    const std::array<VertexAttributeDesc, 2> attrs{{
        {0u, 0u, VertexFormat::Float2, 0u},
        {1u, 0u, VertexFormat::Float2, sizeof(f32) * 2u},
    }};
    GraphicsPipelineDesc pipe_desc{};
    pipe_desc.vertex_spirv = vs->ir_blob;
    pipe_desc.fragment_spirv = fs->ir_blob;
    pipe_desc.vertex_stride = sizeof(PosUv);
    pipe_desc.vertex_attributes = attrs;
    pipe_desc.color_format = TextureFormat::RGBA8Unorm;
    pipe_desc.num_fragment_samplers = 2u;
    pipe_desc.num_vertex_uniform_buffers = 2u;
    pipe_desc.num_fragment_uniform_buffers = 2u;
    pipe_desc.debug_name = "idx_vs_fs_pso";
    const PipelineHandle pso = device.create_graphics_pipeline(pipe_desc);
    REQUIRE(device.valid(pso));

    // Reject oversized pipeline sampler/uniform counts cleanly.
    GraphicsPipelineDesc bad_pipe = pipe_desc;
    bad_pipe.num_fragment_uniform_buffers = caps.max_fragment_uniform_slots + 1u;
    CHECK_FALSE(device.valid(device.create_graphics_pipeline(bad_pipe)));

    const auto run_indexed_case = [&](BufferHandle ib, IndexFormat fmt, f32 shift_x, f32 inst_step_x, u32 instances,
                                      Vec3 fs_mod, ScissorRect scissor) -> std::vector<byte> {
        const std::array<Vec4, 4> vs_u{Vec4{shift_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> step{Vec4{0.0f}, Vec4{inst_step_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> gain{Vec4{0.5f}};
        const std::array<Vec4, 4> fs_u{Vec4{fs_mod * 2.0f, 1.0f}, Vec4{0.0f}, Vec4{0.0f}, Vec4{0.0f}};
        const CommandListHandle cmd = device.begin_command_list();
        const std::array<TextureHandle, 1> targets{rt};
        RenderPassDesc pass{};
        pass.debug_name = "idx_pass";
        pass.color_targets = targets;
        pass.clear_color = true;
        pass.clear_value = Vec4{12.0f / 255.0f, 24.0f / 255.0f, 36.0f / 255.0f, 1.0f};
        device.cmd_begin_pass(cmd, pass);
        device.cmd_bind_pipeline(cmd, pso);
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);

        // Contract rejections inside pass: no silent clipping/mismatch/negative scissor/zero instances.
        CHECK_FALSE(device.cmd_set_scissor(cmd, ScissorRect{-2, 0, 16u, 16u}));
        CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib, static_cast<IndexFormat>(99)));
        CHECK_FALSE(device.cmd_bind_index_buffer(
            cmd, ib, fmt == IndexFormat::Uint16 ? IndexFormat::Uint32 : IndexFormat::Uint16, 0u));
        const std::vector<byte> oversized(static_cast<usize>(caps.max_uniform_slot_bytes) + 16u, byte{1u});
        CHECK_FALSE(device.cmd_push_vertex_uniform(cmd, 0u, oversized));
        CHECK_FALSE(device.cmd_push_fragment_uniform(cmd, 0u, oversized));
        CHECK_FALSE(device.cmd_push_vertex_uniform(cmd, caps.max_vertex_uniform_slots, std::as_bytes(std::span{vs_u})));
        CHECK_FALSE(
            device.cmd_push_fragment_uniform(cmd, caps.max_fragment_uniform_slots, std::as_bytes(std::span{fs_u})));

        REQUIRE(device.cmd_set_scissor(cmd, scissor));
        REQUIRE(device.cmd_bind_index_buffer(cmd, ib, fmt, 0u));
        REQUIRE(device.cmd_push_vertex_uniform(cmd, 0u, std::as_bytes(std::span{vs_u})));
        REQUIRE(device.cmd_push_fragment_uniform(cmd, 0u, std::as_bytes(std::span{fs_u})));
        REQUIRE(device.cmd_push_vertex_uniform(cmd, 1u, std::as_bytes(std::span{step})));
        REQUIRE(device.cmd_push_fragment_uniform(cmd, 1u, std::as_bytes(std::span{gain})));
        REQUIRE(device.cmd_bind_fragment_sampler(cmd, r8_tex, nearest, 0u));
        REQUIRE(device.cmd_bind_fragment_sampler(cmd, pal_tex, nearest, 1u));

        // Out-of-bounds index count, zero instances, and unsupported negative base vertex rejected.
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 7u, 1u, 0u, 2));
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 0u, 0u, 2));
        if (!caps.supports_negative_vertex_offset) {
            CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, -1));
        }

        REQUIRE(device.cmd_draw_indexed(cmd, 6u, instances, 0u, 2));
        device.cmd_end_pass(cmd);
        const FrameStats stats = device.submit(cmd);
        CHECK(stats.pass_count == 1u);
        CHECK(stats.draw_calls == 1u);

        std::vector<byte> rgba;
        REQUIRE(device.download_texture_rgba8(rt, rgba));
        REQUIRE(rgba.size() == 32u * 32u * 4u);
        return rgba;
    };

    // Pass 1 (Uint16 IB, 1 instance): VS shifts quad into right half [16..32), scissor clips to top half [0..16).
    // FS modulates (200, 160, 80) by (0.5, 0.5, 1.0) => (100, 80, 80, 255).
    const std::vector<byte> out16 = run_indexed_case(ib16, IndexFormat::Uint16, 1.0f, 0.0f, 1u, Vec3{0.5f, 0.5f, 1.0f},
                                                     ScissorRect{0, 0, 32u, 16u});
    const usize top_right = (8u * 32u + 24u) * 4u;
    const usize top_left = (8u * 32u + 8u) * 4u;
    const usize bot_right = (24u * 32u + 24u) * 4u;
    CHECK(approx_u8(out16[top_right + 0u], 100u, 3));
    CHECK(approx_u8(out16[top_right + 1u], 80u, 3));
    CHECK(approx_u8(out16[top_right + 2u], 80u, 3));
    CHECK(approx_u8(out16[top_right + 3u], 255u));
    // Left half untouched (proves VS uniform shifted geometry right).
    CHECK(approx_u8(out16[top_left + 0u], 12u));
    CHECK(approx_u8(out16[top_left + 1u], 24u));
    CHECK(approx_u8(out16[top_left + 2u], 36u));
    // Bottom-right untouched (proves scissor clipped y >= 16).
    CHECK(approx_u8(out16[bot_right + 0u], 12u));
    CHECK(approx_u8(out16[bot_right + 1u], 24u));
    CHECK(approx_u8(out16[bot_right + 2u], 36u));

    // Pass 2 (Uint32 IB, 2 instances): instance 0 covers left half [0..16), instance 1 shifted +1.0 via
    // gl_InstanceIndex covers right half [16..32), scissor clips to top half [0..16).
    // FS modulates (200, 160, 80) by (1.0, 0.25, 0.5) => (200, 40, 40, 255).
    const std::vector<byte> out32 = run_indexed_case(ib32, IndexFormat::Uint32, 0.0f, 1.0f, 2u, Vec3{1.0f, 0.25f, 0.5f},
                                                     ScissorRect{0, 0, 32u, 16u});
    CHECK(approx_u8(out32[top_left + 0u], 200u, 3));
    CHECK(approx_u8(out32[top_left + 1u], 40u, 3));
    CHECK(approx_u8(out32[top_left + 2u], 40u, 3));
    CHECK(approx_u8(out32[top_right + 0u], 200u, 3));
    CHECK(approx_u8(out32[top_right + 1u], 40u, 3));
    CHECK(approx_u8(out32[top_right + 2u], 40u, 3));
    CHECK(approx_u8(out32[bot_right + 0u], 12u));
    CHECK(approx_u8(out32[bot_right + 1u], 24u));
    CHECK(approx_u8(out32[bot_right + 2u], 36u));

    const PipelineHandle meta_pso = device.create_pipeline(PipelineDesc{"meta_only"_id, 0x99u, "meta_only"});
    REQUIRE(device.valid(meta_pso));

    // A failed pass invalidates bindings for native and logical pipelines alike.
    {
        const CommandListHandle cmd = device.begin_command_list();
        const std::array<TextureHandle, 1> bad_targets{pal_tex}; // render_target == false
        device.cmd_begin_pass(cmd, RenderPassDesc{"bad_target_pass", bad_targets, {}, false, Vec4{0.0f}});
        device.cmd_bind_pipeline(cmd, pso);
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.cmd_set_scissor(cmd, ScissorRect{0, 0, 16u, 16u}));
        CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.cmd_bind_fragment_sampler(cmd, r8_tex, nearest, 0u));
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 2));
        device.cmd_bind_pipeline(cmd, meta_pso);
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 2));
        device.cmd_end_pass(cmd);
        const FrameStats bad_stats = device.submit(cmd);
        CHECK(bad_stats.draw_calls == 0u);
    }

    // A real pipeline needs a native render pass.
    {
        const CommandListHandle cmd = device.begin_command_list();
        device.cmd_begin_pass(cmd, RenderPassDesc{"logical_pass_with_gpu_pso", {}, {}, false, Vec4{0.0f}});
        device.cmd_bind_pipeline(cmd, pso);
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.cmd_set_scissor(cmd, ScissorRect{0, 0, 16u, 16u}));
        CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 2));
        device.cmd_end_pass(cmd);
        const FrameStats empty_stats = device.submit(cmd);
        CHECK(empty_stats.draw_calls == 0u);
    }

    // A failed second pass on the same command list must preserve the first clear.
    {
        const CommandListHandle cmd = device.begin_command_list();
        const std::array<TextureHandle, 1> good_targets{rt};
        RenderPassDesc pass1{};
        pass1.debug_name = "good_pass1";
        pass1.color_targets = good_targets;
        pass1.clear_color = true;
        pass1.clear_value = Vec4{50.0f / 255.0f, 90.0f / 255.0f, 130.0f / 255.0f, 1.0f};
        device.cmd_begin_pass(cmd, pass1);
        device.cmd_bind_pipeline(cmd, pso);
        REQUIRE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));
        // Binding an index buffer as VB must not pass invalid buffer to GPU and must reject draw.
        device.cmd_bind_vertex_buffer(cmd, ib16, 0u, 0u);
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 0));
        // Positive base vertex >= total_verts (6) must be rejected on both SDL_GPU and bgfx.
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 6));
        device.cmd_end_pass(cmd);

        // Do not truncate a request to its valid first target or clear the previous image.
        const std::array<TextureHandle, 2> bad_targets{rt, pal_tex};
        device.cmd_begin_pass(cmd, RenderPassDesc{"bad_pass2_after_good", bad_targets, {}, true, Vec4{0.0f}});
        device.cmd_bind_pipeline(cmd, pso);
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.cmd_set_scissor(cmd, ScissorRect{0, 0, 32u, 32u}));
        CHECK_FALSE(device.cmd_bind_index_buffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.cmd_bind_fragment_sampler(cmd, r8_tex, nearest, 0u));
        CHECK_FALSE(device.cmd_draw_indexed(cmd, 6u, 1u, 0u, 2));
        device.cmd_end_pass(cmd);

        const FrameStats two_pass_stats = device.submit(cmd);
        CHECK(two_pass_stats.pass_count == 2u);
        CHECK(two_pass_stats.draw_calls == 0u);

        std::vector<byte> preserved;
        REQUIRE(device.download_texture_rgba8(rt, preserved));
        REQUIRE(preserved.size() == 32u * 32u * 4u);
        CHECK(approx_u8(preserved[top_left + 0u], 50u));
        CHECK(approx_u8(preserved[top_left + 1u], 90u));
        CHECK(approx_u8(preserved[top_left + 2u], 130u));
    }

    device.destroy_pipeline(meta_pso);
    device.destroy_pipeline(pso);
    device.destroy_sampler(nearest);
    device.destroy_texture(rt);
    device.destroy_texture(pal_tex);
    device.destroy_texture(r8_tex);
    device.destroy_buffer(ib32);
    device.destroy_buffer(ib16);
    device.destroy_buffer(vb);
}

} // namespace
