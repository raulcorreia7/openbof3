#pragma once

#if defined(ENGINE_EDITOR_NATIVE_RENDERER)
  #include <engine/client/render/renderer.hpp>
#endif

#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/studio/document_store.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include <ankerl/unordered_dense.h>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <sdk/editor_ffi.h>
#include <shared_mutex>
#include <thread>
#include <utility>
#include <vector>

namespace editor_ffi {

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

inline constexpr f64 kDefaultFixedDt = 1.0 / 60.0;
inline constexpr u32 kDefaultRewindCapacity = 600u;
inline constexpr usize kMaxLuauFileBytes = std::numeric_limits<usize>::max();
inline constexpr const char* kWrongThreadError = "editor session accessed from non-owner thread";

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
#if defined(ENGINE_EDITOR_NATIVE_RENDERER)
    std::unique_ptr<client::Renderer> renderer;
#endif
};

} // namespace editor_ffi

struct engine_editor_session {
    std::thread::id owner_thread{};
    bool is_standalone = false;
    bool detached = false;
    editor_ffi::StandaloneOwnership owned{};
    sim::GameHost* host = nullptr;
    std::unique_ptr<sim::LuauHost> luau{};
    sim::RewindBuffer rewind{};

    engine_editor_play_state_t play_state = ENGINE_EDITOR_PLAY_STOPPED;
    core::f64 fixed_dt = editor_ffi::kDefaultFixedDt;
    core::u64 current_tick = 0u;
    core::u32 input_mask = 0u;
    const EngineModuleReflectApi* reflect_api = nullptr;
    void* reflect_user_data = nullptr;

    std::vector<std::shared_ptr<const io::Mount>> base_mounts{};
    mutable std::shared_mutex vfs_mutex{};
    std::shared_ptr<const editor_ffi::VfsStackState> vfs_state{};
    sim::HostVFSProvider prev_vfs_provider{};
    bool vfs_installed = false;

    bool camera_override_enabled = false;
    sim::SceneCamera camera_override{};

    std::vector<editor_ffi::StagedPatch> staged_patches{};

    core::Str pending_reply_cmd{};
    core::Str pending_reply{};
    bool has_pending_reply = false;
    core::Opt<core::Str> pending_rule_error{};

    core::cook::StartupAssetCooker cooker{};
    std::unique_ptr<core::cook::IGameAssetExtractor> cook_extractor{};
    sim::studio::DocumentStore doc_store{};
    sim::studio::PieCoordinator pie{};

    mutable core::Str last_error{};
};

