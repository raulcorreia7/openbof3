#include <engine/core/cook/default_processors.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>

#include "editor_session_internal.hpp"

#include <algorithm>

using namespace editor_ffi;

namespace {

[[nodiscard]] engine_editor_status_t ExecuteEditorCommand(engine_editor_session_t& session, StrView cmd, Str& reply) {
    const auto end = cmd.find_first_of(" \t");
    const auto verb = cmd.substr(0, end);
    if (verb != "editor.input" && verb != "editor.renderer") {
        if (session.host->ExecDevCommand(cmd, reply)) return ENGINE_EDITOR_OK;
        return SetError(&session, ENGINE_EDITOR_NOT_FOUND, "dev command failed or unsupported");
    }
    if (!session.is_standalone || !session.host->IsLoaded()) {
        return SetError(&session, ENGINE_EDITOR_INVALID_STATE, "editor command requires a loaded standalone module");
    }
    const StrView arg = end == StrView::npos ? StrView{} : core::TrimAscii(cmd.substr(end));
    if (verb == "editor.renderer") return SelectEditorRenderer(session, arg, reply);
    const auto mask = core::ParseIntegerExact<u32>(arg);
    if (!mask) return SetError(&session, ENGINE_EDITOR_INVALID_ARGUMENT, "expected a decimal input mask");
    session.input_mask = *mask;
    reply = "ok";
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] core::cook::AssetKind InferAssetKind(StrView path) noexcept {
    if (path.ends_with(".mat.json")) return core::cook::AssetKind::MaterialDesc;
    if (path.ends_with(".json")) return core::cook::AssetKind::DataTable;
    if (path.ends_with(".pcm16")) return core::cook::AssetKind::AudioClip;
    return core::cook::AssetKind::Shader;
}

void RegisterDefaultCookStages(core::cook::StartupAssetCooker& cooker) {
    cooker.AddPostProcessor(std::make_unique<core::cook::SurfaceMaterialDescriptorPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::AudioNormalizationPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::SchemaDataTablePostProcessor>());
}

class SingleVfsAssetExtractor final : public core::cook::IGameAssetExtractor {
public:
    SingleVfsAssetExtractor(Str path, std::vector<byte> bytes) : m_path(std::move(path)), m_bytes(std::move(bytes)) {}

    [[nodiscard]] StrView ExtractorId() const noexcept override { return "editor.vfs"; }
    [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] core::Expected<Str, Str> ComputeSourceFingerprint() const override {
        return core::Sha256Hex(m_bytes);
    }
    [[nodiscard]] core::Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                          const ProgressCallback&) const override {
        core::cook::RawExtractedAsset raw{};
        raw.virtual_path = m_path;
        raw.kind = InferAssetKind(m_path);
        raw.mime_or_format = m_path.ends_with(".json") ? "json" : "bytes";
        raw.raw_bytes = m_bytes;
        raw.source_hash = core::Sha256Hex(m_bytes);
        return on_asset(std::move(raw));
    }

private:
    Str m_path;
    std::vector<byte> m_bytes;
};

// Runs `op(*session, args...)` behind the owner-thread, attached, and exception guards.
template <typename Session, typename Op, typename... Args>
[[nodiscard]] engine_editor_status_t RunCheckedSessionOp(Session* session, Op op, Args... args) noexcept {
    return SessionCall(session, [&]() -> engine_editor_status_t { return op(*session, args...); });
}

// Serializes `produce(*session)` into the caller's two-pass UTF-8 buffer behind the session guards.
template <typename Producer>
[[nodiscard]] engine_editor_status_t RunCheckedTextQuery(const engine_editor_session_t* session, Producer produce,
                                                         char* out_text, core::usize text_cap,
                                                         core::usize* out_written) noexcept {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        return WriteUtf8Buffer(session, produce(*session), out_text, text_cap, out_written);
    });
}

[[nodiscard]] Str CookCatalogJson(const engine_editor_session_t& session) {
    return session.cooker.InspectCatalogJson();
}

