#pragma once

// Project-agnostic zero-dependency C++23 module contract over the flat C11 ABI
// (`<engine/sim/game_api_abi.h>`). Exposes unprefixed types, constants, capability
// queries, and segregated HostServices inside `namespace contract` with zero dependency
// on `engine_base`, `engine_sim`, or C++ STL headers.

#include <engine/sim/game_api_abi.h>

#include <cstddef>
#include <cstdint>

namespace contract {

// Contract and service table types.
using HostServiceTable = ::EngineServices;
using RenderServiceTable = ::EngineRender;
using AudioServiceTable = ::EngineAudio;
using VFSServiceTable = ::EngineVFS;
using UIServiceTable = ::EngineUI;
using VideoServiceTable = ::EngineVideo;
using GameModuleContract = ::GameModuleApi;
using GameModuleEntryFn = ::EngineGameModuleGetApiFn;

// POD geometry, draw, render, audio, video, VFS, UI, and state handover types.
using ByteView = ::EngineByteView;
using StrView = ::EngineStrView;
using ScissorRect = ::EngineScissorRect;
using ActionState = ::EngineActionState;
using ColorRGBA = ::EngineColor;
using Float2 = ::EngineVec2;
using Float3 = ::EngineVec3;
using Quat4 = ::EngineQuat;
using Point2D = ::EnginePoint2D;
using Quad2D = ::EngineQuad;
using Triangle2D = ::EngineTriangle2D;
using Label2D = ::EngineLabel2D;
using HudCounter = ::EngineCounter;
using DrawList2D = ::EngineDrawList;
using FrameHUD = ::EngineFrameHud;
using GameInput = ::EngineGameInput;
using MeshVertex = ::EngineVertex;
using MeshDraw = ::EngineMesh;
using RetainedMeshDraw = ::EngineRetainedMeshDraw;
using SpriteDraw = ::EngineSprite;
using DrawMeta = ::EngineDrawMeta;
using TextureUpload = ::EngineTexture;
using TextureFormat = ::EngineTextureFormat;
using CameraView = ::EngineCamera;
using WorldCamera = ::EngineWorldCamera;
using ProjectionKind = ::EngineProjectionKind;
using MaterialHandle = ::EngineMaterialHandle;
using MaterialDesc = ::EngineMaterialDesc;
using MaterialAlphaMode = ::EngineMaterialAlphaMode;
using SceneEnvironment = ::EngineEnvironment;
using SoundCue = ::EngineSound;
using AudioSynthFn = ::EngineAudioSynthFn;
using VideoFrame = ::EngineVideoFrame;
using RumblePulse = ::EngineRumble;
using UiTextDraw = ::EngineUiTextDraw;
using UIValue = ::EngineUIValue;
using UIValueKind = ::EngineUIValueKind;
using FileStat = ::EngineFileInfo;
using MemoryStats = ::EngineMemoryTelemetry;
using StateView = ::EngineStateView;
using StateWriter = ::EngineStateWriter;
using StateWriteFn = ::EngineStateWriteFn;
using EventSubscription = ::EngineEventSubHandle;
using PodEventFn = ::EnginePodEventFn;
using SimSystemFn = ::EngineSimSystemFn;

// Version and module flags.
inline constexpr std::uint32_t kContractABIVersion = ENGINE_CONTRACT_ABI_VERSION;
inline constexpr std::uint32_t kModuleFlagNone = ENGINE_GAME_MODULE_FLAG_NONE;
inline constexpr std::uint32_t kModuleFlagHotReloadable = ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE;
inline constexpr std::uint32_t kModuleFlagStateHandover = ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER;
inline constexpr std::uint32_t kModuleFlagRenderExtract = ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT;
inline constexpr std::uint32_t kModuleFlagDocumentUi = ENGINE_GAME_MODULE_FLAG_DOCUMENT_UI;
inline constexpr std::uint32_t kModuleFlagWestMenu = ENGINE_GAME_MODULE_FLAG_WEST_MENU;

// Host service capability bits.
inline constexpr std::uint32_t kServiceCapNone = ENGINE_SERVICE_CAP_NONE;
inline constexpr std::uint32_t kServiceCapLogging = ENGINE_SERVICE_CAP_LOGGING;
inline constexpr std::uint32_t kServiceCapArenaTlsf = ENGINE_SERVICE_CAP_ARENA_TLSF;
inline constexpr std::uint32_t kServiceCapPodEvents = ENGINE_SERVICE_CAP_POD_EVENTS;
inline constexpr std::uint32_t kServiceCapStateHandover = ENGINE_SERVICE_CAP_STATE_HANDOVER;
inline constexpr std::uint32_t kServiceCapInstanceStorage = ENGINE_SERVICE_CAP_INSTANCE_STORAGE;
inline constexpr std::uint32_t kServiceCapInput = ENGINE_SERVICE_CAP_INPUT;
inline constexpr std::uint32_t kServiceCapDraw2D = ENGINE_SERVICE_CAP_DRAW_2D;
inline constexpr std::uint32_t kServiceCapSystemRegistration = ENGINE_SERVICE_CAP_SYSTEM_REGISTRATION;
inline constexpr std::uint32_t kServiceCapFrameHUD = ENGINE_SERVICE_CAP_FRAME_HUD;
inline constexpr std::uint32_t kServiceCapRender = ENGINE_SERVICE_CAP_RENDER;
inline constexpr std::uint32_t kServiceCapAudio = ENGINE_SERVICE_CAP_AUDIO;
inline constexpr std::uint32_t kServiceCapPackVFS = ENGINE_SERVICE_CAP_PACK_VFS;
inline constexpr std::uint32_t kServiceCapProfileSaves = ENGINE_SERVICE_CAP_PROFILE_SAVES;
inline constexpr std::uint32_t kServiceCapVFS = ENGINE_SERVICE_CAP_VFS;
inline constexpr std::uint32_t kServiceCapUI = ENGINE_SERVICE_CAP_UI;
inline constexpr std::uint32_t kServiceCapVideo = ENGINE_SERVICE_CAP_VIDEO;
inline constexpr std::uint32_t kServiceCapPreciseGeometry = ENGINE_SERVICE_CAP_PRECISE_GEOMETRY;
inline constexpr std::uint32_t kServiceCapPreviewReframing = ENGINE_SERVICE_CAP_PREVIEW_REFRAMING;
inline constexpr std::uint32_t kServiceCapWeatherMotion = ENGINE_SERVICE_CAP_WEATHER_MOTION;

// Simulation phases for register_system.
inline constexpr std::uint8_t kSimPhasePreSim = ENGINE_SIM_PHASE_PRE_SIM;
inline constexpr std::uint8_t kSimPhaseInput = ENGINE_SIM_PHASE_INPUT;
inline constexpr std::uint8_t kSimPhaseSim = ENGINE_SIM_PHASE_SIM;
inline constexpr std::uint8_t kSimPhaseRules = ENGINE_SIM_PHASE_RULES;
inline constexpr std::uint8_t kSimPhasePhysics = ENGINE_SIM_PHASE_PHYSICS;
inline constexpr std::uint8_t kSimPhasePostSim = ENGINE_SIM_PHASE_POST_SIM;
inline constexpr std::uint8_t kSimPhaseRenderPrep = ENGINE_SIM_PHASE_RENDER_PREP;

// Structured logging channels and levels.
inline constexpr std::uint8_t kLogChannelEngine = ENGINE_LOG_CHANNEL_ENGINE;
inline constexpr std::uint8_t kLogChannelRHI = ENGINE_LOG_CHANNEL_RHI;
inline constexpr std::uint8_t kLogChannelAudio = ENGINE_LOG_CHANNEL_AUDIO;
inline constexpr std::uint8_t kLogChannelVFS = ENGINE_LOG_CHANNEL_VFS;
inline constexpr std::uint8_t kLogChannelMods = ENGINE_LOG_CHANNEL_MODS;
inline constexpr std::uint8_t kLogChannelGame = ENGINE_LOG_CHANNEL_GAME;
inline constexpr std::uint8_t kLogChannelField = ENGINE_LOG_CHANNEL_FIELD;
inline constexpr std::uint8_t kLogChannelBattle = ENGINE_LOG_CHANNEL_BATTLE;
inline constexpr std::uint8_t kLogChannelScenario = ENGINE_LOG_CHANNEL_SCENARIO;
inline constexpr std::uint8_t kLogChannelHotReload = ENGINE_LOG_CHANNEL_HOTRELOAD;

inline constexpr std::uint8_t kLogLevelTrace = ENGINE_LOG_LEVEL_TRACE;
inline constexpr std::uint8_t kLogLevelDebug = ENGINE_LOG_LEVEL_DEBUG;
inline constexpr std::uint8_t kLogLevelInfo = ENGINE_LOG_LEVEL_INFO;
inline constexpr std::uint8_t kLogLevelWarn = ENGINE_LOG_LEVEL_WARN;
inline constexpr std::uint8_t kLogLevelError = ENGINE_LOG_LEVEL_ERROR;
inline constexpr std::uint8_t kLogLevelOff = ENGINE_LOG_LEVEL_OFF;

// Logical input bitmask constants.
inline constexpr std::uint32_t kInputNone = ENGINE_INPUT_NONE;
inline constexpr std::uint32_t kInputUp = ENGINE_INPUT_UP;
inline constexpr std::uint32_t kInputDown = ENGINE_INPUT_DOWN;
inline constexpr std::uint32_t kInputLeft = ENGINE_INPUT_LEFT;
inline constexpr std::uint32_t kInputRight = ENGINE_INPUT_RIGHT;
inline constexpr std::uint32_t kInputConfirm = ENGINE_INPUT_CONFIRM;
inline constexpr std::uint32_t kInputCancel = ENGINE_INPUT_CANCEL;
inline constexpr std::uint32_t kInputMenu = ENGINE_INPUT_MENU;
inline constexpr std::uint32_t kInputDash = ENGINE_INPUT_DASH;
inline constexpr std::uint32_t kInputPartyMenu = ENGINE_INPUT_PARTY_MENU;
inline constexpr std::uint32_t kInputAuxWest = ENGINE_INPUT_AUX_WEST;
inline constexpr std::uint32_t kInputAuxNorth = ENGINE_INPUT_AUX_NORTH;
inline constexpr std::uint32_t kInputSave = ENGINE_INPUT_SAVE;
inline constexpr std::uint32_t kInputLoad = ENGINE_INPUT_LOAD;
inline constexpr std::uint32_t kInputRewind = ENGINE_INPUT_REWIND;
inline constexpr std::uint32_t kInputReload = ENGINE_INPUT_RELOAD;
inline constexpr std::uint32_t kInputNext = ENGINE_INPUT_NEXT;
inline constexpr std::uint32_t kInputPrevious = ENGINE_INPUT_PREVIOUS;
inline constexpr std::uint32_t kInputAction = ENGINE_INPUT_ACTION;
inline constexpr std::uint32_t kInputLeader = ENGINE_INPUT_LEADER;
inline constexpr std::uint32_t kInputLeftTrigger = ENGINE_INPUT_LEFT_TRIGGER;
inline constexpr std::uint32_t kInputRightTrigger = ENGINE_INPUT_RIGHT_TRIGGER;
inline constexpr std::uint32_t kInputSelect = ENGINE_INPUT_SELECT;
inline constexpr std::uint32_t kInputLeftStick = ENGINE_INPUT_LEFT_STICK;
inline constexpr std::uint32_t kInputRightStick = ENGINE_INPUT_RIGHT_STICK;

// Blend, tonemap, reverb, and UI value constants.
inline constexpr std::uint8_t kBlendAlpha = static_cast<std::uint8_t>(ENGINE_BLEND_ALPHA);
inline constexpr std::uint8_t kBlendAdditive = static_cast<std::uint8_t>(ENGINE_BLEND_ADDITIVE);
inline constexpr std::uint8_t kBlendSubtractive = static_cast<std::uint8_t>(ENGINE_BLEND_SUBTRACTIVE);
inline constexpr std::uint8_t kBlendQuarterAdditive = static_cast<std::uint8_t>(ENGINE_BLEND_QUARTER_ADDITIVE);

inline constexpr std::uint8_t kTonemapOriginal = static_cast<std::uint8_t>(ENGINE_TONEMAP_ORIGINAL);
inline constexpr std::uint8_t kTonemapPbrNeutral = static_cast<std::uint8_t>(ENGINE_TONEMAP_PBR_NEUTRAL);
inline constexpr std::uint8_t kTonemapAgx = static_cast<std::uint8_t>(ENGINE_TONEMAP_AGX);
inline constexpr std::uint8_t kTonemapAces = static_cast<std::uint8_t>(ENGINE_TONEMAP_ACES);

inline constexpr std::uint8_t kReverbHardware = static_cast<std::uint8_t>(ENGINE_REVERB_HARDWARE);
inline constexpr std::uint8_t kReverbStudio = static_cast<std::uint8_t>(ENGINE_REVERB_STUDIO);

inline constexpr std::uint8_t kTextureFormatRGBA8 = static_cast<std::uint8_t>(ENGINE_TEXTURE_FORMAT_RGBA8);
inline constexpr std::uint8_t kTextureFormatR8Indexed = static_cast<std::uint8_t>(ENGINE_TEXTURE_FORMAT_R8_INDEXED);
inline constexpr std::uint8_t kTextureFormatR8Indexed16 = ENGINE_TEXTURE_FORMAT_R8_INDEXED16;

enum class PresentationPhase : std::uint8_t {
    Overworld = ENGINE_PRESENTATION_OVERWORLD,
    Field = ENGINE_PRESENTATION_FIELD,
    Battle = ENGINE_PRESENTATION_BATTLE,
    Casting = ENGINE_PRESENTATION_CASTING,
    Camp = ENGINE_PRESENTATION_CAMP,
    Menu = ENGINE_PRESENTATION_MENU,
    Cutscene = ENGINE_PRESENTATION_CUTSCENE,
    Shop = ENGINE_PRESENTATION_SHOP,
    Fishing = ENGINE_PRESENTATION_FISHING,
    DualPageMenu = ENGINE_PRESENTATION_DUAL_PAGE_MENU,
    Substate = ENGINE_PRESENTATION_SUBSTATE,
};

enum class RenderClass : std::uint8_t {
    Unclassified = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_UNCLASSIFIED),
    Terrain = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_TERRAIN),
    RaisedProp = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_RAISED_PROP),
    Actor = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_ACTOR),
    Effect = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_EFFECT),
    Water = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_WATER),
    UI = static_cast<std::uint8_t>(ENGINE_RENDER_CLASS_UI),
};

