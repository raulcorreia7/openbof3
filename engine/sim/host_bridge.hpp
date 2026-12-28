#pragma once

// The host owns the bridge in SimRuntime across module reloads.
// Any game module (shared or static) consumes InputSnapshot / an optional content package
// and emits RenderFrameOutput (2D quads + audio triggers + status HUD telemetry).

#include <engine/core/math/vector.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <contract/game_module.hpp>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::cstr;
using core::f32;
using core::f64;
using core::i16;
using core::i32;
using core::i64;
using core::Opt;
using core::RuntimePerfConfig;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

enum HostInputBits : u32 {
    HostInputNone = contract::kInputNone,
    HostInputUp = contract::kInputUp,
    HostInputDown = contract::kInputDown,
    HostInputLeft = contract::kInputLeft,
    HostInputRight = contract::kInputRight,
    HostInputConfirm = contract::kInputConfirm,
    HostInputCancel = contract::kInputCancel,
    HostInputMenu = contract::kInputMenu,
    HostInputAuxWest = contract::kInputAuxWest,
    HostInputAuxNorth = contract::kInputAuxNorth,
    HostInputSave = contract::kInputSave,
    HostInputLoad = contract::kInputLoad,
    HostInputRewind = contract::kInputRewind,
    HostInputReload = contract::kInputReload,
    HostInputNext = contract::kInputNext,
    HostInputPrevious = contract::kInputPrevious,
    HostInputAction = contract::kInputAction,
    HostInputLeader = contract::kInputLeader,
    HostInputLeftTrigger = contract::kInputLeftTrigger,
    HostInputRightTrigger = contract::kInputRightTrigger,
    HostInputSelect = contract::kInputSelect,
    HostInputLeftStick = contract::kInputLeftStick,
    HostInputRightStick = contract::kInputRightStick,
};

struct InputSnapshot {
    u32 held_mask = HostInputNone;
    u32 pressed_mask = HostInputNone;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    f32 trigger_l = 0.0f;
    f32 trigger_r = 0.0f;
    u32 released_mask = HostInputNone;
    u32 repeated_mask = HostInputNone;
    std::vector<contract::ActionState> actions{};
    u8 input_glyph_family = 0u;
};

// Lock-free atomic late-latch input buffer preserving short taps, repeats, analog sticks, and triggers
// across decoupled presentation / simulation cadences.
class LateInputLatch {
public:
    void Publish(u32 held_mask, u32 pressed_mask, f32 move_x = 0.0f, f32 move_y = 0.0f, u32 repeated_mask = 0u,
                 f32 look_x = 0.0f, f32 look_y = 0.0f, f32 trigger_l = 0.0f, f32 trigger_r = 0.0f) noexcept {
        m_held.store(held_mask, std::memory_order_release);
        m_move_x.store(move_x, std::memory_order_release);
        m_move_y.store(move_y, std::memory_order_release);
        m_look_x.store(look_x, std::memory_order_release);
        m_look_y.store(look_y, std::memory_order_release);
        m_trigger_l.store(trigger_l, std::memory_order_release);
        m_trigger_r.store(trigger_r, std::memory_order_release);
        if (pressed_mask != 0u) {
            m_pressed_accum.fetch_or(pressed_mask, std::memory_order_acq_rel);
        }
        if (repeated_mask != 0u) {
            m_repeated_accum.fetch_or(repeated_mask, std::memory_order_acq_rel);
        }
    }