[[nodiscard]] Str PrototypeCatalogJson(const engine_editor_session_t& session) {
    return SerializePrototypesJson(session.luau->Prototypes());
}

[[nodiscard]] Str PrototypeCatalogToml(const engine_editor_session_t& session) {
    return ExportPrototypesToml(session.luau->Prototypes());
}

[[nodiscard]] Str ActiveDocListJson(const engine_editor_session_t& session) {
    return SerializeDocListJson(ActiveDocStore(session));
}

} // namespace

extern "C" {

core::u32 engine_editor_abi_version(void) {
    return ENGINE_EDITOR_ABI_VERSION;
}

const char* engine_editor_last_error(const engine_editor_session_t* session) {
    if (session == nullptr) return "";
    if (std::this_thread::get_id() != session->owner_thread) return kWrongThreadError;
    return session->last_error.c_str();
}

engine_editor_status_t engine_editor_attach(void* game_host_ptr, engine_editor_session_t** out_session) {
    if (out_session != nullptr) *out_session = nullptr;
    if (game_host_ptr == nullptr || out_session == nullptr) return ENGINE_EDITOR_INVALID_ARGUMENT;
    return GuardedCall(nullptr, [&]() -> engine_editor_status_t {
        auto session = std::make_unique<engine_editor_session>();
        session->owner_thread = std::this_thread::get_id();
        session->is_standalone = false;
        session->host = static_cast<sim::GameHost*>(game_host_ptr);
        session->luau = std::make_unique<sim::LuauHost>(session->host->Runtime());
        session->luau->Prototypes().Freeze();
        session->rewind = sim::RewindBuffer(sim::RewindConfig{.capacity = kDefaultRewindCapacity});
        RegisterDefaultCookStages(session->cooker);

        auto stack = BuildVfsStack({}, {});
        if (!stack) return ENGINE_EDITOR_INTERNAL_ERROR;
        StoreVfsState(*session, std::move(*stack));
        InstallVfsBridge(*session);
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
    return GuardedCall(nullptr, [&]() -> engine_editor_status_t {
        auto session = std::make_unique<engine_editor_session>();
        session->owner_thread = std::this_thread::get_id();
        session->is_standalone = true;
        RegisterDefaultCookStages(session->cooker);
        const auto st = SetupStandaloneRuntime(*session, *cfg);
        if (st != ENGINE_EDITOR_OK) {
            UninstallVfsBridge(*session);
            return st;
        }
        *out_session = session.release();
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_detach(engine_editor_session_t* session) {
    return SessionCall(
        session,
        [&]() -> engine_editor_status_t {
            if (!session->is_standalone && !session->detached) {
                UninstallVfsBridge(*session);
                session->luau.reset();
                session->host = nullptr;
                session->detached = true;
            }
            ClearError(session);
            return ENGINE_EDITOR_OK;
        },
        false);
}

void engine_editor_destroy(engine_editor_session_t* session) {
    if (session == nullptr) return;
    try {
        UninstallVfsBridge(*session);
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
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (state != ENGINE_EDITOR_PLAY_STOPPED && state != ENGINE_EDITOR_PLAY_PAUSED &&
            state != ENGINE_EDITOR_PLAY_RUNNING) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid play state");
        }
        session->play_state = state;
        if (state == ENGINE_EDITOR_PLAY_RUNNING) {
            if (session->pie.Mode() == sim::studio::PieMode::Edit) {
                (void)session->pie.StartPlay(session->doc_store);
            } else if (session->pie.Mode() == sim::studio::PieMode::Paused) {
                (void)session->pie.Resume();
            }
        } else if (state == ENGINE_EDITOR_PLAY_PAUSED) {
            if (session->pie.Mode() == sim::studio::PieMode::Play ||
                session->pie.Mode() == sim::studio::PieMode::Simulate) {
                (void)session->pie.Pause();
            }
        } else {
            ResetStandaloneInput(*session);
            if (session->pie.Mode() != sim::studio::PieMode::Edit) (void)session->pie.Stop();
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_step_ticks(engine_editor_session_t* session, core::u32 tick_count) {
    return RunCheckedSessionOp(session, StepSessionTicks, tick_count);
}

engine_editor_status_t engine_editor_rewind_to_tick(engine_editor_session_t* session, core::u64 target_tick,
                                                    core::u64* out_restored_tick) {
    return RunCheckedSessionOp(session, RewindSessionToTick, target_tick, out_restored_tick);
}

engine_editor_status_t engine_editor_step_back(engine_editor_session_t* session, core::u64* out_restored_tick) {
    return RunCheckedSessionOp(session, StepSessionBack, out_restored_tick);
}

engine_editor_status_t engine_editor_get_timeline(const engine_editor_session_t* session,
                                                  engine_editor_timeline_t* out_timeline) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (out_timeline == nullptr) return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null timeline");
        if (out_timeline->struct_size < sizeof(engine_editor_timeline_t)) {
            return SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "timeline struct_size too small");
        }
        return FillTimeline(*session, *out_timeline);
    });
}

engine_editor_status_t engine_editor_list_prototypes_json(const engine_editor_session_t* session, char* out_json,
                                                          core::usize json_cap, core::usize* out_written) {
    return RunCheckedTextQuery(session, PrototypeCatalogJson, out_json, json_cap, out_written);
}

engine_editor_status_t engine_editor_stage_patch_prototype_json(engine_editor_session_t* session, const char* category,
                                                                const char* id, const char* patch_json) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (category == nullptr || category[0] == '\0' || id == nullptr || id[0] == '\0' || patch_json == nullptr) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid prototype patch arguments");
        }
        auto parsed = ParsePatchJson(category, id, patch_json);
        if (!parsed) {
            return SetError(session, ENGINE_EDITOR_PARSE_ERROR, parsed.error());
        }
        session->staged_patches.push_back(StagedPatch{Str{category}, Str{id}, std::move(*parsed)});
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_commit_prototypes(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        sim::PrototypeDb rebuilt = RebuildPrototypeDb(session->luau->Prototypes(), session->staged_patches);
        session->luau->Prototypes() = std::move(rebuilt);
        session->staged_patches.clear();
        session->rewind.Clear();
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_export_prototypes_toml(const engine_editor_session_t* session, char* out_toml,
                                                            core::usize toml_cap, core::usize* out_written) {
    return RunCheckedTextQuery(session, PrototypeCatalogToml, out_toml, toml_cap, out_written);
}

engine_editor_status_t engine_editor_vfs_list_json(const engine_editor_session_t* session, const char* directory,
                                                   char* out_json, core::usize json_cap, core::usize* out_written) {
    const StrView dir = directory != nullptr ? StrView{directory} : StrView{};
    return RunCheckedSessionOp(session, ListVfsJson, dir, out_json, json_cap, out_written);
}

engine_editor_status_t engine_editor_vfs_read(const engine_editor_session_t* session, const char* path,
                                              core::u8* out_bytes, core::usize bytes_cap, core::usize* out_written) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (path == nullptr || path[0] == '\0') {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty VFS path");
        }
        std::vector<byte> data;
        const auto rd = ReadVfsAll(*session, path, data);
        if (rd != ENGINE_EDITOR_OK) {
            return SetError(session, rd, "failed to read VFS path");
        }
        return WriteBytesBuffer(session, data, out_bytes, bytes_cap, out_written);
    });
}

engine_editor_status_t engine_editor_vfs_put_override(engine_editor_session_t* session, const char* path,
                                                      const core::u8* bytes, core::usize byte_count) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (path == nullptr || path[0] == '\0' || (byte_count > 0u && bytes == nullptr)) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid VFS override arguments");
        }
        return MutateVfsOverride(*session, path, bytes, byte_count, false);
    });
}

