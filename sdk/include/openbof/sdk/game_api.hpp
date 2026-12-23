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
using ::EngineAudio;
using ::EngineBlend;
using ::EngineCamera;
using ::EngineEnvironment;
using ::EngineFileInfo;
using ::EngineGameModuleGetApiFn;
using ::EngineMesh;
using ::EngineQuat;
using ::EngineRender;
using ::EngineReverb;
using ::EngineRumble;
using ::EngineServices;
using ::EngineSound;
using ::EngineSprite;
using ::EngineStateView;
using ::EngineStateWriteFn;
using ::EngineStateWriter;
using ::EngineTexture;
using ::EngineTonemap;
using ::EngineUI;
using ::EngineUIValue;
using ::EngineUIValueKind;
using ::EngineVec2;
using ::EngineVec3;
using ::EngineVertex;
using ::EngineVFS;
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

    struct Render {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return engine_supports_render(raw); }
        [[nodiscard]] bool UploadTexture(const EngineTexture& texture) const noexcept {
            return Available() && raw->render->upload_texture && raw->render->upload_texture(raw->host, &texture);
        }
        [[nodiscard]] bool SetPalette(core::u64 palette_id, const core::u32* rgba8, core::usize count) const noexcept {
            return Available() && raw->render->set_palette &&
                   raw->render->set_palette(raw->host, palette_id, rgba8, count);
        }
        [[nodiscard]] bool SetCamera(const EngineCamera& camera) const noexcept {
            return Available() && raw->render->set_camera && raw->render->set_camera(raw->host, &camera);
        }
        [[nodiscard]] bool SetEnvironment(const EngineEnvironment& env) const noexcept {
            return Available() && raw->render->set_environment && raw->render->set_environment(raw->host, &env);
        }
        [[nodiscard]] bool DrawMeshes(const EngineMesh* meshes, core::usize count) const noexcept {
            return Available() && raw->render->draw_meshes && raw->render->draw_meshes(raw->host, meshes, count);
        }
        [[nodiscard]] bool DrawSprites(const EngineSprite* sprites, core::usize count) const noexcept {
            return Available() && raw->render->draw_sprites && raw->render->draw_sprites(raw->host, sprites, count);
        }
    };

    struct Audio {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return engine_supports_audio(raw); }
        [[nodiscard]] bool LoadBank(core::u64 bank_id, const core::u8* data, core::usize size) const noexcept {
            return Available() && raw->audio->load_bank && raw->audio->load_bank(raw->host, bank_id, data, size);
        }
        [[nodiscard]] bool PlayMusic(core::u64 track_id, core::f32 gain = 1.0f, bool loop = true) const noexcept {
            return Available() && raw->audio->play_music && raw->audio->play_music(raw->host, track_id, gain, loop);
        }
        [[nodiscard]] bool StopMusic(core::u32 fade_ms = 0u) const noexcept {
            return Available() && raw->audio->stop_music && raw->audio->stop_music(raw->host, fade_ms);
        }
        [[nodiscard]] bool PlaySound(const EngineSound& sound) const noexcept {
            return Available() && raw->audio->play_sound && raw->audio->play_sound(raw->host, &sound);
        }
        [[nodiscard]] bool PlayVoice(core::u64 stream_id, core::f32 gain = 1.0f) const noexcept {
            return Available() && raw->audio->play_voice && raw->audio->play_voice(raw->host, stream_id, gain);
        }
        [[nodiscard]] bool SetReverb(core::u8 mode, core::u32 preset = 0u) const noexcept {
            return Available() && raw->audio->set_reverb && raw->audio->set_reverb(raw->host, mode, preset);
        }
        [[nodiscard]] bool SetVolume(core::f32 master, core::f32 music, core::f32 sfx, bool mono) const noexcept {
            return Available() && raw->audio->set_volume &&
                   raw->audio->set_volume(raw->host, master, music, sfx, mono);
        }
        [[nodiscard]] bool SubmitPCM(const core::i16* stereo, core::usize frame_count,
                                     core::u32 sample_rate) const noexcept {
            return Available() && raw->audio->submit_pcm &&
                   raw->audio->submit_pcm(raw->host, stereo, frame_count, sample_rate);
        }
    };

    struct VFS {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return engine_supports_vfs(raw); }
        [[nodiscard]] bool StatFile(core::cstr path, EngineFileInfo* out) const noexcept {
            return Available() && raw->vfs->stat_file && raw->vfs->stat_file(raw->host, path, out);
        }
        [[nodiscard]] bool ReadFile(core::cstr path, core::u8* out, core::usize capacity,
                                    core::usize* out_size) const noexcept {
            return Available() && raw->vfs->read_file &&
                   raw->vfs->read_file(raw->host, path, out, capacity, out_size);
        }
        [[nodiscard]] bool PrefetchFile(core::cstr path) const noexcept {
            return Available() && raw->vfs->prefetch_file && raw->vfs->prefetch_file(raw->host, path);
        }
        [[nodiscard]] bool GetContent(core::u64* out_schema, const void** out_data) const noexcept {
            return Available() && raw->vfs->get_content && raw->vfs->get_content(raw->host, out_schema, out_data);
        }
    };

    struct UI {
        const EngineServices* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return engine_supports_ui(raw); }
        [[nodiscard]] bool ShowScreen(core::cstr screen_id) const noexcept {
            return Available() && raw->ui->show_screen && raw->ui->show_screen(raw->host, screen_id);
        }
        [[nodiscard]] bool HideScreen(core::cstr screen_id) const noexcept {
            return Available() && raw->ui->hide_screen && raw->ui->hide_screen(raw->host, screen_id);
        }
        [[nodiscard]] bool SetValue(core::cstr key, const EngineUIValue& value) const noexcept {
            return Available() && raw->ui->set_value && raw->ui->set_value(raw->host, key, &value);
        }
        [[nodiscard]] bool Notify(core::u8 severity, core::cstr title, core::cstr body,
                                  core::f32 ttl_sec = 3.0f) const noexcept {
            return Available() && raw->ui->notify && raw->ui->notify(raw->host, severity, title, body, ttl_sec);
        }
        [[nodiscard]] bool Rumble(const EngineRumble& pulse) const noexcept {
            return Available() && raw->ui->rumble && raw->ui->rumble(raw->host, &pulse);
        }
    };

    [[nodiscard]] constexpr struct Memory Memory() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Log Log() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Events Events() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Runtime Runtime() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Presentation Presentation() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Render Render() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct Audio Audio() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct VFS VFS() const noexcept { return {raw}; }
    [[nodiscard]] constexpr struct UI UI() const noexcept { return {raw}; }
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
