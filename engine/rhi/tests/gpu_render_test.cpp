#include <engine/rhi/rhi.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <iostream>
#include <vector>

namespace {

using namespace rhi;
using namespace rhi;
using namespace core::literals;

struct ColorVertex {
    f32 x;
    f32 y;
    f32 r;
    f32 g;
    f32 b;
    f32 a;
};

[[nodiscard]] bool ApproxU8(byte actual, u8 expected, int tol = 2) noexcept {
    return std::abs(static_cast<int>(actual) - static_cast<int>(expected)) <= tol;
}

[[nodiscard]] std::vector<byte> MakeRgba8Pattern(u32 w, u32 h, u8 r_base, u8 g_base, u8 b_base) {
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
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);

    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    const Str vs_glsl = R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 out_color;
void main() {
    gl_Position = vec4(in_pos, 0.0, 1.0);
    out_color = in_color;
}
)";
    const Str fs_glsl{R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = in_color * texture(atlas, vec2(0.75, 0.5));
}
)"};

    ShaderCache shader_cache;
    const auto t_spv0 = std::chrono::steady_clock::now();
    const auto vs = shader_cache.CompileOrLoad(ShaderCompileRequest{"sdl_gpu.tri.vs"_id, "tri.vert", vs_glsl, "main",
                                                                    ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs = shader_cache.CompileOrLoad(ShaderCompileRequest{"sdl_gpu.tri.fs"_id, "tri.frag", fs_glsl, "main",
                                                                    ShaderTarget::SpirV, ShaderStage::Fragment});
    const auto t_spv1 = std::chrono::steady_clock::now();
    const f64 spv_ms = std::chrono::duration<f64, std::milli>(t_spv1 - t_spv0).count();
    REQUIRE_MESSAGE(vs.has_value(), (vs.has_value() ? "" : vs.error().c_str()));
    REQUIRE_MESSAGE(fs.has_value(), (fs.has_value() ? "" : fs.error().c_str()));

    constexpr u32 kWidth = 64u;
    constexpr u32 kHeight = 64u;
    const TextureHandle rt = device.CreateTexture(TextureDesc{kWidth, kHeight, 1u, TextureFormat::RGBA8Unorm, "rt"});
    REQUIRE(device.Valid(rt));

    // The sample must select the second texel and modulate it by the vertex color.
    const auto atlas = device.CreateTexture({2, 1, 1, TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto nearest = device.CreateSampler({false, false});
    const std::array<u8, 8> texels{255, 0, 0, 255, 255, 96, 255, 255};
    REQUIRE(device.UploadTextureRgba8(atlas, std::as_bytes(std::span{texels})));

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
        device.CreateBuffer(BufferDesc{sizeof(verts), sizeof(ColorVertex), "tri_vb", BufferUsage::Vertex});
    REQUIRE(device.Valid(vb));
    REQUIRE(device.UploadBuffer(vb, ByteSpan{reinterpret_cast<const byte*>(verts.data()), sizeof(verts)}));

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

    const PipelineHandle pso = device.CreateGraphicsPipeline(pipe_desc);
    REQUIRE(device.Valid(pso));

    const auto t_gpu0 = std::chrono::steady_clock::now();
    const CommandListHandle cmd = device.BeginCommandList();
    const std::array<TextureHandle, 1> color_targets{rt};
    RenderPassDesc pass{};
    pass.debug_name = "tri_pass";
    pass.color_targets = Span<const TextureHandle>{color_targets.data(), color_targets.size()};
    pass.clear_color = true;
    pass.clear_value = Vec4{16.0f / 255.0f, 24.0f / 255.0f, 48.0f / 255.0f, 1.0f};
    device.CmdBeginPass(cmd, pass);
    device.CmdBindPipeline(cmd, pso);
    CHECK_FALSE(device.CmdBindFragmentSampler(cmd, {}, nearest));
    REQUIRE(device.CmdBindFragmentSampler(cmd, atlas, nearest));
    device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    device.CmdDraw(cmd, 3u, 1u);
    device.CmdEndPass(cmd);
    const FrameStats stats = device.Submit(cmd);
    CHECK(stats.pass_count == 1u);
    CHECK(stats.draw_calls == 1u);

    std::vector<byte> rgba;
    REQUIRE(device.DownloadTextureRgba8(rt, rgba));
    const auto t_gpu1 = std::chrono::steady_clock::now();
    const f64 gpu_ms = std::chrono::duration<f64, std::milli>(t_gpu1 - t_gpu0).count();

    REQUIRE(rgba.size() == static_cast<usize>(kWidth) * kHeight * 4u);

    const usize corner_off = 0u;
    const usize center_off = (static_cast<usize>(kHeight / 2u) * kWidth + static_cast<usize>(kWidth / 2u)) * 4u;

    const cstr tag = "[engine_rhi_sdl_gpu] driver=";
    std::cout << tag << device.DriverName() << " shaderc_ms=" << spv_ms << " render_readback_ms=" << gpu_ms
              << " corner=(" << static_cast<int>(rgba[corner_off + 0u]) << ","
              << static_cast<int>(rgba[corner_off + 1u]) << "," << static_cast<int>(rgba[corner_off + 2u]) << ","
              << static_cast<int>(rgba[corner_off + 3u]) << ") center=(" << static_cast<int>(rgba[center_off + 0u])
              << "," << static_cast<int>(rgba[center_off + 1u]) << "," << static_cast<int>(rgba[center_off + 2u]) << ","
              << static_cast<int>(rgba[center_off + 3u]) << ")\n";

    // Corner pixel matches clear color (16, 24, 48, 255)
    CHECK(ApproxU8(rgba[corner_off + 0u], 16u));
    CHECK(ApproxU8(rgba[corner_off + 1u], 24u));
    CHECK(ApproxU8(rgba[corner_off + 2u], 48u));
    CHECK(ApproxU8(rgba[corner_off + 3u], 255u));

    // Center pixel matches drawn triangle color (240, 96, 32, 255)
    CHECK(ApproxU8(rgba[center_off + 0u], 240u));
    CHECK(ApproxU8(rgba[center_off + 1u], 96u));
    CHECK(ApproxU8(rgba[center_off + 2u], 32u));
    CHECK(ApproxU8(rgba[center_off + 3u], 255u));

    device.DestroySampler(nearest);
    device.DestroyTexture(atlas);
    device.DestroyPipeline(pso);
    device.DestroyBuffer(vb);
    device.DestroyTexture(rt);
}

TEST_CASE("GPU: direct_mapped_upload_batch_dedup_and_reused_readback") {
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    const TextureHandle tex = device.CreateTexture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "batch_tex", true, true});
    const BufferHandle vb = device.CreateBuffer({1024u, 16u, "batch_vb", BufferUsage::Vertex});
    REQUIRE(device.Valid(tex));
    REQUIRE(device.Valid(vb));

    std::vector<byte> pixels(16u * 16u * 4u, byte{0x5Au});
    std::vector<byte> verts(512u, byte{0xA5u});

    device.ResetUploadStats();
    device.BeginUploadBatch();
    REQUIRE(device.UploadTextureRgba8(tex, ByteSpan{pixels}));
    REQUIRE(device.UploadBuffer(vb, ByteSpan{verts}));
    REQUIRE(device.EndUploadBatch());

    const auto st1 = device.GetUploadStats();
    CHECK(st1.texture_uploads == 1u);
    CHECK(st1.buffer_uploads == 1u);
    CHECK(st1.staging_submits == 1u);
    CHECK(st1.bytes_uploaded == pixels.size() + verts.size());

    // Identical uploads in a second batch must deduplicate without any GPU submit.
    device.BeginUploadBatch();
    REQUIRE(device.UploadTextureRgba8(tex, ByteSpan{pixels}));
    REQUIRE(device.UploadBuffer(vb, ByteSpan{verts}));
    REQUIRE(device.EndUploadBatch());
    const auto st2 = device.GetUploadStats();
    CHECK(st2.staging_submits == 1u);
    CHECK(st2.uploads_skipped_dedup == 2u);

    // Repeated readbacks reuse the cached download transfer buffer cleanly.
    std::vector<byte> out1;
    std::vector<byte> out2;
    REQUIRE(device.DownloadTextureRgba8(tex, out1));
    REQUIRE(device.DownloadTextureRgba8(tex, out2));
    CHECK(out1 == pixels);
    CHECK(out2 == pixels);

    device.DestroyBuffer(vb);
    device.DestroyTexture(tex);
}

TEST_CASE("GPU: render targets keep distinct uploads and invalidate cached bytes after a clear") {
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    // 1. Same-size mixed render target and non-RT uploads in one batch must not alias staging.
    const TextureHandle rt_a = device.CreateTexture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_a", true, true});
    const TextureHandle rt_b = device.CreateTexture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_b", true, true});
    const TextureHandle tex_c = device.CreateTexture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "tex_c", false, true});
    const TextureHandle rt_d = device.CreateTexture({8u, 8u, 1u, TextureFormat::RGBA8Unorm, "rt_d", true, true});
    REQUIRE(device.Valid(rt_a));
    REQUIRE(device.Valid(rt_b));
    REQUIRE(device.Valid(tex_c));
    REQUIRE(device.Valid(rt_d));

    const std::vector<byte> pat_a = MakeRgba8Pattern(16u, 16u, 10u, 40u, 80u);
    const std::vector<byte> pat_b = MakeRgba8Pattern(16u, 16u, 120u, 20u, 200u);
    const std::vector<byte> pat_c = MakeRgba8Pattern(16u, 16u, 200u, 150u, 30u);
    const std::vector<byte> pat_d = MakeRgba8Pattern(8u, 8u, 55u, 210u, 110u);

    device.ResetUploadStats();
    device.BeginUploadBatch();
    REQUIRE(device.UploadTextureRgba8(rt_a, ByteSpan{pat_a}));
    REQUIRE(device.UploadTextureRgba8(rt_b, ByteSpan{pat_b}));
    REQUIRE(device.UploadTextureRgba8(tex_c, ByteSpan{pat_c}));
    REQUIRE(device.UploadTextureRgba8(rt_d, ByteSpan{pat_d}));
    REQUIRE(device.EndUploadBatch());

    const UploadStats batch_st = device.GetUploadStats();
    CHECK(batch_st.texture_uploads == 4u);
    CHECK(batch_st.staging_submits == 1u);
    CHECK(batch_st.bytes_uploaded == pat_a.size() + pat_b.size() + pat_c.size() + pat_d.size());

    std::vector<byte> read_a;
    std::vector<byte> read_b;
    std::vector<byte> read_c;
    std::vector<byte> read_d;
    REQUIRE(device.DownloadTextureRgba8(rt_a, read_a));
    REQUIRE(device.DownloadTextureRgba8(rt_b, read_b));
    REQUIRE(device.DownloadTextureRgba8(tex_c, read_c));
    REQUIRE(device.DownloadTextureRgba8(rt_d, read_d));
    CHECK(read_a == pat_a);
    CHECK(read_b == pat_b);
    CHECK(read_c == pat_c);
    CHECK(read_d == pat_d);

    // Back-to-back unbatched same-size RT uploads before any submit/readback must also stay isolated.
    const std::vector<byte> pat_a2 = MakeRgba8Pattern(16u, 16u, 91u, 13u, 177u);
    const std::vector<byte> pat_b2 = MakeRgba8Pattern(16u, 16u, 23u, 222u, 64u);
    REQUIRE(device.UploadTextureRgba8(rt_a, ByteSpan{pat_a2}));
    REQUIRE(device.UploadTextureRgba8(rt_b, ByteSpan{pat_b2}));
    REQUIRE(device.DownloadTextureRgba8(rt_a, read_a));
    REQUIRE(device.DownloadTextureRgba8(rt_b, read_b));
    CHECK(read_a == pat_a2);
    CHECK(read_b == pat_b2);

    // 2. Render pass clear must invalidate texture upload dedup state so identical bytes re-upload.
    const CommandListHandle clear_cmd = device.BeginCommandList();
    const std::array<TextureHandle, 1> clear_targets{rt_a};
    RenderPassDesc clear_pass{};
    clear_pass.debug_name = "clear_rt_a";
    clear_pass.color_targets = Span<const TextureHandle>{clear_targets.data(), clear_targets.size()};
    clear_pass.clear_color = true;
    clear_pass.clear_value = Vec4{16.0f / 255.0f, 32.0f / 255.0f, 64.0f / 255.0f, 1.0f};
    device.CmdBeginPass(clear_cmd, clear_pass);
    device.CmdEndPass(clear_cmd);
    (void)device.Submit(clear_cmd);

    std::vector<byte> cleared_a;
    REQUIRE(device.DownloadTextureRgba8(rt_a, cleared_a));
    REQUIRE(cleared_a.size() == pat_a2.size());
    CHECK(ApproxU8(cleared_a[0u], 16u));
    CHECK(ApproxU8(cleared_a[1u], 32u));
    CHECK(ApproxU8(cleared_a[2u], 64u));
    CHECK(ApproxU8(cleared_a[3u], 255u));

    device.ResetUploadStats();
    REQUIRE(device.UploadTextureRgba8(rt_a, ByteSpan{pat_a2}));
    const UploadStats after_clear_st = device.GetUploadStats();
    CHECK(after_clear_st.texture_uploads == 1u);
    CHECK(after_clear_st.uploads_skipped_dedup == 0u);
    CHECK(after_clear_st.staging_submits == 1u);

    REQUIRE(device.DownloadTextureRgba8(rt_a, read_a));
    CHECK(read_a == pat_a2);

    // Immediate identical re-upload without an intervening clear still deduplicates.
    REQUIRE(device.UploadTextureRgba8(rt_a, ByteSpan{pat_a2}));
    const UploadStats dedup_st = device.GetUploadStats();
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
    const std::array<UnsupportedCase, 5> unsupported{{
        {TextureFormat::RGBA16Float, true, true, "fmt_rgba16f"},
        {TextureFormat::R11G11B10Float, true, true, "fmt_r11g11b10f"},
        {TextureFormat::D32Float, false, false, "fmt_d32f"},
        {TextureFormat::R32Uint, false, true, "fmt_r32u"},
        {TextureFormat::BGRA8Unorm, true, true, "fmt_bgra8"},
    }};
    for (const UnsupportedCase& tc : unsupported) {
        const TextureHandle bad = device.CreateTexture({4u, 4u, 1u, tc.fmt, tc.name, tc.rt, tc.sampled});
        REQUIRE(device.Valid(bad));
        device.ResetUploadStats();
        CHECK_FALSE(device.UploadTextureRgba8(bad, ByteSpan{rgba4x4}));
        const UploadStats bad_st = device.GetUploadStats();
        CHECK(bad_st.texture_uploads == 0u);
        CHECK(bad_st.staging_submits == 0u);
        CHECK(bad_st.uploads_skipped_dedup == 0u);

        std::vector<byte> dst = sentinel;
        CHECK_FALSE(device.DownloadTextureRgba8(bad, dst));
        CHECK(dst == sentinel);
        device.DestroyTexture(bad);
    }

    std::vector<byte> invalid_dst = sentinel;
    CHECK_FALSE(device.DownloadTextureRgba8(TextureHandle{}, invalid_dst));
    CHECK(invalid_dst == sentinel);

    device.DestroyTexture(rt_d);
    device.DestroyTexture(tex_c);
    device.DestroyTexture(rt_b);
    device.DestroyTexture(rt_a);
}