inline constexpr std::uint8_t kDrawMetaFlagNone = static_cast<std::uint8_t>(ENGINE_DRAW_META_FLAG_NONE);
inline constexpr std::uint8_t kDrawMetaFlagNoBloom = static_cast<std::uint8_t>(ENGINE_DRAW_META_FLAG_NO_BLOOM);
inline constexpr std::uint8_t kDrawMetaFlagGrounded = static_cast<std::uint8_t>(ENGINE_DRAW_META_FLAG_GROUNDED);
inline constexpr std::uint8_t kDrawMetaFlagOccluder = static_cast<std::uint8_t>(ENGINE_DRAW_META_FLAG_OCCLUDER);
inline constexpr std::uint8_t kDrawMetaFlagScreenSupport = ENGINE_DRAW_META_FLAG_SCREEN_SUPPORT;
inline constexpr std::uint8_t kDrawMetaFlagShadowReceiver = ENGINE_DRAW_META_FLAG_SHADOW_RECEIVER;
inline constexpr std::uint8_t kDrawMetaFlagPainterDepth = ENGINE_DRAW_META_FLAG_PAINTER_DEPTH;
inline constexpr std::uint8_t kDrawMetaFlagWidescreenStaged =
    static_cast<std::uint8_t>(ENGINE_DRAW_META_FLAG_WIDESCREEN_STAGED);

