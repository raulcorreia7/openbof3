#include <engine/rhi/rhi.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <ranges>
#include <span>
#include <vector>

namespace {

using namespace rhi;
using namespace core::literals;

struct ColorVertex {
    f32 x, y, r, g, b, a;
};

[[nodiscard]] bool ApproxU8(byte actual, u8 expected, int tol = 2) noexcept {
    return std::abs(static_cast<int>(actual) - static_cast<int>(expected)) <= tol;
}

void CheckRgb(Span<const byte> rgba, usize off, u8 r, u8 g, u8 b, int tol = 2) {
    CHECK(ApproxU8(rgba[off + 0u], r, tol));
    CHECK(ApproxU8(rgba[off + 1u], g, tol));
    CHECK(ApproxU8(rgba[off + 2u], b, tol));
}

void CheckRgba(Span<const byte> rgba, usize off, u8 r, u8 g, u8 b, u8 a, int tol = 2) {
    CheckRgb(rgba, off, r, g, b, tol);
    CHECK(ApproxU8(rgba[off + 3u], a, tol));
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

struct GpuTestFixture {
    Device device;
    ShaderCache shaders;
    std::vector<PipelineHandle> pipelines;
    std::vector<SamplerHandle> samplers;
    std::vector<TextureHandle> textures;
    std::vector<BufferHandle> buffers;

    GpuTestFixture() {
        REQUIRE(Device::Backend() == RHIBackendKind::SDLGPU);
        REQUIRE_MESSAGE(device.IsReady(), "GPU device initialization failed on this host");
    }

    ~GpuTestFixture() {
        for (const auto& p : std::views::reverse(pipelines)) device.DestroyPipeline(p);
        for (const auto& s : std::views::reverse(samplers)) device.DestroySampler(s);
        for (const auto& b : std::views::reverse(buffers)) device.DestroyBuffer(b);
        for (const auto& t : std::views::reverse(textures)) device.DestroyTexture(t);
    }

    TextureHandle Tex(const TextureDesc& d) {
        const auto h = device.CreateTexture(d);
        REQUIRE(device.Valid(h));
        textures.push_back(h);
        return h;
    }

    BufferHandle Buf(const BufferDesc& d) {
        const auto h = device.CreateBuffer(d);
        REQUIRE(device.Valid(h));
        buffers.push_back(h);
        return h;
    }

    SamplerHandle Sampler(const SamplerDesc& d) {
        const auto h = device.CreateSampler(d);
        REQUIRE(device.Valid(h));
        samplers.push_back(h);
        return h;
    }

    PipelineHandle Pipe(const GraphicsPipelineDesc& d) {
        const auto h = device.CreateGraphicsPipeline(d);
        REQUIRE(device.Valid(h));
        pipelines.push_back(h);
        return h;
    }

    std::vector<byte> Compile(StrID id, StrView path, StrView src, ShaderStage stage) {
        const auto res = shaders.CompileOrLoad({id, Str{path}, Str{src}, "main", ShaderTarget::SpirV, stage});
        REQUIRE_MESSAGE(res.has_value(), (res.has_value() ? "" : res.error().c_str()));
        return res->ir_blob;
    }

    std::vector<byte> Download(TextureHandle tex) {
        std::vector<byte> out;
        REQUIRE(device.DownloadTextureRgba8(tex, out));
        return out;
    }
};

TEST_CASE("GPU: real_spirv_offscreen_triangle_render_and_pixel_readback") {
    GpuTestFixture fx;
    const auto vs = fx.Compile("sdl_gpu.tri.vs"_id, "tri.vert", R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 out_color;
void main() { gl_Position = vec4(in_pos, 0.0, 1.0); out_color = in_color; })",
                               ShaderStage::Vertex);
    const auto fs = fx.Compile("sdl_gpu.tri.fs"_id, "tri.frag", R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec4 in_color;
layout(location = 0) out vec4 frag_color;
void main() { frag_color = in_color * texture(atlas, vec2(0.75, 0.5)); })",
                               ShaderStage::Fragment);

