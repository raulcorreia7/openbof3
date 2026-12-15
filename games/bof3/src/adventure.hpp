#pragma once
#include <engine/sim/rewind.hpp>

#include "activities.hpp"
#include "combat.hpp"
#include "exploration.hpp"
#include "mod_menu.hpp"
#include "session.hpp"

namespace bof3 {
enum class Page : u8 { Title, Field, Menu, Settings, Mods, Cheats, WorldMap, Battle, Activity, Enemy, Boss };

class Adventure {
public:
    explicit Adventure(engine::sim::HostBridge& bridge);
    bool start(bool reload);
    void suspend();
    void tick(f32 dt);

private:
    void new_game(bool training);
    bool enter(const engine::sim::AreaGridPayload& data, bool restoring = false);
    bool restore(ByteSpan bytes);
    std::vector<byte> snapshot();
    void save();
    void load();
    void travel(usize index);
    void encounter(bool boss);
    void open(Activity which);
    struct Entry {
        StrView title;
        void (*activate)(Adventure&);
    };
    static Span<const Entry> choices(Page screen);
    void select(u32 keys);
    void edit(u32 keys);
    void restore_party();
    bool skip_encounters = false;
    bool heal_after_battle = false;
    f32 travel_speed = 1.0f;
    void field_step(u32 keys, f32 dt);
    void update(u32 keys, f32 dt);
    void render();
    void notice(Str text);

    using Options = openbof3::sdk::SelectToEditController;
    engine::sim::HostBridge& host;
    Session game;
    ShopStock stock;
    ModMenu mods{game.world};
    engine::sim::AreaGridPayload gym;
    Exploration field;
    Activities activities;
    Combat combat;
    WorldMapGraph map;
    engine::sim::RewindBuffer history;
    PlayClock clock;
    InputRepeatState repeat;
    LocaleCatalog locale;
    Page page = Page::Title;
    Page back = Page::Title;
    Activity activity = Activity::Party;
    struct Opponent {
        const engine::sim::AreaUnit* unit;
        StrView origin;
    };
    std::vector<Opponent> opponents;
    usize opponent = 0;
    usize title_cursor = 0, menu_cursor = 0, destination = 0;
    Options settings, cheats;
    Str message;
    f32 message_time = 0;
};
} // namespace bof3
