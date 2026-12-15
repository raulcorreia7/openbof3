#pragma once

// Complete Slice 3 Boot/Title/Input/Flags/Scene, Native ScenarioIr & Luau Coroutines,
// Dialogue/Choices, 13-Language Localisation & All Menus (RW-01..06, RW-20..24, RW-32).
// Zero legacy deps (ZERO sdk_content_retail, ZERO game_legacy.{dll,so,dylib}, ZERO SDL3, ZERO PS1 opcodes).

#include <bof3/field_worldmap.hpp>
#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <vector>

namespace bof3 {

// --- RW-01 & RW-02: Boot Sequence, Title & Name Entry ---

enum class GameMode : u8 {
    Boot = 0,
    Title,
    NewGame,
    NameEntry,
    LoadDiary,
    Field,
    WorldMap,
    Battle,
    Menu,
    Camp,
};

struct GameModeMachine {
    GameMode mode = GameMode::Boot;
    GameMode prev_mode = GameMode::Boot;
    Str hero_name = "Ryu";
    u64 transitions = 0;

    void transition_to(GameMode next) noexcept;
    void set_hero_name(StrView utf8_name);
};

// --- RW-03: Input Mapping & Deterministic Button Repeat ---

enum class InputAction : u8 {
    Confirm = 0,
    Cancel,
    Menu,
    Up,
    Down,
    Left,
    Right,
    FieldAction,
    Dash,
    NextPage,
    PrevPage,
    Custom,
};

struct InputRepeatState {
    u32 initial_delay_ticks = 18u;
    u32 repeat_interval_ticks = 4u;
    f32 initial_delay_sec = 18.0f / 60.0f;
    f32 repeat_interval_sec = 4.0f / 60.0f;
    ankerl::unordered_dense::map<u32, InputAction> key_bindings;
    ankerl::unordered_dense::map<u8, u32> held_ticks;
    ankerl::unordered_dense::map<u8, f32> held_remaining_sec;

    void register_default_bindings();
    void bind_key(u32 key_code, InputAction action);
    [[nodiscard]] Opt<InputAction> resolve_key(u32 key_code) const noexcept;
    void reset_action(InputAction action);
    void reset_all() noexcept;
    [[nodiscard]] bool step_action(InputAction action, bool pressed);
    [[nodiscard]] bool step_action_dt(InputAction action, bool pressed, f32 dt);
};

// --- RW-04: Global Flags & Scenario Progress ---

struct FlagStore {
    ankerl::unordered_dense::map<StrId, i32> values;

    void set(StrId key, i32 val);
    [[nodiscard]] i32 get(StrId key, i32 fallback = 0) const noexcept;
    [[nodiscard]] bool has(StrId key) const noexcept;
};

struct ScenarioProgress {
    u32 chapter_index = 0;
    Str active_scenario_id;
    std::vector<Str> completed_scenarios;

    void mark_completed(StrView scenario_id);
    [[nodiscard]] bool is_completed(StrView scenario_id) const noexcept;
};

// --- RW-05: Play Clock, Fade & Input Lock ---

struct PlayClock {
    f64 total_seconds = 0.0;
    u64 total_ticks = 0;

    void step(f64 dt) noexcept;
};

struct FadeState {
    f32 alpha = 0.0f;
    f32 target_alpha = 0.0f;
    f32 rate_per_sec = 2.0f;
    bool input_locked = false;

    void fade_to(f32 target, f32 rate = 2.0f) noexcept;
    void step(f32 dt) noexcept;
};

struct ScreenEffectState {
    Vec4 tint_rgba{0.0f, 0.0f, 0.0f, 0.0f};
    f32 flash_alpha = 0.0f;
    Vec4 flash_color{1.0f, 1.0f, 1.0f, 1.0f};
    f32 flash_decay = 4.0f;
    engine::sim::BlendMode blend = engine::sim::BlendMode::Alpha;

    void trigger_flash(Vec4 color, f32 alpha = 0.6f, f32 decay = 4.0f,
                       engine::sim::BlendMode mode = engine::sim::BlendMode::Alpha) noexcept;
    void set_tint(Vec4 rgba, engine::sim::BlendMode mode = engine::sim::BlendMode::Alpha) noexcept;
    void clear() noexcept;
    void step(f32 dt) noexcept;
    [[nodiscard]] bool active() const noexcept;
};

// --- RW-06: Scene Dispatch ---

struct ReturnPoint {
    Str area_id;
    Vec3 position{0.0f};
};

struct SceneDispatch {
    std::vector<ReturnPoint> return_stack;
    std::vector<Str> gene_banners_shown;
    u32 inn_rests = 0;

    void push_return_point(StrView area_id, Vec3 pos);
    [[nodiscard]] Opt<ReturnPoint> pop_return_point();
    void trigger_gene_found(StrView gene_id);
    static void advance_chapter(ScenarioProgress& progress, StrView next_scenario_id);
};

// --- RW-22 & RW-23: Dialogue & Choices ---

struct DialogueWaitStop {
    usize byte_offset = 0;
    u32 ticks = 0;
};

struct DialogueSession {
    bool active = false;
    Str speaker;
    std::vector<Str> pages;
    usize current_page = 0;
    usize revealed_chars = 0;
    bool waiting_confirm = false;
    std::vector<std::vector<DialogueWaitStop>> page_waits;
    std::vector<Vec4> page_colors;
    u32 wait_ticks_remaining = 0;
    usize next_wait_index = 0;