engine_editor_status_t engine_editor_vfs_clear_override(engine_editor_session_t* session, const char* path) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (path != nullptr && path[0] == '\0') {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty override path");
        }
        const StrView view = path != nullptr ? StrView{path} : StrView{};
        return MutateVfsOverride(*session, view, nullptr, 0u, true);
    });
}

engine_editor_status_t engine_editor_export_override_pack(const engine_editor_session_t* session, const char* pack_id,
                                                          const char* pack_name, const char* pack_version,
                                                          const char* out_zip_path) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (pack_id == nullptr || pack_id[0] == '\0' || pack_version == nullptr || pack_version[0] == '\0' ||
            out_zip_path == nullptr || out_zip_path[0] == '\0') {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid override pack export arguments");
        }
        const StrView id_view{pack_id};
        const bool valid_id = std::ranges::all_of(id_view, [](char ch) noexcept {
            return core::IsAsciiAlpha(ch) || core::IsAsciiDigit(ch) || ch == '_' || ch == '-' || ch == '.';
        });
        if (!valid_id) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid pack_id characters");
        }
        const StrView name_view = pack_name != nullptr ? StrView{pack_name} : StrView{};
        return ExportOverridesZip(*session, id_view, name_view, pack_version, out_zip_path);
    });
}

engine_editor_status_t engine_editor_get_camera(const engine_editor_session_t* session,
                                                engine_editor_camera_t* out_camera) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (out_camera == nullptr) return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null camera");
        if (out_camera->struct_size < sizeof(engine_editor_camera_t)) {
            return SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "camera struct_size too small");
        }
        return FillCamera(*session, *out_camera);
    });
}