    constexpr u32 kW = 64u;
    constexpr u32 kH = 64u;
    const auto rt = fx.Tex({kW, kH, 1u, TextureFormat::RGBA8Unorm, "rt"});
    const auto atlas = fx.Tex({2u, 1u, 1u, TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto nearest = fx.Sampler({false, false});
    const std::array<u8, 8> texels{255, 0, 0, 255, 255, 96, 255, 255};
    REQUIRE(fx.device.UploadTextureRgba8(atlas, std::as_bytes(std::span{texels})));

    constexpr f32 kR = 240.0f / 255.0f;
    constexpr f32 kG = 1.0f;
    constexpr f32 kB = 32.0f / 255.0f;
    const std::array<ColorVertex, 3> verts{
        {{0.0f, 0.65f, kR, kG, kB, 1.0f}, {-0.65f, -0.65f, kR, kG, kB, 1.0f}, {0.65f, -0.65f, kR, kG, kB, 1.0f}}};
    const auto vb = fx.Buf({sizeof(verts), sizeof(ColorVertex), "tri_vb", BufferUsage::Vertex});
    REQUIRE(fx.device.UploadBuffer(vb, std::as_bytes(std::span{verts})));

    const std::array<VertexAttributeDesc, 2> attrs{
        {{0u, 0u, VertexFormat::Float2, 0u}, {1u, 0u, VertexFormat::Float4, sizeof(f32) * 2u}}};
    GraphicsPipelineDesc pd{};
    pd.vertex_spirv = vs;
    pd.fragment_spirv = fs;
    pd.vertex_stride = sizeof(ColorVertex);
    pd.vertex_attributes = attrs;
    pd.num_fragment_samplers = 1u;
    pd.debug_name = "tri_pso";
    const auto pso = fx.Pipe(pd);

    const auto cmd = fx.device.BeginCommandList();
    const std::array<TextureHandle, 1> targets{rt};
    fx.device.CmdBeginPass(cmd,
                           {"tri_pass", targets, {}, true, {16.0f / 255.0f, 24.0f / 255.0f, 48.0f / 255.0f, 1.0f}});
    fx.device.CmdBindPipeline(cmd, pso);
    CHECK_FALSE(fx.device.CmdBindFragmentSampler(cmd, {}, nearest));
    REQUIRE(fx.device.CmdBindFragmentSampler(cmd, atlas, nearest));
    fx.device.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    fx.device.CmdDraw(cmd, 3u, 1u);
    fx.device.CmdEndPass(cmd);
    const FrameStats stats = fx.device.Submit(cmd);
    CHECK((stats.pass_count == 1u && stats.draw_calls == 1u));

    const auto rgba = fx.Download(rt);
    REQUIRE(rgba.size() == static_cast<usize>(kW) * kH * 4u);
    const usize center = (static_cast<usize>(kH / 2u) * kW + static_cast<usize>(kW / 2u)) * 4u;
    CheckRgba(rgba, 0u, 16u, 24u, 48u, 255u);
    CheckRgba(rgba, center, 240u, 96u, 32u, 255u);
}

TEST_CASE("GPU: upload_batch_dedup_rt_isolation_clear_invalidation_and_format_guards") {
    GpuTestFixture fx;
    auto& dev = fx.device;

    // 1. Batched dedup + reused readback buffer.
    const auto tex = fx.Tex({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "batch_tex", true, true});
    const auto vb = fx.Buf({1024u, 16u, "batch_vb", BufferUsage::Vertex});
    const std::vector<byte> pixels(16u * 16u * 4u, byte{0x5Au});
    const std::vector<byte> verts(512u, byte{0xA5u});

    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    REQUIRE((dev.UploadTextureRgba8(tex, pixels) && dev.UploadBuffer(vb, verts) && dev.EndUploadBatch()));
    const auto st1 = dev.GetUploadStats();
    CHECK((st1.texture_uploads == 1u && st1.buffer_uploads == 1u && st1.staging_submits == 1u));
    CHECK(st1.bytes_uploaded == pixels.size() + verts.size());

    dev.BeginUploadBatch();
    REQUIRE((dev.UploadTextureRgba8(tex, pixels) && dev.UploadBuffer(vb, verts) && dev.EndUploadBatch()));
    const auto st2 = dev.GetUploadStats();
    CHECK((st2.staging_submits == 1u && st2.uploads_skipped_dedup == 2u));
    CHECK(fx.Download(tex) == pixels);
    CHECK(fx.Download(tex) == pixels);

    // 2. Mixed same-size RT and non-RT uploads stay isolated (batched and unbatched).
    const auto rt_a = fx.Tex({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_a", true, true});
    const auto rt_b = fx.Tex({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "rt_b", true, true});
    const auto tex_c = fx.Tex({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "tex_c", false, true});
    const auto rt_d = fx.Tex({8u, 8u, 1u, TextureFormat::RGBA8Unorm, "rt_d", true, true});
    const auto pat_a = MakeRgba8Pattern(16u, 16u, 10u, 40u, 80u);
    const auto pat_b = MakeRgba8Pattern(16u, 16u, 120u, 20u, 200u);
    const auto pat_c = MakeRgba8Pattern(16u, 16u, 200u, 150u, 30u);
    const auto pat_d = MakeRgba8Pattern(8u, 8u, 55u, 210u, 110u);

    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    REQUIRE((dev.UploadTextureRgba8(rt_a, pat_a) && dev.UploadTextureRgba8(rt_b, pat_b) &&
             dev.UploadTextureRgba8(tex_c, pat_c) && dev.UploadTextureRgba8(rt_d, pat_d) && dev.EndUploadBatch()));
    const auto bst = dev.GetUploadStats();
    CHECK((bst.texture_uploads == 4u && bst.staging_submits == 1u));
    CHECK((fx.Download(rt_a) == pat_a && fx.Download(rt_b) == pat_b && fx.Download(tex_c) == pat_c &&
           fx.Download(rt_d) == pat_d));

    const auto pat_a2 = MakeRgba8Pattern(16u, 16u, 91u, 13u, 177u);
    const auto pat_b2 = MakeRgba8Pattern(16u, 16u, 23u, 222u, 64u);
    REQUIRE((dev.UploadTextureRgba8(rt_a, pat_a2) && dev.UploadTextureRgba8(rt_b, pat_b2)));
    CHECK((fx.Download(rt_a) == pat_a2 && fx.Download(rt_b) == pat_b2));

    // 3. Render pass clear invalidates dedup cache so identical bytes re-upload.
    const auto clear_cmd = dev.BeginCommandList();
    const std::array<TextureHandle, 1> ct{rt_a};
    dev.CmdBeginPass(clear_cmd, {"clear_rt_a", ct, {}, true, {16.0f / 255.0f, 32.0f / 255.0f, 64.0f / 255.0f, 1.0f}});
    dev.CmdEndPass(clear_cmd);
    (void)dev.Submit(clear_cmd);
    CheckRgba(fx.Download(rt_a), 0u, 16u, 32u, 64u, 255u);

    dev.ResetUploadStats();
    REQUIRE(dev.UploadTextureRgba8(rt_a, pat_a2));
    CHECK((dev.GetUploadStats().texture_uploads == 1u && dev.GetUploadStats().uploads_skipped_dedup == 0u));
    CHECK(fx.Download(rt_a) == pat_a2);
    REQUIRE(dev.UploadTextureRgba8(rt_a, pat_a2));
    CHECK(dev.GetUploadStats().uploads_skipped_dedup == 1u);

    // 4. Unsupported formats leave destination untouched.
    const std::vector<byte> sentinel{byte{0xDEu}, byte{0xADu}, byte{0xBEu}, byte{0xEFu}};
    const std::vector<byte> rgba4x4(64u, byte{0x42u});
    struct BadFmt {
        TextureFormat fmt;
        bool rt, sampled;
        const char* name;
    };
    for (const BadFmt tc : std::array{BadFmt{TextureFormat::RGBA16Float, true, true, "rgba16f"},
                                      BadFmt{TextureFormat::R11G11B10Float, true, true, "r11g11b10f"},
                                      BadFmt{TextureFormat::D32Float, false, false, "d32f"},
                                      BadFmt{TextureFormat::R32Uint, false, true, "r32u"},
                                      BadFmt{TextureFormat::BGRA8Unorm, true, true, "bgra8"}}) {
        const auto bad = fx.Tex({4u, 4u, 1u, tc.fmt, tc.name, tc.rt, tc.sampled});
        dev.ResetUploadStats();
        CHECK_FALSE(dev.UploadTextureRgba8(bad, rgba4x4));
        CHECK((dev.GetUploadStats().texture_uploads == 0u && dev.GetUploadStats().staging_submits == 0u));
        std::vector<byte> dst = sentinel;
        CHECK_FALSE(dev.DownloadTextureRgba8(bad, dst));
        CHECK(dst == sentinel);
    }
    std::vector<byte> inv = sentinel;
    CHECK_FALSE(dev.DownloadTextureRgba8({}, inv));
    CHECK(inv == sentinel);
}

TEST_CASE("GPU: textured_indexed_draw_vs_fs_uniforms_r8_scissor_and_pass_isolation") {
    GpuTestFixture fx;
    auto& dev = fx.device;
    const DeviceCapabilities caps = Device::Capabilities();
    CHECK((caps.max_fragment_samplers >= 8u && caps.max_vertex_uniform_slots >= 4u &&
           caps.max_fragment_uniform_slots >= 4u && caps.max_uniform_slot_bytes >= 64u));
    CHECK((caps.supports_instanced_draw && caps.supports_r8_textures && caps.supports_negative_vertex_offset));

    const auto vs = fx.Compile("gpu.idx.vs"_id, "idx.vert", R"(#version 450
layout(set = 1, binding = 0) uniform VsParams { vec4 u_vs0[4]; };
layout(set = 1, binding = 1) uniform VsStep { vec4 u_vs1[4]; };
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 0) out vec2 v_uv;
void main() {
    gl_Position = vec4(in_pos + u_vs0[0].xy + vec2(float(gl_InstanceIndex) * u_vs1[1].x, 0.0), 0.0, 1.0);
    v_uv = in_uv;
})",
                               ShaderStage::Vertex);
    const auto fs = fx.Compile("gpu.idx.fs"_id, "idx.frag", R"(#version 450
layout(set = 3, binding = 0) uniform FsParams { vec4 u_fs0[4]; };
layout(set = 3, binding = 1) uniform FsTint { vec4 u_fs1[4]; };
layout(set = 2, binding = 0) uniform sampler2D r8_tex;
layout(set = 2, binding = 1) uniform sampler2D rgba_tex;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 frag_color;
void main() {
    vec4 base = texture(rgba_tex, vec2(texture(r8_tex, v_uv).r, 0.5));
    frag_color = vec4(base.rgb * u_fs0[0].rgb * u_fs1[0].rgb, 1.0);
})",
                               ShaderStage::Fragment);

    struct PosUv {
        f32 x, y, u, v;
    };
    const std::array<PosUv, 6> verts{
        {{0, 0, 0, 0}, {0, 0, 0, 0}, {-1, -1, 0, 1}, {0, -1, 1, 1}, {0, 1, 1, 0}, {-1, 1, 0, 0}}};
    const std::array<u16, 6> idx16{0u, 1u, 2u, 0u, 2u, 3u};
    const std::array<u32, 6> idx32{0u, 1u, 2u, 0u, 2u, 3u};

    CHECK_FALSE(dev.Valid(dev.CreateBuffer({12u, 3u, "bad_ib", BufferUsage::Index})));
    const auto vb = fx.Buf({sizeof(verts), sizeof(PosUv), "idx_vb", BufferUsage::Vertex});
    const auto ib16 = fx.Buf({sizeof(idx16), sizeof(u16), "idx_ib16", BufferUsage::Index});
    const auto ib32 = fx.Buf({sizeof(idx32), sizeof(u32), "idx_ib32", BufferUsage::Index});
    REQUIRE((dev.UploadBuffer(vb, std::as_bytes(std::span{verts})) &&
             dev.UploadBuffer(ib16, std::as_bytes(std::span{idx16})) &&
             dev.UploadBuffer(ib32, std::as_bytes(std::span{idx32}))));

    const auto r8_tex = fx.Tex({4u, 4u, 1u, TextureFormat::R8Unorm, "r8_mask", false, true});
    const auto pal_tex = fx.Tex({4u, 1u, 1u, TextureFormat::RGBA8Unorm, "pal4", false, true});
    const auto rt = fx.Tex({32u, 32u, 1u, TextureFormat::RGBA8Unorm, "idx_rt", true, true});
    const auto nearest = fx.Sampler({false, false});

    const std::vector<byte> r8_bytes(16u, byte{200u});
    const std::vector<byte> sentinel{byte{0xAAu}, byte{0x55u}};
    std::vector<byte> read_r8 = sentinel;
    REQUIRE(dev.UploadTextureR8(r8_tex, r8_bytes));
    CHECK_FALSE(dev.UploadTextureR8(pal_tex, r8_bytes));
    CHECK_FALSE(dev.UploadTextureRgba8(r8_tex, std::vector<byte>(64u, byte{1u})));
    CHECK_FALSE(dev.DownloadTextureRgba8(r8_tex, read_r8));
    CHECK(read_r8 == sentinel);

    const std::array<u8, 16> pal_px{10, 10, 10, 255, 20, 20, 20, 255, 40, 40, 40, 255, 200, 160, 80, 255};
    REQUIRE(dev.UploadTextureRgba8(pal_tex, std::as_bytes(std::span{pal_px})));

    const std::array<VertexAttributeDesc, 2> attrs{
        {{0u, 0u, VertexFormat::Float2, 0u}, {1u, 0u, VertexFormat::Float2, sizeof(f32) * 2u}}};
    GraphicsPipelineDesc pd{};
    pd.vertex_spirv = vs;
    pd.fragment_spirv = fs;
    pd.vertex_stride = sizeof(PosUv);
    pd.vertex_attributes = attrs;
    pd.num_fragment_samplers = 2u;
    pd.num_vertex_uniform_buffers = 2u;
    pd.num_fragment_uniform_buffers = 2u;
    pd.debug_name = "idx_vs_fs_pso";
    const auto pso = fx.Pipe(pd);

    auto bad_pd = pd;
    bad_pd.num_fragment_uniform_buffers = caps.max_fragment_uniform_slots + 1u;
    CHECK_FALSE(dev.Valid(dev.CreateGraphicsPipeline(bad_pd)));

    const auto run_indexed = [&](BufferHandle ib, IndexFormat fmt, f32 shift_x, f32 step_x, u32 inst, Vec3 mod) {
        const std::array<Vec4, 4> vs_u{Vec4{shift_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> step{Vec4{0.0f}, Vec4{step_x, 0.0f, 0.0f, 0.0f}};
        const std::array<Vec4, 4> gain{Vec4{0.5f}};
        const std::array<Vec4, 4> fs_u{Vec4{mod * 2.0f, 1.0f}};
        const auto cmd = dev.BeginCommandList();
        const std::array<TextureHandle, 1> targets{rt};
        dev.CmdBeginPass(cmd, {"idx_pass", targets, {}, true, {12.0f / 255.0f, 24.0f / 255.0f, 36.0f / 255.0f, 1.0f}});
        dev.CmdBindPipeline(cmd, pso);
        dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);

        CHECK_FALSE(dev.CmdSetScissor(cmd, {-2, 0, 16u, 16u}));
        CHECK_FALSE(dev.CmdBindIndexBuffer(cmd, ib, static_cast<IndexFormat>(99)));
        CHECK_FALSE(
            dev.CmdBindIndexBuffer(cmd, ib, fmt == IndexFormat::Uint16 ? IndexFormat::Uint32 : IndexFormat::Uint16));
        const std::vector<byte> big(static_cast<usize>(caps.max_uniform_slot_bytes) + 16u, byte{1u});
        CHECK_FALSE(dev.CmdPushVertexUniform(cmd, 0u, big));
        CHECK_FALSE(dev.CmdPushFragmentUniform(cmd, 0u, big));
        CHECK_FALSE(dev.CmdPushVertexUniform(cmd, caps.max_vertex_uniform_slots, std::as_bytes(std::span{vs_u})));
        CHECK_FALSE(dev.CmdPushFragmentUniform(cmd, caps.max_fragment_uniform_slots, std::as_bytes(std::span{fs_u})));

        REQUIRE(dev.CmdSetScissor(cmd, {0, 0, 32u, 16u}));
        REQUIRE(dev.CmdBindIndexBuffer(cmd, ib, fmt, 0u));
        REQUIRE(dev.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{vs_u})));
        REQUIRE(dev.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{fs_u})));
        REQUIRE(dev.CmdPushVertexUniform(cmd, 1u, std::as_bytes(std::span{step})));
        REQUIRE(dev.CmdPushFragmentUniform(cmd, 1u, std::as_bytes(std::span{gain})));
        REQUIRE(dev.CmdBindFragmentSampler(cmd, r8_tex, nearest, 0u));
        REQUIRE(dev.CmdBindFragmentSampler(cmd, pal_tex, nearest, 1u));
        CHECK_FALSE(dev.CmdDrawIndexed(cmd, 7u, 1u, 0u, 2));
        CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 0u, 0u, 2));
        REQUIRE(dev.CmdDrawIndexed(cmd, 6u, inst, 0u, 2));
        dev.CmdEndPass(cmd);
        const FrameStats st = dev.Submit(cmd);
        CHECK((st.pass_count == 1u && st.draw_calls == 1u));
        return fx.Download(rt);
    };

    const usize top_right = (8u * 32u + 24u) * 4u;
    const usize top_left = (8u * 32u + 8u) * 4u;
    const usize bot_right = (24u * 32u + 24u) * 4u;
    const auto out16 = run_indexed(ib16, IndexFormat::Uint16, 1.0f, 0.0f, 1u, {0.5f, 0.5f, 1.0f});
    CheckRgba(out16, top_right, 100u, 80u, 80u, 255u, 3);
    CheckRgb(out16, top_left, 12u, 24u, 36u);
    CheckRgb(out16, bot_right, 12u, 24u, 36u);

    const auto out32 = run_indexed(ib32, IndexFormat::Uint32, 0.0f, 1.0f, 2u, {1.0f, 0.25f, 0.5f});
    CheckRgb(out32, top_left, 200u, 40u, 40u, 3);
    CheckRgb(out32, top_right, 200u, 40u, 40u, 3);
    CheckRgb(out32, bot_right, 12u, 24u, 36u);

    // Invalid passes (non-RT target, logical pass with GPU PSO, or bad second pass) reject draws & preserve prior
    // clear.
    const auto meta_pso = dev.CreatePipeline({"meta_only"_id, 0x99u, "meta_only"});
    fx.pipelines.push_back(meta_pso);
    const auto check_bad_pass = [&](Span<const TextureHandle> targets, bool try_meta) {
        const auto cmd = dev.BeginCommandList();
        dev.CmdBeginPass(cmd, {"bad_pass", targets, {}, false, Vec4{0.0f}});
        dev.CmdBindPipeline(cmd, pso);
        dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
        CHECK_FALSE(dev.CmdSetScissor(cmd, {0, 0, 16u, 16u}));
        CHECK_FALSE(dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
        CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        if (try_meta) {
            dev.CmdBindPipeline(cmd, meta_pso);
            CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
        }
        dev.CmdEndPass(cmd);
        CHECK(dev.Submit(cmd).draw_calls == 0u);
    };
    const std::array<TextureHandle, 1> non_rt{pal_tex};
    check_bad_pass(non_rt, true);
    check_bad_pass({}, false);

    // Failed second pass on same command list preserves first pass clear and validates VB usage / base_vertex OOB.
    const auto cmd = dev.BeginCommandList();
    const std::array<TextureHandle, 1> good_t{rt};
    dev.CmdBeginPass(cmd, {"good_pass1", good_t, {}, true, {50.0f / 255.0f, 90.0f / 255.0f, 130.0f / 255.0f, 1.0f}});
    dev.CmdBindPipeline(cmd, pso);
    REQUIRE(dev.CmdBindIndexBuffer(cmd, ib16, IndexFormat::Uint16, 0u));
    dev.CmdBindVertexBuffer(cmd, ib16, 0u, 0u);
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 6));
    dev.CmdEndPass(cmd);

    const std::array<TextureHandle, 2> mixed_bad{rt, pal_tex};
    dev.CmdBeginPass(cmd, {"bad_pass2", mixed_bad, {}, true, Vec4{0.0f}});
    dev.CmdBindPipeline(cmd, pso);
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    CHECK_FALSE(dev.CmdSetScissor(cmd, {0, 0, 32u, 32u}));
    CHECK_FALSE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 2));
    dev.CmdEndPass(cmd);
    const FrameStats st2 = dev.Submit(cmd);
    CHECK((st2.pass_count == 2u && st2.draw_calls == 0u));
    CheckRgb(fx.Download(rt), top_left, 50u, 90u, 130u);
}