TEST_CASE("GPU: textured_indexed_draw_vs_fs_uniforms_r8_scissor_and_capabilities") {
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    const DeviceCapabilities caps = Device::Capabilities();
    CHECK(caps.max_fragment_samplers >= 8u);
    CHECK(caps.max_vertex_uniform_slots >= 4u);
    CHECK(caps.max_fragment_uniform_slots >= 4u);
    CHECK(caps.max_uniform_slot_bytes >= 64u);
    CHECK(caps.supports_instanced_draw);
    CHECK(caps.supports_r8_textures);
    CHECK(caps.supports_negative_vertex_offset);

    // Vertex shader consumes u_vs0[0].xy offset + per-instance u_vs1[1].x step via gl_InstanceIndex;
    // fragment shader samples R8 mask (slot 0) + RGBA8 palette (slot 1) and modulates by u_fs0[0].rgb * u_fs1[0].rgb.
    const Str vs_glsl{R"(#version 450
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

    const Str fs_glsl{R"(#version 450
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
        cache.CompileOrLoad({"gpu.idx.vs"_id, "idx.vert", vs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs =
        cache.CompileOrLoad({"gpu.idx.fs"_id, "idx.frag", fs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Fragment});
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

    CHECK_FALSE(device.Valid(device.CreateBuffer({12u, 3u, "bad_ib", BufferUsage::Index})));
    const BufferHandle vb = device.CreateBuffer({sizeof(verts), sizeof(PosUv), "idx_vb", BufferUsage::Vertex});
    const BufferHandle ib16 = device.CreateBuffer({sizeof(idx16), sizeof(u16), "idx_ib16", BufferUsage::Index});
    const BufferHandle ib32 = device.CreateBuffer({sizeof(idx32), sizeof(u32), "idx_ib32", BufferUsage::Index});
    REQUIRE(device.Valid(vb));
    REQUIRE(device.Valid(ib16));
    REQUIRE(device.Valid(ib32));
    REQUIRE(device.UploadBuffer(vb, std::as_bytes(std::span{verts})));
    REQUIRE(device.UploadBuffer(ib16, std::as_bytes(std::span{idx16})));
    REQUIRE(device.UploadBuffer(ib32, std::as_bytes(std::span{idx32})));

    const TextureHandle r8_tex = device.CreateTexture({4u, 4u, 1u, TextureFormat::R8Unorm, "r8_mask", false, true});
    const TextureHandle pal_tex = device.CreateTexture({4u, 1u, 1u, TextureFormat::RGBA8Unorm, "pal4", false, true});
    const TextureHandle rt = device.CreateTexture({32u, 32u, 1u, TextureFormat::RGBA8Unorm, "idx_rt", true, true});
    const SamplerHandle nearest = device.CreateSampler({false, false});
    REQUIRE(device.Valid(r8_tex));
    REQUIRE(device.Valid(pal_tex));
    REQUIRE(device.Valid(rt));
    REQUIRE(device.Valid(nearest));

    // Verify R8 format boundaries on real GPU backends.
    const std::vector<byte> r8_bytes(16u, byte{200u}); // ~0.784 -> texel 3 of 4-texel palette
    const std::vector<byte> sentinel{byte{0xAAu}, byte{0x55u}};
    std::vector<byte> read_r8 = sentinel;
    REQUIRE(device.UploadTextureR8(r8_tex, r8_bytes));
    CHECK_FALSE(device.UploadTextureR8(pal_tex, r8_bytes));
    CHECK_FALSE(device.UploadTextureRgba8(r8_tex, std::vector<byte>(64u, byte{1u})));
    CHECK_FALSE(device.DownloadTextureRgba8(r8_tex, read_r8));
    CHECK(read_r8 == sentinel);

    // 4-texel RGBA8 palette; texel 3 = (200, 160, 80, 255).
    const std::array<u8, 16> pal_pixels{
        10u, 10u, 10u, 255u, 20u, 20u, 20u, 255u, 40u, 40u, 40u, 255u, 200u, 160u, 80u, 255u,
    };
    REQUIRE(device.UploadTextureRgba8(pal_tex, std::as_bytes(std::span{pal_pixels})));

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
    const PipelineHandle pso = device.CreateGraphicsPipeline(pipe_desc);
    REQUIRE(device.Valid(pso));

    // Reject oversized pipeline sampler/uniform counts cleanly.
    GraphicsPipelineDesc bad_pipe = pipe_desc;
    bad_pipe.num_fragment_uniform_buffers = caps.max_fragment_uniform_slots + 1u;
    CHECK_FALSE(device.Valid(device.CreateGraphicsPipeline(bad_pipe)));

    const auto run_indexed_case = [&](BufferHandle ib, IndexFormat fmt, f32 shift_x, f32 inst_step_x, u32 instances,
                                      Vec3 fs_mod, ScissorRect scissor) -> std::vector<byte> {
        const std::array<Vec4, 4> vs_u{Vec4{shift_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> step{Vec4{0.0f}, Vec4{inst_step_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> gain{Vec4{0.5f}};
        const std::array<Vec4, 4> fs_u{Vec4{fs_mod * 2.0f, 1.0f}, Vec4{0.0f}, Vec4{0.0f}, Vec4{0.0f}};
        const CommandListHandle cmd = device.BeginCommandList();
        const std::array<TextureHandle, 1> targets{rt};
        RenderPassDesc pass{};
        pass.debug_name = "idx_pass";
        pass.color_targets = targets;
        pass.clear_color = true;
        pass.clear_value = Vec4{12.0f / 255.0f, 24.0f / 255.0f, 36.0f / 255.0f, 1.0f};
        device.CmdBeginPass(cmd, pass);
        device.CmdBindPipeline(cmd, pso);
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);

        // Contract rejections inside pass: no silent clipping/mismatch/negative scissor/zero instances.
        CHECK_FALSE(device.CmdSetScissor(cmd, ScissorRect{-2, 0, 16u, 16u}));
        CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib, static_cast<IndexFormat>(99)));
        CHECK_FALSE(device.CmdBindIndexBuffer(
            cmd, ib, fmt == IndexFormat::Uint16 ? IndexFormat::Uint32 : IndexFormat::Uint16, 0u));
        const std::vector<byte> oversized(static_cast<usize>(caps.max_uniform_slot_bytes) + 16u, byte{1u});
        CHECK_FALSE(device.CmdPushVertexUniform(cmd, 0u, oversized));
        CHECK_FALSE(device.CmdPushFragmentUniform(cmd, 0u, oversized));
        CHECK_FALSE(device.CmdPushVertexUniform(cmd, caps.max_vertex_uniform_slots, std::as_bytes(std::span{vs_u})));
        CHECK_FALSE(
            device.CmdPushFragmentUniform(cmd, caps.max_fragment_uniform_slots, std::as_bytes(std::span{fs_u})));

        REQUIRE(device.CmdSetScissor(cmd, scissor));
        REQUIRE(device.CmdBindIndexBuffer(cmd, ib, fmt, 0u));
        REQUIRE(device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{vs_u})));
        REQUIRE(device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{fs_u})));
        REQUIRE(device.CmdPushVertexUniform(cmd, 1u, std::as_bytes(std::span{step})));
        REQUIRE(device.CmdPushFragmentUniform(cmd, 1u, std::as_bytes(std::span{gain})));
        REQUIRE(device.CmdBindFragmentSampler(cmd, r8_tex, nearest, 0u));
        REQUIRE(device.CmdBindFragmentSampler(cmd, pal_tex, nearest, 1u));

        // Out-of-bounds index count, zero instances, and unsupported negative base vertex rejected.
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 7u, 1u, 0u, 2));
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 0u, 0u, 2));
        if (!caps.supports_negative_vertex_offset) {
            CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, -1));
        }

        REQUIRE(device.CmdDrawIndexed(cmd, 6u, instances, 0u, 2));
        device.CmdEndPass(cmd);
        const FrameStats stats = device.Submit(cmd);
        CHECK(stats.pass_count == 1u);
        CHECK(stats.draw_calls == 1u);

        std::vector<byte> rgba;
        REQUIRE(device.DownloadTextureRgba8(rt, rgba));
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
    CHECK(ApproxU8(out16[top_right + 0u], 100u, 3));
    CHECK(ApproxU8(out16[top_right + 1u], 80u, 3));
    CHECK(ApproxU8(out16[top_right + 2u], 80u, 3));
    CHECK(ApproxU8(out16[top_right + 3u], 255u));
    // Left half untouched (proves VS uniform shifted geometry right).
    CHECK(ApproxU8(out16[top_left + 0u], 12u));
    CHECK(ApproxU8(out16[top_left + 1u], 24u));
    CHECK(ApproxU8(out16[top_left + 2u], 36u));
    // Bottom-right untouched (proves scissor clipped y >= 16).
    CHECK(ApproxU8(out16[bot_right + 0u], 12u));
    CHECK(ApproxU8(out16[bot_right + 1u], 24u));
    CHECK(ApproxU8(out16[bot_right + 2u], 36u));

    // Pass 2 (Uint32 IB, 2 instances): instance 0 covers left half [0..16), instance 1 shifted +1.0 via
    // gl_InstanceIndex covers right half [16..32), scissor clips to top half [0..16).
    // FS modulates (200, 160, 80) by (1.0, 0.25, 0.5) => (200, 40, 40, 255).
    const std::vector<byte> out32 = run_indexed_case(ib32, IndexFormat::Uint32, 0.0f, 1.0f, 2u, Vec3{1.0f, 0.25f, 0.5f},
                                                     ScissorRect{0, 0, 32u, 16u});
    CHECK(ApproxU8(out32[top_left + 0u], 200u, 3));
    CHECK(ApproxU8(out32[top_left + 1u], 40u, 3));
    CHECK(ApproxU8(out32[top_left + 2u], 40u, 3));
    CHECK(ApproxU8(out32[top_right + 0u], 200u, 3));
    CHECK(ApproxU8(out32[top_right + 1u], 40u, 3));
    CHECK(ApproxU8(out32[top_right + 2u], 40u, 3));
    CHECK(ApproxU8(out32[bot_right + 0u], 12u));
    CHECK(ApproxU8(out32[bot_right + 1u], 24u));
    CHECK(ApproxU8(out32[bot_right + 2u], 36u));

    const PipelineHandle meta_pso = device.CreatePipeline(PipelineDesc{"meta_only"_id, 0x99u, "meta_only"});
    REQUIRE(device.Valid(meta_pso));

    // A failed pass invalidates bindings for native and logical pipelines alike.
    {
        const CommandListHandle cmd = device.BeginCommandList();
        const std::array<TextureHandle, 1> bad_targets{pal_tex}; // render_target == false
        device.CmdBeginPass(cmd, RenderPassDesc{"bad_target_pass", bad_targets, {}, false, Vec4{0.0f}});
        device.CmdBindPipeline(cmd, pso);
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.CmdSetScissor(cmd, ScissorRect{0, 0, 16u, 16u}));
        CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.CmdBindFragmentSampler(cmd, r8_tex, nearest, 0u));
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        device.CmdBindPipeline(cmd, meta_pso);
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        device.CmdEndPass(cmd);
        const FrameStats bad_stats = device.Submit(cmd);
        CHECK(bad_stats.draw_calls == 0u);
    }

    // A real pipeline needs a native render pass.
    {
        const CommandListHandle cmd = device.BeginCommandList();
        device.CmdBeginPass(cmd, RenderPassDesc{"logical_pass_with_gpu_pso", {}, {}, false, Vec4{0.0f}});
        device.CmdBindPipeline(cmd, pso);
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.CmdSetScissor(cmd, ScissorRect{0, 0, 16u, 16u}));
        CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        device.CmdEndPass(cmd);
        const FrameStats empty_stats = device.Submit(cmd);
        CHECK(empty_stats.draw_calls == 0u);
    }

    // A failed second pass on the same command list must preserve the first clear.
    {
        const CommandListHandle cmd = device.BeginCommandList();
        const std::array<TextureHandle, 1> good_targets{rt};
        RenderPassDesc pass1{};
        pass1.debug_name = "good_pass1";
        pass1.color_targets = good_targets;
        pass1.clear_color = true;
        pass1.clear_value = Vec4{50.0f / 255.0f, 90.0f / 255.0f, 130.0f / 255.0f, 1.0f};
        device.CmdBeginPass(cmd, pass1);
        device.CmdBindPipeline(cmd, pso);
        REQUIRE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
        // Binding an index buffer as VB must not pass invalid buffer to GPU and must reject draw.
        device.CmdBindVertexBuffer(cmd, ib16, 0u, 0u);
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
        // Positive base vertex >= total_verts (6) must be rejected.
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 6));
        device.CmdEndPass(cmd);

        // Do not truncate a request to its valid first target or clear the previous image.
        const std::array<TextureHandle, 2> bad_targets{rt, pal_tex};
        device.CmdBeginPass(cmd, RenderPassDesc{"bad_pass2_after_good", bad_targets, {}, true, Vec4{0.0f}});
        device.CmdBindPipeline(cmd, pso);
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(device.CmdSetScissor(cmd, ScissorRect{0, 0, 32u, 32u}));
        CHECK_FALSE(device.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(device.CmdBindFragmentSampler(cmd, r8_tex, nearest, 0u));
        CHECK_FALSE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        device.CmdEndPass(cmd);

        const FrameStats two_pass_stats = device.Submit(cmd);
        CHECK(two_pass_stats.pass_count == 2u);
        CHECK(two_pass_stats.draw_calls == 0u);

        std::vector<byte> preserved;
        REQUIRE(device.DownloadTextureRgba8(rt, preserved));
        REQUIRE(preserved.size() == 32u * 32u * 4u);
        CHECK(ApproxU8(preserved[top_left + 0u], 50u));
        CHECK(ApproxU8(preserved[top_left + 1u], 90u));
        CHECK(ApproxU8(preserved[top_left + 2u], 130u));
    }

    device.DestroyPipeline(meta_pso);
    device.DestroyPipeline(pso);
    device.DestroySampler(nearest);
    device.DestroyTexture(rt);
    device.DestroyTexture(pal_tex);
    device.DestroyTexture(r8_tex);
    device.DestroyBuffer(ib32);
    device.DestroyBuffer(ib16);
    device.DestroyBuffer(vb);
}

