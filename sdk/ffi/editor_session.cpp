#include <engine/core/jobs/jobs.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/dev_overlay.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <sdk/editor_ffi.h>
#include <shared_mutex>
#include <thread>
#include <utility>
#include <vector>

namespace internal {

using core::byte;
using core::f32;
using core::f64;
using core::i32;
using core::i64;
using core::Opt;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr f64 kDefaultFixedDt = 1.0 / 60.0;
constexpr u32 kDefaultRewindCapacity = 600u;
constexpr usize kMaxLuauFileBytes = usize{4} * 1024u * 1024u;
constexpr const char* kWrongThreadError = "editor session accessed from non-owner thread";

struct VfsStackState {
    io::Vfs vfs{};
    ankerl::unordered_dense::map<Str, std::vector<byte>> overrides{};
    std::shared_ptr<const io::Mount> override_mount{};
};

struct StagedPatch {
    Str category;
    Str id;
    sim::PrototypeRecord delta;
};

struct StandaloneOwnership {
    std::unique_ptr<core::JobSystem> jobs;
    std::unique_ptr<core::RNGHub> rng;
    std::unique_ptr<sim::SimRuntime> runtime;
    std::unique_ptr<sim::GameHost> host;
};

} // namespace internal

struct engine_editor_session {
    std::thread::id owner_thread{};
    bool is_standalone = false;
    bool detached = false;
    internal::StandaloneOwnership owned{};
    sim::GameHost* host = nullptr;
    std::unique_ptr<sim::LuauHost> luau{};
    sim::RewindBuffer rewind{};

    engine_editor_play_state_t play_state = ENGINE_EDITOR_PLAY_PAUSED;
    core::f64 fixed_dt = internal::kDefaultFixedDt;
    core::u64 current_tick = 0u;

    std::vector<std::shared_ptr<const io::Mount>> base_mounts{};
    mutable std::shared_mutex vfs_mutex{};
    std::shared_ptr<const internal::VfsStackState> vfs_state{};
    sim::HostVFSProvider prev_vfs_provider{};
    bool vfs_installed = false;

    bool camera_override_enabled = false;
    sim::SceneCamera camera_override{};

    std::vector<internal::StagedPatch> staged_patches{};

    core::Str pending_reply_cmd{};
    core::Str pending_reply{};
    bool has_pending_reply = false;
    core::Opt<core::Str> pending_rule_error{};

    mutable core::Str last_error{};
};

namespace internal {

[[nodiscard]] std::filesystem::path PathFromUtf8Str(StrView utf8) {
    return {std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size())};
}

[[nodiscard]] engine_editor_status_t SetError(const engine_editor_session_t* session, engine_editor_status_t status,
                                              StrView message) {
    if (session != nullptr) {
        session->last_error.assign(message);
    }
    return status;
}

void ClearError(const engine_editor_session_t* session) noexcept {
    if (session != nullptr) {
        session->last_error.clear();
    }
}