TEST_CASE("GPU: indexed_clut_overbright2x_semi_trans_blends_retained_mesh_and_row_pitch") {
    GpuTestFixture fx;
    auto& dev = fx.device;

    const auto vs = fx.Compile("gpu.optics.vs"_id, "optics.vert", R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec2 in_inst_offset;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
void main() { gl_Position = vec4(in_pos + in_inst_offset, 0.0, 1.0); v_uv = in_uv; v_color = in_color; })",
                               ShaderStage::Vertex);
    const auto fs = fx.Compile("gpu.optics.fs"_id, "optics.frag", R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_indexed_tex;
layout(set = 2, binding = 1) uniform sampler2D u_clut_tex;
layout(set = 3, binding = 0) uniform OpticsParams { vec4 u_optics; };
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 frag_color;
void main() {
    int idx = clamp(int(texture(u_indexed_tex, v_uv).r * 255.0 + 0.5), 0, 255);
    vec4 texel = texelFetch(u_clut_tex, ivec2(idx, int(u_optics.x + 0.5)), 0);
    if (texel.a == 0.0) discard;
    frag_color = vec4(clamp(texel.rgb * v_color.rgb * u_optics.w, vec3(0.0), vec3(1.0)), u_optics.z);
})",
                               ShaderStage::Fragment);

    struct OpticsVert {
        f32 x, y, u, v, r, g, b, a;
    };
    struct InstOff {
        f32 dx, dy;
    };
    auto make_quad = [](f32 c) {
        return std::array<OpticsVert, 4>{{{-1, -1, 0, 1, c, c, c, 1},
                                          {1, -1, 1, 1, c, c, c, 1},
                                          {1, 1, 1, 0, c, c, c, 1},
                                          {-1, 1, 0, 0, c, c, c, 1}}};
    };
    const auto neutral_quad = make_quad(0.5f);
    const auto overbright_quad = make_quad(1.0f);
    const std::array<u16, 6> quad_idx{0u, 1u, 2u, 0u, 2u, 3u};
    const std::array<InstOff, 1> zero_inst{{{0.0f, 0.0f}}};

    // Odd-width 5x3 R8Unorm exercises 256B row-pitch + 512B transfer-ring offset alignment.
    const auto idx_tex = fx.Tex({5u, 3u, 1u, TextureFormat::R8Unorm, "idx_5x3", false, true});
    const auto clut_tex = fx.Tex({256u, 2u, 1u, TextureFormat::RGBA8Unorm, "clut_256x2", false, true});
    const auto rt = fx.Tex({40u, 24u, 1u, TextureFormat::RGBA8Unorm, "optics_rt", true, true});
    const auto nearest = fx.Sampler({false, false});

    std::vector<byte> idx_bytes(15u, byte{42u});
    for (u32 y = 0u; y < 3u; ++y) idx_bytes[y * 5u] = byte{0u};
    std::vector<byte> clut_bytes(256u * 2u * 4u, byte{0u});
    const auto set_clut = [&](usize row, usize idx, u8 r, u8 g, u8 b) {
        const usize o = (row * 256u + idx) * 4u;
        clut_bytes[o] = byte{r};
        clut_bytes[o + 1u] = byte{g};
        clut_bytes[o + 2u] = byte{b};
        clut_bytes[o + 3u] = byte{255u};
    };
    set_clut(0u, 42u, 80u, 60u, 40u);
    set_clut(1u, 42u, 40u, 100u, 60u);

    const auto vb_n = fx.Buf({sizeof(neutral_quad), sizeof(OpticsVert), "vb_n", BufferUsage::Vertex});
    const auto vb_o = fx.Buf({sizeof(overbright_quad), sizeof(OpticsVert), "vb_o", BufferUsage::Vertex});
    const auto vb_i = fx.Buf({sizeof(zero_inst), sizeof(InstOff), "vb_i", BufferUsage::Vertex});
    const auto ib = fx.Buf({sizeof(quad_idx), sizeof(u16), "ib_q", BufferUsage::Index});

    dev.ResetUploadStats();
    dev.BeginUploadBatch();
    REQUIRE(
        (dev.UploadBuffer(vb_n, std::as_bytes(std::span{neutral_quad})) && dev.UploadTextureR8(idx_tex, idx_bytes) &&
         dev.UploadBuffer(vb_o, std::as_bytes(std::span{overbright_quad})) &&
         dev.UploadTextureRgba8(clut_tex, clut_bytes) && dev.UploadBuffer(vb_i, std::as_bytes(std::span{zero_inst})) &&
         dev.UploadBuffer(ib, std::as_bytes(std::span{quad_idx})) && dev.EndUploadBatch()));
    const UploadStats init_st = dev.GetUploadStats();
    CHECK(init_st.staging_submits == 1u);

    const std::array<VertexAttributeDesc, 4> attrs{{{0u, 0u, VertexFormat::Float2, 0u, false},
                                                    {1u, 0u, VertexFormat::Float2, sizeof(f32) * 2u, false},
                                                    {2u, 0u, VertexFormat::Float4, sizeof(f32) * 4u, false},
                                                    {3u, 1u, VertexFormat::Float2, 0u, true}}};
    const auto make_pso = [&](bool blend, BlendState bs, const char* name) {
        GraphicsPipelineDesc pd{};
        pd.vertex_spirv = vs;
        pd.fragment_spirv = fs;
        pd.vertex_stride = sizeof(OpticsVert);
        pd.instance_stride = sizeof(InstOff);
        pd.vertex_attributes = attrs;
        pd.enable_blend = blend;
        pd.blend_state = bs;
        pd.num_fragment_samplers = 2u;
        pd.num_fragment_uniform_buffers = 1u;
        pd.debug_name = name;
        return fx.Pipe(pd);
    };
    const auto pso_op = make_pso(false, BlendState::Alpha, "op");
    const auto pso_al = make_pso(true, BlendState::Alpha, "al");
    const auto pso_ad = make_pso(true, BlendState::Additive, "ad");
    const auto pso_su = make_pso(true, BlendState::Subtractive, "su");
    const auto pso_qa = make_pso(true, BlendState::QuarterAdditive, "qa");

    const Vec4 bg{100.0f / 255.0f, 120.0f / 255.0f, 140.0f / 255.0f, 1.0f};
    const usize cutout_px = (12u * 40u + 2u) * 4u;
    const usize center_px = (12u * 40u + 24u) * 4u;
    const usize clipped_px = (20u * 40u + 24u) * 4u;

    struct BlendCase {
        PipelineHandle pso;
        BufferHandle vb;
        Vec4 optics;
        u32 sc_h;
        u8 r, g, b;
    };
    for (const auto& c : std::array{BlendCase{pso_op, vb_n, {0, 2, 1.0f, 2}, 16u, 80, 60, 40},
                                    BlendCase{pso_op, vb_o, {0, 2, 1.0f, 2}, 24u, 160, 120, 80},
                                    BlendCase{pso_al, vb_n, {1, 2, 0.5f, 2}, 24u, 70, 110, 100},
                                    BlendCase{pso_ad, vb_n, {0, 2, 1.0f, 2}, 24u, 180, 180, 180},
                                    BlendCase{pso_su, vb_n, {0, 2, 1.0f, 2}, 24u, 20, 60, 100},
                                    BlendCase{pso_qa, vb_n, {0, 2, 0.25f, 2}, 24u, 120, 135, 150}}) {
        const auto cmd = dev.BeginCommandList();
        const std::array<TextureHandle, 1> targets{rt};
        dev.CmdBeginPass(cmd, {"optics_pass", targets, {}, true, bg});
        dev.CmdBindPipeline(cmd, c.pso);
        REQUIRE(dev.CmdSetScissor(cmd, {0, 0, 40u, c.sc_h}));
        dev.CmdBindVertexBuffer(cmd, c.vb, 0u, 0u);
        dev.CmdBindVertexBuffer(cmd, vb_i, 1u, 0u);
        REQUIRE(dev.CmdBindIndexBuffer(cmd, ib, IndexFormat::Uint16, 0u));
        REQUIRE(dev.CmdBindFragmentSampler(cmd, idx_tex, nearest, 0u));
        REQUIRE(dev.CmdBindFragmentSampler(cmd, clut_tex, nearest, 1u));
        REQUIRE(dev.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&c.optics, 1u})));
        REQUIRE(dev.CmdDrawIndexed(cmd, 6u, 1u, 0u, 0));
        dev.CmdEndPass(cmd);
        (void)dev.Submit(cmd);
        const auto out = fx.Download(rt);
        CheckRgb(out, center_px, c.r, c.g, c.b, 3);
        if (c.sc_h == 16u) {
            CHECK(ApproxU8(out[cutout_px], 100u, 2));
            CHECK(ApproxU8(out[clipped_px], 100u, 2));
        }
    }

    const UploadStats after = dev.GetUploadStats();
    CHECK((after.buffer_uploads == init_st.buffer_uploads && after.texture_uploads == init_st.texture_uploads &&
           after.staging_submits == init_st.staging_submits));
}