engine_editor_status_t engine_editor_set_camera_override(engine_editor_session_t* session,
                                                         const engine_editor_camera_t* camera) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (camera == nullptr) return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "null camera");
        if (camera->struct_size < sizeof(engine_editor_camera_t)) {
            return SetError(session, ENGINE_EDITOR_ABI_MISMATCH, "camera struct_size too small");
        }
        return ApplyCameraOverrideRequest(*session, *camera);
    });
}

engine_editor_status_t engine_editor_query_domain_json(const engine_editor_session_t* session, const char* domain_name,
                                                       char* out_json, core::usize json_cap, core::usize* out_written) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (domain_name == nullptr || domain_name[0] == '\0') {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty domain name");
        }
        Str json;
        if (session->host->QueryDomainJson(domain_name, json)) {
            return WriteUtf8Buffer(session, json, out_json, json_cap, out_written);
        }
        const StrView domain{domain_name};
        constexpr StrView kEntityPrefix = "entity:";
        if (domain.starts_with(kEntityPrefix)) {
            const StrView key = domain.substr(kEntityPrefix.size());
            if (auto ent = SerializeDocEntityJson(ActiveDocStore(*session), key); ent.has_value()) {
                return WriteUtf8Buffer(session, *ent, out_json, json_cap, out_written);
            }
            return SetError(session, ENGINE_EDITOR_NOT_FOUND, "entity not found");
        }
        if (domain == "document") {
            return WriteUtf8Buffer(session, SerializeDocListJson(ActiveDocStore(*session)), out_json, json_cap,
                                   out_written);
        }
        if (domain == "pie") {
            return WriteUtf8Buffer(session, SerializePieStatusJson(*session), out_json, json_cap, out_written);
        }
        return SetError(session, ENGINE_EDITOR_NOT_FOUND, "domain query failed or unsupported");
    });
}

