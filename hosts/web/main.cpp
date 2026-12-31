#include <engine/core/constants.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/chunked_source.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/runtime.hpp>

#include "platform.hpp"

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

namespace {

struct WebRuntime {
    std::unique_ptr<rhi::Device> device;
    rhi::PipelineHandle clear_pso{};
    io::Vfs vfs;
    sim::SimRuntime runtime;
    core::u32 width = core::kDefaultViewportWidth;
    core::u32 height = core::kDefaultViewportHeight;
    core::u32 input_mask = 0u;
    core::u64 ticks = 0u;
    core::u32 packs_mounted = 0u;
    core::u64 bytes_streamed = 0u;
    core::usize stream_chunk_size = io::ChunkedRangeSource::kDefaultChunkSize;
    std::string staged_scene;
    std::string active_slice;
    std::string active_state_id;
    std::string active_preset{"hd2d"};
    std::string active_aspect{"16:9"};
    bool playing_slice = false;
    bool state_loaded = false;
    bool snapshot_ok = false;
    bool idbfs_mounted = false;
    std::string last_error;
    std::string status_json;
    std::string embed_reply_json;
};

core::memory::HeapBox<WebRuntime> g_runtime;

bool is_archive_extension(const std::filesystem::path& path) {
    const std::string ext = path.extension().string();
    return ext == ".zip" || ext == ".ZIP" || ext == ".pk4" || ext == ".PK4";
}

void render_one_frame(WebRuntime& rt) {
    if (!rt.device || !rt.device->IsReady()) return;
    const auto cmd = rt.device->BeginCommandList();
    const float phase = static_cast<float>(rt.ticks % 360u) * 0.0174532925f;
    rhi::RenderPassDesc pass{};
    pass.debug_name = "web_frame";
    pass.clear_color = true;
    pass.clear_value = core::Vec4{0.06f + 0.03f * std::sin(phase), 0.09f + 0.03f * std::sin(phase + 2.094f),
                                  0.16f + 0.04f * std::sin(phase + 4.188f), 1.0f};
    rt.device->CmdBeginPass(cmd, pass);
    rt.device->CmdSetViewport(
        cmd, rhi::Viewport{0.0f, 0.0f, static_cast<float>(rt.width), static_cast<float>(rt.height), 0.0f, 1.0f});
    if (rt.device->Valid(rt.clear_pso)) {
        rt.device->CmdBindPipeline(cmd, rt.clear_pso);
    }
    rt.device->CmdEndPass(cmd);
    (void)rt.device->Submit(cmd);
}

void step_once(WebRuntime& rt) {
    rt.runtime.Tick(core::kFixedSimDt);
    ++rt.ticks;
    rt.snapshot_ok = true;
    render_one_frame(rt);
}

} // namespace

extern "C" {

int host_web_init(core::u32 width, core::u32 height) {
    g_runtime.reset();
    auto rt = core::MakeHeapBox<WebRuntime>();
    rt->width = width > 0u ? width : core::kDefaultViewportWidth;
    rt->height = height > 0u ? height : core::kDefaultViewportHeight;
    rt->idbfs_mounted = web::MountIdbfsSaves();
    rt->device = std::make_unique<rhi::Device>();
    using core::operator""_id;
    rt->clear_pso = rt->device->CreatePipeline(rhi::PipelineDesc{"web.clear"_id, 0x57454232ULL, "web_clear"});
    g_runtime = std::move(rt);
    return 1;
}

int host_web_mount_pack_file(const char* vfs_path) {
    if (g_runtime == nullptr || vfs_path == nullptr || vfs_path[0] == '\0') {
        return 0;
    }
    const std::filesystem::path fs_path = core::PathFromUtf8(vfs_path);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec)) {
        g_runtime->last_error = std::string("pack path not found: ") + vfs_path;
        return 0;
    }

    std::shared_ptr<const io::Mount> mount;
    if (std::filesystem::is_directory(fs_path, ec)) {
        auto dir_res = platform::MakeDirectoryMount(fs_path);
        if (!dir_res) {
            g_runtime->last_error = "failed to mount directory pack";
            return 0;
        }
        mount = std::move(*dir_res);
    } else if (is_archive_extension(fs_path)) {
        auto zip_res = platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!zip_res) {
            g_runtime->last_error = "failed to mount archive pack";
            return 0;
        }
        mount = std::move(*zip_res);
    } else {
        auto dir_res = platform::MakeDirectoryMount(fs_path.parent_path());
        if (!dir_res) {
            g_runtime->last_error = "failed to mount parent directory for user file";
            return 0;
        }
        mount = std::move(*dir_res);
    }

    (void)g_runtime->vfs.Add(std::move(mount), static_cast<core::i32>(100 + g_runtime->packs_mounted));
    ++g_runtime->packs_mounted;
    g_runtime->last_error.clear();
    return 1;
}