[[nodiscard]] engine_editor_status_t CheckSession(const engine_editor_session_t* session,
                                                  bool require_attached = true) noexcept {
    if (session == nullptr) return ENGINE_EDITOR_INVALID_ARGUMENT;
    if (std::this_thread::get_id() != session->owner_thread) return ENGINE_EDITOR_THREAD_ERROR;
    if (require_attached && (session->detached || session->host == nullptr)) {
        return SetError(session, ENGINE_EDITOR_INVALID_STATE, "editor session is detached");
    }
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t WriteUtf8Buffer(const engine_editor_session_t* session, StrView text,
                                                     char* out_buf, usize buf_cap, usize* out_written) {
    if (out_written == nullptr || (out_buf == nullptr && buf_cap > 0u)) {
        return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid output buffer arguments");
    }
    const usize required = text.size() + 1u;
    if (out_buf == nullptr && buf_cap == 0u) {
        *out_written = required;
        ClearError(session);
        return ENGINE_EDITOR_OK;
    }
    if (buf_cap < required) {
        *out_written = required;
        return SetError(session, ENGINE_EDITOR_BUFFER_TOO_SMALL, "output buffer too small");
    }
    if (!text.empty()) {
        std::memcpy(out_buf, text.data(), text.size());
    }
    out_buf[text.size()] = '\0';
    *out_written = text.size();
    ClearError(session);
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t WriteBytesBuffer(const engine_editor_session_t* session, core::ByteSpan bytes,
                                                      u8* out_buf, usize buf_cap, usize* out_written) {
    if (out_written == nullptr || (out_buf == nullptr && buf_cap > 0u)) {
        return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid byte buffer arguments");
    }
    if (out_buf == nullptr && buf_cap == 0u) {
        *out_written = bytes.size();
        ClearError(session);
        return ENGINE_EDITOR_OK;
    }
    if (buf_cap < bytes.size()) {
        *out_written = bytes.size();
        return SetError(session, ENGINE_EDITOR_BUFFER_TOO_SMALL, "byte buffer too small");
    }
    if (!bytes.empty()) {
        std::memcpy(out_buf, bytes.data(), bytes.size());
    }
    *out_written = bytes.size();
    ClearError(session);
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] std::shared_ptr<const VfsStackState> LoadVfsState(const engine_editor_session_t& session) {
    std::shared_lock lock(session.vfs_mutex);
    return session.vfs_state;
}

void StoreVfsState(engine_editor_session_t& session, std::shared_ptr<const VfsStackState> next) {
    std::unique_lock lock(session.vfs_mutex);
    session.vfs_state = std::move(next);
}

[[nodiscard]] core::Expected<std::shared_ptr<const VfsStackState>, Str>
BuildVfsStack(const std::vector<std::shared_ptr<const io::Mount>>& base_mounts,
              ankerl::unordered_dense::map<Str, std::vector<byte>> overrides) {
    auto next = std::make_shared<VfsStackState>();
    next->overrides = std::move(overrides);
    i32 priority = 0;
    for (const auto& mount : base_mounts) {
        if (mount) {
            (void)next->vfs.Add(mount, priority++);
        }
    }
    if (!next->overrides.empty()) {
        std::vector<io::NamedBytes> entries;
        entries.reserve(next->overrides.size());
        for (const auto& [path, data] : next->overrides) {
            entries.push_back(io::NamedBytes{path, data});
        }
        auto mem = io::MakeMemoryMount(std::move(entries));
        if (!mem) {
            return std::unexpected(Str{"failed to build immutable override mount: "} +
                                   Str{io::VfsErrorName(mem.error())});
        }
        next->override_mount = std::move(*mem);
        (void)next->vfs.Add(next->override_mount, io::kDevOverlayPriority);
    }
    return next;
}

bool EditorVfsStat(void* ctx, core::cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    const auto* session = static_cast<const engine_editor_session_t*>(ctx);
    if (session == nullptr || path == nullptr) return false;
    const auto state = LoadVfsState(*session);
    if (state) {
        if (const auto st = state->vfs.Stat(path); st.has_value()) {
            if (out_size != nullptr) *out_size = st->size;
            if (out_dir != nullptr) *out_dir = st->directory;
            if (out_exists != nullptr) *out_exists = true;
            return true;
        }
    }
    if (session->prev_vfs_provider.stat_file != nullptr) {
        return session->prev_vfs_provider.stat_file(session->prev_vfs_provider.context, path, out_size, out_dir,
                                                    out_exists);
    }
    if (out_exists != nullptr) *out_exists = false;
    return true;
}

bool EditorVfsRead(void* ctx, core::cstr path, u8* out, usize capacity, usize* out_size) {
    const auto* session = static_cast<const engine_editor_session_t*>(ctx);
    if (session == nullptr || path == nullptr || out_size == nullptr) return false;
    const auto state = LoadVfsState(*session);
    if (state) {
        if (const auto st = state->vfs.Stat(path); st.has_value() && !st->directory) {
            *out_size = static_cast<usize>(st->size);
            if (st->size > capacity || (st->size > 0u && out == nullptr)) return false;
            if (st->size == 0u) return true;
            const auto rd = state->vfs.ReadRange(path, 0u, std::span<byte>{reinterpret_cast<byte*>(out), *out_size});
            if (!rd) return false;
            *out_size = *rd;
            return true;
        }
    }
    if (session->prev_vfs_provider.read_file != nullptr) {
        return session->prev_vfs_provider.read_file(session->prev_vfs_provider.context, path, out, capacity, out_size);
    }
    return false;
}

bool EditorVfsPrefetch(void* ctx, core::cstr path) {
    const auto* session = static_cast<const engine_editor_session_t*>(ctx);
    if (session == nullptr || path == nullptr) return false;
    if (session->prev_vfs_provider.prefetch_file != nullptr) {
        return session->prev_vfs_provider.prefetch_file(session->prev_vfs_provider.context, path);
    }
    return true;
}

void InstallVfsBridge(engine_editor_session_t& session) noexcept {
    if (session.host == nullptr || session.vfs_installed) return;
    auto& provider = session.host->Runtime().Bridge().vfs_provider;
    session.prev_vfs_provider = provider;
    provider.context = &session;
    provider.stat_file = &EditorVfsStat;
    provider.read_file = &EditorVfsRead;
    provider.prefetch_file = &EditorVfsPrefetch;
    session.vfs_installed = true;
}

void UninstallVfsBridge(engine_editor_session_t& session) noexcept {
    if (!session.vfs_installed || session.host == nullptr) return;
    auto& provider = session.host->Runtime().Bridge().vfs_provider;
    if (provider.context == &session) {
        provider = session.prev_vfs_provider;
    }
    session.prev_vfs_provider = {};
    session.vfs_installed = false;
}

void WritePrototypeNodeJson(core::json::Writer& writer, const sim::PrototypeTree& tree, u32 node_index) {
    const sim::PrototypeNode* node = tree.NodeAt(node_index);
    if (node == nullptr || node->kind == sim::PrototypeNodeKind::Nil) {
        writer.NullValue();
        return;
    }
    switch (node->kind) {
    case sim::PrototypeNodeKind::Bool:
        writer.value(node->bool_value);
        return;
    case sim::PrototypeNodeKind::Number:
        writer.value(node->number_value);
        return;
    case sim::PrototypeNodeKind::String:
        writer.value(tree.NodeString(*node));
        return;
    case sim::PrototypeNodeKind::Array:
        writer.BeginArray();
        for (const u32 child : tree.ArrayItems(*node)) {
            WritePrototypeNodeJson(writer, tree, child);
        }
        writer.EndArray();
        return;
    case sim::PrototypeNodeKind::Table:
        writer.BeginObject();
        for (const sim::PrototypeTableEntry& entry : tree.TableEntries(*node)) {
            writer.Key(tree.EntryKey(entry));
            WritePrototypeNodeJson(writer, tree, entry.value_node);
        }
        writer.EndObject();
        return;
    case sim::PrototypeNodeKind::Nil:
        writer.NullValue();
        return;
    }
}

void WritePrototypeRecordJson(core::json::Writer& writer, const sim::PrototypeRecord& rec) {
    writer.BeginObject();
    std::vector<Str> keys;
    keys.reserve(rec.numbers.size() + rec.strings.size() + rec.flags.size() + rec.nested.size());
    for (const auto& [k, _] : rec.numbers) keys.push_back(k);
    for (const auto& [k, _] : rec.strings) keys.push_back(k);
    for (const auto& [k, _] : rec.flags) keys.push_back(k);
    for (const auto& [k, _] : rec.nested) keys.push_back(k);
    std::ranges::sort(keys);
    for (const Str& key : keys) {
        writer.Key(key);
        if (const auto it = rec.numbers.find(key); it != rec.numbers.end()) {
            writer.value(it->second);
        } else if (const auto it = rec.strings.find(key); it != rec.strings.end()) {
            writer.value(it->second);
        } else if (const auto it = rec.flags.find(key); it != rec.flags.end()) {
            writer.value(it->second);
        } else if (const auto it = rec.nested.find(key); it != rec.nested.end()) {
            WritePrototypeNodeJson(writer, rec.tree, it->second);
        }
    }
    writer.EndObject();
}

[[nodiscard]] Str SerializePrototypesJson(const sim::PrototypeDb& db) {
    core::json::Writer writer;
    writer.BeginObject();
    writer.Key("frozen").value(db.Frozen());
    writer.Key("categories").BeginObject();
    for (const Str& cat : db.Categories()) {
        writer.Key(cat).BeginObject();
        for (const Str& id : db.Ids(cat)) {
            if (const auto* rec = db.find(cat, id)) {
                writer.Key(id);
                WritePrototypeRecordJson(writer, *rec);
            }
        }
        writer.EndObject();
    }
    writer.EndObject();
    writer.EndObject();
    return writer.Take();
}

u32 AppendJsonNodeToTree(sim::PrototypeTree& tree, const core::json::Value& val) {
    sim::PrototypeNode node{};
    if (val.IsBool()) {
        node.kind = sim::PrototypeNodeKind::Bool;
        node.bool_value = *val.AsBool();
    } else if (val.IsNumber()) {
        node.kind = sim::PrototypeNodeKind::Number;
        node.number_value = *val.AsF64();
    } else if (val.IsString()) {
        node.kind = sim::PrototypeNodeKind::String;
        tree.AppendString(*val.AsString(), node.str_offset, node.str_length);
    } else if (const auto* arr = val.AsArray()) {
        std::vector<u32> items;
        items.reserve(arr->size());
        for (const auto& elem : *arr) items.push_back(AppendJsonNodeToTree(tree, elem));
        node.kind = sim::PrototypeNodeKind::Array;
        node.child_offset = static_cast<u32>(tree.array_items.size());
        node.child_count = static_cast<u32>(items.size());
        tree.array_items.insert(tree.array_items.end(), items.begin(), items.end());
    } else if (const auto* obj = val.AsObject()) {
        std::vector<sim::PrototypeTableEntry> entries;
        entries.reserve(obj->size());
        for (const auto& [k, v] : *obj) {
            sim::PrototypeTableEntry entry{};
            tree.AppendString(k, entry.key_offset, entry.key_length);
            entry.value_node = AppendJsonNodeToTree(tree, v);
            entries.push_back(entry);
        }
        node.kind = sim::PrototypeNodeKind::Table;
        node.child_offset = static_cast<u32>(tree.table_entries.size());
        node.child_count = static_cast<u32>(entries.size());
        tree.table_entries.insert(tree.table_entries.end(), entries.begin(), entries.end());
    }
    const u32 idx = static_cast<u32>(tree.nodes.size());
    tree.nodes.push_back(node);
    return idx;
}

[[nodiscard]] core::Expected<sim::PrototypeRecord, Str> ParsePatchJson(StrView category, StrView id, StrView text) {
    auto parsed = core::json::ParseText(text);
    if (!parsed) return std::unexpected(parsed.error());
    const auto* obj = parsed->AsObject();
    if (obj == nullptr) return std::unexpected(Str{"prototype patch JSON must be an object"});

    sim::PrototypeRecord delta{};
    delta.category.assign(category);
    delta.id.assign(id);
    for (const auto& [key, val] : *obj) {
        if (val.IsBool()) {
            delta.flags.insert_or_assign(key, *val.AsBool());
        } else if (val.IsNumber()) {
            delta.numbers.insert_or_assign(key, *val.AsF64());
        } else if (val.IsString()) {
            delta.strings.insert_or_assign(key, Str{*val.AsString()});
        } else if (val.IsArray() || val.IsObject()) {
            const u32 root_idx = AppendJsonNodeToTree(delta.tree, val);
            delta.nested.insert_or_assign(key, root_idx);
        } else {
            return std::unexpected(Str{"unsupported null value in prototype patch for key '"} + key + "'");
        }
    }
    return delta;
}

[[nodiscard]] core::toml::Value PrototypeNodeToToml(const sim::PrototypeTree& tree, u32 node_index) {
    const sim::PrototypeNode* node = tree.NodeAt(node_index);
    if (node == nullptr) return core::toml::Value{Str{}};
    switch (node->kind) {
    case sim::PrototypeNodeKind::Bool:
        return core::toml::Value{node->bool_value};
    case sim::PrototypeNodeKind::Number:
        return core::toml::Value{node->number_value};
    case sim::PrototypeNodeKind::String:
        return core::toml::Value{Str{tree.NodeString(*node)}};
    case sim::PrototypeNodeKind::Array: {
        core::toml::Array arr;
        for (const u32 child : tree.ArrayItems(*node)) {
            arr.push_back(PrototypeNodeToToml(tree, child));
        }
        return core::toml::Value{std::move(arr)};
    }
    case sim::PrototypeNodeKind::Table: {
        core::toml::Table tbl;
        for (const sim::PrototypeTableEntry& entry : tree.TableEntries(*node)) {
            tbl.Set(tree.EntryKey(entry), PrototypeNodeToToml(tree, entry.value_node));
        }
        return core::toml::Value{std::move(tbl)};
    }
    case sim::PrototypeNodeKind::Nil:
        return core::toml::Value{Str{}};
    }
    return core::toml::Value{Str{}};
}

[[nodiscard]] Str ExportPrototypesToml(const sim::PrototypeDb& db) {
    core::toml::Table root;
    for (const Str& cat : db.Categories()) {
        core::toml::Table cat_tbl;
        for (const Str& id : db.Ids(cat)) {
            const auto* rec = db.find(cat, id);
            if (rec == nullptr) continue;
            core::toml::Table rec_tbl;
            std::vector<Str> keys;
            for (const auto& [k, _] : rec->numbers) keys.push_back(k);
            for (const auto& [k, _] : rec->strings) keys.push_back(k);
            for (const auto& [k, _] : rec->flags) keys.push_back(k);
            for (const auto& [k, _] : rec->nested) keys.push_back(k);
            std::ranges::sort(keys);
            for (const Str& key : keys) {
                if (const auto it = rec->numbers.find(key); it != rec->numbers.end()) {
                    rec_tbl.Set(key, core::toml::Value{it->second});
                } else if (const auto it = rec->strings.find(key); it != rec->strings.end()) {
                    rec_tbl.Set(key, core::toml::Value{it->second});
                } else if (const auto it = rec->flags.find(key); it != rec->flags.end()) {
                    rec_tbl.Set(key, core::toml::Value{it->second});
                } else if (const auto it = rec->nested.find(key); it != rec->nested.end()) {
                    rec_tbl.Set(key, PrototypeNodeToToml(rec->tree, it->second));
                }
            }
            cat_tbl.Set(id, core::toml::Value{std::move(rec_tbl)});
        }
        root.Set(cat, core::toml::Value{std::move(cat_tbl)});
    }
    return core::toml::Serialize(root);
}

[[nodiscard]] sim::PrototypeDb RebuildPrototypeDb(const sim::PrototypeDb& current,
                                                  const std::vector<StagedPatch>& patches) {
    sim::PrototypeDb fresh{};
    for (const Str& cat : current.Categories()) {
        for (const Str& id : current.Ids(cat)) {
            if (const auto* rec = current.find(cat, id)) {
                fresh.Upsert(*rec);
            }
        }
    }
    for (const StagedPatch& patch : patches) {
        if (!fresh.Patch(patch.category, patch.id, patch.delta, "editor")) {
            fresh.Upsert(patch.delta, "editor");
        }
    }
    fresh.Freeze();
    return fresh;
}

[[nodiscard]] bool ValidCameraOverride(const engine_editor_camera_t& cam) noexcept {
    constexpr usize kVec3Count = 3u;
    constexpr usize kVec4Count = 4u;
    const auto finite3 = [](const f32 v[kVec3Count]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    const auto finite4 = [](const f32 v[kVec4Count]) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && std::isfinite(v[kVec3Count]);
    };
    return finite3(cam.target) && finite3(cam.angles) && finite4(cam.rotation) && std::isfinite(cam.distance) &&
           std::isfinite(cam.focal_length) && std::isfinite(cam.near_plane) && std::isfinite(cam.far_plane) &&
           cam.near_plane > 0.0f && cam.far_plane > cam.near_plane;
}

void ApplyCameraOverride(engine_editor_session_t& session) noexcept {
    if (!session.camera_override_enabled || session.host == nullptr) return;
    session.host->Runtime().Bridge().frame.camera = session.camera_override;
}

void FillCameraStruct(const sim::SceneCamera& src, bool override_enabled, engine_editor_camera_t& dst) noexcept {
    constexpr usize kWIndex = 3u;
    dst.target[0] = src.target.x;
    dst.target[1] = src.target.y;
    dst.target[2] = src.target.z;
    dst.angles[0] = src.angles.x;
    dst.angles[1] = src.angles.y;
    dst.angles[2] = src.angles.z;
    dst.rotation[0] = src.rotation.x;
    dst.rotation[1] = src.rotation.y;
    dst.rotation[2] = src.rotation.z;
    dst.rotation[kWIndex] = src.rotation.w;
    dst.distance = src.distance;
    dst.focal_length = src.focal_length;
    dst.near_plane = src.near_plane;
    dst.far_plane = src.far_plane;
    dst.cut_epoch = src.cut_epoch;
    dst.allow_widescreen = src.allow_widescreen ? 1u : 0u;
    dst.active = src.active ? 1u : 0u;
    dst.override_enabled = override_enabled ? 1u : 0u;
}

[[nodiscard]] bool ReadOptionalScript(const io::Mount& mount, StrView path, Str& out) {
    const auto st = mount.Stat(path);
    if (!st || st->directory) return true;
    auto text = io::ReadText(mount, path, kMaxLuauFileBytes);
    if (!text) return false;
    out = std::move(*text);
    return true;
}

[[nodiscard]] engine_editor_status_t InitStandalonePack(engine_editor_session_t& session, StrView pack_path,
                                                        sim::ModScriptSet& out_scripts) {
    const auto fs_path = PathFromUtf8Str(pack_path);
    std::error_code ec;
    const bool is_dir = std::filesystem::is_directory(fs_path, ec);
    auto mount = is_dir ? platform::MakeDirectoryMount(fs_path) : platform::MakeZipMount(fs_path);
    if (!mount) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR,
                        Str{"failed to mount pack: "} + Str{io::VfsErrorName(mount.error())});
    }
    out_scripts.mod_id = "standalone.pack";
    if (!ReadOptionalScript(**mount, "data.luau", out_scripts.data_luau) ||
        !ReadOptionalScript(**mount, "data-updates.luau", out_scripts.data_updates_luau) ||
        !ReadOptionalScript(**mount, "data-final-fixes.luau", out_scripts.data_final_fixes_luau) ||
        !ReadOptionalScript(**mount, "control.luau", out_scripts.control_luau)) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR, "failed to read pack scripts");
    }
    session.base_mounts.push_back(std::move(*mount));
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t SetupStandaloneRuntime(engine_editor_session_t& session,
                                                            const engine_editor_config_t& cfg) {
    session.fixed_dt = cfg.fixed_dt > 0.0 ? cfg.fixed_dt : kDefaultFixedDt;
    const u32 cap = cfg.rewind_capacity > 0u ? cfg.rewind_capacity : kDefaultRewindCapacity;
    session.rewind = sim::RewindBuffer(sim::RewindConfig{.capacity = cap});

    session.owned.jobs = std::make_unique<core::JobSystem>(1u);
    session.owned.rng = std::make_unique<core::RNGHub>(cfg.rng_seed > 0u ? cfg.rng_seed : 1u);
    session.owned.runtime = std::make_unique<sim::SimRuntime>();
    auto& bridge = session.owned.runtime->Bridge();
    bridge.width = cfg.viewport_width > 0u ? cfg.viewport_width : sim::kDefaultViewportWidth;
    bridge.height = cfg.viewport_height > 0u ? cfg.viewport_height : sim::kDefaultViewportHeight;

    session.owned.host = std::make_unique<sim::GameHost>(*session.owned.runtime, session.owned.jobs.get(), nullptr,
                                                         &core::GlobalInterner(), session.owned.rng.get());
    session.host = session.owned.host.get();
    session.luau = std::make_unique<sim::LuauHost>(*session.owned.runtime);

    sim::ModScriptSet scripts{};
    if (cfg.pack_path != nullptr && cfg.pack_path[0] != '\0') {
        const auto st = InitStandalonePack(session, cfg.pack_path, scripts);
        if (st != ENGINE_EDITOR_OK) return st;
    }

    auto stack = BuildVfsStack(session.base_mounts, {});
    if (!stack) return SetError(&session, ENGINE_EDITOR_IO_ERROR, stack.error());
    StoreVfsState(session, std::move(*stack));
    InstallVfsBridge(session);

    if (!scripts.mod_id.empty()) {
        const std::array<sim::ModScriptSet, 1> list{scripts};
        if (auto s1 = session.luau->RunStage1Data(list); !s1) {
            return SetError(&session, ENGINE_EDITOR_SCRIPT_ERROR, s1.error().message);
        }
    }
    session.luau->Prototypes().Freeze();

    if (cfg.game_module_path != nullptr && cfg.game_module_path[0] != '\0') {
        if (!session.host->LoadDynamic(cfg.game_module_path, nullptr, false)) {
            return SetError(&session, ENGINE_EDITOR_IO_ERROR, "failed to load game module");
        }
        session.host->RenderExtract(1.0);
        (void)session.rewind.Push(0u, *session.host);
    }
    if (!scripts.control_luau.empty()) {
        const std::array<sim::ModScriptSet, 1> list{scripts};
        if (auto s2 = session.luau->RunStage2Control(list); !s2) {
            return SetError(&session, ENGINE_EDITOR_SCRIPT_ERROR, s2.error().message);
        }
    }
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t ReadFromPrevProvider(const engine_editor_session_t& session, core::cstr path,
                                                          std::vector<byte>& out_bytes) {
    if (session.prev_vfs_provider.stat_file == nullptr || session.prev_vfs_provider.read_file == nullptr) {
        return ENGINE_EDITOR_NOT_FOUND;
    }
    u64 size = 0u;
    bool is_dir = false;
    bool exists = false;
    if (!session.prev_vfs_provider.stat_file(session.prev_vfs_provider.context, path, &size, &is_dir, &exists) ||
        !exists || is_dir) {
        return ENGINE_EDITOR_NOT_FOUND;
    }
    out_bytes.resize(static_cast<usize>(size));
    usize read_size = 0u;
    if (!session.prev_vfs_provider.read_file(session.prev_vfs_provider.context, path,
                                             reinterpret_cast<u8*>(out_bytes.data()), out_bytes.size(), &read_size)) {
        return ENGINE_EDITOR_IO_ERROR;
    }
    out_bytes.resize(read_size);
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] engine_editor_status_t ReadVfsAll(const engine_editor_session_t& session, StrView path,
                                                std::vector<byte>& out_bytes) {
    const auto state = LoadVfsState(session);
    if (state) {
        if (const auto opened = state->vfs.Open(path); opened.has_value()) {
            const u64 sz = (*opened)->size();
            out_bytes.resize(static_cast<usize>(sz));
            if (sz > 0u) {
                const auto rd = (*opened)->ReadAt(0u, std::span<byte>{out_bytes.data(), out_bytes.size()});
                if (!rd) return ENGINE_EDITOR_IO_ERROR;
                out_bytes.resize(*rd);
            }
            return ENGINE_EDITOR_OK;
        }
    }
    const Str path_str(path);
    return ReadFromPrevProvider(session, path_str.c_str(), out_bytes);
}

[[nodiscard]] engine_editor_status_t MutateVfsOverride(engine_editor_session_t& session, StrView path, const u8* bytes,
                                                       usize byte_count, bool remove) {
    auto prev = LoadVfsState(session);
    auto next_map = prev ? prev->overrides : ankerl::unordered_dense::map<Str, std::vector<byte>>{};
    if (remove && path.empty()) {
        next_map.clear();
    } else {
        const auto norm = io::NormalizePath(path);
        if (!norm) return SetError(&session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid virtual path");
        if (remove) {
            if (next_map.erase(*norm) == 0u) {
                return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "override path not found");
            }
        } else {
            std::vector<byte> copy(byte_count);
            if (byte_count > 0u) {
                std::memcpy(copy.data(), bytes, byte_count);
            }
            next_map.insert_or_assign(*norm, std::move(copy));
        }
    }
    auto rebuilt = BuildVfsStack(session.base_mounts, std::move(next_map));
    if (!rebuilt) return SetError(&session, ENGINE_EDITOR_IO_ERROR, rebuilt.error());
    StoreVfsState(session, std::move(*rebuilt));
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

template <typename Fn>
[[nodiscard]] engine_editor_status_t GuardedCall(const engine_editor_session_t* session, Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::exception& ex) {
        if (session != nullptr && std::this_thread::get_id() == session->owner_thread) {
            session->last_error.assign(ex.what());
        }
        return ENGINE_EDITOR_INTERNAL_ERROR;
    } catch (...) {
        if (session != nullptr && std::this_thread::get_id() == session->owner_thread) {
            session->last_error.assign("unknown internal exception");
        }
        return ENGINE_EDITOR_INTERNAL_ERROR;
    }
}

} // namespace internal

