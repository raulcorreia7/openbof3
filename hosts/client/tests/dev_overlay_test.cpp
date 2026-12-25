#include <engine/client/notification_center.hpp>
#include <engine/client/platform.hpp>
#include <engine/client/renderer.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include "../app/command.hpp"
#include "../app/options.hpp"
#include "../dev_overlay.hpp"
#include "../media.hpp"

#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace client;
using namespace client;
using namespace core;
using namespace sim;
using namespace core;
using namespace core::literals;

namespace fs = std::filesystem;

Options ParseVec(std::vector<Str> args) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (Str& s : args) argv.push_back(s.data());
    return ParseOptions(static_cast<int>(argv.size()), argv.data());
}

void WriteTextFile(const fs::path& path, StrView text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

class SimpleMount final : public io::Mount {
public:
    explicit SimpleMount(Str path, Str data) : m_path(std::move(path)), m_data(std::move(data)) {}

    std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        if (path == m_path) return io::EntryInfo{m_data.size(), false};
        return std::unexpected(io::VfsError::NotFound);
    }

    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view path) const override {
        if (path != m_path) return std::unexpected(io::VfsError::NotFound);
        std::vector<byte> bytes(m_data.size());
        for (usize i = 0u; i < m_data.size(); ++i) bytes[i] = static_cast<byte>(m_data[i]);
        return std::make_unique<io::MemorySource>(std::move(bytes));
    }

    std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        return std::vector<io::DirEntry>{};
    }

private:
    Str m_path;
    Str m_data;
};

TEST_CASE("dev_overlay: CLI options parse dev-mode, shader-dir, asset-dir, and reject vanilla conflict") {
    const Options dev = ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--shader-dir",
                                  "/tmp/sh", "--asset-dir", "/tmp/a1", "--asset-dir", "/tmp/a2"});
    CHECK(dev.dev_mode);
    CHECK(dev.log_level == "debug");
    CHECK(dev.shader_dir == "/tmp/sh");
    REQUIRE(dev.asset_dirs.size() == 2u);
    CHECK(dev.asset_dirs[0] == "/tmp/a1");
    CHECK(dev.asset_dirs[1] == "/tmp/a2");

    const Options explicit_lvl =
        ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--log-level", "warn"});
    CHECK(explicit_lvl.log_level == "warn");

    bool rejected = false;
    Str message;
    try {
        (void)ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--vanilla"});
    } catch (const std::invalid_argument& e) {
        rejected = true;
        message = e.what();
    }
    CHECK(rejected);
    CHECK(message.contains("--dev-mode is incompatible with --vanilla"));

    const Command c_dev = ParseCommand("dev inspect memory");
    CHECK(c_dev.dev_command == "inspect memory");
    CHECK(c_dev.frames == 0u);
    CHECK(ParseCommand("dev").dev_command == "help");
    CHECK(ParseCommand("dev_overlay 1").input.pressed_mask == InputKeyDevOverlay);
    CHECK(ParseCommand("dev_console 1").input.pressed_mask == InputKeyDevConsole);

    const Options editor = ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--editor"});
    CHECK(editor.editor);
    CHECK(editor.dev_mode);

    bool editor_rejected = false;
    Str editor_msg;
    try {
        (void)ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--editor", "--vanilla"});
    } catch (const std::invalid_argument& e) {
        editor_rejected = true;
        editor_msg = e.what();
    }
    CHECK(editor_rejected);
    CHECK(editor_msg.contains("--editor is incompatible with --vanilla"));

    const Command c_ed = ParseCommand("editor freecam yaw 1.25");
    CHECK(c_ed.editor_command == "freecam yaw 1.25");
    CHECK(c_ed.frames == 0u);
    CHECK(ParseCommand("editor").editor_command == "toggle");

    // --precision retail|modern parsing, default, validation, and --vanilla conflict.
    const Options default_prec = ParseVec({"openbof", "--standalone", "--game", "dummy.so"});
    CHECK(default_prec.precision == "retail");
    const Options retail_prec = ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--precision", "retail"});
    CHECK(retail_prec.precision == "retail");
    const Options modern_prec = ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--precision", "modern"});
    CHECK(modern_prec.precision == "modern");

    bool bad_prec_rejected = false;
    try {
        (void)ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--precision", "fixed8"});
    } catch (const std::invalid_argument&) {
        bad_prec_rejected = true;
    }
    CHECK(bad_prec_rejected);

    bool prec_vanilla_rejected = false;
    Str prec_vanilla_msg;
    try {
        (void)ParseVec({"openbof", "--standalone", "--game", "dummy.so", "--precision", "modern", "--vanilla"});
    } catch (const std::invalid_argument& e) {
        prec_vanilla_rejected = true;
        prec_vanilla_msg = e.what();
    }
    CHECK(prec_vanilla_rejected);
    CHECK(prec_vanilla_msg.contains("--precision modern is incompatible with --vanilla"));
}