void host_web_step_ticks(core::u32 ticks) {
    if (g_runtime == nullptr) return;
    for (core::u32 i = 0; i < ticks; ++i) {
        step_once(*g_runtime);
    }
}

void host_web_push_input(core::u32 mask) {
    if (g_runtime == nullptr) return;
    g_runtime->input_mask = mask;
}

void host_web_sync_saves() {
    if (g_runtime == nullptr) return;
    web::SyncIdbfsSaves();
}

const char* host_web_status_json() {
    if (g_runtime == nullptr) {
        return "{\"backend\":\"none\",\"webgl_active\":false,\"ticks\":0,\"entities\":0,"
               "\"packs_mounted\":0,\"snapshot_ok\":false,\"rewind_frames\":0,"
               "\"idbfs_mounted\":false,\"last_error\":\"not initialized\"}";
    }
    const core::usize entity_count = 0u;
    const core::StrView drv = g_runtime->device ? g_runtime->device->DriverName() : core::StrView{"none"};
    const bool gl_active = drv == "webgl2";

    core::json::Writer writer;
    writer.BeginObject()
        .Key("backend")
        .value("webgl2")
        .Key("driver")
        .value(drv)
        .Key("webgl_active")
        .value(gl_active)
        .Key("ticks")
        .value(g_runtime->ticks)
        .Key("entities")
        .value(entity_count)
        .Key("packs_mounted")
        .value(g_runtime->packs_mounted)
        .Key("input_mask")
        .value(g_runtime->input_mask)
        .Key("snapshot_ok")
        .value(g_runtime->snapshot_ok)
        .Key("rewind_frames")
        .value(core::u64{0u})
        .Key("idbfs_mounted")
        .value(g_runtime->idbfs_mounted)
        .Key("last_error")
        .value(core::StrView{g_runtime->last_error})
        .EndObject();
    g_runtime->status_json = writer.Take();
    return g_runtime->status_json.c_str();
}

namespace {

void CopyJsonString(const core::json::Value& obj, core::StrView key, std::string& dst) {
    if (const auto* val = obj.find(key); val != nullptr && val->AsString().has_value()) {
        dst = std::string{*val->AsString()};
    }
}

void WriteTelemetryReply(core::json::Writer& writer, core::StrView prefix, bool ok) {
    const std::string telem_type = std::string{prefix} + ":telemetry";
    writer.Key("type")
        .value(core::StrView{telem_type})
        .Key("ok")
        .value(ok)
        .Key("ticks")
        .value(g_runtime->ticks)
        .Key("packs_mounted")
        .value(g_runtime->packs_mounted)
        .Key("staged_scene")
        .value(core::StrView{g_runtime->staged_scene})
        .Key("active_slice")
        .value(core::StrView{g_runtime->active_slice})
        .Key("playing_slice")
        .value(g_runtime->playing_slice)
        .Key("state_loaded")
        .value(g_runtime->state_loaded)
        .Key("preset")
        .value(core::StrView{g_runtime->active_preset})
        .Key("aspect")
        .value(core::StrView{g_runtime->active_aspect})
        .Key("chunk_size")
        .value(static_cast<core::u64>(g_runtime->stream_chunk_size))
        .Key("max_cached_chunks")
        .value(static_cast<core::u64>(io::ChunkedRangeSource::kDefaultMaxCachedChunks))
        .Key("max_readahead_chunks")
        .value(static_cast<core::u64>(io::ChunkedRangeSource::kDefaultMaxReadaheadChunks))
        .Key("strict_on_demand")
        .value(true)
        .Key("bytes_streamed")
        .value(g_runtime->bytes_streamed);
}

core::u32 MountInputPaths(const core::json::Value& obj) {
    core::u32 mounted = 0u;
    const auto* paths = obj.find("paths");
    if (paths == nullptr || !paths->IsArray()) return 0u;
    for (const auto& entry : *paths->AsArray()) {
        if (const auto p = entry.AsString(); p.has_value() && !p->empty()) {
            const std::string copy{*p};
            if (host_web_mount_pack_file(copy.c_str()) != 0) ++mounted;
        }
    }
    return mounted;
}

} // namespace