TEST_CASE("GPU: spirv13_premul_alpha_dirty_row_upload_single_cb_and_load_preservation") {
    GpuTestFixture fx;
    auto& dev = fx.device;
    const auto& caps = dev.CachedCapabilities();
    CHECK((caps.supports_d32_float || caps.supports_d24_unorm));
    CHECK(IsDepthTextureFormat(caps.preferred_depth_format));

    const auto vs = fx.Compile("gpu.premul.vs"_id, "premul.vert", R"(#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_color;
layout(location = 0) out vec4 v_color;
void main() { gl_Position = vec4(in_pos, 0.0, 1.0); v_color = in_color; })",
                               ShaderStage::Vertex);
    const auto fs = fx.Compile("gpu.premul.fs"_id, "premul.frag", R"(#version 450
layout(location = 0) in vec4 v_color;
layout(location = 0) out vec4 frag_color;
void main() { frag_color = v_color; })",
                               ShaderStage::Fragment);

    // Verify SPIR-V 1.3 header for Vulkan 1.1+ compatibility.
    REQUIRE(fs.size() >= sizeof(u32) * 2u);
    u32 magic = 0u;
    u32 version = 0u;
    std::memcpy(&magic, fs.data(), sizeof(u32));
    std::memcpy(&version, fs.data() + sizeof(u32), sizeof(u32));
    CHECK((magic == 0x07230203u && version <= 0x00010300u));

    const std::array<VertexAttributeDesc, 2> attrs{
        {{0u, 0u, VertexFormat::Float2, 0u}, {1u, 0u, VertexFormat::Float4, sizeof(f32) * 2u}}};
    GraphicsPipelineDesc pd{};
    pd.vertex_spirv = vs;
    pd.fragment_spirv = fs;
    pd.vertex_stride = sizeof(ColorVertex);
    pd.vertex_attributes = attrs;
    pd.enable_blend = true;
    pd.blend_state = BlendState::PremultipliedAlpha;
    pd.debug_name = "overlay_premul_pso";
    const auto pso = fx.Pipe(pd);

    const std::array<ColorVertex, 3> tri{
        {{-1, -1, 0.4f, 0.2f, 0.0f, 0.5f}, {3, -1, 0.4f, 0.2f, 0.0f, 0.5f}, {-1, 3, 0.4f, 0.2f, 0.0f, 0.5f}}};
    const auto vb = fx.Buf({sizeof(tri), sizeof(ColorVertex), "premul_vb", BufferUsage::Vertex});
    const auto rt = fx.Tex({16u, 16u, 1u, TextureFormat::RGBA8Unorm, "premul_rt", true, true});

    dev.ResetUploadStats();
    const auto cmd = dev.BeginCommandList();
    dev.BeginUploadBatch(cmd);
    REQUIRE((dev.UploadBuffer(vb, std::as_bytes(std::span{tri})) && dev.EndUploadBatch(cmd)));

    const std::array<ColorAttachmentDesc, 1> clear_a{
        {{rt, LoadOp::Clear, StoreOp::Store, {100.0f / 255.0f, 120.0f / 255.0f, 140.0f / 255.0f, 1.0f}, true}}};
    const std::array<ColorAttachmentDesc, 1> load_a{{{rt, LoadOp::Load, StoreOp::Store, Vec4{0.0f}, true}}};
    RenderPassDesc p1{};
    p1.debug_name = "premul_clear";
    p1.color_attachments = clear_a;
    dev.CmdBeginPass(cmd, p1);
    dev.CmdEndPass(cmd);

    RenderPassDesc p2{};
    p2.debug_name = "premul_blend";
    p2.color_attachments = load_a;
    dev.CmdBeginPass(cmd, p2);
    dev.CmdBindPipeline(cmd, pso);
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    dev.CmdDraw(cmd, 3u, 1u);
    dev.CmdEndPass(cmd);
    const FrameStats st = dev.Submit(cmd);
    CHECK((st.pass_count == 2u && st.draw_calls == 1u));

    const UploadStats up = dev.GetUploadStats();
    CHECK((up.retained_staging_bytes > 0u && up.retained_staging_bytes <= 16u * 1024u * 1024u &&
           up.peak_staging_bytes >= up.retained_staging_bytes));
    CheckRgb(fx.Download(rt), (8u * 16u + 8u) * 4u, 152u, 111u, 70u, 3);

    // Dirty-row upload retains unchanged rows.
    REQUIRE(dev.UploadTextureRgba8(rt, std::vector<byte>(16u * 16u * 4u, byte{0x22u})));
    REQUIRE(dev.UploadTextureRegionRgba8(rt, {0u, 4u, 16u, 2u}, std::vector<byte>(16u * 2u * 4u, byte{0xCCu})));
    const auto patched = fx.Download(rt);
    CHECK((patched[0u] == byte{0x22u} && patched[3u * 64u] == byte{0x22u} && patched[4u * 64u] == byte{0xCCu} &&
           patched[5u * 64u] == byte{0xCCu} && patched[6u * 64u] == byte{0x22u}));
}