// Screen actors reserve the low two bits for battle side. Zero in the upper bits means no pivot.
inline constexpr std::uint16_t kDrawSideMask = 3u;
inline constexpr unsigned kSupportShift = 2u;
inline constexpr float kSupportScale = 16382.0f;

constexpr void SetScreenSupportX(DrawMeta& meta, float x) noexcept {
    if (!(x >= 0.0f && x <= 1.0f)) return;
    const auto column = static_cast<unsigned>(x * kSupportScale + 0.5f) + 1u;
    meta.reserved = static_cast<std::uint16_t>((column << kSupportShift) | (meta.reserved & kDrawSideMask));
}

[[nodiscard]] constexpr float ScreenSupportX(const DrawMeta& meta) noexcept {
    return (static_cast<float>(meta.reserved >> kSupportShift) - 1.0f) / kSupportScale;
}

inline constexpr std::uint8_t kUIBool = static_cast<std::uint8_t>(ENGINE_UI_BOOL);
inline constexpr std::uint8_t kUIInt = static_cast<std::uint8_t>(ENGINE_UI_INT);
inline constexpr std::uint8_t kUIFloat = static_cast<std::uint8_t>(ENGINE_UI_FLOAT);
inline constexpr std::uint8_t kUIText = static_cast<std::uint8_t>(ENGINE_UI_TEXT);