    void open(StrView speaker_name, StrView raw_utf8_text, StrView hero_name, i64 zenny, usize page_chars = 120u,
              Span<const i32> script_vars = {});
    void step_typewriter(usize chars_per_tick) noexcept;
    [[nodiscard]] bool advance_page() noexcept;
    [[nodiscard]] StrView current_page_text() const noexcept;
    [[nodiscard]] Vec4 current_page_color() const noexcept;
};

struct DialogueChoice {
    bool active = false;
    std::vector<Str> options;
    usize cursor = 0;
    usize scroll_offset = 0;
    usize visible_rows = 4u;
    Opt<usize> committed_choice;

    void open(std::vector<Str> choices, usize max_visible_rows = 4u);
    void move_cursor(i32 delta) noexcept;
    [[nodiscard]] usize commit() noexcept;
};

// --- RW-24: 13-Language Localisation Catalog ---

struct LocaleCatalog {
    Str active_locale = "en";
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, Str>> tables;

    void register_13_language_defaults();
    void set_locale(StrView locale_code);
    void set_entry(StrView locale_code, StrView key, StrView utf8_value);
    [[nodiscard]] StrView get(StrView key) const;
    [[nodiscard]] usize language_count() const noexcept { return tables.size(); }
};

// --- RW-20 & RW-21: Native ScenarioIr & Luau Coroutine Scheduler ---

enum class ScenarioOpKind : u8 {
    WaitFrames = 0,
    SetFlag,
    BranchFlag,
    ShowDialogue,
    ShowChoice,
    MoveActor,
    FaceActor,
    SpawnActor,
    PlaySound,
    TintScreen,
    WarpArea,
    AdvanceChapter,
    CallLuau,
};

struct ScenarioOp {
    ScenarioOpKind kind = ScenarioOpKind::WaitFrames;
    StrId key;
    i32 arg_i32 = 0;
    usize branch_target = 0;
    Str text;
    Vec3 vec{0.0f};
    std::vector<Str> choices;
};

struct ScenarioScript {
    Str id;
    std::vector<ScenarioOp> ops;
};

struct ScenarioThread {
    ScenarioScript script;
    usize ip = 0;
    u32 wait_frames = 0;
    bool finished = false;
};

struct ScenarioContext {
    FlagStore* flags = nullptr;
    ScenarioProgress* progress = nullptr;
    DialogueSession* dialogue = nullptr;
    DialogueChoice* choice = nullptr;
    FadeState* fade = nullptr;
    FieldArea* area = nullptr;
    engine::sim::LuauHost* luau = nullptr;
    Str hero_name = "Ryu";
    i64 zenny = 0;
    std::vector<StrId> played_sounds;
    std::vector<Str> spawned_actors;
    u32 luau_calls_succeeded = 0;
    ScreenEffectState* screen_effect = nullptr;
    engine::sim::SimWorld* world = nullptr;
    Span<const i32> script_vars{};
    std::function<void(StrId actor, Vec3 target)> on_move_actor;
    std::function<void(StrId actor, Vec3 direction)> on_face_actor;
    std::function<void(StrView actor_name, Vec3 pos)> on_spawn_actor;
    std::function<void(StrId sound_id, Vec3 pos)> on_play_sound;
    std::function<void(Vec4 tint_rgba, f32 fade_target)> on_tint_screen;
    std::function<void(StrView area_id, Vec3 pos)> on_warp_area;
    std::function<void(u32 chapter_index, StrView scenario_id)> on_advance_chapter;
};

struct ScenarioScheduler {
    std::vector<ScenarioThread> threads;

    void start(ScenarioScript script);
    void step(ScenarioContext& ctx);
    [[nodiscard]] bool all_finished() const noexcept;
};

struct ScenarioChapterDef {
    Str id;
    Str title;
    u32 chapter_index = 0;
    StrId entry_flag;
    StrId complete_flag;
};

struct ScenarioRegistry {
    std::vector<ScenarioChapterDef> chapters;

    void register_default_scenarios();
    void register_chapter(ScenarioChapterDef def);
    [[nodiscard]] const ScenarioChapterDef* find(StrView id) const noexcept;
};

// --- RW-32: All Main & Sub-Menu Controllers ---

enum class MenuScreenKind : u8 {
    None = 0,
    Title,
    MainMenu,
    Items,
    Skills,
    Equip,
    Status,
    Formation,
    PartySwap,
    Config,
    Shop,
    Camp,
    Bate,
    Shisu,
    Custom,
};

struct MenuPanelRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 0.0f;
    f32 height = 0.0f;
};

struct MenuRouter {
    std::vector<MenuScreenKind> stack;
    StrId active_custom_id;
    ankerl::unordered_dense::map<StrId, Str> custom_screens;

    void push(MenuScreenKind screen);
    bool pop();
    void register_custom_screen(StrId id, Str title);
    bool open_custom_screen(StrId id);
    [[nodiscard]] MenuScreenKind current() const noexcept;
    [[nodiscard]] static MenuPanelRect compute_panel_layout(u32 viewport_w, u32 viewport_h) noexcept;
};

} // namespace bof3
