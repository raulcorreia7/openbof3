#include <engine/core/json/json.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/dev_overlay.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include "editor_session_internal.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <span>
#include <utility>

namespace editor_ffi {

namespace {

bool EditorVfsStat(void* ctx, core::cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    const auto* session = static_cast<const engine_editor_session_t*>(ctx);
    if (session == nullptr || path == nullptr) return false;
    const auto state = LoadVfsState(*session);
    bool exists = false;
    if (state && sim::VfsStatSnapshot(state->vfs, path, out_size, out_dir, &exists) && exists) {
        if (out_exists != nullptr) *out_exists = true;
        return true;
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
            return sim::VfsReadSnapshot(state->vfs, path, out, capacity, out_size);
        }
    }
    if (session->prev_vfs_provider.read_file != nullptr) {
        return session->prev_vfs_provider.read_file(session->prev_vfs_provider.context, path, out, capacity, out_size);
    }
    return false;
}

bool EditorVfsReadRange(void* ctx, core::cstr path, u64 offset, u8* out, usize capacity, usize* out_size) {
    const auto* session = static_cast<const engine_editor_session_t*>(ctx);
    if (session == nullptr || path == nullptr || out_size == nullptr) return false;
    const auto state = LoadVfsState(*session);
    if (state) {
        if (const auto st = state->vfs.Stat(path); st.has_value() && !st->directory) {
            return sim::VfsReadRangeSnapshot(state->vfs, path, offset, out, capacity, out_size);
        }
    }
    if (session->prev_vfs_provider.read_range != nullptr) {
        return session->prev_vfs_provider.read_range(session->prev_vfs_provider.context, path, offset, out, capacity,
                                                     out_size);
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

} // namespace

std::shared_ptr<const VfsStackState> LoadVfsState(const engine_editor_session_t& session) {
    std::shared_lock lock(session.vfs_mutex);
    return session.vfs_state;
}

void StoreVfsState(engine_editor_session_t& session, std::shared_ptr<const VfsStackState> next) {
    std::unique_lock lock(session.vfs_mutex);
    session.vfs_state = std::move(next);
}

core::Expected<std::shared_ptr<const VfsStackState>, Str>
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

void InstallVfsBridge(engine_editor_session_t& session) noexcept {
    if (session.host == nullptr || session.vfs_installed) return;
    auto& provider = session.host->Runtime().Bridge().vfs_provider;
    session.prev_vfs_provider = provider;
    provider.context = &session;
    provider.stat_file = &EditorVfsStat;
    provider.read_file = &EditorVfsRead;
    provider.prefetch_file = &EditorVfsPrefetch;
    provider.read_range = &EditorVfsReadRange;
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

engine_editor_status_t ReadVfsAll(const engine_editor_session_t& session, StrView path, std::vector<byte>& out_bytes) {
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

engine_editor_status_t MutateVfsOverride(engine_editor_session_t& session, StrView path, const u8* bytes,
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

engine_editor_status_t ListVfsJson(const engine_editor_session_t& session, StrView directory, char* out_json,
                                   usize json_cap, usize* out_written) {
    const auto state = LoadVfsState(session);
    auto listed = state ? state->vfs.List(directory) : std::expected<std::vector<io::DirEntry>, io::VfsError>{};
    if (!listed && listed.error() != io::VfsError::NotFound) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR, io::VfsErrorName(listed.error()));
    }
    core::json::Writer writer;
    writer.BeginArray();
    if (listed) {
        const auto norm_dir = io::NormalizeDirectory(directory);
        const Str prefix = (norm_dir && !norm_dir->empty()) ? (*norm_dir + "/") : Str{};
        for (const io::DirEntry& entry : *listed) {
            const Str full_path = prefix + entry.name;
            const bool overridden = state && state->overrides.contains(full_path);
            u64 entry_size = 0u;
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
    return WriteUtf8Buffer(&session, writer.View(), out_json, json_cap, out_written);
}

engine_editor_status_t ExportOverridesZip(const engine_editor_session_t& session, StrView pack_id, StrView pack_name,
                                          StrView pack_version, StrView out_zip_path) {
    const StrView name_view = !pack_name.empty() ? pack_name : pack_id;
    core::toml::Table manifest;
    manifest.Set("schema_version", core::toml::Value{i64{1}});
    manifest.Set("format_version", core::toml::Value{i64{1}});
    manifest.Set("id", core::toml::Value{Str{pack_id}});
    manifest.Set("name", core::toml::Value{Str{name_view}});
    manifest.Set("version", core::toml::Value{Str{pack_version}});
    manifest.Set("kind", core::toml::Value{Str{"mod"}});
    manifest.Set("sdk_api_version", core::toml::Value{Str{"1.0.0"}});
    const Str manifest_toml = core::toml::Serialize(manifest);

    const Str prototypes_toml = ExportPrototypesToml(session.luau->Prototypes());
    const auto vfs_state = LoadVfsState(session);

    std::vector<std::pair<Str, core::ByteSpan>> ordered;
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
        ordered.emplace_back(Str{"pack.toml"},
                             core::ByteSpan{reinterpret_cast<const byte*>(manifest_toml.data()), manifest_toml.size()});
    }
    if (!has_proto_override && !prototypes_toml.empty()) {
        ordered.emplace_back(
            Str{"data/prototypes.toml"},
            core::ByteSpan{reinterpret_cast<const byte*>(prototypes_toml.data()), prototypes_toml.size()});
    }
    std::ranges::sort(ordered, {}, &std::pair<Str, core::ByteSpan>::first);

    std::vector<io::ZipWriteEntry> entries;
    entries.reserve(ordered.size());
    for (const auto& [path, span] : ordered) {
        entries.push_back(io::ZipWriteEntry{path, span, io::ZipCompression::Deflate});
    }
    const auto zip_bytes = io::WriteZipBytes(entries);
    if (!zip_bytes) {
        return SetError(&session, ENGINE_EDITOR_IO_ERROR, "failed to encode override pack zip");
    }
    platform::ReplaceFile(core::PathFromUtf8(out_zip_path),
                          StrView{reinterpret_cast<const char*>(zip_bytes->data()), zip_bytes->size()});
    ClearError(&session);
    return ENGINE_EDITOR_OK;
}

} // namespace editor_ffi