    [[nodiscard]] InputSnapshot Latch(bool enabled, InputSnapshot deterministic_fallback = {}) noexcept {
        if (!enabled) return deterministic_fallback;
        InputSnapshot snap{};
        snap.held_mask = m_held.load(std::memory_order_acquire);
        snap.pressed_mask = m_pressed_accum.exchange(0u, std::memory_order_acq_rel);
        snap.repeated_mask = m_repeated_accum.exchange(0u, std::memory_order_acq_rel);
        snap.move_x = m_move_x.load(std::memory_order_acquire);
        snap.move_y = m_move_y.load(std::memory_order_acquire);
        snap.look_x = m_look_x.load(std::memory_order_acquire);
        snap.look_y = m_look_y.load(std::memory_order_acquire);
        snap.trigger_l = m_trigger_l.load(std::memory_order_acquire);
        snap.trigger_r = m_trigger_r.load(std::memory_order_acquire);
        return snap;
    }

    void clear() noexcept {
        m_held.store(0u, std::memory_order_release);
        m_pressed_accum.store(0u, std::memory_order_release);
        m_repeated_accum.store(0u, std::memory_order_release);
        m_move_x.store(0.0f, std::memory_order_release);
        m_move_y.store(0.0f, std::memory_order_release);
        m_look_x.store(0.0f, std::memory_order_release);
        m_look_y.store(0.0f, std::memory_order_release);
        m_trigger_l.store(0.0f, std::memory_order_release);
        m_trigger_r.store(0.0f, std::memory_order_release);
    }

private:
    std::atomic<u32> m_held{0u};
    std::atomic<u32> m_pressed_accum{0u};
    std::atomic<u32> m_repeated_accum{0u};
    std::atomic<f32> m_move_x{0.0f};
    std::atomic<f32> m_move_y{0.0f};
    std::atomic<f32> m_look_x{0.0f};
    std::atomic<f32> m_look_y{0.0f};
    std::atomic<f32> m_trigger_l{0.0f};
    std::atomic<f32> m_trigger_r{0.0f};
};

// Blend mode for 2D quads and triangles (maps PS1 ABR modes to native GPU blend pipelines).
enum class BlendMode : u8 {
    Alpha = 0,
    Additive = 1,
    Subtractive = 2,
    QuarterAdditive = 3,
};

// Axis-aligned 2D colored quad in normalized [0, 1] screen coordinates (top-left origin).
struct RenderQuad2D {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    f32 depth = 0.0f;
    u32 layer = 0u;
    BlendMode blend = BlendMode::Alpha;
};

struct RenderTriangle {
    Vec2 a, b, c;
    Vec4 rgba;
    u32 layer;
    u32 texture = 0;
    Vec2 uv_a{}, uv_b{}, uv_c{};
    BlendMode blend = BlendMode::Alpha;
    f32 z_a = 0.0f;
    f32 z_b = 0.0f;
    f32 z_c = 0.0f;
    bool has_vertex_colors = false;
    bool depth_test = false;
    bool depth_write = false;
    bool solid_flash = false;
    Vec4 rgba_b{};
    Vec4 rgba_c{};
};

struct RenderLabel {
    f32 x, y, height;
    Str text;
    Vec4 rgba;
    u32 layer;
};

struct RenderImage {
    f32 x, y, w, h;
    u32 width, height;
    std::vector<byte> rgba;
    u32 layer;
    ByteSpan view{}; // Optional immutable host asset, stable for the renderer lifetime.
};

struct AudioTrigger {
    u32 sound_id = 0u;
    f32 gain = 1.0f;
    Vec3 world_pos{0.0f};
    bool spatial = false;
};

struct AudioMixConfig {
    f32 master = 1.0f;
    f32 music = 1.0f;
    f32 sfx = 1.0f;
    bool mono = false;
    Vec3 listener_pos{0.0f};
    Vec3 listener_right{1.0f, 0.0f, 0.0f};
};

struct RumbleRequest {
    f32 low_frequency = 0.0f;
    f32 high_frequency = 0.0f;
    u32 duration_ms = 0u;
};

inline constexpr f32 kDefaultSceneNearPlane = 0.05f;
inline constexpr f32 kDefaultSceneFarPlane = 500.0f;
inline constexpr f32 kDefaultNoonHours = 12.0f;
inline constexpr f32 kDefaultNotificationTtlSec = 3.0f;