extern "C" {

core::u32 engine_editor_abi_version(void) {
    return ENGINE_EDITOR_ABI_VERSION;
}

const char* engine_editor_last_error(const engine_editor_session_t* session) {
    if (session == nullptr) return "";
    if (std::this_thread::get_id() != session->owner_thread) return internal::kWrongThreadError;
    return session->last_error.c_str();
}

engine_editor_status_t engine_editor_attach(void* game_host_ptr, engine_editor_session_t** out_session) {
    if (out_session != nullptr) *out_session = nullptr;
    if (game_host_ptr == nullptr || out_session == nullptr) return ENGINE_EDITOR_INVALID_ARGUMENT;
    return internal::GuardedCall(nullptr, [&]() -> engine_editor_status_t {
        auto session = std::make_unique<engine_editor_session>();
        session->owner_thread = std::this_thread::get_id();
        session->is_standalone = false;
        session->host = static_cast<sim::GameHost*>(game_host_ptr);
        session->luau = std::make_unique<sim::LuauHost>(session->host->Runtime());
        session->luau->Prototypes().Freeze();
        session->rewind = sim::RewindBuffer(sim::RewindConfig{.capacity = internal::kDefaultRewindCapacity});

        auto stack = internal::BuildVfsStack({}, {});
        if (!stack) return ENGINE_EDITOR_INTERNAL_ERROR;
        internal::StoreVfsState(*session, std::move(*stack));
        internal::InstallVfsBridge(*session);
        if (session->host->IsLoaded()) {
            (void)session->rewind.Push(0u, *session->host);
        }
        *out_session = session.release();
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_create_standalone(const engine_editor_config_t* cfg,
                                                       engine_editor_session_t** out_session) {
    if (out_session != nullptr) *out_session = nullptr;
    if (cfg == nullptr || out_session == nullptr) return ENGINE_EDITOR_INVALID_ARGUMENT;
    if (cfg->abi_version != ENGINE_EDITOR_ABI_VERSION || cfg->struct_size < sizeof(engine_editor_config_t)) {
        return ENGINE_EDITOR_ABI_MISMATCH;
    }
    return internal::GuardedCall(nullptr, [&]() -> engine_editor_status_t {
        auto session = std::make_unique<engine_editor_session>();
        session->owner_thread = std::this_thread::get_id();
        session->is_standalone = true;
        const auto st = internal::SetupStandaloneRuntime(*session, *cfg);
        if (st != ENGINE_EDITOR_OK) {
            internal::UninstallVfsBridge(*session);
            return st;
        }
        *out_session = session.release();
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_detach(engine_editor_session_t* session) {
    const auto st = internal::CheckSession(session, false);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (!session->is_standalone && !session->detached) {
            internal::UninstallVfsBridge(*session);
            session->luau.reset();
            session->host = nullptr;
            session->detached = true;
        }
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

void engine_editor_destroy(engine_editor_session_t* session) {
    if (session == nullptr) return;
    try {
        internal::UninstallVfsBridge(*session);
        if (session->is_standalone && session->owned.host) {
            session->owned.host->Unload();
        }
        session->luau.reset();
        session->host = nullptr;
        delete session;
    } catch (...) {
        delete session;
    }
}

void* engine_editor_host_handle(const engine_editor_session_t* session) {
    if (session == nullptr || std::this_thread::get_id() != session->owner_thread || session->detached) {
        return nullptr;
    }
    return session->host;
}

engine_editor_status_t engine_editor_set_play_state(engine_editor_session_t* session,
                                                    engine_editor_play_state_t state) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (state != ENGINE_EDITOR_PLAY_STOPPED && state != ENGINE_EDITOR_PLAY_PAUSED &&
        state != ENGINE_EDITOR_PLAY_RUNNING) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid play state");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        session->play_state = state;
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_step_ticks(engine_editor_session_t* session, core::u32 tick_count) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (session->rewind.Empty() && session->host->IsLoaded()) {
            (void)session->rewind.Push(session->current_tick, *session->host);
        }
        auto& world = session->host->Runtime();
        for (core::u32 i = 0u; i < tick_count; ++i) {
            world.BeginFrame(session->fixed_dt);
            session->host->Tick(session->fixed_dt);
            session->host->RenderExtract(1.0);
            internal::ApplyCameraOverride(*session);
            world.EndFrame();
            ++session->current_tick;
            if (session->host->IsLoaded()) {
                (void)session->rewind.Push(session->current_tick, *session->host);
            }
        }
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_rewind_to_tick(engine_editor_session_t* session, core::u64 target_tick,
                                                    core::u64* out_restored_tick) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (!session->rewind.RewindTo(target_tick, *session->host)) {
            return internal::SetError(session, ENGINE_EDITOR_NOT_FOUND, "no rewind snapshot at or before target tick");
        }
        const core::u64 restored = session->rewind.LatestTick().value_or(0u);
        session->current_tick = restored;
        if (session->luau) session->luau->RestoreModSaves();
        session->host->RenderExtract(1.0);
        internal::ApplyCameraOverride(*session);
        if (out_restored_tick != nullptr) *out_restored_tick = restored;
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_step_back(engine_editor_session_t* session, core::u64* out_restored_tick) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (!session->rewind.StepBack(*session->host)) {
            return internal::SetError(session, ENGINE_EDITOR_NOT_FOUND, "insufficient rewind history to step back");
        }
        const core::u64 restored = session->rewind.LatestTick().value_or(0u);
        session->current_tick = restored;
        if (session->luau) session->luau->RestoreModSaves();
        session->host->RenderExtract(1.0);
        internal::ApplyCameraOverride(*session);
        if (out_restored_tick != nullptr) *out_restored_tick = restored;
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_get_timeline(const engine_editor_session_t* session,
                                                  engine_editor_timeline_t* out_timeline) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (out_timeline == nullptr) return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null timeline");
    if (out_timeline->struct_size < sizeof(engine_editor_timeline_t)) {
        return internal::SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "timeline struct_size too small");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::u32 saved_size = out_timeline->struct_size;
        std::memset(out_timeline, 0, sizeof(engine_editor_timeline_t));
        out_timeline->struct_size = saved_size;
        out_timeline->play_state = static_cast<core::u32>(session->play_state);
        out_timeline->current_tick = session->current_tick;
        const auto oldest = session->rewind.OldestTick();
        const auto latest = session->rewind.LatestTick();
        out_timeline->has_snapshots = oldest.has_value() ? 1u : 0u;
        out_timeline->oldest_tick = oldest.value_or(0u);
        out_timeline->latest_tick = latest.value_or(0u);
        out_timeline->snapshot_count = session->rewind.Size();
        out_timeline->snapshot_capacity = session->rewind.Capacity();
        out_timeline->compressed_bytes = session->rewind.TotalCompressedBytes();
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_list_prototypes_json(const engine_editor_session_t* session, char* out_json,
                                                          core::usize json_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::Str json = internal::SerializePrototypesJson(session->luau->Prototypes());
        return internal::WriteUtf8Buffer(session, json, out_json, json_cap, out_written);
    });
}

engine_editor_status_t engine_editor_stage_patch_prototype_json(engine_editor_session_t* session, const char* category,
                                                                const char* id, const char* patch_json) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (category == nullptr || category[0] == '\0' || id == nullptr || id[0] == '\0' || patch_json == nullptr) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid prototype patch arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        auto parsed = internal::ParsePatchJson(category, id, patch_json);
        if (!parsed) {
            return internal::SetError(session, ENGINE_EDITOR_PARSE_ERROR, parsed.error());
        }
        session->staged_patches.push_back(
            internal::StagedPatch{core::Str{category}, core::Str{id}, std::move(*parsed)});
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_commit_prototypes(engine_editor_session_t* session) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        sim::PrototypeDb rebuilt = internal::RebuildPrototypeDb(session->luau->Prototypes(), session->staged_patches);
        session->luau->Prototypes() = std::move(rebuilt);
        session->staged_patches.clear();
        // Prototype changes invalidate prior rewind snapshots.
        session->rewind.Clear();
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_export_prototypes_toml(const engine_editor_session_t* session, char* out_toml,
                                                            core::usize toml_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::Str toml = internal::ExportPrototypesToml(session->luau->Prototypes());
        return internal::WriteUtf8Buffer(session, toml, out_toml, toml_cap, out_written);
    });
}

engine_editor_status_t engine_editor_vfs_list_json(const engine_editor_session_t* session, const char* directory,
                                                   char* out_json, core::usize json_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const auto state = internal::LoadVfsState(*session);
        const core::StrView dir = directory != nullptr ? core::StrView{directory} : core::StrView{};
        auto listed = state ? state->vfs.List(dir) : std::expected<std::vector<io::DirEntry>, io::VfsError>{};
        if (!listed && listed.error() != io::VfsError::NotFound) {
            return internal::SetError(session, ENGINE_EDITOR_IO_ERROR, io::VfsErrorName(listed.error()));
        }
        core::json::Writer writer;
        writer.BeginArray();
        if (listed) {
            const auto norm_dir = io::NormalizeDirectory(dir);
            const core::Str prefix = (norm_dir && !norm_dir->empty()) ? (*norm_dir + "/") : core::Str{};
            for (const io::DirEntry& entry : *listed) {
                const core::Str full_path = prefix + entry.name;
                const bool overridden = state && state->overrides.contains(full_path);
                core::u64 entry_size = 0u;
                if (!entry.directory && state) {
                    if (const auto info = state->vfs.Stat(full_path); info.has_value()) {
                        entry_size = info->size;
                    }
                }
                writer.BeginObject()
                    .Key("name")
                    .value(entry.name)
                    .Key("directory")
                    .value(entry.directory)
                    .Key("size")
                    .value(entry_size)
                    .Key("overridden")
                    .value(overridden)
                    .EndObject();
            }
        }
        writer.EndArray();
        return internal::WriteUtf8Buffer(session, writer.View(), out_json, json_cap, out_written);
    });
}

engine_editor_status_t engine_editor_vfs_read(const engine_editor_session_t* session, const char* path,
                                              core::u8* out_bytes, core::usize bytes_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (path == nullptr || path[0] == '\0') {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty VFS path");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        std::vector<core::byte> data;
        const auto rd = internal::ReadVfsAll(*session, path, data);
        if (rd != ENGINE_EDITOR_OK) {
            return internal::SetError(session, rd, "failed to read VFS path");
        }
        return internal::WriteBytesBuffer(session, data, out_bytes, bytes_cap, out_written);
    });
}

engine_editor_status_t engine_editor_vfs_put_override(engine_editor_session_t* session, const char* path,
                                                      const core::u8* bytes, core::usize byte_count) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (path == nullptr || path[0] == '\0' || (byte_count > 0u && bytes == nullptr)) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid VFS override arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        return internal::MutateVfsOverride(*session, path, bytes, byte_count, false);
    });
}