inline constexpr std::uint32_t kUiTextFlagNone = ENGINE_UI_TEXT_FLAG_NONE;
inline constexpr std::uint32_t kUiTextFlagShadow = ENGINE_UI_TEXT_FLAG_SHADOW;
inline constexpr std::uint32_t kUiTextFlagBold = ENGINE_UI_TEXT_FLAG_BOLD;
inline constexpr std::uint32_t kUiTextFlagMonospace = ENGINE_UI_TEXT_FLAG_MONOSPACE;
inline constexpr std::uint32_t kUiTextFlagWrap = ENGINE_UI_TEXT_FLAG_WRAP;
inline constexpr std::uint32_t kUiTextFlagClip = ENGINE_UI_TEXT_FLAG_CLIP;

inline constexpr float kDefaultNotifyTtlSec = 3.0f;

// Capability queries over the flat C11 contract.
[[nodiscard]] inline bool ValidateServicesABI(const HostServiceTable* services) noexcept {
    return engine_validate_services_abi(services);
}

[[nodiscard]] inline bool SupportsPlay(const HostServiceTable* services) noexcept {
    return engine_supports_play(services);
}

[[nodiscard]] inline bool SupportsSystemRegistration(const HostServiceTable* services) noexcept {
    return engine_supports_system_registration(services);
}