engine_editor_status_t engine_editor_exec_command(engine_editor_session_t* session, const char* command_line,
                                                  char* out_reply, core::usize reply_cap, core::usize* out_written) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (command_line == nullptr || command_line[0] == '\0' || out_written == nullptr ||
            (out_reply == nullptr && reply_cap > 0u)) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid exec_command arguments");
        }
        const StrView cmd{command_line};
        if (session->has_pending_reply && session->pending_reply_cmd == cmd) {
            const auto res = WriteUtf8Buffer(session, session->pending_reply, out_reply, reply_cap, out_written);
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

        Str reply;
        const auto status = ExecuteEditorCommand(*session, cmd, reply);
        if (status != ENGINE_EDITOR_OK) return status;
        const auto res = WriteUtf8Buffer(session, reply, out_reply, reply_cap, out_written);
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
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (mod_id == nullptr || mod_id[0] == '\0' || chunk_name == nullptr || chunk_name[0] == '\0' ||
            source == nullptr) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid luau_eval arguments");
        }
        if (auto res = session->luau->EvalModChunk(mod_id, chunk_name, source); !res) {
            return SetError(session, ENGINE_EDITOR_SCRIPT_ERROR, res.error().message);
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_luau_reload_mod(engine_editor_session_t* session, const char* mod_id,
                                                     const char* source) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (mod_id == nullptr || mod_id[0] == '\0' || source == nullptr) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid luau_reload_mod arguments");
        }
        if (auto res = session->luau->ReloadMod(mod_id, source); !res) {
            return SetError(session, ENGINE_EDITOR_SCRIPT_ERROR, res.error().message);
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_luau_take_rule_error(engine_editor_session_t* session, char* out_error,
                                                          core::usize error_cap, core::usize* out_written) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (out_written == nullptr || (out_error == nullptr && error_cap > 0u)) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid rule error buffer arguments");
        }
        if (!session->pending_rule_error.has_value()) {
            if (auto err = session->luau->TakeRuleError(); err.has_value()) {
                session->pending_rule_error = std::move(err->message);
            } else {
                *out_written = 0u;
                return SetError(session, ENGINE_EDITOR_NOT_FOUND, "no pending rule error");
            }
        }
        const auto res = WriteUtf8Buffer(session, *session->pending_rule_error, out_error, error_cap, out_written);
        if (res == ENGINE_EDITOR_OK && out_error != nullptr) {
            session->pending_rule_error.reset();
        }
        return res;
    });
}

engine_editor_status_t engine_editor_cook_inspect_json(const engine_editor_session_t* session, char* out_json,
                                                       core::usize cap, core::usize* out_written) {
    return RunCheckedTextQuery(session, CookCatalogJson, out_json, cap, out_written);
}

engine_editor_status_t engine_editor_cook_recook(engine_editor_session_t* session, const char* virtual_path) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (virtual_path == nullptr || virtual_path[0] == '\0') {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "empty virtual_path");
        }
        if (session->cook_extractor != nullptr) {
            auto rec = session->cooker.RecookAsset(*session->cook_extractor, virtual_path, true);
            if (!rec) return SetError(session, ENGINE_EDITOR_NOT_FOUND, rec.error());
            ClearError(session);
            return ENGINE_EDITOR_OK;
        }
        std::vector<byte> raw_bytes;
        const auto rd = ReadVfsAll(*session, virtual_path, raw_bytes);
        if (rd != ENGINE_EDITOR_OK) {
            return SetError(session, rd, "failed to read asset for recook");
        }
        SingleVfsAssetExtractor extractor{Str{virtual_path}, std::move(raw_bytes)};
        auto rec = session->cooker.RecookAsset(extractor, virtual_path, true);
        if (!rec) return SetError(session, ENGINE_EDITOR_PARSE_ERROR, rec.error());
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_render_rgba(engine_editor_session_t* session, core::u8* out_rgba,
                                                 core::usize rgba_cap, core::u32* inout_width,
                                                 core::u32* inout_height) {
    return RunCheckedSessionOp(session, RenderSessionRgba, out_rgba, rgba_cap, inout_width, inout_height);
}