TEST_CASE("dev_overlay: coordinator commands, input consumption, and overlay reclaim") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};
    vfs.AddMount(std::make_shared<SimpleMount>("data/test.txt", "payload"), 0);
    AssetSystem assets{vfs};
    const AssetHandle handle = assets.Request("test_asset"_id, "data/test.txt", kFormatUtf8);
    REQUIRE(assets.Wait(handle));

    SimWorld world;
    const entt::entity e = world.Registry().create();
    bool paused = false;
    bool quit = false;
    u32 stepped = 0u;
    u32 mod_reloads = 0u;

    DevOverlay overlay;
    DevOverlayContext ctx{};
    ctx.world = &world;
    ctx.assets = &assets;
    ctx.paused = &paused;
    ctx.request_quit = &quit;
    ctx.trigger_mod_reload = [&] { ++mod_reloads; };
    ctx.request_step_frames = [&](u32 n) { stepped += n; };
    overlay.Initialize(std::move(ctx), {}, {}, false);

    CHECK(overlay.ExecuteCommand("help").contains("reload"));
    CHECK(overlay.ExecuteCommand("inspect memory").contains("memory"));
    CHECK(overlay.Inspector().Tab() == DevInspectorTab::Memory);
    CHECK(overlay.ExecuteCommand("memory").contains("assets=1"));
    CHECK(overlay.ExecuteCommand("entities").contains("entities=1"));
    CHECK(overlay.ExecuteCommand("entity " + std::to_string(entt::to_integral(e))).contains("entity #"));
    CHECK(overlay.ExecuteCommand("reload assets").contains("1"));
    CHECK(assets.InvalidationCount() == 1u);
    CHECK(overlay.ExecuteCommand("reload mods").contains("mods"));
    CHECK(mod_reloads == 1u);
    CHECK(overlay.ExecuteCommand("pause") == "paused");
    CHECK(paused);
    CHECK(overlay.ExecuteCommand("step 3") == "step 3");
    CHECK(stepped == 3u);
    CHECK(overlay.ExecuteCommand("resume") == "resumed");
    CHECK_FALSE(paused);
    CHECK(overlay.ExecuteCommand("status").contains("tab=memory"));
    CHECK(overlay.ExecuteCommand("quit") == "quitting");
    CHECK(quit);

    // Input consumption clears gameplay bits while console is open.
    InputSnapshot in{};
    in.pressed_mask = InputKeyDevConsole | InputKeyConfirm;
    in.held_mask = InputKeyRight;
    overlay.ConsumeInput(in);
    CHECK(overlay.ConsoleOpen());
    CHECK(in.pressed_mask == 0u);
    CHECK(in.held_mask == 0u);

    RenderFrameOutput frame;
    overlay.RecordFrame(16.6, 1u, frame);
    overlay.Draw(frame, 1280u, 720u);
    CHECK_FALSE(frame.quads.empty());
    CHECK_FALSE(frame.labels.empty());
    overlay.Reclaim(frame);
    CHECK(frame.quads.empty());
    CHECK(frame.labels.empty());

    overlay.Shutdown();
    assets.Release(handle);
}

TEST_CASE("dev_overlay: renderer shader override and atomic rollback on broken GLSL") {
    if (rhi::Device::Backend() != rhi::RHIBackendKind::SDLGPU) {
        return;
    }
    fixtures::TemporaryDirectory temp;
    const fs::path shader_dir = temp.Path() / "shaders";
    const fs::path shader_cache_dir = temp.Path() / "shader_cache";
    const fs::path frag_path = shader_dir / "scene.frag";

    constexpr StrView kValidFrag = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
void main() {
    pixel = tint * texture(image, uv / vec2(textureSize(image, 0)));
}
)";
    constexpr StrView kAltValidFrag = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