TEST_CASE("GPU: mrt_two_rgba16f_targets_with_d32_depth_and_validation") {
    GpuTestFixture fx;
    auto& dev = fx.device;
    const auto& caps = dev.CachedCapabilities();
    if (!caps.supports_hdr_float || !caps.supports_d32_float) return;
    CHECK(caps.supports_depth_mrt);

    const auto mrt_vs = fx.Compile("gpu.mrt.vs"_id, "mrt.vert", R"(#version 450
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec4 in_c0;
layout(location = 2) in vec4 in_c1;
layout(location = 0) out vec4 v_c0;
layout(location = 1) out vec4 v_c1;
void main() {
    gl_Position = vec4(in_pos, 1.0);
    v_c0 = in_c0;
    v_c1 = in_c1;
})",
                                   ShaderStage::Vertex);
    const auto mrt_fs = fx.Compile("gpu.mrt.fs"_id, "mrt.frag", R"(#version 450
layout(location = 0) in vec4 v_c0;
layout(location = 1) in vec4 v_c1;
layout(location = 0) out vec4 out_c0;
layout(location = 1) out vec4 out_c1;
void main() {
    out_c0 = v_c0;
    out_c1 = v_c1;
})",
                                   ShaderStage::Fragment);
    const auto blit_vs = fx.Compile("gpu.mrt_blit.vs"_id, "mrt_blit.vert", R"(#version 450
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 pos = vec2((gl_VertexIndex == 1) ? 3.0 : -1.0, (gl_VertexIndex == 2) ? -3.0 : 1.0);
    v_uv = vec2((gl_VertexIndex == 1) ? 2.0 : 0.0, (gl_VertexIndex == 2) ? 2.0 : 0.0);
    gl_Position = vec4(pos, 0.0, 1.0);
})",
                                    ShaderStage::Vertex);
    const auto blit_fs = fx.Compile("gpu.mrt_blit.fs"_id, "mrt_blit.frag", R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_src;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
void main() {
    out_color = clamp(texture(u_src, v_uv), vec4(0.0), vec4(1.0));
})",
                                    ShaderStage::Fragment);

    struct MrtVert {
        f32 x, y, z;
        f32 r0, g0, b0, a0;
        f32 r1, g1, b1, a1;
    };
    const std::array<VertexAttributeDesc, 3> attrs{{
        {0u, 0u, VertexFormat::Float3, 0u},
        {1u, 0u, VertexFormat::Float4, sizeof(f32) * 3u},
        {2u, 0u, VertexFormat::Float4, sizeof(f32) * 7u},
    }};
    const std::array<ColorTargetDesc, 2> mrt_targets{{
        {TextureFormat::RGBA16Float, false, BlendState::Alpha},
        {TextureFormat::RGBA16Float, false, BlendState::Alpha},
    }};

    // Validate MRT count and sample_count guards.
    TextureDesc bad_msaa_tex{16u, 16u, 1u, TextureFormat::RGBA8Unorm, "bad_msaa", true, true};
    bad_msaa_tex.sample_count = 3u;
    CHECK_FALSE(dev.Valid(dev.CreateTexture(bad_msaa_tex)));

    const std::array<ColorTargetDesc, kMaxColorTargets + 1u> too_many{};
    GraphicsPipelineDesc bad_pd{};
    bad_pd.vertex_spirv = mrt_vs;
    bad_pd.fragment_spirv = mrt_fs;
    bad_pd.vertex_stride = sizeof(MrtVert);
    bad_pd.vertex_attributes = attrs;
    bad_pd.color_targets = too_many;
    CHECK_FALSE(dev.Valid(dev.CreateGraphicsPipeline(bad_pd)));
    bad_pd.color_targets = mrt_targets;
    bad_pd.sample_count = 3u;
    CHECK_FALSE(dev.Valid(dev.CreateGraphicsPipeline(bad_pd)));

    GraphicsPipelineDesc mrt_pd{};
    mrt_pd.vertex_spirv = mrt_vs;
    mrt_pd.fragment_spirv = mrt_fs;
    mrt_pd.vertex_stride = sizeof(MrtVert);
    mrt_pd.vertex_attributes = attrs;
    mrt_pd.color_targets = mrt_targets;
    mrt_pd.has_depth_target = true;
    mrt_pd.enable_depth_test = true;
    mrt_pd.enable_depth_write = true;
    mrt_pd.depth_format = TextureFormat::D32Float;
    mrt_pd.debug_name = "mrt_2x_rgba16f_d32";
    const auto mrt_pso = fx.Pipe(mrt_pd);

    GraphicsPipelineDesc blit_pd{};
    blit_pd.vertex_spirv = blit_vs;
    blit_pd.fragment_spirv = blit_fs;
    blit_pd.color_format = TextureFormat::RGBA8Unorm;
    blit_pd.num_fragment_samplers = 1u;
    blit_pd.debug_name = "mrt_blit_pso";
    const auto blit_pso = fx.Pipe(blit_pd);

    constexpr u32 kW = 32u;
    constexpr u32 kH = 32u;
    const auto mrt0 = fx.Tex({kW, kH, 1u, TextureFormat::RGBA16Float, "mrt_color0", true, true});
    const auto mrt1 = fx.Tex({kW, kH, 1u, TextureFormat::RGBA16Float, "mrt_color1", true, true});
    const auto depth = fx.Tex({kW, kH, 1u, TextureFormat::D32Float, "mrt_depth", false, false});
    const auto rb0 = fx.Tex({kW, kH, 1u, TextureFormat::RGBA8Unorm, "mrt_rb0", true, true});
    const auto rb1 = fx.Tex({kW, kH, 1u, TextureFormat::RGBA8Unorm, "mrt_rb1", true, true});
    const auto nearest = fx.Sampler({false, false});

    // Draw near center quad first (z = 0.25), then far fullscreen quad (z = 0.75) to prove depth testing.
    const std::array<MrtVert, 12> verts{{
        // Near center quad ([-0.5, 0.5], z = 0.25)
        {-0.5f, -0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        {0.5f, -0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        {0.5f, 0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        {-0.5f, -0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        {0.5f, 0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        {-0.5f, 0.5f, 0.25f, 0.8f, 0.2f, 0.1f, 1.0f, 0.25f, 0.5f, 0.75f, 1.0f},
        // Far fullscreen quad ([-1, 1], z = 0.75)
        {-1.0f, -1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
        {1.0f, -1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
        {1.0f, 1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
        {-1.0f, -1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
        {1.0f, 1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
        {-1.0f, 1.0f, 0.75f, 0.1f, 0.8f, 0.4f, 1.0f, 0.9f, 0.1f, 0.5f, 1.0f},
    }};
    const auto vb = fx.Buf({sizeof(verts), sizeof(MrtVert), "mrt_vb", BufferUsage::Vertex});
    REQUIRE(dev.UploadBuffer(vb, std::as_bytes(std::span{verts})));

    const auto cmd = dev.BeginCommandList();
    const std::array<ColorAttachmentDesc, 2> mrt_attach{{
        {mrt0, LoadOp::Clear, StoreOp::Store, Vec4{0.0f}, true},
        {mrt1, LoadOp::Clear, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc mrt_pass{};
    mrt_pass.debug_name = "mrt_scene";
    mrt_pass.color_attachments = mrt_attach;
    mrt_pass.depth_attachment = DepthAttachmentDesc{depth, LoadOp::Clear, StoreOp::DontCare, 1.0f, true};
    dev.CmdBeginPass(cmd, mrt_pass);
    dev.CmdBindPipeline(cmd, mrt_pso);
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    dev.CmdDraw(cmd, 12u, 1u);
    dev.CmdEndPass(cmd);

    const auto blit_target = [&](TextureHandle src, TextureHandle dst, const char* name) {
        const std::array<ColorAttachmentDesc, 1> attach{{{dst, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, true}}};
        RenderPassDesc pass{};
        pass.debug_name = name;
        pass.color_attachments = attach;
        dev.CmdBeginPass(cmd, pass);
        dev.CmdBindPipeline(cmd, blit_pso);
        REQUIRE(dev.CmdBindFragmentSampler(cmd, src, nearest, 0u));
        dev.CmdDraw(cmd, 3u, 1u);
        dev.CmdEndPass(cmd);
    };
    blit_target(mrt0, rb0, "blit_mrt0");
    blit_target(mrt1, rb1, "blit_mrt1");
    const FrameStats st = dev.Submit(cmd);
    CHECK((st.pass_count == 3u && st.draw_calls == 3u));

    const auto out0 = fx.Download(rb0);
    const auto out1 = fx.Download(rb1);
    const usize center = (static_cast<usize>(kH / 2u) * kW + static_cast<usize>(kW / 2u)) * 4u;
    const usize corner = (static_cast<usize>(2u) * kW + static_cast<usize>(2u)) * 4u;
    CheckRgba(out0, center, 204u, 51u, 26u, 255u, 3);
    CheckRgba(out1, center, 64u, 128u, 191u, 255u, 3);
    CheckRgba(out0, corner, 26u, 204u, 102u, 255u, 3);
    CheckRgba(out1, corner, 230u, 26u, 128u, 255u, 3);
}

TEST_CASE("GPU: depth_only_shadow_atlas_d32_and_compare_sampler") {
    GpuTestFixture fx;
    auto& dev = fx.device;
    const auto& caps = dev.CachedCapabilities();
    if (!caps.supports_sampled_depth) return;

    const auto shadow_vs = fx.Compile("gpu.shadow.vs"_id, "shadow.vert", R"(#version 450
layout(location = 0) in vec3 in_pos;
void main() { gl_Position = vec4(in_pos, 1.0); })",
                                      ShaderStage::Vertex);
    const auto shadow_fs = fx.Compile("gpu.shadow.fs"_id, "shadow.frag", R"(#version 450
void main() {})",
                                      ShaderStage::Fragment);
    const auto sample_vs = fx.Compile("gpu.shadow_sample.vs"_id, "shadow_sample.vert", R"(#version 450
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 pos = vec2((gl_VertexIndex == 1) ? 3.0 : -1.0, (gl_VertexIndex == 2) ? -3.0 : 1.0);
    v_uv = vec2((gl_VertexIndex == 1) ? 2.0 : 0.0, (gl_VertexIndex == 2) ? 2.0 : 0.0);
    gl_Position = vec4(pos, 0.0, 1.0);
})",
                                      ShaderStage::Vertex);
    const auto sample_fs = fx.Compile("gpu.shadow_sample.fs"_id, "shadow_sample.frag", R"(#version 450
layout(set = 2, binding = 0) uniform sampler2DShadow u_shadow_cmp;
layout(set = 2, binding = 1) uniform sampler2D u_shadow_raw;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
void main() {
    float cmp = texture(u_shadow_cmp, vec3(v_uv, 0.6));
    vec4 raw = textureGather(u_shadow_raw, v_uv, 0);
    float d = 0.25 * (raw.x + raw.y + raw.z + raw.w);
    out_color = vec4(cmp, d, 0.0, 1.0);
})",
                                      ShaderStage::Fragment);

    struct Pos3 {
        f32 x, y, z;
    };
    const std::array<Pos3, 6> blocker{{
        {-0.5f, -0.5f, 0.35f},
        {0.5f, -0.5f, 0.35f},
        {0.5f, 0.5f, 0.35f},
        {-0.5f, -0.5f, 0.35f},
        {0.5f, 0.5f, 0.35f},
        {-0.5f, 0.5f, 0.35f},
    }};
    const auto vb = fx.Buf({sizeof(blocker), sizeof(Pos3), "shadow_blocker_vb", BufferUsage::Vertex});
    REQUIRE(dev.UploadBuffer(vb, std::as_bytes(std::span{blocker})));

    const std::array<VertexAttributeDesc, 1> attrs{{{0u, 0u, VertexFormat::Float3, 0u}}};
    GraphicsPipelineDesc shadow_pd{};
    shadow_pd.vertex_spirv = shadow_vs;
    shadow_pd.fragment_spirv = shadow_fs;
    shadow_pd.vertex_stride = sizeof(Pos3);
    shadow_pd.vertex_attributes = attrs;
    shadow_pd.has_depth_target = true;
    shadow_pd.enable_depth_test = true;
    shadow_pd.enable_depth_write = true;
    shadow_pd.depth_format = TextureFormat::D32Float;
    shadow_pd.depth_only = true;
    shadow_pd.debug_name = "shadow_depth_only_pso";
    const auto shadow_pso = fx.Pipe(shadow_pd);

    GraphicsPipelineDesc sample_pd{};
    sample_pd.vertex_spirv = sample_vs;
    sample_pd.fragment_spirv = sample_fs;
    sample_pd.color_format = TextureFormat::RGBA8Unorm;
    sample_pd.num_fragment_samplers = 2u;
    sample_pd.debug_name = "shadow_sample_pso";
    const auto sample_pso = fx.Pipe(sample_pd);

    constexpr u32 kDim = 32u;
    const auto atlas = fx.Tex({kDim, kDim, 1u, TextureFormat::D32Float, "test_shadow_atlas", false, true});
    const auto rb = fx.Tex({kDim, kDim, 1u, TextureFormat::RGBA8Unorm, "test_shadow_rb", true, true});
    const auto cmp_sampler = fx.Sampler({true, false, false, 1.0f, true});
    const auto raw_sampler = fx.Sampler({false, false, false, 1.0f, false});

    const auto cmd = dev.BeginCommandList();
    RenderPassDesc depth_pass{};
    depth_pass.debug_name = "test_shadow_depth";
    depth_pass.depth_attachment = DepthAttachmentDesc{atlas, LoadOp::Clear, StoreOp::Store, 1.0f, true};
    dev.CmdBeginPass(cmd, depth_pass);
    dev.CmdBindPipeline(cmd, shadow_pso);
    dev.CmdBindVertexBuffer(cmd, vb, 0u, 0u);
    dev.CmdDraw(cmd, 6u, 1u);
    dev.CmdEndPass(cmd);

    const std::array<ColorAttachmentDesc, 1> rb_attach{{{rb, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, true}}};
    RenderPassDesc read_pass{};
    read_pass.debug_name = "test_shadow_read";
    read_pass.color_attachments = rb_attach;
    dev.CmdBeginPass(cmd, read_pass);
    dev.CmdBindPipeline(cmd, sample_pso);
    REQUIRE(dev.CmdBindFragmentSampler(cmd, atlas, cmp_sampler, 0u));
    REQUIRE(dev.CmdBindFragmentSampler(cmd, atlas, raw_sampler, 1u));
    dev.CmdDraw(cmd, 3u, 1u);
    dev.CmdEndPass(cmd);
    const FrameStats st = dev.Submit(cmd);
    CHECK((st.pass_count == 2u && st.draw_calls == 2u));

    const auto out = fx.Download(rb);
    const usize center = (16u * kDim + 16u) * 4u;
    const usize corner = (2u * kDim + 2u) * 4u;
    // Center is occluded by blocker at z=0.35 (< compare 0.6 -> cmp=0); corner is unoccluded (z=1.0 -> cmp=1).
    CheckRgb(out, center, 0u, 89u, 0u, 4);
    CheckRgb(out, corner, 255u, 255u, 0u, 4);
}

} // namespace