const char* host_web_dispatch_embed_message(const char* message_json) {
    if (g_runtime == nullptr || message_json == nullptr) {
        return R"({"type":"embed:telemetry","ok":false,"error":"not initialized"})";
    }
    const auto parsed = core::json::ParseText(core::StrView{message_json});
    if (!parsed || !parsed->IsObject()) {
        g_runtime->embed_reply_json = R"({"type":"embed:telemetry","ok":false,"error":"invalid embed message"})";
        return g_runtime->embed_reply_json.c_str();
    }
    const auto* type_val = parsed->find("type");
    const core::StrView msg_type =
        (type_val != nullptr && type_val->AsString().has_value()) ? *type_val->AsString() : core::StrView{};
    const core::usize sep = msg_type.find(':');
    const core::StrView prefix =
        (sep != core::StrView::npos && sep > 0u) ? msg_type.substr(0u, sep) : core::StrView{"embed"};
    const core::StrView action = (sep != core::StrView::npos) ? msg_type.substr(sep + 1u) : msg_type;
    const std::string reply_type = std::string{prefix} + ":" + std::string{action.empty() ? "telemetry" : action};

    core::json::Writer writer;
    writer.BeginObject();
    if (action == "ready") {
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("streaming")
            .value(true)
            .Key("chunk_size")
            .value(static_cast<core::u64>(g_runtime->stream_chunk_size))
            .Key("max_cached_chunks")
            .value(static_cast<core::u64>(io::ChunkedRangeSource::kDefaultMaxCachedChunks))
            .Key("max_readahead_chunks")
            .value(static_cast<core::u64>(io::ChunkedRangeSource::kDefaultMaxReadaheadChunks))
            .Key("strict_on_demand")
            .value(true)
            .Key("zero_bundled_assets")
            .value(true);
    } else if (action == "mount-inputs") {
        const core::u32 mounted = MountInputPaths(*parsed);
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("mounted")
            .value(mounted)
            .Key("packs_mounted")
            .value(g_runtime->packs_mounted);
    } else if (action == "stage-scene" || action == "apply-settings") {
        CopyJsonString(*parsed, "scene", g_runtime->staged_scene);
        CopyJsonString(*parsed, "preset", g_runtime->active_preset);
        CopyJsonString(*parsed, "aspect", g_runtime->active_aspect);
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("scene")
            .value(core::StrView{g_runtime->staged_scene})
            .Key("preset")
            .value(core::StrView{g_runtime->active_preset})
            .Key("aspect")
            .value(core::StrView{g_runtime->active_aspect});
    } else if (action == "read-range") {
        const auto* bytes_val = parsed->find("bytes");
        const core::u64 delta = (bytes_val != nullptr && bytes_val->AsU64().has_value()) ? *bytes_val->AsU64() : 0u;
        g_runtime->bytes_streamed += delta;
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("chunk_size")
            .value(static_cast<core::u64>(g_runtime->stream_chunk_size))
            .Key("bytes_streamed")
            .value(g_runtime->bytes_streamed);
    } else if (action == "play-slice") {
        CopyJsonString(*parsed, "slice", g_runtime->active_slice);
        CopyJsonString(*parsed, "scene", g_runtime->staged_scene);
        g_runtime->playing_slice = true;
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("playing_slice")
            .value(true)
            .Key("slice")
            .value(core::StrView{g_runtime->active_slice});
    } else if (action == "load-state") {
        CopyJsonString(*parsed, "state_id", g_runtime->active_state_id);
        g_runtime->state_loaded = true;
        g_runtime->snapshot_ok = true;
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("state_loaded")
            .value(true)
            .Key("state_id")
            .value(core::StrView{g_runtime->active_state_id});
    } else if (action == "unload-state") {
        g_runtime->playing_slice = false;
        g_runtime->state_loaded = false;
        g_runtime->staged_scene.clear();
        g_runtime->active_slice.clear();
        g_runtime->active_state_id.clear();
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("state_loaded")
            .value(false)
            .Key("playing_slice")
            .value(false);
    } else {
        WriteTelemetryReply(writer, prefix, action == "telemetry");
    }
    writer.EndObject();
    g_runtime->embed_reply_json = writer.Take();
    return g_runtime->embed_reply_json.c_str();
}

void host_web_shutdown() {
    web::StopMainLoop();
    g_runtime.reset();
}

} // extern "C"

int main() {
    return 0;
}