[[nodiscard]] inline bool SupportsFrameHUD(const HostServiceTable* services) noexcept {
    return engine_supports_frame_hud(services);
}

[[nodiscard]] inline bool SupportsRender(const HostServiceTable* services) noexcept {
    return engine_supports_render(services);
}

[[nodiscard]] inline bool SupportsDrawMeta(const HostServiceTable* services) noexcept {
    return engine_supports_draw_meta(services);
}

[[nodiscard]] inline bool SupportsWorldCamera(const HostServiceTable* services) noexcept {
    const auto* r = SupportsRender(services) ? services->render : nullptr;
    return r && r->struct_size >= offsetof(RenderServiceTable, set_world_camera) + sizeof(r->set_world_camera) &&
           r->set_world_camera;
}

[[nodiscard]] inline bool SupportsMaterials(const HostServiceTable* services) noexcept {
    const auto* r = SupportsRender(services) ? services->render : nullptr;
    return r && r->struct_size >= offsetof(RenderServiceTable, destroy_material) + sizeof(r->destroy_material) &&
           r->create_material && r->destroy_material;
}

[[nodiscard]] inline bool SupportsAudio(const HostServiceTable* services) noexcept {
    return engine_supports_audio(services);
}

[[nodiscard]] inline bool SupportsVFS(const HostServiceTable* services) noexcept {
    return engine_supports_vfs(services);
}
[[nodiscard]] inline bool SupportsVfsReadRange(const HostServiceTable* services) noexcept {
    return engine_supports_vfs_read_range(services);
}
[[nodiscard]] inline bool SupportsProfileSaves(const HostServiceTable* services) noexcept {
    return engine_supports_profile_saves(services);
}

[[nodiscard]] inline bool SupportsUI(const HostServiceTable* services) noexcept {
    return engine_supports_ui(services);
}

[[nodiscard]] inline bool SupportsUiDrawText(const HostServiceTable* services) noexcept {
    return engine_supports_ui_draw_text(services);
}

[[nodiscard]] inline const char* ActiveLocale(const HostServiceTable* services) noexcept {
    return engine_active_locale(services);
}

[[nodiscard]] inline bool SupportsVideo(const HostServiceTable* services) noexcept {
    return engine_supports_video(services);
}

[[nodiscard]] inline bool ValidateGameModuleABI(const GameModuleContract* module_api) noexcept {
    return engine_validate_game_module_abi(module_api);
}

[[nodiscard]] constexpr bool ModuleUsesDocumentUi(const GameModuleContract* module_api) noexcept {
    return module_api != nullptr && (module_api->flags & kModuleFlagDocumentUi) != 0u;
}

[[nodiscard]] inline bool ModuleSupportsReloadMods(const GameModuleContract* module_api) noexcept {
    return engine_module_supports_reload_mods(module_api);
}

[[nodiscard]] inline bool ModuleSupportsQueryDomainJson(const GameModuleContract* module_api) noexcept {
    return engine_module_supports_query_domain_json(module_api);
}

[[nodiscard]] inline bool ModuleSupportsExecDevCommand(const GameModuleContract* module_api) noexcept {
    return engine_module_supports_exec_dev_command(module_api);
}

[[nodiscard]] inline double ModuleNativeTickHz(const GameModuleContract* module_api,
                                               const HostServiceTable* services) noexcept {
    return engine_module_native_tick_hz(module_api, services);
}

// Zero-overhead segregated C++23 view over the flat C11 HostServiceTable.
struct HostServices {
    const HostServiceTable* raw = nullptr;

    explicit constexpr HostServices(const HostServiceTable* services = nullptr) noexcept : raw(services) {}

    [[nodiscard]] bool Valid() const noexcept { return ValidateServicesABI(raw); }