engine_editor_status_t engine_editor_vfs_clear_override(engine_editor_session_t* session, const char* path) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (path != nullptr && path[0] == '\0') {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty override path");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::StrView view = path != nullptr ? core::StrView{path} : core::StrView{};
        return internal::MutateVfsOverride(*session, view, nullptr, 0u, true);
    });
}

engine_editor_status_t engine_editor_export_override_pack(const engine_editor_session_t* session, const char* pack_id,
                                                          const char* pack_name, const char* pack_version,
                                                          const char* out_zip_path) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (pack_id == nullptr || pack_id[0] == '\0' || pack_version == nullptr || pack_version[0] == '\0' ||
        out_zip_path == nullptr || out_zip_path[0] == '\0') {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid override pack export arguments");
    }
    const core::StrView id_view{pack_id};
    const bool valid_id = std::ranges::all_of(id_view, [](char ch) noexcept {
        return core::IsAsciiAlpha(ch) || core::IsAsciiDigit(ch) || ch == '_' || ch == '-' || ch == '.';
    });
    if (!valid_id) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid pack_id characters");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::StrView name_view =
            (pack_name != nullptr && pack_name[0] != '\0') ? core::StrView{pack_name} : id_view;
        core::toml::Table manifest;
        manifest.Set("schema_version", core::toml::Value{core::i64{1}});
        manifest.Set("format_version", core::toml::Value{core::i64{1}});
        manifest.Set("id", core::toml::Value{core::Str{id_view}});
        manifest.Set("name", core::toml::Value{core::Str{name_view}});
        manifest.Set("version", core::toml::Value{core::Str{pack_version}});
        manifest.Set("kind", core::toml::Value{core::Str{"mod"}});
        manifest.Set("sdk_api_version", core::toml::Value{core::Str{"1.0.0"}});
        const core::Str manifest_toml = core::toml::Serialize(manifest);

        const core::Str prototypes_toml = internal::ExportPrototypesToml(session->luau->Prototypes());
        const auto vfs_state = internal::LoadVfsState(*session);

        std::vector<std::pair<core::Str, core::ByteSpan>> ordered;
        bool has_manifest_override = false;
        bool has_proto_override = false;
        if (vfs_state) {
            ordered.reserve(vfs_state->overrides.size() + 2u);
            for (const auto& [path, data] : vfs_state->overrides) {
                if (path == "pack.toml") has_manifest_override = true;
                if (path == "data/prototypes.toml") has_proto_override = true;
                ordered.emplace_back(path, core::ByteSpan{data.data(), data.size()});
            }
        }
        if (!has_manifest_override) {
            ordered.emplace_back(
                core::Str{"pack.toml"},
                core::ByteSpan{reinterpret_cast<const core::byte*>(manifest_toml.data()), manifest_toml.size()});
        }
        if (!has_proto_override && !prototypes_toml.empty()) {
            ordered.emplace_back(
                core::Str{"data/prototypes.toml"},
                core::ByteSpan{reinterpret_cast<const core::byte*>(prototypes_toml.data()), prototypes_toml.size()});
        }
        std::ranges::sort(ordered, {}, &std::pair<core::Str, core::ByteSpan>::first);

        std::vector<io::ZipWriteEntry> entries;
        entries.reserve(ordered.size());
        for (const auto& [path, span] : ordered) {
            entries.push_back(io::ZipWriteEntry{path, span, io::ZipCompression::Deflate});
        }
        const auto zip_bytes = io::WriteZipBytes(entries);
        if (!zip_bytes) {
            return internal::SetError(session, ENGINE_EDITOR_IO_ERROR, "failed to encode override pack zip");
        }
        platform::ReplaceFile(core::PathFromUtf8(out_zip_path),
                              core::StrView{reinterpret_cast<const char*>(zip_bytes->data()), zip_bytes->size()});
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_get_camera(const engine_editor_session_t* session,
                                                engine_editor_camera_t* out_camera) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (out_camera == nullptr) return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null camera");
    if (out_camera->struct_size < sizeof(engine_editor_camera_t)) {
        return internal::SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "camera struct_size too small");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::u32 saved_size = out_camera->struct_size;
        std::memset(out_camera, 0, sizeof(engine_editor_camera_t));
        out_camera->struct_size = saved_size;
        internal::FillCameraStruct(session->host->Runtime().Bridge().frame.camera, session->camera_override_enabled,
                                   *out_camera);
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_set_camera_override(engine_editor_session_t* session,
                                                         const engine_editor_camera_t* camera) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (camera == nullptr) return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null camera");
    if (camera->struct_size < sizeof(engine_editor_camera_t)) {
        return internal::SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "camera struct_size too small");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (camera->override_enabled == 0u) {
            session->camera_override_enabled = false;
            internal::ClearError(session);
            return ENGINE_EDITOR_OK;
        }
        if (!internal::ValidCameraOverride(*camera)) {
            return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid camera parameters");
        }
        constexpr usize kWIndex = 3u;
        session->camera_override = sim::SceneCamera{
            .target = core::Vec3{camera->target[0], camera->target[1], camera->target[2]},
            .angles = core::Vec3{camera->angles[0], camera->angles[1], camera->angles[2]},
            .rotation =
                core::Vec4{camera->rotation[0], camera->rotation[1], camera->rotation[2], camera->rotation[kWIndex]},
            .distance = camera->distance,
            .focal_length = camera->focal_length,
            .near_plane = camera->near_plane,
            .far_plane = camera->far_plane,
            .cut_epoch = camera->cut_epoch,
            .allow_widescreen = camera->allow_widescreen != 0u,
            .active = true,
        };
        session->camera_override_enabled = true;
        internal::ApplyCameraOverride(*session);
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_query_domain_json(const engine_editor_session_t* session, const char* domain_name,
                                                       char* out_json, core::usize json_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (domain_name == nullptr || domain_name[0] == '\0') {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty domain name");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        core::Str json;
        if (!session->host->QueryDomainJson(domain_name, json)) {
            return internal::SetError(session, ENGINE_EDITOR_NOT_FOUND, "domain query failed or unsupported");
        }
        return internal::WriteUtf8Buffer(session, json, out_json, json_cap, out_written);
    });
}