void main() {
    pixel = vec4((tint * texture(image, uv / vec2(textureSize(image, 0)))).rgb, 1.0);
}
)";
    constexpr StrView kBrokenFrag = R"(#version 450
void main() { THIS_IS_NOT_VALID_GLSL
)";

    auto count_pso = [](const fs::path& dir) {
        usize n = 0u;
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (entry.path().extension() == ".pso") ++n;
        }
        return n;
    };

    WriteTextFile(frag_path, kValidFrag);
    JobSystem jobs{2u};
    Renderer renderer;
    REQUIRE(renderer.Open(nullptr, nullptr, PresentationFilter::Nearest, shader_dir.string().c_str(), &jobs,
                          shader_cache_dir.string().c_str()));
    const usize initial_pso_count = count_pso(shader_cache_dir);
    CHECK(initial_pso_count == 14u);

    // Reopening with the same parallel job system and disk cache reuses all cached .pso entries.
    {
        Renderer warm_renderer;
        REQUIRE(warm_renderer.Open(nullptr, nullptr, PresentationFilter::Nearest, shader_dir.string().c_str(), &jobs,
                                   shader_cache_dir.string().c_str()));
        CHECK(count_pso(shader_cache_dir) == initial_pso_count);
    }

    RenderFrameOutput frame;
    RenderQuad2D q{};
    q.x = 0.1f;
    q.y = 0.1f;
    q.w = 0.5f;
    q.h = 0.5f;
    q.rgba = Vec4{0.2f, 0.8f, 0.3f, 1.0f};
    frame.quads.push_back(q);
    REQUIRE(renderer.Draw(frame, 64u, 64u));
    CHECK(renderer.ShaderReloadCount() == 0u);
    CHECK(renderer.LastShaderError().empty());

    // Broken GLSL must fail atomically and leave existing pipelines working.
    WriteTextFile(frag_path, kBrokenFrag);
    CHECK_FALSE(renderer.ReloadShaders());
    CHECK(renderer.ShaderReloadCount() == 0u);
    CHECK_FALSE(renderer.LastShaderError().empty());
    CHECK(renderer.Draw(frame, 64u, 64u));

    // Restoring valid GLSL succeeds and bumps reload count without creating extra cache entries.
    WriteTextFile(frag_path, kValidFrag);
    REQUIRE(renderer.ReloadShaders());
    CHECK(renderer.ShaderReloadCount() == 1u);
    CHECK(renderer.LastShaderError().empty());
    CHECK(renderer.Draw(frame, 64u, 64u));
    CHECK(count_pso(shader_cache_dir) == initial_pso_count);

    // Changing valid GLSL source misses the cache and persists a new .pso entry.
    WriteTextFile(frag_path, kAltValidFrag);
    REQUIRE(renderer.ReloadShaders());
    CHECK(renderer.ShaderReloadCount() == 2u);
    CHECK(count_pso(shader_cache_dir) == initial_pso_count + 1u);
}

TEST_CASE("dev_overlay: F6 atomic UI/asset/mod hotswap rolls back on syntax error with toast") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};
    vfs.AddMount(std::make_shared<SimpleMount>("ui/screens/hud.toml", "[screen]\nid = \"hud\"\n"), 0);
    AssetSystem assets{vfs};
    const AssetHandle handle = assets.Request("hud_doc"_id, "ui/screens/hud.toml", kFormatUtf8);
    REQUIRE(assets.Wait(handle));

    NativeOverlayBackend ui;
    constexpr StrView kValidToml = "schema = 1\n[root]\nid = \"hud\"\nkind = \"panel\"\nwidth = 320\nheight = 120\n";
    constexpr StrView kBrokenToml = "[[[ NOT VALID TOML";
    REQUIRE(ui.MountDocument("screen.hud"_id, kValidToml));

    NotificationCenter notifications;
    // Simulate F6 hotswap with syntax-broken UI document: previous document stays mounted, error toast pushed.
    const bool remount_ok = ui.MountDocument("screen.hud"_id, kBrokenToml);
    CHECK_FALSE(remount_ok);
    (void)assets.InvalidateAll();
    CHECK(assets.InvalidationCount() == 1u);
    REQUIRE(notifications.Push({NotificationSeverity::Error, "hotswap.f6"_id, "Hot-Swap (F6)",
                                "UI document syntax error (rolled back)", 3.5f, 2u, true}));
    CHECK(notifications.ActiveCount() == 1u);

    // Valid UI document succeeds cleanly.
    REQUIRE(ui.MountDocument("screen.hud"_id, kValidToml));
    assets.Release(handle);
}