namespace editor_ffi {

[[nodiscard]] inline engine_editor_status_t SetError(const engine_editor_session_t* session,
                                                     engine_editor_status_t status, StrView message) {
    if (session != nullptr) {
        session->last_error.assign(message);
    }
    return status;
}

inline void ClearError(const engine_editor_session_t* session) noexcept {
    if (session != nullptr) {
        session->last_error.clear();
    }
}

[[nodiscard]] inline engine_editor_status_t CheckSession(const engine_editor_session_t* session,
                                                         bool require_attached = true) noexcept {
    if (session == nullptr) return ENGINE_EDITOR_INVALID_ARGUMENT;
    if (std::this_thread::get_id() != session->owner_thread) return ENGINE_EDITOR_THREAD_ERROR;
    if (require_attached && (session->detached || session->host == nullptr)) {
        return SetError(session, ENGINE_EDITOR_INVALID_STATE, "editor session is detached");
    }
    return ENGINE_EDITOR_OK;
}

template <typename Fn>
[[nodiscard]] inline engine_editor_status_t GuardedCall(const engine_editor_session_t* session, Fn&& fn) noexcept {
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

template <typename Fn>
[[nodiscard]] inline engine_editor_status_t SessionCall(const engine_editor_session_t* session, Fn&& fn,
                                                        bool require_attached = true) noexcept {
    const auto st = CheckSession(session, require_attached);
    if (st != ENGINE_EDITOR_OK) return st;
    return GuardedCall(session, std::forward<Fn>(fn));
}

[[nodiscard]] inline engine_editor_status_t WriteBuffer(const engine_editor_session_t* session, core::ByteSpan bytes,
                                                        void* out_buf, usize buf_cap, usize* out_written,
                                                        bool null_terminate) {
    if (out_written == nullptr || (out_buf == nullptr && buf_cap > 0u)) {
        return SetError(session, ENGINE_EDITOR_INVALID_ARGUMENT,
                        null_terminate ? "invalid output buffer arguments" : "invalid byte buffer arguments");
    }
    const usize required = bytes.size() + (null_terminate ? 1u : 0u);
    if (out_buf == nullptr && buf_cap == 0u) {
        *out_written = required;
        ClearError(session);
        return ENGINE_EDITOR_OK;
    }
    if (buf_cap < required) {
        *out_written = required;
        return SetError(session, ENGINE_EDITOR_BUFFER_TOO_SMALL,
                        null_terminate ? "output buffer too small" : "byte buffer too small");
    }
    if (!bytes.empty()) {
        std::memcpy(out_buf, bytes.data(), bytes.size());
    }
    if (null_terminate) {
        static_cast<char*>(out_buf)[bytes.size()] = '\0';
    }
    *out_written = bytes.size();
    ClearError(session);
    return ENGINE_EDITOR_OK;
}

[[nodiscard]] inline engine_editor_status_t WriteUtf8Buffer(const engine_editor_session_t* session, StrView text,
                                                            char* out_buf, usize buf_cap, usize* out_written) {
    return WriteBuffer(session, core::ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()}, out_buf,
                       buf_cap, out_written, true);
}

[[nodiscard]] inline engine_editor_status_t WriteBytesBuffer(const engine_editor_session_t* session,
                                                             core::ByteSpan bytes, u8* out_buf, usize buf_cap,
                                                             usize* out_written) {
    return WriteBuffer(session, bytes, out_buf, buf_cap, out_written, false);
}

// VFS stack & override export (editor_session_vfs.cpp)
[[nodiscard]] std::shared_ptr<const VfsStackState> LoadVfsState(const engine_editor_session_t& session);
void StoreVfsState(engine_editor_session_t& session, std::shared_ptr<const VfsStackState> next);
[[nodiscard]] core::Expected<std::shared_ptr<const VfsStackState>, Str>
BuildVfsStack(const std::vector<std::shared_ptr<const io::Mount>>& base_mounts,
              ankerl::unordered_dense::map<Str, std::vector<byte>> overrides);
void InstallVfsBridge(engine_editor_session_t& session) noexcept;
void UninstallVfsBridge(engine_editor_session_t& session) noexcept;
[[nodiscard]] engine_editor_status_t ReadVfsAll(const engine_editor_session_t& session, StrView path,
                                                std::vector<byte>& out_bytes);
[[nodiscard]] engine_editor_status_t MutateVfsOverride(engine_editor_session_t& session, StrView path, const u8* bytes,
                                                       usize byte_count, bool remove);
[[nodiscard]] engine_editor_status_t ListVfsJson(const engine_editor_session_t& session, StrView directory,
                                                 char* out_json, usize json_cap, usize* out_written);
[[nodiscard]] engine_editor_status_t ExportOverridesZip(const engine_editor_session_t& session, StrView pack_id,
                                                        StrView pack_name, StrView pack_version, StrView out_zip_path);

// Prototype inspection & staged patching (editor_session_prototypes.cpp)
[[nodiscard]] Str SerializePrototypesJson(const sim::PrototypeDb& db);
[[nodiscard]] core::Expected<sim::PrototypeRecord, Str> ParsePatchJson(StrView category, StrView id, StrView text);
[[nodiscard]] Str ExportPrototypesToml(const sim::PrototypeDb& db);
[[nodiscard]] sim::PrototypeDb RebuildPrototypeDb(const sim::PrototypeDb& current,
                                                  const std::vector<StagedPatch>& patches);

// Runtime lifecycle, timeline/rewind & camera (editor_session_runtime.cpp)
[[nodiscard]] engine_editor_status_t SetupStandaloneRuntime(engine_editor_session_t& session,
                                                            const engine_editor_config_t& cfg);
void ApplyCameraOverride(engine_editor_session_t& session) noexcept;
void ResetStandaloneInput(engine_editor_session_t& session) noexcept;
[[nodiscard]] engine_editor_status_t SelectEditorRenderer(engine_editor_session_t& session, StrView name, Str& reply);
[[nodiscard]] engine_editor_status_t StepSessionTicks(engine_editor_session_t& session, u32 tick_count);
[[nodiscard]] engine_editor_status_t RewindSessionToTick(engine_editor_session_t& session, u64 target_tick,
                                                         u64* out_restored_tick);
[[nodiscard]] engine_editor_status_t StepSessionBack(engine_editor_session_t& session, u64* out_restored_tick);
[[nodiscard]] engine_editor_status_t FillTimeline(const engine_editor_session_t& session,
                                                  engine_editor_timeline_t& out_timeline);
[[nodiscard]] engine_editor_status_t FillCamera(const engine_editor_session_t& session,
                                                engine_editor_camera_t& out_camera);
[[nodiscard]] engine_editor_status_t ApplyCameraOverrideRequest(engine_editor_session_t& session,
                                                                const engine_editor_camera_t& camera);
[[nodiscard]] engine_editor_status_t RenderSessionRgba(engine_editor_session_t& session, u8* out_rgba, usize rgba_cap,
                                                       u32* inout_width, u32* inout_height);

// DocumentStore & Reflection serialization helpers (editor_session_prototypes.cpp)
[[nodiscard]] sim::studio::DocumentStore& ActiveDocStore(engine_editor_session_t& session) noexcept;
[[nodiscard]] const sim::studio::DocumentStore& ActiveDocStore(const engine_editor_session_t& session) noexcept;
[[nodiscard]] Str SerializeDocListJson(const sim::studio::DocumentStore& store);
[[nodiscard]] Opt<Str> SerializeDocEntityJson(const sim::studio::DocumentStore& store, StrView entity_key);
[[nodiscard]] Str SerializePieStatusJson(const engine_editor_session_t& session);
[[nodiscard]] Str SerializeReflectSchemaJson(const engine_editor_session_t& session);
[[nodiscard]] core::Expected<Opt<sim::studio::DocPropertyValue>, Str> ParseDocPropertyJson(StrView value_json);

} // namespace editor_ffi