engine_editor_status_t engine_editor_exec_command(engine_editor_session_t* session, const char* command_line,
                                                  char* out_reply, core::usize reply_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (command_line == nullptr || command_line[0] == '\0' || out_written == nullptr ||
        (out_reply == nullptr && reply_cap > 0u)) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid exec_command arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        const core::StrView cmd{command_line};
        if (session->has_pending_reply && session->pending_reply_cmd == cmd) {
            const auto res =
                internal::WriteUtf8Buffer(session, session->pending_reply, out_reply, reply_cap, out_written);
            if (res == ENGINE_EDITOR_OK && out_reply != nullptr) {
                session->has_pending_reply = false;
                session->pending_reply_cmd.clear();
                session->pending_reply.clear();
            }
            return res;
        }
        session->has_pending_reply = false;
        session->pending_reply_cmd.clear();
        session->pending_reply.clear();

        core::Str reply;
        if (!session->host->ExecDevCommand(cmd, reply)) {
            return internal::SetError(session, ENGINE_EDITOR_NOT_FOUND, "dev command failed or unsupported");
        }
        const auto res = internal::WriteUtf8Buffer(session, reply, out_reply, reply_cap, out_written);
        if (res == ENGINE_EDITOR_BUFFER_TOO_SMALL || (res == ENGINE_EDITOR_OK && out_reply == nullptr)) {
            session->pending_reply_cmd.assign(cmd);
            session->pending_reply = std::move(reply);
            session->has_pending_reply = true;
        }
        return res;
    });
}

