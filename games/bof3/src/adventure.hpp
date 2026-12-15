#pragma once
#include <bof3/content.hpp>
#include <engine/core/jobs.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/snapshot.hpp>

#include "activities.hpp"
#include "audio.hpp"
#include "battle.hpp"
#include "field.hpp"
#include "mod_menu.hpp"
#include "name_entry.hpp"
#include "scenario.hpp"
#include "session.hpp"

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
    Chapters
};

class Adventure {
public:
    explicit Adventure(engine::sim::HostBridge& bridge);
    bool start(bool reload);
    void suspend();
    void tick(f32 dt);

private:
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
    static Span<const Entry> choices(Page screen);
    void select(u32 keys);
    void chapter_step(u32 keys);
    void draw_chapters(f32 scale);
    static void browse(usize& cursor, usize size, u32 keys);
    static constexpr auto languages = std::to_array<StrView>(
        {"en", "de", "ru", "el", "vi", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th"});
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
    f32 travel_speed = 1.0f;
    void field_step(u32 keys, f32 dt);
    void update(u32 keys, f32 dt);
    void render();
    void notice(Str text);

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
