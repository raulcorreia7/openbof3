#pragma once

// OpenBOF3 C++23 SDK contract header for game modules.
//
// Primary external ABI (C11, ABI-isolated):
//   New and external C/C++ game modules MUST implement the flat versioned C11
//   contract (`GameModuleApi` <-> `EngineServices`) exported via
//   `engine_game_module_get_api` in `<openbof/sdk/game_api.h>`.
//   No EnTT, STL, or RTTI types cross the `GameModuleApi` boundary; hosts
//   auto-negotiate `engine_game_module_get_api` ahead of any legacy symbol.
//
// Legacy shared-registry ABI (deprecated):
//   `GameApi` / `EngineApi` and the shared-registry C++ helpers below are
//   deprecated and retained solely for backward compatibility with existing
//   in-tree modules that require matching C++23/EnTT layouts on both sides.
//   Do not use them for new external modules.

#include <engine/sim/game_host.hpp>
#include <openbof/sdk/ecs.hpp>
#include <openbof/sdk/game_api.h>

namespace openbof {

// Primary external C11 ABI contract (preferred for all new modules).
using ::EngineGameModuleGetApiFn;
using ::EngineServices;
using ::EngineStateView;
using ::EngineStateWriteFn;
using ::EngineStateWriter;
using ::GameModuleApi;

// Zero-overhead segregated C++23 view over the flat C11 EngineServices table.
struct HostServices {
    const EngineServices* raw = nullptr;

    explicit constexpr HostServices(const EngineServices* services = nullptr) noexcept : raw(services) {}

    [[nodiscard]] bool Valid() const noexcept { return engine_validate_services_abi(raw); }

    struct Memory {
        const EngineServices* raw = nullptr;

        [[nodiscard]] void* HeapAlloc(core::usize size, core::usize align) const noexcept {
            return raw && raw->heap_alloc ? raw->heap_alloc(size, align) : nullptr;
        }
        void HeapFree(void* ptr) const noexcept {
            if (raw && raw->heap_free) raw->heap_free(ptr);
        }
        [[nodiscard]] void* FrameAlloc(core::usize size, core::usize align) const noexcept {
            return raw && raw->frame_alloc ? raw->frame_alloc(raw->host, size, align) : nullptr;
        }
        [[nodiscard]] void* SceneAlloc(core::usize size, core::usize align) const noexcept {
            return raw && raw->scene_alloc ? raw->scene_alloc(raw->host, size, align) : nullptr;
        }
        void SceneReset(core::cstr scene_name, bool decommit_excess) const noexcept {
            if (raw && raw->scene_reset) raw->scene_reset(raw->host, scene_name, decommit_excess);
        }
        [[nodiscard]] void* TlsfAlloc(core::usize size, core::usize align) const noexcept {
            return raw && raw->tlsf_alloc ? raw->tlsf_alloc(raw->host, size, align) : nullptr;
        }
        void TlsfFree(void* ptr) const noexcept {
            if (raw && raw->tlsf_free) raw->tlsf_free(raw->host, ptr);
        }
        [[nodiscard]] bool Telemetry(EngineMemoryTelemetry* out) const noexcept {
            return raw && raw->memory_telemetry && raw->memory_telemetry(raw->host, out);
        }
    };

    struct Log {
        const EngineServices* raw = nullptr;

        void Write(core::u8 channel, core::u8 level, core::cstr file, core::u32 line, core::cstr msg) const noexcept {
            if (raw && raw->log_write) raw->log_write(channel, level, file, line, msg);
        }
        [[nodiscard]] bool ShouldEmit(core::u8 channel, core::u8 level) const noexcept {
            return raw && raw->log_should_emit && raw->log_should_emit(channel, level);
        }
    };

    struct Events {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool Emit(core::u64 type_id, const void* payload, core::usize size) const noexcept {
            return raw && raw->emit_event && raw->emit_event(raw->host, type_id, payload, size);
        }
        [[nodiscard]] bool Trigger(core::u64 type_id, const void* payload, core::usize size) const noexcept {
            return raw && raw->trigger_event && raw->trigger_event(raw->host, type_id, payload, size);
        }
        [[nodiscard]] EngineEventSubHandle Subscribe(core::u64 type_id, EnginePodEventFn fn,
                                                     void* user_data) const noexcept {
            return raw && raw->subscribe_event ? raw->subscribe_event(raw->host, type_id, fn, user_data) : 0u;
        }
        void Unsubscribe(EngineEventSubHandle handle) const noexcept {
            if (raw && raw->unsubscribe_event) raw->unsubscribe_event(raw->host, handle);
        }
    };

    struct Runtime {
        const EngineServices* raw = nullptr;

        [[nodiscard]] core::u64 FrameIndex() const noexcept {
            return raw && raw->frame_index ? raw->frame_index(raw->host) : 0u;
        }
        [[nodiscard]] core::u64 RngNextU64(core::u64 stream_id) const noexcept {
            return raw && raw->rng_next_u64 ? raw->rng_next_u64(raw->host, stream_id) : 0u;
        }
        [[nodiscard]] void* InstanceStorage(core::usize size, core::usize alignment) const noexcept {
            return engine_supports_play(raw) ? raw->instance_storage(raw->host, size, alignment) : nullptr;
        }
        [[nodiscard]] bool RegisterSystem(core::u8 phase, core::cstr system_id, EngineSimSystemFn fn, void* user_data,
                                          core::i32 priority) const noexcept {
            return engine_supports_system_registration(raw) &&
                   raw->register_system(raw->host, phase, system_id, fn, user_data, priority);
        }
    };

    struct Presentation {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool ReadInput(EngineGameInput* out) const noexcept {
            return engine_supports_play(raw) && raw->read_input(raw->host, out);
        }
        [[nodiscard]] bool Draw2d(const EngineDrawList* frame) const noexcept {
            return engine_supports_play(raw) && raw->draw_2d(raw->host, frame);
        }
        [[nodiscard]] bool SubmitHud(const EngineFrameHud* hud) const noexcept {
            return engine_supports_frame_hud(raw) && raw->submit_hud(raw->host, hud);
        }
    };

    [[nodiscard]] constexpr struct Memory Memory() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Log Log() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Events Events() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Runtime Runtime() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Presentation Presentation() const noexcept { return {raw}; }
};

// @deprecated Legacy shared-registry ABI retained for backward compatibility.
// Prefer `GameModuleApi` / `EngineServices` via `engine_game_module_get_api`.
using ::EngineApi;
// @deprecated Legacy shared-registry entry-point signature; use `EngineGameModuleGetApiFn`.
using ::EngineGameGetApiFn;
// @deprecated Legacy shared-registry snapshot restore callback.
using ::EngineGameRestoreFn;
// @deprecated Legacy shared-registry snapshot emit callback.
using ::EngineGameSnapshotEmitFn;
// @deprecated Legacy shared-registry snapshot callback.
using ::EngineGameSnapshotFn;
// @deprecated Legacy shared-registry system callback.
using ::EngineGameSystemFn;
// @deprecated Legacy shared-registry game descriptor; implement `GameModuleApi` instead.
using ::GameApi;

using sim::GameHost;

// @deprecated Legacy EngineApi helper; retained as a no-op for existing `GameApi` modules.
using sim::BindGameMetaContext;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::RegisterGameComponent;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::RegisterGameSystem;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::TrackGameConnection;

} // namespace openbof
