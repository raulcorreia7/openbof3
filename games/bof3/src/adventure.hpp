#pragma once
#include <bof3/content.hpp>
#include <engine/core/jobs.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/snapshot.hpp>

#include "activities.hpp"
#include "audio.hpp"
#include "battle.hpp"
#include "field.hpp"
#include "mod_menu.hpp"
#include "name_entry.hpp"
#include "save_diary.hpp"
#include "scenario.hpp"
#include "session.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <mutex>

namespace bof3 {
enum class Page : u8 {
    Title,
    Field,
    Menu,
    Settings,
    Mods,
    Cheats,
    WorldMap,
    Battle,
    Activity,
    Enemy,
    Boss,
    Media,
    NameEntry,
    Chapters,
    Save,
    Load,
    Controls
};

enum class TitlePhase : u8 { Mural = 0, Logo = 1, Choices = 2, System = 3 };

class Adventure {
public:
    explicit Adventure(engine::sim::HostBridge& bridge);
    ~Adventure();
    bool start(bool reload);
    void suspend();
    void tick(f32 dt);
    void on_render_extract(const engine::sim::RenderExtractEvent& ev);

private:
    void sync_scenario_bindings();
    void sync_audio_mix();
    void load_settings();
    void save_settings();
    void trigger_fade_in(f32 start_alpha = 0.25f, f32 rate = 4.0f) noexcept;
    void emit_rumble(f32 low, f32 high, u32 duration_ms) noexcept;
    [[nodiscard]] std::filesystem::path slot_path(u32 port, u32 slot) const;
    [[nodiscard]] bool has_extra_save_slots() const;
    [[nodiscard]] bool has_any_save() const;
    void return_to_title(bool skip_mural = true);
    [[nodiscard]] bool is_dev_ui() const noexcept { return dev_mode_ || game.grid == &gym; }
    void open_save_slots(bool saving, Page return_page);
    void refresh_save_slots();
    void save_to_path(const std::filesystem::path& dest, bool refresh_slots);
    bool load_from_path(const std::filesystem::path& src, StrView missing_label);
    void save_slots_step(u32 keys);
    void controls_step(u32 keys);
    void draw_save_slots(f32 scale);
    void draw_controls(f32 scale);
    void new_game(bool training);
    void enter_mod_area(usize mod_index);
    void prepare_sandbox_kit();
    void spawn_wildcard_boss();
    void open_activity_by_name(StrView name, Opt<u32> service = std::nullopt);
    void warp_to_chapter(u32 chapter, u32 sequence = 0);
    void handle_mod_event(const engine::sim::LuauNamedEvent& ev);
    bool enter(const bof3::FieldMap& data, bool restoring = false, Opt<Vec2> landing = std::nullopt);
    bool restore(ByteSpan bytes);
    std::vector<byte> snapshot();
    void save();
    void load();
    void travel(usize index, Opt<Vec2> landing = std::nullopt, bool returning = false);
    void encounter(bool boss);
    void open(Activity which, Opt<u32> service = std::nullopt);
    struct Entry {
        StrView title;
        void (*activate)(Adventure&);
    };
    static Span<const Entry> choices(Page screen, bool dev_mode);
    void select(u32 keys);
    void chapter_step(u32 keys);
    void draw_chapters(f32 scale);
    static void browse(usize& cursor, usize size, u32 keys);
    static constexpr auto languages = std::to_array<StrView>(
        {"en", "de", "ru", "el", "vi", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th"});
    static constexpr usize kSlotsPerCard = 15u;
    void edit(u32 keys);
    void unlock();
    void apply_option(engine::core::StrId id, i32 value);
    void restore_party();
    Opt<u32> pending_action;
    Opt<u32> pending_gene;
    u32 gene_ticks = 0;
    void finish_gene();
    void run_action();
    bool scripted_battle = false;
    bool skip_encounters = false;
    bool heal_after_battle = false;
    bool disc_font = true;
    bool audio_mono_ = false;
    bool rumble_enabled_ = true;
    f32 travel_speed = 1.0f;
    f32 master_vol_ = 1.0f;
    f32 music_vol_ = 1.0f;
    f32 sfx_vol_ = 1.0f;
    usize text_speed_ = 1u;
    u8 window_style_ = 0u;
    u32 last_battle_impacts_ = 0u;
    f32 title_fade_alpha_ = 0.0f;
    TitlePhase title_phase_ = TitlePhase::Mural;
    f32 title_timer_ = 0.0f;
    bool dev_mode_ = false;
    bool title_has_save_ = false;
    void field_step(u32 keys, f32 dt);
    void update(u32 keys, f32 dt);
    void render(f32 alpha = 1.0f);
    void notice(Str text);

    struct AsyncSaveError {
        std::mutex mutex;
        Str error;
    };
    struct SlotView {
        bool occupied = false;
        bool corrupt = false;
        DiarySummary summary{};
    };

    using Options = openbof3::sdk::SelectToEditController;
    engine::sim::HostBridge& host;
    const GameContent& content;
    Session game;
    ShopStock stock;
    ModMenu mods{game.world};
    bof3::FieldMap gym;
    std::vector<bof3::FieldMap> mod_areas_;
    usize wildcard_boss_cursor_ = 0;
    Exploration field;
    ScenarioRuntime scenario;
    usize media_index = 0, chapter_index = 0, sequence_index = 0;
    NameEntry names;
    Activities activities;
    Combat combat;
    GameAudio sound;
    WorldMapGraph map;
    engine::sim::RewindBuffer history;
    engine::core::JobSystem save_jobs{1u};
    engine::sim::AsyncSnapshotSaver async_saver{save_jobs};
    std::shared_ptr<AsyncSaveError> async_save_error_ = std::make_shared<AsyncSaveError>();
    std::array<SlotView, kSlotsPerCard> slot_views_{};
    u32 save_port_ = 0u;
    usize save_slot_ = 0u;
    bool save_confirm_overwrite_ = false;
    bool save_confirm_delete_ = false;
    usize controls_cursor_ = 0u;
    InputRepeatState repeat;
    LocaleCatalog locale;
    Page page = Page::Title;
    Page back = Page::Title;
    Activity activity = Activity::Party;
    struct Opponent {
        const bof3::Enemy* unit;
        StrView origin;
    };
    std::vector<Opponent> opponents;
    usize opponent = 0;
    usize destination_region = 0, destination_spot = 0;
    usize title_cursor = 0, menu_cursor = 0, destination = 0;
    Options settings, cheats;
    Str message;
    f32 message_time = 0;
};
} // namespace bof3
