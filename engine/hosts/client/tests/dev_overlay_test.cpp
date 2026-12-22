#include <engine/client/platform.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/vfs.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/world.hpp>

#include "../app/command.hpp"
#include "../app/options.hpp"
#include "../dev_overlay.hpp"
#include "../renderer.hpp"

#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::client::app;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;
using namespace engine::core::literals;

namespace fs = std::filesystem;

Options parse_vec(std::vector<Str> args) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (Str& s : args) argv.push_back(s.data());
    return parse_options(static_cast<int>(argv.size()), argv.data());
}

void write_text_file(const fs::path& path, StrView text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

class SimpleMount final : public foundation::io::mount {
public:
    explicit SimpleMount(Str path, Str data) : path_(std::move(path)), data_(std::move(data)) {}

    std::expected<foundation::io::entry_info, foundation::io::vfs_error> stat(std::string_view path) const override {
        if (path == path_) return foundation::io::entry_info{data_.size(), false};
        return std::unexpected(foundation::io::vfs_error::not_found);
    }

    std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view path) const override {
        if (path != path_) return std::unexpected(foundation::io::vfs_error::not_found);
        std::vector<byte> bytes(data_.size());
        for (usize i = 0u; i < data_.size(); ++i) bytes[i] = static_cast<byte>(data_[i]);
        return std::make_unique<foundation::io::memory_source>(std::move(bytes));
    }

    std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view) const override {
        return std::vector<foundation::io::dir_entry>{};
    }

private:
    Str path_;
    Str data_;
};

TEST_CASE("dev_overlay: CLI options parse dev-mode, shader-dir, asset-dir, and reject vanilla conflict") {
    const Options dev = parse_vec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--shader-dir",
                                   "/tmp/sh", "--asset-dir", "/tmp/a1", "--asset-dir", "/tmp/a2"});
    CHECK(dev.dev_mode);
    CHECK(dev.log_level == "debug");
    CHECK(dev.shader_dir == "/tmp/sh");
    REQUIRE(dev.asset_dirs.size() == 2u);
    CHECK(dev.asset_dirs[0] == "/tmp/a1");
    CHECK(dev.asset_dirs[1] == "/tmp/a2");

    const Options explicit_lvl =
        parse_vec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--log-level", "warn"});
    CHECK(explicit_lvl.log_level == "warn");

    bool rejected = false;
    Str message;
    try {
        (void)parse_vec({"openbof", "--standalone", "--game", "dummy.so", "--dev-mode", "--vanilla"});
    } catch (const std::invalid_argument& e) {
        rejected = true;
        message = e.what();
    }
    CHECK(rejected);
    CHECK(message.contains("--dev-mode is incompatible with --vanilla"));

    const Command c_dev = parse_command("dev inspect memory");
    CHECK(c_dev.dev_command == "inspect memory");
    CHECK(c_dev.frames == 0u);
    CHECK(parse_command("dev").dev_command == "help");
    CHECK(parse_command("dev_overlay 1").input.pressed_mask == InputKeyDevOverlay);
    CHECK(parse_command("dev_console 1").input.pressed_mask == InputKeyDevConsole);
}

TEST_CASE("dev_overlay: coordinator commands, input consumption, and overlay reclaim") {
    JobSystem jobs{2};
    AsyncVfs vfs{jobs};
    vfs.add_mount(std::make_shared<SimpleMount>("data/test.txt", "payload"), 0);
    AssetStore assets{vfs};
    const AssetHandle handle = assets.request("test_asset"_id, "data/test.txt", kFormatUtf8);
    REQUIRE(assets.wait(handle));

    SimWorld world;
    const entt::entity e = world.registry().create();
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
    overlay.initialize(std::move(ctx), {}, {}, false);

    CHECK(overlay.execute_command("help").contains("reload"));
    CHECK(overlay.execute_command("inspect memory").contains("memory"));
    CHECK(overlay.inspector().tab() == DevInspectorTab::Memory);
    CHECK(overlay.execute_command("memory").contains("assets=1"));
    CHECK(overlay.execute_command("entities").contains("entities=1"));
    CHECK(overlay.execute_command("entity " + std::to_string(entt::to_integral(e))).contains("entity #"));
    CHECK(overlay.execute_command("reload assets").contains("1"));
    CHECK(assets.invalidation_count() == 1u);
    CHECK(overlay.execute_command("reload mods").contains("mods"));
    CHECK(mod_reloads == 1u);
    CHECK(overlay.execute_command("pause") == "paused");
    CHECK(paused);
    CHECK(overlay.execute_command("step 3") == "step 3");
    CHECK(stepped == 3u);
    CHECK(overlay.execute_command("resume") == "resumed");
    CHECK_FALSE(paused);
    CHECK(overlay.execute_command("status").contains("tab=memory"));
    CHECK(overlay.execute_command("quit") == "quitting");
    CHECK(quit);

    // Input consumption clears gameplay bits while console is open.
    InputSnapshot in{};
    in.pressed_mask = InputKeyDevConsole | InputKeyConfirm;
    in.held_mask = InputKeyRight;
    overlay.consume_input(in);
    CHECK(overlay.console_open());
    CHECK(in.pressed_mask == 0u);
    CHECK(in.held_mask == 0u);

    RenderFrameOutput frame;
    overlay.record_frame(16.6, 1u, frame);
    overlay.draw(frame, 1280u, 720u);
    CHECK_FALSE(frame.quads.empty());
    CHECK_FALSE(frame.labels.empty());
    overlay.reclaim(frame);
    CHECK(frame.quads.empty());
    CHECK(frame.labels.empty());

    overlay.shutdown();
    assets.release(handle);
}

TEST_CASE("dev_overlay: renderer shader override and atomic rollback on broken GLSL") {
    if (engine::rhi::Device::backend() != engine::rhi::RhiBackendKind::SdlGpu) {
        return;
    }
    fixtures::TemporaryDirectory temp;
    const fs::path shader_dir = temp.path() / "shaders";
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
    constexpr StrView kBrokenFrag = R"(#version 450
void main() { THIS_IS_NOT_VALID_GLSL
)";

    write_text_file(frag_path, kValidFrag);
    JobSystem jobs{2u};
    Renderer renderer;
    REQUIRE(renderer.open(nullptr, nullptr, PresentationFilter::Nearest, shader_dir.string().c_str(), &jobs));

    RenderFrameOutput frame;
    RenderQuad2D q{};
    q.x = 0.1f;
    q.y = 0.1f;
    q.w = 0.5f;
    q.h = 0.5f;
    q.rgba = Vec4{0.2f, 0.8f, 0.3f, 1.0f};
    frame.quads.push_back(q);
    REQUIRE(renderer.draw(frame, 64u, 64u));
    CHECK(renderer.shader_reload_count() == 0u);
    CHECK(renderer.last_shader_error().empty());

    // Broken GLSL must fail atomically and leave existing pipelines working.
    write_text_file(frag_path, kBrokenFrag);
    CHECK_FALSE(renderer.reload_shaders());
    CHECK(renderer.shader_reload_count() == 0u);
    CHECK_FALSE(renderer.last_shader_error().empty());
    CHECK(renderer.draw(frame, 64u, 64u));

    // Restoring valid GLSL succeeds and bumps reload count.
    write_text_file(frag_path, kValidFrag);
    REQUIRE(renderer.reload_shaders());
    CHECK(renderer.shader_reload_count() == 1u);
    CHECK(renderer.last_shader_error().empty());
    CHECK(renderer.draw(frame, 64u, 64u));
}

} // namespace