engine_editor_status_t engine_editor_luau_eval(engine_editor_session_t* session, const char* mod_id,
                                               const char* chunk_name, const char* source) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (mod_id == nullptr || mod_id[0] == '\0' || chunk_name == nullptr || chunk_name[0] == '\0' || source == nullptr) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid luau_eval arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (auto res = session->luau->EvalModChunk(mod_id, chunk_name, source); !res) {
            return internal::SetError(session, ENGINE_EDITOR_SCRIPT_ERROR, res.error().message);
        }
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_luau_reload_mod(engine_editor_session_t* session, const char* mod_id,
                                                     const char* source) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (mod_id == nullptr || mod_id[0] == '\0' || source == nullptr) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid luau_reload_mod arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (auto res = session->luau->ReloadMod(mod_id, source); !res) {
            return internal::SetError(session, ENGINE_EDITOR_SCRIPT_ERROR, res.error().message);
        }
        internal::ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_luau_take_rule_error(engine_editor_session_t* session, char* out_error,
                                                          core::usize error_cap, core::usize* out_written) {
    const auto st = internal::CheckSession(session);
    if (st != ENGINE_EDITOR_OK) return st;
    if (out_written == nullptr || (out_error == nullptr && error_cap > 0u)) {
        return internal::SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid rule error buffer arguments");
    }
    return internal::GuardedCall(session, [&]() -> engine_editor_status_t {
        if (!session->pending_rule_error.has_value()) {
            if (auto err = session->luau->TakeRuleError(); err.has_value()) {
                session->pending_rule_error = std::move(err->message);
            } else {
                *out_written = 0u;
                return internal::SetError(session, ENGINE_EDITOR_NOT_FOUND, "no pending rule error");
            }
        }
        const auto res =
            internal::WriteUtf8Buffer(session, *session->pending_rule_error, out_error, error_cap, out_written);
        if (res == ENGINE_EDITOR_OK && out_error != nullptr) {
            session->pending_rule_error.reset();
        }
        return res;
    });
}

} // extern "C"