struct SceneCamera {
    Vec3 target{0.0f};
    Vec3 angles{0.0f};
    Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    f32 distance = 0.0f;
    f32 focal_length = 0.0f;
    f32 near_plane = kDefaultSceneNearPlane;
    f32 far_plane = kDefaultSceneFarPlane;
    u64 cut_epoch = 0u;
    bool allow_widescreen = true;
    bool active = false;
};

struct SceneVertex {
    Vec3 position{0.0f};
    Vec2 uv{0.0f};
    Vec4 color{1.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

struct SceneScissorRect {
    i32 x = 0;
    i32 y = 0;
    i32 w = 0;
    i32 h = 0;
    bool enabled = false;
};

struct SceneTexture {
    u64 id = 0u;
    u32 width = 0u;
    u32 height = 0u;
    std::vector<byte> rgba8;
    u64 revision = 0u;
    bool nearest = true;
    u8 format = contract::kTextureFormatRGBA8;
    u16 row_pitch_align = 0u;
};

struct SceneMesh {
    std::vector<SceneVertex> vertices;
    std::vector<u32> indices;
    u64 texture_id = 0u;
    u64 brightmap_id = 0u;
    u32 layer = 1u;
    BlendMode blend = BlendMode::Alpha;
    bool depth_test = true;
    bool depth_write = true;
    bool cutout = false;
    bool flash = false;
    u64 palette_id = 0u;
    u16 palette_row = 0u;
    u8 abr_mode = 0u;
    bool semi_transparent = false;
    SceneScissorRect scissor{};
};

struct RetainedMeshDrawCmd {
    u64 mesh_handle = 0u;
    std::array<f32, 16> transform{};
    u64 palette_id = 0u;
    u16 palette_row = 0u;
    u32 layer = 1u;
    bool flash = false;
};

struct SceneSprite {
    Vec3 position{0.0f};
    Vec2 size{1.0f};
    Vec2 pivot{0.5f, 1.0f};
    Vec2 uv_min{0.0f};
    Vec2 uv_max{1.0f};
    Vec4 color{1.0f};
    u64 texture_id = 0u;
    u64 brightmap_id = 0u;
    u32 layer = 2u;
    BlendMode blend = BlendMode::Alpha;
    bool world_space = true;
    bool mirror = false;
    bool depth_test = true;
    bool depth_write = false;
    bool flash = false;
    u64 palette_id = 0u;
    u16 palette_row = 0u;
    u8 abr_mode = 0u;
    bool semi_transparent = false;
    SceneScissorRect scissor{};
};

struct SceneEnvironment {
    Vec4 clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    Vec4 ambient_color{1.0f};
    Vec3 sun_direction{0.0f, -1.0f, 0.0f};
    Vec4 sun_color{1.0f};
    u8 weather_kind = 0u;
    f32 weather_intensity = 0.0f;
    f32 time_of_day = kDefaultNoonHours;
    u8 tonemap = 0u;
    bool interior = false;
    u8 widescreen_mode = 0u;
    bool hd_lighting = false;
};

struct AudioBankUpload {
    u64 bank_id = 0u;
    std::vector<byte> bytes;
};

struct AudioCommand {
    enum class Kind : u8 { PlayMusic, StopMusic, PlaySound, PlayVoice, SetReverb, SetVoiceParams };
    Kind kind = Kind::PlaySound;
    u64 id = 0u;
    f32 gain = 1.0f;
    f32 pitch = 1.0f;
    f32 pan = 0.0f;
    Vec3 position{0.0f};
    u32 param = 0u;
    u8 mode = 0u;
    bool loop = true;
    bool spatial = false;
};

struct AudioSynthRegistration {
    Str name;
    contract::AudioSynthFn fn = nullptr;
    void* user_data = nullptr;
};

struct UIBindingUpdate {
    enum class Kind : u8 { Bool, Int, Float, Text };
    Kind kind = Kind::Text;
    Str key;
    bool flag = false;
    i64 integer = 0;
    f64 number = 0.0;
    Str text;
};

struct UINotification {
    u8 severity = 0u;
    Str title;
    Str body;
    f32 ttl_sec = kDefaultNotificationTtlSec;
};

struct UIFrameCommands {
    std::vector<Str> show_screens;
    std::vector<Str> hide_screens;
    std::vector<UIBindingUpdate> bindings;
    std::vector<UINotification> notifications;
};

struct RenderFrameOutput {
    Span<const RenderImage> sprites{};
    u32 media_selection = 0;
    // A one-based catalog index, zero for silence, or empty for the startup score.
    Opt<u32> background_music{};
    bool stop_media = false;
    Vec4 clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<RenderQuad2D> quads;
    std::vector<RenderTriangle> triangles;
    std::vector<RenderLabel> labels;
    std::vector<RenderImage> images;
    SceneCamera camera{};
    SceneEnvironment environment{};
    std::vector<SceneMesh> world_meshes;
    std::vector<RetainedMeshDrawCmd> retained_mesh_draws;
    std::vector<u64> backdrop_captures;
    std::vector<SceneSprite> world_sprites;
    std::vector<SceneTexture> textures;
    std::vector<std::pair<u64, std::vector<u32>>> palettes;
    std::vector<AudioBankUpload> audio_banks;
    std::vector<AudioCommand> audio_commands;
    std::vector<AudioSynthRegistration> audio_synths;
    std::vector<i16> pcm_buffer;
    u32 pcm_sample_rate = 0u;
    UIFrameCommands ui_commands;
    std::vector<AudioTrigger> audio_triggers;
    AudioMixConfig audio_mix{};
    RumbleRequest rumble{};
    u8 window_style = 0u;
    Str active_mode;
    Str status_banner;
    u64 save_count = 0u;
    u64 reload_count = 0;
    Str location;
    Vec3 position{0.0f};
    std::vector<std::pair<Str, usize>> counters;
    bool reload_safe = false;
    bool menu_editing = false;
    [[nodiscard]] Opt<usize> Counter(core::StrView name) const {
        for (const auto& [key, value] : counters)
            if (name == key) return value;
        return {};
    }
};

// The adapter retains the concrete deleter. Unload it only after releasing the package.
struct ContentPackage {
    u64 schema = 0;
    std::shared_ptr<const void> data;
};

using LoadContent = bool (*)(const char*, ContentPackage*, Str*);
// Optional import-time hook. The adapter owns pack interpretation and publishes
// a single, complete package. Original adapters continue to use LoadContent.
using LoadContentWithMods = bool (*)(const char*, Span<const Str>, ContentPackage*, Str*);

// Game defaults apply before the profile's keyboard overrides.
struct InputDefaults {
    Str bindings;
};

// Host-owned selection for games that support several packs. The game resolves
// dependencies before publishing any changes to its live world.
struct ModSources {
    std::vector<Str> paths;
};

// Optional registry resource for games that mix their own continuous stereo stream.
// The host consumes the borrowed block after each simulation tick, before the next game callback.
struct PlaybackStream {
    u32 sample_rate{};
    f64 tick_rate{};
    Span<const i16> stereo{};
};

inline constexpr u32 kDefaultViewportWidth = 1280;
inline constexpr u32 kDefaultViewportHeight = 720;

// Optional host file provider allowing modules to read virtual pack and disc paths over C11 VFS.
struct HostVFSProvider {
    void* context = nullptr;
    bool (*stat_file)(void* ctx, cstr path, u64* out_size, bool* out_dir, bool* out_exists) = nullptr;
    bool (*read_file)(void* ctx, cstr path, u8* out, usize capacity, usize* out_size) = nullptr;
    bool (*prefetch_file)(void* ctx, cstr path) = nullptr;
};

// Optional host video streaming provider over C11 EngineVideo.
struct HostVideoProvider {
    void* context = nullptr;
    u64 (*open)(void* ctx, contract::StrView path) = nullptr;
    bool (*read_frame)(void* ctx, u64 stream_handle, contract::VideoFrame* out_frame) = nullptr;
    void (*close)(void* ctx, u64 stream_handle) = nullptr;
};

inline constexpr usize kMaxCachedSceneTextures = 1024u;
inline constexpr usize kMaxCachedSceneTextureBytes = usize{32} * 1024u * 1024u;
inline constexpr usize kMaxCachedScenePalettes = 1024u;

struct CachedResourceIndex {
    static constexpr u32 kInvalid = std::numeric_limits<u32>::max();
    struct Node {
        u32 prev = kInvalid;
        u32 next = kInvalid;
    };
    ankerl::unordered_dense::map<u64, usize> by_id;
    std::vector<Node> lru;
    u32 head = kInvalid;
    u32 tail = kInvalid;
    usize bytes_used = 0u;
    usize max_entries = kMaxCachedSceneTextures;
    usize max_bytes = kMaxCachedSceneTextureBytes;

    CachedResourceIndex(usize max_entries_ = kMaxCachedSceneTextures, usize max_bytes_ = kMaxCachedSceneTextureBytes)
        : max_entries(max_entries_), max_bytes(max_bytes_) {}

    void Reset() noexcept {
        by_id.clear();
        lru.clear();
        head = kInvalid;
        tail = kInvalid;
        bytes_used = 0u;
    }

    void Unlink(u32 idx) noexcept {
        const u32 p = lru[idx].prev;
        const u32 n = lru[idx].next;
        if (p != kInvalid) {
            lru[p].next = n;
        } else {
            head = n;
        }
        if (n != kInvalid) {
            lru[n].prev = p;
        } else {
            tail = p;
        }
        lru[idx].prev = kInvalid;
        lru[idx].next = kInvalid;
    }

    void PushFront(u32 idx) noexcept {
        lru[idx].prev = kInvalid;
        lru[idx].next = head;
        if (head != kInvalid) {
            lru[head].prev = idx;
        } else {
            tail = idx;
        }
        head = idx;
    }

    void Touch(u32 idx) noexcept {
        if (idx >= lru.size() || head == idx) return;
        Unlink(idx);
        PushFront(idx);
    }
};

using RetainedMeshMap = ankerl::unordered_dense::map<u64, SceneMesh>;

struct HostBridge {
    ContentPackage content;
    HostVFSProvider vfs_provider{};
    HostVideoProvider video_provider{};
    RetainedMeshMap retained_meshes;
    std::vector<u64> retired_mesh_ids;
    u64 next_retained_mesh_id = 1u;
    bool track_retired_meshes = false;
    std::vector<Str> media_names;
    Str mod_path, profile_dir;
    InputSnapshot input;
    u32 width = kDefaultViewportWidth, height = kDefaultViewportHeight;
    RenderFrameOutput frame;
    CachedResourceIndex texture_cache{kMaxCachedSceneTextures, kMaxCachedSceneTextureBytes};
    CachedResourceIndex palette_cache{kMaxCachedScenePalettes, 0u};
    std::vector<byte> reload_state;
    std::vector<std::pair<core::StrID, i32>> reload_options;
    core::RuntimePerfConfig perf{};
    f64 present_alpha = 0.0;
    bool request_quit = false;
    // Host-owned rebindable control reflection (zero platform headers across ABI).
    u32 rebind_action_bit = 0u;
    bool reset_bindings = false;
    std::vector<std::pair<u32, Str>> action_binding_labels;
    Str last_rebind_status;
    // A renderer can advertise its representable batch size before the first tick.
    usize quad_capacity = std::numeric_limits<usize>::max();
};

} // namespace sim