engine_editor_status_t engine_editor_pie_start_play(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!session->pie.StartPlay(session->doc_store)) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "PIE session is already active");
        }
        session->play_state = ENGINE_EDITOR_PLAY_RUNNING;
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_pie_start_simulate(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!session->pie.StartSimulate(session->doc_store)) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "PIE session is already active");
        }
        session->play_state = ENGINE_EDITOR_PLAY_RUNNING;
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_pie_eject(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!session->pie.Eject()) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "cannot eject outside PIE Play mode");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_pie_possess(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!session->pie.Possess()) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "cannot possess outside PIE Simulate mode");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_pie_stop(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        (void)session->pie.Stop();
        session->play_state = ENGINE_EDITOR_PLAY_STOPPED;
        ResetStandaloneInput(*session);
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_pie_keep_changes(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!session->pie.IsActive()) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "no active PIE session to promote");
        }
        (void)session->pie.KeepSimulationChanges(session->doc_store);
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_create_object(engine_editor_session_t* session, const char* type_name,
                                                       const char* display_name, engine_editor_doc_id_t prototype_id,
                                                       engine_editor_doc_id_t parent_id,
                                                       engine_editor_doc_id_t* out_id) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (out_id != nullptr) *out_id = ENGINE_EDITOR_DOC_ID_INVALID;
        if (type_name == nullptr || type_name[0] == '\0' || display_name == nullptr || out_id == nullptr) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid doc_create_object arguments");
        }
        auto& store = ActiveDocStore(*session);
        const auto proto = sim::studio::DocObjectId::Unpack(prototype_id);
        const auto parent = sim::studio::DocObjectId::Unpack(parent_id);
        const auto created = store.CreateObject(type_name, display_name, proto, parent);
        if (!created.Valid()) {
            return SetError(session, ENGINE_EDITOR_NOT_FOUND, "invalid prototype_id or parent_id");
        }
        *out_id = created.Packed();
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_destroy_object(engine_editor_session_t* session,
                                                        engine_editor_doc_id_t object_id) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        const auto id = sim::studio::DocObjectId::Unpack(object_id);
        if (!id.Valid()) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid object_id");
        }
        if (!ActiveDocStore(*session).DestroyObject(id)) {
            return SetError(session, ENGINE_EDITOR_NOT_FOUND, "document object not found");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_reparent_object(engine_editor_session_t* session,
                                                         engine_editor_doc_id_t child_id,
                                                         engine_editor_doc_id_t new_parent_id) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        const auto child = sim::studio::DocObjectId::Unpack(child_id);
        if (!child.Valid()) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid child_id");
        }
        const auto parent = sim::studio::DocObjectId::Unpack(new_parent_id);
        if (!ActiveDocStore(*session).ReparentObject(child, parent)) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "reparent rejected (missing object or cycle)");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_set_property_json(engine_editor_session_t* session,
                                                           engine_editor_doc_id_t object_id, core::u32 prop_index,
                                                           const char* value_json, core::u64 merge_key) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        const auto id = sim::studio::DocObjectId::Unpack(object_id);
        if (!id.Valid() || value_json == nullptr) {
            return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT, "invalid doc_set_property_json arguments");
        }
        auto parsed = ParseDocPropertyJson(value_json);
        if (!parsed) {
            return SetError(session, ENGINE_EDITOR_PARSE_ERROR, parsed.error());
        }
        auto& store = ActiveDocStore(*session);
        if (store.FindObject(id) == nullptr) {
            return SetError(session, ENGINE_EDITOR_NOT_FOUND, "document object not found");
        }
        if (parsed->has_value()) {
            if (!store.SetProperty(id, prop_index, std::move(**parsed), merge_key)) {
                return SetError(session, ENGINE_EDITOR_NOT_FOUND, "failed to set document property");
            }
        } else {
            (void)store.RevertProperty(id, prop_index);
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_undo(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!ActiveDocStore(*session).Undo()) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "nothing to undo");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_redo(engine_editor_session_t* session) {
    return SessionCall(session, [&]() -> engine_editor_status_t {
        if (!ActiveDocStore(*session).Redo()) {
            return SetError(session, ENGINE_EDITOR_INVALID_STATE, "nothing to redo");
        }
        ClearError(session);
        return ENGINE_EDITOR_OK;
    });
}

engine_editor_status_t engine_editor_doc_list_json(const engine_editor_session_t* session, char* out_json,
                                                   core::usize json_cap, core::usize* out_written) {
    return RunCheckedTextQuery(session, ActiveDocListJson, out_json, json_cap, out_written);
}

engine_editor_status_t engine_editor_reflect_schema_json(const engine_editor_session_t* session, char* out_json,
                                                         core::usize json_cap, core::usize* out_written) {
    return RunCheckedTextQuery(session, SerializeReflectSchemaJson, out_json, json_cap, out_written);
}

} // extern "C"