    struct Memory {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] void* HeapAlloc(std::size_t size, std::size_t align) const noexcept {
            return raw && raw->heap_alloc ? raw->heap_alloc(size, align) : nullptr;
        }
        void HeapFree(void* ptr) const noexcept {
            if (raw && raw->heap_free) raw->heap_free(ptr);
        }
        [[nodiscard]] void* FrameAlloc(std::size_t size, std::size_t align) const noexcept {
            return raw && raw->frame_alloc ? raw->frame_alloc(raw->host, size, align) : nullptr;
        }
        [[nodiscard]] void* SceneAlloc(std::size_t size, std::size_t align) const noexcept {
            return raw && raw->scene_alloc ? raw->scene_alloc(raw->host, size, align) : nullptr;
        }
        void SceneReset(const char* scene_name, bool decommit_excess) const noexcept {
            if (raw && raw->scene_reset) raw->scene_reset(raw->host, scene_name, decommit_excess);
        }
        [[nodiscard]] void* TlsfAlloc(std::size_t size, std::size_t align) const noexcept {
            return raw && raw->tlsf_alloc ? raw->tlsf_alloc(raw->host, size, align) : nullptr;
        }
        void TlsfFree(void* ptr) const noexcept {
            if (raw && raw->tlsf_free) raw->tlsf_free(raw->host, ptr);
        }
        [[nodiscard]] bool Telemetry(MemoryStats* out) const noexcept {
            return raw && raw->memory_telemetry && raw->memory_telemetry(raw->host, out);
        }
    };

    struct Log {
        const HostServiceTable* raw = nullptr;

        void Write(std::uint8_t channel, std::uint8_t level, const char* file, std::uint32_t line,
                   const char* msg) const noexcept {
            if (raw && raw->log_write) raw->log_write(channel, level, file, line, msg);
        }
        [[nodiscard]] bool ShouldEmit(std::uint8_t channel, std::uint8_t level) const noexcept {
            return raw && raw->log_should_emit && raw->log_should_emit(channel, level);
        }
    };

    struct Events {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Emit(std::uint64_t type_id, const void* payload, std::size_t size) const noexcept {
            return raw && raw->emit_event && raw->emit_event(raw->host, type_id, payload, size);
        }
        [[nodiscard]] bool Trigger(std::uint64_t type_id, const void* payload, std::size_t size) const noexcept {
            return raw && raw->trigger_event && raw->trigger_event(raw->host, type_id, payload, size);
        }
        [[nodiscard]] EventSubscription Subscribe(std::uint64_t type_id, PodEventFn fn,
                                                  void* user_data) const noexcept {
            return raw && raw->subscribe_event ? raw->subscribe_event(raw->host, type_id, fn, user_data) : 0u;
        }
        void Unsubscribe(EventSubscription handle) const noexcept {
            if (raw && raw->unsubscribe_event) raw->unsubscribe_event(raw->host, handle);
        }
    };

    struct Runtime {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] std::uint64_t FrameIndex() const noexcept {
            return raw && raw->frame_index ? raw->frame_index(raw->host) : 0u;
        }
        [[nodiscard]] std::uint64_t RngNextU64(std::uint64_t stream_id) const noexcept {
            return raw && raw->rng_next_u64 ? raw->rng_next_u64(raw->host, stream_id) : 0u;
        }
        [[nodiscard]] void* InstanceStorage(std::size_t size, std::size_t alignment) const noexcept {
            return SupportsPlay(raw) ? raw->instance_storage(raw->host, size, alignment) : nullptr;
        }
        [[nodiscard]] bool RegisterSystem(std::uint8_t phase, const char* system_id, SimSystemFn fn, void* user_data,
                                          std::int32_t priority) const noexcept {
            return SupportsSystemRegistration(raw) &&
                   raw->register_system(raw->host, phase, system_id, fn, user_data, priority);
        }
        [[nodiscard]] const char* ActiveLocale() const noexcept { return contract::ActiveLocale(raw); }
    };

    struct Presentation {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool ReadInput(GameInput* out) const noexcept {
            return SupportsPlay(raw) && raw->read_input(raw->host, out);
        }
        [[nodiscard]] bool Draw2D(const DrawList2D* frame) const noexcept {
            return SupportsPlay(raw) && raw->draw_2d(raw->host, frame);
        }
        [[nodiscard]] bool SubmitHUD(const FrameHUD* hud) const noexcept {
            return SupportsFrameHUD(raw) && raw->submit_hud(raw->host, hud);
        }
    };

    struct Render {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return SupportsRender(raw); }
        [[nodiscard]] bool UploadTexture(const TextureUpload& texture) const noexcept {
            return Available() && raw->render->upload_texture && raw->render->upload_texture(raw->host, &texture);
        }
        [[nodiscard]] bool SetPalette(std::uint64_t palette_id, const std::uint32_t* rgba8,
                                      std::size_t count) const noexcept {
            return Available() && raw->render->set_palette &&
                   raw->render->set_palette(raw->host, palette_id, rgba8, count);
        }
        [[nodiscard]] bool SetCamera(const CameraView& camera) const noexcept {
            return Available() && raw->render->set_camera && raw->render->set_camera(raw->host, &camera);
        }
        [[nodiscard]] bool SetEnvironment(const SceneEnvironment& env) const noexcept {
            return Available() && raw->render->set_environment && raw->render->set_environment(raw->host, &env);
        }
        [[nodiscard]] bool DrawMeshes(const MeshDraw* meshes, std::size_t count) const noexcept {
            return Available() && raw->render->draw_meshes && raw->render->draw_meshes(raw->host, meshes, count);
        }
        [[nodiscard]] bool DrawSprites(const SpriteDraw* sprites, std::size_t count) const noexcept {
            return Available() && raw->render->draw_sprites && raw->render->draw_sprites(raw->host, sprites, count);
        }
        [[nodiscard]] std::uint64_t CreateMesh(const MeshDraw& mesh) const noexcept {
            if (!Available()) return 0u;
            const auto need = offsetof(RenderServiceTable, create_mesh) + sizeof(raw->render->create_mesh);
            if (raw->render->struct_size < need || !raw->render->create_mesh) return 0u;
            return raw->render->create_mesh(raw->host, &mesh);
        }
        void DestroyMesh(std::uint64_t mesh_handle) const noexcept {
            if (!Available()) return;
            const auto need = offsetof(RenderServiceTable, destroy_mesh) + sizeof(raw->render->destroy_mesh);
            if (raw->render->struct_size < need || !raw->render->destroy_mesh) return;
            raw->render->destroy_mesh(raw->host, mesh_handle);
        }
        [[nodiscard]] bool DrawRetainedMeshes(const RetainedMeshDraw* draws, std::size_t count) const noexcept {
            if (!Available()) return false;
            const auto need =
                offsetof(RenderServiceTable, draw_retained_meshes) + sizeof(raw->render->draw_retained_meshes);
            return raw->render->struct_size >= need && raw->render->draw_retained_meshes &&
                   raw->render->draw_retained_meshes(raw->host, draws, count);
        }
        [[nodiscard]] bool CaptureBackdrop(std::uint64_t target_texture_id) const noexcept {
            if (!Available()) return false;
            const auto need = offsetof(RenderServiceTable, capture_backdrop) + sizeof(raw->render->capture_backdrop);
            return raw->render->struct_size >= need && raw->render->capture_backdrop &&
                   raw->render->capture_backdrop(raw->host, target_texture_id);
        }
        [[nodiscard]] bool SupportsDrawMeta() const noexcept { return contract::SupportsDrawMeta(raw); }
        [[nodiscard]] bool SubmitDrawMeta(const DrawMeta* items, std::size_t count) const noexcept {
            return contract::SupportsDrawMeta(raw) && raw->render->submit_draw_meta(raw->host, items, count);
        }
    };

    struct Audio {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return SupportsAudio(raw); }
        [[nodiscard]] bool LoadBank(std::uint64_t bank_id, const std::uint8_t* data, std::size_t size) const noexcept {
            return Available() && raw->audio->load_bank && raw->audio->load_bank(raw->host, bank_id, data, size);
        }
        [[nodiscard]] bool PlayMusic(std::uint64_t track_id, float gain = 1.0f, bool loop = true) const noexcept {
            return Available() && raw->audio->play_music && raw->audio->play_music(raw->host, track_id, gain, loop);
        }
        [[nodiscard]] bool StopMusic(std::uint32_t fade_ms = 0u) const noexcept {
            return Available() && raw->audio->stop_music && raw->audio->stop_music(raw->host, fade_ms);
        }
        [[nodiscard]] bool PlaySound(const SoundCue& sound) const noexcept {
            return Available() && raw->audio->play_sound && raw->audio->play_sound(raw->host, &sound);
        }
        [[nodiscard]] bool PlayVoice(std::uint64_t stream_id, float gain = 1.0f) const noexcept {
            return Available() && raw->audio->play_voice && raw->audio->play_voice(raw->host, stream_id, gain);
        }
        [[nodiscard]] bool SetReverb(std::uint8_t mode, std::uint32_t preset = 0u) const noexcept {
            return Available() && raw->audio->set_reverb && raw->audio->set_reverb(raw->host, mode, preset);
        }
        [[nodiscard]] bool SetVolume(float master, float music, float sfx, bool mono) const noexcept {
            return Available() && raw->audio->set_volume && raw->audio->set_volume(raw->host, master, music, sfx, mono);
        }
        [[nodiscard]] bool SubmitPCM(const std::int16_t* stereo, std::size_t frame_count,
                                     std::uint32_t sample_rate) const noexcept {
            return Available() && raw->audio->submit_pcm &&
                   raw->audio->submit_pcm(raw->host, stereo, frame_count, sample_rate);
        }
        [[nodiscard]] bool SetVoiceParams(std::uint64_t voice_id, float gain, float pitch, float pan,
                                          const Float3* position = nullptr, bool spatial = false) const noexcept {
            if (!Available()) return false;
            const auto need = offsetof(AudioServiceTable, set_voice_params) + sizeof(raw->audio->set_voice_params);
            return raw->audio->struct_size >= need && raw->audio->set_voice_params &&
                   raw->audio->set_voice_params(raw->host, voice_id, gain, pitch, pan, position, spatial);
        }
        [[nodiscard]] bool AttachSynth(const char* name, AudioSynthFn fn, void* user_data) const noexcept {
            if (!Available()) return false;
            const auto need = offsetof(AudioServiceTable, attach_synth) + sizeof(raw->audio->attach_synth);
            return raw->audio->struct_size >= need && raw->audio->attach_synth &&
                   raw->audio->attach_synth(raw->host, name, fn, user_data);
        }
    };

    struct VFS {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return SupportsVFS(raw); }
        [[nodiscard]] bool StatFile(const char* path, FileStat* out) const noexcept {
            return Available() && raw->vfs->stat_file && raw->vfs->stat_file(raw->host, path, out);
        }
        [[nodiscard]] bool ReadFile(const char* path, std::uint8_t* out, std::size_t capacity,
                                    std::size_t* out_size) const noexcept {
            return Available() && raw->vfs->read_file && raw->vfs->read_file(raw->host, path, out, capacity, out_size);
        }
        [[nodiscard]] bool ReadRange(const char* path, std::uint64_t offset, std::uint8_t* out, std::size_t capacity,
                                     std::size_t* out_size) const noexcept {
            return SupportsVfsReadRange(raw) && raw->vfs->read_range(raw->host, path, offset, out, capacity, out_size);
        }
        [[nodiscard]] bool PrefetchFile(const char* path) const noexcept {
            return Available() && raw->vfs->prefetch_file && raw->vfs->prefetch_file(raw->host, path);
        }
        [[nodiscard]] bool GetContent(std::uint64_t* out_schema, const void** out_data) const noexcept {
            return Available() && raw->vfs->get_content && raw->vfs->get_content(raw->host, out_schema, out_data);
        }
    };

    struct UI {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return SupportsUI(raw); }
        [[nodiscard]] bool ShowScreen(const char* screen_id) const noexcept {
            return Available() && raw->ui->show_screen && raw->ui->show_screen(raw->host, screen_id);
        }
        [[nodiscard]] bool HideScreen(const char* screen_id) const noexcept {
            return Available() && raw->ui->hide_screen && raw->ui->hide_screen(raw->host, screen_id);
        }
        [[nodiscard]] bool SetValue(const char* key, const UIValue& value) const noexcept {
            return Available() && raw->ui->set_value && raw->ui->set_value(raw->host, key, &value);
        }
        [[nodiscard]] bool Notify(std::uint8_t severity, const char* title, const char* body,
                                  float ttl_sec = kDefaultNotifyTtlSec) const noexcept {
            return Available() && raw->ui->notify && raw->ui->notify(raw->host, severity, title, body, ttl_sec);
        }
        [[nodiscard]] bool Rumble(const RumblePulse& pulse) const noexcept {
            return Available() && raw->ui->rumble && raw->ui->rumble(raw->host, &pulse);
        }
        [[nodiscard]] bool SupportsDrawText() const noexcept { return contract::SupportsUiDrawText(raw); }
        [[nodiscard]] bool DrawText(const UiTextDraw& desc) const noexcept {
            return contract::SupportsUiDrawText(raw) && raw->ui->draw_text(raw->host, &desc);
        }
    };

    struct Video {
        const HostServiceTable* raw = nullptr;

        [[nodiscard]] bool Available() const noexcept { return SupportsVideo(raw); }
        [[nodiscard]] std::uint64_t Open(StrView path) const noexcept {
            return Available() && raw->video->open ? raw->video->open(raw->host, path) : 0u;
        }
        [[nodiscard]] bool ReadFrame(std::uint64_t stream_handle, VideoFrame* out_frame) const noexcept {
            return Available() && raw->video->read_frame && raw->video->read_frame(raw->host, stream_handle, out_frame);
        }
        void Close(std::uint64_t stream_handle) const noexcept {
            if (Available() && raw->video->close) raw->video->close(raw->host, stream_handle);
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
    [[nodiscard]] constexpr struct Video Video() const noexcept { return {raw}; }
};

} // namespace contract
