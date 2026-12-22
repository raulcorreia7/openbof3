#include <engine/base/io/vfs.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/zip_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include "web_platform.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace {

constexpr std::uint32_t kDefaultWidth = 1280u;
constexpr std::uint32_t kDefaultHeight = 720u;
constexpr std::size_t kMaxRewindBytes = 4u * 1024u * 1024u;
constexpr float kFixedDt = 1.0f / 60.0f;

struct WebRuntime {
    std::unique_ptr<rhi::Device> device;
    rhi::PipelineHandle clear_pso{};
    io::vfs vfs;
    sim::SimWorld world;
    sim::RewindBuffer rewind{kMaxRewindBytes};
    std::uint32_t width = kDefaultWidth;
    std::uint32_t height = kDefaultHeight;
    std::uint32_t input_mask = 0u;
    std::uint64_t ticks = 0u;
    std::uint32_t packs_mounted = 0u;
    bool snapshot_ok = false;
    bool idbfs_mounted = false;
    std::string last_error;
    std::string status_json;
};

WebRuntime* g_runtime = nullptr;

bool is_archive_extension(const std::filesystem::path& path) {
    const std::string ext = path.extension().string();
    return ext == ".zip" || ext == ".pk4" || ext == ".ZIP" || ext == ".PK4";
}

void render_one_frame(WebRuntime& rt) {
    if (!rt.device || !rt.device->is_ready()) return;
    const auto cmd = rt.device->begin_command_list();
    const float phase = static_cast<float>(rt.ticks % 360u) * 0.0174532925f;
    rhi::RenderPassDesc pass{};
    pass.debug_name = "web_frame";
    pass.clear_color = true;
    pass.clear_value = core::Vec4{0.06f + 0.03f * std::sin(phase), 0.09f + 0.03f * std::sin(phase + 2.094f),
                                  0.16f + 0.04f * std::sin(phase + 4.188f), 1.0f};
    rt.device->cmd_begin_pass(cmd, pass);
    rt.device->cmd_set_viewport(
        cmd, rhi::Viewport{0.0f, 0.0f, static_cast<float>(rt.width), static_cast<float>(rt.height), 0.0f, 1.0f});
    if (rt.device->valid(rt.clear_pso)) {
        rt.device->cmd_bind_pipeline(cmd, rt.clear_pso);
    }
    rt.device->cmd_end_pass(cmd);
    (void)rt.device->submit(cmd);
}

void step_once(WebRuntime& rt) {
    rt.world.tick(kFixedDt);
    ++rt.ticks;
    if ((rt.ticks % 30u) == 0u || rt.ticks == 1u) {
        const auto bin = sim::save_world_binary(rt.world.registry(), nullptr, nullptr);
        rt.snapshot_ok = !bin.bytes.empty();
        if (rt.snapshot_ok) {
            (void)rt.rewind.push_frame(rt.ticks, core::ByteSpan{bin.bytes});
        }
    }
    render_one_frame(rt);
}

std::string json_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (const char c : input) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

} // namespace

extern "C" {

int openbof_web_init(std::uint32_t width, std::uint32_t height) {
    if (g_runtime != nullptr) {
        delete g_runtime;
        g_runtime = nullptr;
    }
    auto rt = std::make_unique<WebRuntime>();
    rt->width = width > 0u ? width : kDefaultWidth;
    rt->height = height > 0u ? height : kDefaultHeight;
    rt->idbfs_mounted = web::mount_idbfs_saves();
    rt->device = std::make_unique<rhi::Device>();
    rt->clear_pso =
        rt->device->create_pipeline(rhi::PipelineDesc{core::StrID{"web.clear"}, 0x57454232ULL, "web_clear"});
    g_runtime = rt.release();
    return 1;
}

int openbof_web_mount_pack_file(const char* vfs_path) {
    if (g_runtime == nullptr || vfs_path == nullptr || vfs_path[0] == '\0') {
        return 0;
    }
    const std::filesystem::path fs_path = core::path_from_utf8(vfs_path);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec)) {
        g_runtime->last_error = std::string("pack path not found: ") + vfs_path;
        return 0;
    }

    std::shared_ptr<const io::mount> mount;
    if (std::filesystem::is_directory(fs_path, ec)) {
        auto dir_res = platform::make_directory_mount(fs_path);
        if (!dir_res) {
            g_runtime->last_error = "failed to mount directory pack";
            return 0;
        }
        mount = std::move(*dir_res);
    } else if (is_archive_extension(fs_path)) {
        auto zip_res = platform::make_zip_mount(fs_path);
        if (!zip_res) {
            g_runtime->last_error = "failed to mount archive pack";
            return 0;
        }
        mount = std::move(*zip_res);
    } else {
        auto dir_res = platform::make_directory_mount(fs_path.parent_path());
        if (!dir_res) {
            g_runtime->last_error = "failed to mount parent directory for user file";
            return 0;
        }
        mount = std::move(*dir_res);
    }

    (void)g_runtime->vfs.add(std::move(mount), static_cast<core::i32>(100 + g_runtime->packs_mounted));
    ++g_runtime->packs_mounted;
    g_runtime->last_error.clear();
    return 1;
}

void openbof_web_step_ticks(std::uint32_t ticks) {
    if (g_runtime == nullptr) return;
    for (std::uint32_t i = 0; i < ticks; ++i) {
        step_once(*g_runtime);
    }
}

void openbof_web_push_input(std::uint32_t mask) {
    if (g_runtime == nullptr) return;
    g_runtime->input_mask = mask;
}

void openbof_web_sync_saves() {
    if (g_runtime == nullptr) return;
    web::sync_idbfs_saves();
}

const char* openbof_web_status_json() {
    if (g_runtime == nullptr) {
        return "{\"backend\":\"none\",\"webgl_active\":false,\"ticks\":0,\"entities\":0,"
               "\"packs_mounted\":0,\"snapshot_ok\":false,\"rewind_frames\":0,"
               "\"idbfs_mounted\":false,\"last_error\":\"not initialized\"}";
    }
    const std::size_t entity_count = g_runtime->world.registry().storage<entt::entity>().free_list();
    const core::StrView drv = g_runtime->device ? g_runtime->device->driver_name() : core::StrView{"none"};
    const bool gl_active = drv == "webgl2";
    const std::string err = json_escape(g_runtime->last_error);

    char buf[512];
    const int n =
        std::snprintf(buf, sizeof(buf),
                      "{\"backend\":\"webgl2\",\"driver\":\"%.*s\",\"webgl_active\":%s,\"ticks\":%llu,"
                      "\"entities\":%zu,\"packs_mounted\":%u,\"input_mask\":%u,\"snapshot_ok\":%s,"
                      "\"rewind_frames\":%zu,\"idbfs_mounted\":%s,\"last_error\":\"%s\"}",
                      static_cast<int>(drv.size()), drv.data(), gl_active ? "true" : "false",
                      static_cast<unsigned long long>(g_runtime->ticks), entity_count, g_runtime->packs_mounted,
                      g_runtime->input_mask, g_runtime->snapshot_ok ? "true" : "false", g_runtime->rewind.frame_count(),
                      g_runtime->idbfs_mounted ? "true" : "false", err.c_str());
    if (n > 0) {
        g_runtime->status_json.assign(buf, static_cast<std::size_t>(n));
    }
    return g_runtime->status_json.c_str();
}

void openbof_web_shutdown() {
    web::stop_main_loop();
    delete g_runtime;
    g_runtime = nullptr;
}

} // extern "C"

int main() {
    return 0;
}