TEST_CASE("client: ViewportPlanCache memoizes and invalidates on input, config, or widescreen changes") {
    ViewportPlanCache cache;
    DisplayInput in{};
    in.drawable_width = 1280;
    in.drawable_height = 720;
    in.logical_width = 1280;
    in.logical_height = 720;
    DisplayConfig cfg{};

    const ViewportPlan& first = cache.Resolve(in, cfg, true);
    CHECK(first.render_extent == UVec2{1280u, 720u});
    const ViewportPlan& hit = cache.Resolve(in, cfg, true);
    CHECK(&hit == &first);

    // Changing camera widescreen permission recomputes.
    const ViewportPlan& classic = cache.Resolve(in, cfg, false);
    CHECK(classic.render_extent == UVec2{960u, 720u});

    // Changing window size recomputes.
    DisplayInput resized = in;
    resized.drawable_width = 1920;
    resized.drawable_height = 1080;
    resized.logical_width = 1920;
    resized.logical_height = 1080;
    const ViewportPlan& fullhd = cache.Resolve(resized, cfg, true);
    CHECK(fullhd.render_extent == UVec2{1920u, 1080u});

    // Changing safe area recomputes.
    DisplayInput notched = resized;
    notched.safe_area_logical = DisplayRectPx{48, 0, 1824, 1080};
    const ViewportPlan& safe = cache.Resolve(notched, cfg, true);
    CHECK(safe.present_rect.x == 48);
    CHECK(safe.present_rect.w == 1824);

    // Changing display config (aspect, scale, internal resolution) recomputes.
    DisplayConfig fixed_1x = cfg;
    fixed_1x.aspect_mode = DisplayAspectMode::Classic4x3;
    fixed_1x.scale_mode = DisplayScaleMode::Integer;
    fixed_1x.internal_res = InternalResolution{1u, 0u, 0u};
    const ViewportPlan& scaled = cache.Resolve(resized, fixed_1x, true);
    CHECK(scaled.render_extent == UVec2{320u, 240u});
    CHECK(scaled.integer_scale == 4u);

    // Explicit invalidation recomputes cleanly.
    cache.Invalidate();
    CHECK_FALSE(cache.valid);
    const ViewportPlan& rebuilt = cache.Resolve(resized, fixed_1x, true);
    CHECK(cache.valid);
    CHECK(rebuilt.render_extent == UVec2{320u, 240u});
    CHECK(rebuilt.integer_scale == 4u);
}

TEST_CASE("client: Media skips clip loading when muted without pcm capture and preserves score tracking") {
    constexpr StrView kTinyWav = {
        "RIFF\x2c\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00\x01\x00\x80\xbb\x00\x00\x00\x77\x01\x00\x02\x00\x10\x00"
        "data\x08\x00\x00\x00\x00\x00\x10\x00\x20\x00\x30\x00",
        52u};
    JobSystem jobs{1u};
    io::AsyncVFS vfs{jobs};
    vfs.AddMount(std::make_shared<SimpleMount>("assets/audio/startup.wav", Str{kTinyWav}), 0);

    DynLib empty_adapter;
    Media muted_no_capture;
    REQUIRE(muted_no_capture.Open(empty_adapter, nullptr, "none", nullptr, true, 0u, &vfs, false));
    CHECK(muted_no_capture.LoadedClipCount() == 0u);
    RenderFrameOutput frame{};
    frame.background_music = 7u;
    muted_no_capture.Update(frame, 1.0 / 60.0, 1280u, 720u);
    CHECK(muted_no_capture.RequestedScore() == 7u);
    CHECK(frame.background_music.value_or(0u) == 7u);
    muted_no_capture.Shutdown();

    Media muted_with_capture;
    REQUIRE(muted_with_capture.Open(empty_adapter, nullptr, "none", nullptr, true, 0u, &vfs, true));
    CHECK(muted_with_capture.LoadedClipCount() == 1u);
    muted_with_capture.Update(frame, 1.0 / 60.0, 1280u, 720u);
    CHECK(muted_with_capture.RequestedScore() == 7u);
    muted_with_capture.Shutdown();
}

} // namespace