TEST_CASE("GPU: indexed_clut_overbright2x_semi_trans_blends_retained_mesh_and_row_pitch") {
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    // Vertex shader passes per-vertex UV and Gouraud color, with optional per-instance XY offset (slot 1).
    const Str vs_glsl{R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_inst_offset;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
void main() {
    gl_Position = vec4(in_pos + in_inst_offset, 0.0, 1.0);
    v_uv = in_uv;
    v_color = in_color;
}
)"};

    // Fragment shader performs R8Unorm -> 256x2 RGBA8 CLUT lookup via int(r8 * 255.0 + 0.5),
    // discards alpha == 0 texels (AlphaCutoff), applies 2x overbright Gouraud modulation,
    // and outputs semi-transparent alpha scale from u_optics.z.
    const Str fs_glsl{R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_indexed_tex;
layout(set = 2, binding = 1) uniform sampler2D u_clut_tex;
layout(set = 3, binding = 0) uniform OpticsParams {
    vec4 u_optics; // x = clut_row, y = clut_rows, z = semi_trans_alpha, w = overbright_scale
};
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 frag_color;
void main() {
    float r8 = texture(u_indexed_tex, v_uv).r;
    int idx = clamp(int(r8 * 255.0 + 0.5), 0, 255);
    int row = int(u_optics.x + 0.5);
    vec4 texel = texelFetch(u_clut_tex, ivec2(idx, row), 0);
    if (texel.a == 0.0) {
        discard;
    }
    vec3 lit = clamp(texel.rgb * v_color.rgb * u_optics.w, vec3(0.0), vec3(1.0));
    frag_color = vec4(lit, u_optics.z);
}
)"};

    ShaderCache cache;
    const auto vs = cache.CompileOrLoad(
        {"gpu.optics.vs"_id, "optics.vert", vs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs = cache.CompileOrLoad(
        {"gpu.optics.fs"_id, "optics.frag", fs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Fragment});
    REQUIRE_MESSAGE(vs.has_value(), (vs.has_value() ? "" : vs.error().c_str()));
    REQUIRE_MESSAGE(fs.has_value(), (fs.has_value() ? "" : fs.error().c_str()));

    struct OpticsVertex {
        f32 x;
        f32 y;
        f32 u;
        f32 v;
        f32 r;
        f32 g;
        f32 b;
        f32 a;
    };
    struct InstanceOffset {
        f32 dx;
        f32 dy;
    };

    // Full-quad mesh with Gouraud vertex color = 0.5 on left (neutral 1x under 2x overbright) and 1.0 on right (2x).
    const std::array<OpticsVertex, 4> neutral_quad{{
        {-1.0f, -1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.5f, 1.0f},
        {1.0f, -1.0f, 1.0f, 1.0f, 0.5f, 0.5f, 0.5f, 1.0f},
        {1.0f, 1.0f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, 1.0f},
        {-1.0f, 1.0f, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f, 1.0f},
    }};
    const std::array<OpticsVertex, 4> overbright_quad{{
        {-1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        {1.0f, -1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        {1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        {-1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f},
    }};
    const std::array<u16, 6> quad_indices{0u, 1u, 2u, 0u, 2u, 3u};
    const std::array<InstanceOffset, 1> zero_inst{{{0.0f, 0.0f}}};

    // Odd-width 5x3 R8Unorm indexed texture (exercises 256-byte row-pitch + 512-byte transfer-ring offset alignment).
    // Column 0 = index 0 (alpha == 0 cutout discard), Columns 1..4 = index 42 (opaque color).
    const TextureHandle idx_tex = device.CreateTexture({5u, 3u, 1u, TextureFormat::R8Unorm, "idx_5x3", false, true});
    const TextureHandle clut_tex =
        device.CreateTexture({256u, 2u, 1u, TextureFormat::RGBA8Unorm, "clut_256x2", false, true});
    const TextureHandle rt = device.CreateTexture({40u, 24u, 1u, TextureFormat::RGBA8Unorm, "optics_rt", true, true});
    const SamplerHandle nearest = device.CreateSampler({false, false});
    REQUIRE(device.Valid(idx_tex));
    REQUIRE(device.Valid(clut_tex));
    REQUIRE(device.Valid(rt));
    REQUIRE(device.Valid(nearest));

    std::vector<byte> idx_bytes(5u * 3u, byte{42u});
    for (u32 y = 0u; y < 3u; ++y) {
        idx_bytes[y * 5u + 0u] = byte{0u}; // left column triggers alpha == 0 discard
    }
    std::vector<byte> clut_bytes(256u * 2u * 4u, byte{0u});
    // Row 0, index 42: (80, 60, 40, 255)
    const usize r0_off = 42u * 4u;
    clut_bytes[r0_off + 0u] = byte{80u};
    clut_bytes[r0_off + 1u] = byte{60u};
    clut_bytes[r0_off + 2u] = byte{40u};
    clut_bytes[r0_off + 3u] = byte{255u};
    // Row 1, index 42: (40, 100, 60, 255)
    const usize r1_off = (256u + 42u) * 4u;
    clut_bytes[r1_off + 0u] = byte{40u};
    clut_bytes[r1_off + 1u] = byte{100u};
    clut_bytes[r1_off + 2u] = byte{60u};
    clut_bytes[r1_off + 3u] = byte{255u};

    const BufferHandle vb_neutral =
        device.CreateBuffer({sizeof(neutral_quad), sizeof(OpticsVertex), "vb_neutral", BufferUsage::Vertex});
    const BufferHandle vb_overbright =
        device.CreateBuffer({sizeof(overbright_quad), sizeof(OpticsVertex), "vb_overbright", BufferUsage::Vertex});
    const BufferHandle vb_inst =
        device.CreateBuffer({sizeof(zero_inst), sizeof(InstanceOffset), "vb_inst", BufferUsage::Vertex});
    const BufferHandle ib = device.CreateBuffer({sizeof(quad_indices), sizeof(u16), "ib_quad", BufferUsage::Index});
    REQUIRE(device.Valid(vb_neutral));
    REQUIRE(device.Valid(vb_overbright));
    REQUIRE(device.Valid(vb_inst));
    REQUIRE(device.Valid(ib));

    // Coalesce all uploads in one batch to exercise 512-byte offset alignment between buffer and texture entries.
    device.ResetUploadStats();
    device.BeginUploadBatch();
    REQUIRE(device.UploadBuffer(vb_neutral, std::as_bytes(std::span{neutral_quad})));
    REQUIRE(device.UploadTextureR8(idx_tex, idx_bytes));
    REQUIRE(device.UploadBuffer(vb_overbright, std::as_bytes(std::span{overbright_quad})));
    REQUIRE(device.UploadTextureRgba8(clut_tex, clut_bytes));
    REQUIRE(device.UploadBuffer(vb_inst, std::as_bytes(std::span{zero_inst})));
    REQUIRE(device.UploadBuffer(ib, std::as_bytes(std::span{quad_indices})));
    REQUIRE(device.EndUploadBatch());
    const UploadStats initial_uploads = device.GetUploadStats();
    CHECK(initial_uploads.staging_submits == 1u);

    const std::array<VertexAttributeDesc, 4> attrs{{
        {0u, 0u, VertexFormat::Float2, 0u, false},
        {1u, 0u, VertexFormat::Float2, sizeof(f32) * 2u, false},
        {2u, 0u, VertexFormat::Float4, sizeof(f32) * 4u, false},
        {3u, 1u, VertexFormat::Float2, 0u, true},
    }};
    const auto make_pso = [&](bool enable_blend, BlendState blend, const char* name) -> PipelineHandle {
        GraphicsPipelineDesc pd{};
        pd.vertex_spirv = vs->ir_blob;
        pd.fragment_spirv = fs->ir_blob;
        pd.vertex_stride = sizeof(OpticsVertex);
        pd.instance_stride = sizeof(InstanceOffset);
        pd.vertex_attributes = attrs;
        pd.color_format = TextureFormat::RGBA8Unorm;
        pd.enable_blend = enable_blend;
        pd.blend_state = blend;
        pd.num_fragment_samplers = 2u;
        pd.num_fragment_uniform_buffers = 1u;
        pd.debug_name = name;
        return device.CreateGraphicsPipeline(pd);
    };

    const PipelineHandle pso_opaque = make_pso(false, BlendState::Alpha, "optics_opaque");
    const PipelineHandle pso_alpha = make_pso(true, BlendState::Alpha, "optics_alpha");
    const PipelineHandle pso_add = make_pso(true, BlendState::Additive, "optics_add");
    const PipelineHandle pso_sub = make_pso(true, BlendState::Subtractive, "optics_sub");
    const PipelineHandle pso_qadd = make_pso(true, BlendState::QuarterAdditive, "optics_qadd");
    REQUIRE(device.Valid(pso_opaque));
    REQUIRE(device.Valid(pso_alpha));
    REQUIRE(device.Valid(pso_add));
    REQUIRE(device.Valid(pso_sub));
    REQUIRE(device.Valid(pso_qadd));

    const auto draw_case = [&](PipelineHandle pso, BufferHandle vb, Vec4 clear_col, Vec4 optics_u,
                               ScissorRect scissor) -> std::vector<byte> {
        const CommandListHandle cmd = device.BeginCommandList();
        const std::array<TextureHandle, 1> targets{rt};
        RenderPassDesc pass{};
        pass.debug_name = "optics_pass";
        pass.color_targets = targets;
        pass.clear_color = true;
        pass.clear_value = clear_col;
        device.CmdBeginPass(cmd, pass);
        device.CmdBindPipeline(cmd, pso);
        REQUIRE(device.CmdSetScissor(cmd, scissor));
        device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        device.CmdBindVertexBuffer(cmd, vb_inst, 1u, 0u);
        REQUIRE(device.CmdBindIndexBuffer(cmd, ib, IndexFormat::Uint16, 0u));
        REQUIRE(device.CmdBindFragmentSampler(cmd, idx_tex, nearest, 0u));
        REQUIRE(device.CmdBindFragmentSampler(cmd, clut_tex, nearest, 1u));
        REQUIRE(device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&optics_u, 1u})));
        REQUIRE(device.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
        device.CmdEndPass(cmd);
        (void)device.Submit(cmd);
        std::vector<byte> out;
        REQUIRE(device.DownloadTextureRgba8(rt, out));
        return out;
    };

    const Vec4 bg{100.0f / 255.0f, 120.0f / 255.0f, 140.0f / 255.0f, 1.0f};
    const usize cutout_px = (12u * 40u + 2u) * 4u;  // column 0 -> index 0 -> discarded
    const usize center_px = (12u * 40u + 24u) * 4u; // column 3 -> index 42 -> shaded
    const usize clipped_px = (20u * 40u + 24u) * 4u;

    // 1. Opaque CLUT row 0 + neutral 0.5 vertex color * 2.0 overbright = (80, 60, 40) + scissor y < 16.
    const auto out_neutral =
        draw_case(pso_opaque, vb_neutral, bg, Vec4{0.0f, 2.0f, 1.0f, 2.0f}, ScissorRect{0, 0, 40u, 16u});
    CHECK(ApproxU8(out_neutral[cutout_px + 0u], 100u, 2)); // alpha == 0 discard preserved background
    CHECK(ApproxU8(out_neutral[center_px + 0u], 80u, 3));
    CHECK(ApproxU8(out_neutral[center_px + 1u], 60u, 3));
    CHECK(ApproxU8(out_neutral[center_px + 2u], 40u, 3));
    CHECK(ApproxU8(out_neutral[clipped_px + 0u], 100u, 2)); // scissor clipped y >= 16

    // 2. 2x Overbright Gouraud: vertex color 1.0 * 2.0 * (80, 60, 40) = (160, 120, 80).
    const auto out_overbright =
        draw_case(pso_opaque, vb_overbright, bg, Vec4{0.0f, 2.0f, 1.0f, 2.0f}, ScissorRect{0, 0, 40u, 24u});
    CHECK(ApproxU8(out_overbright[center_px + 0u], 160u, 3));
    CHECK(ApproxU8(out_overbright[center_px + 1u], 120u, 3));
    CHECK(ApproxU8(out_overbright[center_px + 2u], 80u, 3));

    // 3. CLUT row 1 + Alpha 50/50 blend: 0.5*(40,100,60) + 0.5*(100,120,140) = (70, 110, 100).
    const auto out_alpha =
        draw_case(pso_alpha, vb_neutral, bg, Vec4{1.0f, 2.0f, 0.5f, 2.0f}, ScissorRect{0, 0, 40u, 24u});
    CHECK(ApproxU8(out_alpha[center_px + 0u], 70u, 3));
    CHECK(ApproxU8(out_alpha[center_px + 1u], 110u, 3));
    CHECK(ApproxU8(out_alpha[center_px + 2u], 100u, 3));

    // 4. Additive blend (B + F): (100,120,140) + (80,60,40) = (180, 180, 180).
    const auto out_add = draw_case(pso_add, vb_neutral, bg, Vec4{0.0f, 2.0f, 1.0f, 2.0f}, ScissorRect{0, 0, 40u, 24u});
    CHECK(ApproxU8(out_add[center_px + 0u], 180u, 3));
    CHECK(ApproxU8(out_add[center_px + 1u], 180u, 3));
    CHECK(ApproxU8(out_add[center_px + 2u], 180u, 3));

    // 5. Subtractive blend (isolated B - F): (100,120,140) - (80,60,40) = (20, 60, 100).
    const auto out_sub = draw_case(pso_sub, vb_neutral, bg, Vec4{0.0f, 2.0f, 1.0f, 2.0f}, ScissorRect{0, 0, 40u, 24u});
    CHECK(ApproxU8(out_sub[center_px + 0u], 20u, 3));
    CHECK(ApproxU8(out_sub[center_px + 1u], 60u, 3));
    CHECK(ApproxU8(out_sub[center_px + 2u], 100u, 3));

    // 6. QuarterAdditive blend (B + 0.25 * F): (100,120,140) + 0.25*(80,60,40) = (120, 135, 150).
    const auto out_qadd =
        draw_case(pso_qadd, vb_neutral, bg, Vec4{0.0f, 2.0f, 0.25f, 2.0f}, ScissorRect{0, 0, 40u, 24u});
    CHECK(ApproxU8(out_qadd[center_px + 0u], 120u, 3));
    CHECK(ApproxU8(out_qadd[center_px + 1u], 135u, 3));
    CHECK(ApproxU8(out_qadd[center_px + 2u], 150u, 3));

    // Retained GPU mesh buffers: all 6 draws incurred zero additional uploads!
    const UploadStats after_draws = device.GetUploadStats();
    CHECK(after_draws.buffer_uploads == initial_uploads.buffer_uploads);
    CHECK(after_draws.texture_uploads == initial_uploads.texture_uploads);
    CHECK(after_draws.staging_submits == initial_uploads.staging_submits);

    device.DestroyPipeline(pso_qadd);
    device.DestroyPipeline(pso_sub);
    device.DestroyPipeline(pso_add);
    device.DestroyPipeline(pso_alpha);
    device.DestroyPipeline(pso_opaque);
    device.DestroyBuffer(ib);
    device.DestroyBuffer(vb_inst);
    device.DestroyBuffer(vb_overbright);
    device.DestroyBuffer(vb_neutral);
    device.DestroySampler(nearest);
    device.DestroyTexture(rt);
    device.DestroyTexture(clut_tex);
    device.DestroyTexture(idx_tex);
}

TEST_CASE("rhi_gpu: shader compiler emits SPIR-V 1.3 for Vulkan 1.1+ compatibility") {
    ShaderCache cache;
    ShaderCompileRequest req{};
    req.shader_id = StrID{"spirv13_probe"};
    req.source_path = "spirv13_probe.frag";
    req.source_code = "#version 450\n"
                      "layout(location = 0) out vec4 out_color;\n"
                      "void main() { out_color = vec4(1.0); }\n";
    req.target = ShaderTarget::SpirV;
    req.stage = ShaderStage::Fragment;

    const auto compiled = cache.CompileOrLoad(req);
    REQUIRE(compiled.has_value());
    REQUIRE(compiled->ir_blob.size() >= sizeof(u32) * 2u);
    u32 magic = 0u;
    u32 version = 0u;
    std::memcpy(&magic, compiled->ir_blob.data(), sizeof(u32));
    std::memcpy(&version, compiled->ir_blob.data() + sizeof(u32), sizeof(u32));
    CHECK(magic == 0x07230203u);
    CHECK(version <= 0x00010300u);
}

TEST_CASE("GPU: premultiplied_alpha_dirty_row_upload_single_cb_and_load_preservation") {
    REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
    Device device;
    REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");

    const DeviceCapabilities& caps = device.CachedCapabilities();
    CHECK((caps.supports_d32_float || caps.supports_d24_unorm));
    CHECK(IsDepthTextureFormat(caps.preferred_depth_format));

    const Str vs_glsl{R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 v_color;
void main() {
    gl_Position = vec4(in_pos, 0.0, 1.0);
    v_color = in_color;
}
)"};
    const Str fs_glsl{R"(#version 450
layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 frag_color;
void main() {
    frag_color = v_color;
}
)"};

    ShaderCache cache;
    const auto vs = cache.CompileOrLoad(
        {"gpu.premul.vs"_id, "premul.vert", vs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Vertex});
    const auto fs = cache.CompileOrLoad(
        {"gpu.premul.fs"_id, "premul.frag", fs_glsl, "main", ShaderTarget::SpirV, ShaderStage::Fragment});
    REQUIRE(vs.has_value());
    REQUIRE(fs.has_value());

    const std::array<VertexAttributeDesc, 2> attrs{{
        {0u, 0u, VertexFormat::Float2, 0u},
        {1u, 0u, VertexFormat::Float4, sizeof(f32) * 2u},
    }};
    GraphicsPipelineDesc pd{};
    pd.vertex_spirv = vs->ir_blob;
    pd.fragment_spirv = fs->ir_blob;
    pd.vertex_stride = sizeof(ColorVertex);
    pd.vertex_attributes = attrs;
    pd.color_format = TextureFormat::RGBA8Unorm;
    pd.enable_blend = true;
    pd.blend_state = BlendState::PremultipliedAlpha;
    pd.has_depth_target = false;
    pd.debug_name = "overlay_premul_pso";
    const PipelineHandle pso_premul = device.CreateGraphicsPipeline(pd);
    REQUIRE(device.Valid(pso_premul));

    // Premultiplied source: rgb = (0.4, 0.2, 0.0), a = 0.5 over dst (100, 120, 140)/255.
    // Result = src_rgb + (1 - 0.5) * dst_rgb = (102 + 50, 51 + 60, 0 + 70) = (152, 111, 70).
    const std::array<ColorVertex, 3> tri{{
        {-1.0f, -1.0f, 0.4f, 0.2f, 0.0f, 0.5f},
        {3.0f, -1.0f, 0.4f, 0.2f, 0.0f, 0.5f},
        {-1.0f, 3.0f, 0.4f, 0.2f, 0.0f, 0.5f},
    }};
    const BufferHandle vb = device.CreateBuffer({sizeof(tri), sizeof(ColorVertex), "premul_vb", BufferUsage::Vertex});
    const TextureHandle rt = device.CreateTexture({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "premul_rt", true, true});
    REQUIRE(device.Valid(vb));
    REQUIRE(device.Valid(rt));

    // Single-CB upload recording strictly BEFORE the first render pass.
    device.ResetUploadStats();
    const CommandListHandle cmd = device.BeginCommandList();
    device.BeginUploadBatch(cmd);
    REQUIRE(device.UploadBuffer(vb, std::as_bytes(std::span{tri})));
    REQUIRE(device.EndUploadBatch(cmd));

    const std::array<ColorAttachmentDesc, 1> clear_attach{{
        ColorAttachmentDesc{rt, LoadOp::Clear, StoreOp::Store,
                            Vec4{100.0f / 255.0f, 120.0f / 255.0f, 140.0f / 255.0f, 1.0f}, true},
    }};
    RenderPassDesc clear_pass{};
    clear_pass.debug_name = "premul_clear";
    clear_pass.color_attachments = clear_attach;
    device.CmdBeginPass(cmd, clear_pass);
    device.CmdEndPass(cmd);

    // Second pass uses LoadOp::Load with cycle=true requested: ResolveAttachmentCycle must force cycle=false
    // so the clear color is preserved before premultiplied alpha blending!
    const std::array<ColorAttachmentDesc, 1> load_attach{{
        ColorAttachmentDesc{rt, LoadOp::Load, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc draw_pass{};
    draw_pass.debug_name = "premul_blend";
    draw_pass.color_attachments = load_attach;
    device.CmdBeginPass(cmd, draw_pass);
    device.CmdBindPipeline(cmd, pso_premul);
    device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    device.CmdDraw(cmd, 3u, 1u);
    device.CmdEndPass(cmd);
    const FrameStats stats = device.Submit(cmd);
    CHECK(stats.pass_count == 2u);
    CHECK(stats.draw_calls == 1u);

    const UploadStats up_stats = device.GetUploadStats();
    CHECK(up_stats.retained_staging_bytes > 0u);
    CHECK(up_stats.retained_staging_bytes <= 16u * 1024u * 1024u);
    CHECK(up_stats.peak_staging_bytes >= up_stats.retained_staging_bytes);

    std::vector<byte> rgba;
    REQUIRE(device.DownloadTextureRgba8(rt, rgba));
    const usize px = (8u * 16u + 8u) * 4u;
    CHECK(ApproxU8(rgba[px + 0u], 152u, 3));
    CHECK(ApproxU8(rgba[px + 1u], 111u, 3));
    CHECK(ApproxU8(rgba[px + 2u], 70u, 3));

    // Destination-offset dirty-row upload on real GPU retains unchanged rows.
    const std::vector<byte> base_img(16u * 16u * 4u, byte{0x22u});
    REQUIRE(device.UploadTextureRgba8(rt, base_img));
    const std::vector<byte> dirty_band(16u * 2u * 4u, byte{0xCCu});
    REQUIRE(device.UploadTextureRegionRgba8(rt, TextureRegionUpload{0u, 4u, 16u, 2u}, dirty_band));
    std::vector<byte> patched;
    REQUIRE(device.DownloadTextureRgba8(rt, patched));
    CHECK(patched[0u] == byte{0x22u});
    CHECK(patched[(3u * 16u) * 4u] == byte{0x22u});
    CHECK(patched[(4u * 16u) * 4u] == byte{0xCCu});
    CHECK(patched[(5u * 16u) * 4u] == byte{0xCCu});
    CHECK(patched[(6u * 16u) * 4u] == byte{0x22u});

    device.DestroyPipeline(pso_premul);
    device.DestroyBuffer(vb);
    device.DestroyTexture(rt);
}

} // namespace
