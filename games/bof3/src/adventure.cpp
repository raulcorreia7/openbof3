#include "adventure.hpp"

#include <foundation/host/files.hpp>

#include "diary.hpp"
#include "draw.hpp"
#include "sprite.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3 {
using namespace engine::sim;

namespace {
constexpr auto languages =
    std::to_array<StrView>({"en", "de", "ru", "el", "vi", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th"});

void browse(usize& cursor, usize size, u32 keys) {
    if (!size) return;
    if (keys & HostInputUp) cursor = (cursor + size - 1) % size;
    if (keys & HostInputDown) cursor = (cursor + 1) % size;
}

void add_stock(Session& game, ItemDef item) {
    game.shop.entries.push_back({item.proto_id, item.price, 100});
    game.items.add(std::move(item));
}

AreaGridPayload training_ground() {
    AreaGridPayload gym;
    gym.area_id = "dev_gym";
    gym.width = 24;
    gym.height = 24;
    for (u32 z = 0; z < gym.height; ++z) {
        for (u32 x = 0; x < gym.width; ++x) {
            const bool edge = x == 0 || z == 0 || x + 1 == gym.width || z + 1 == gym.height;
            gym.tiles.push_back(edge ? 1 : 0);
            u32 tint = (x + z) % 2 ? 0x806039u : 0x704c32u;
            if (x % 5 == 2 || z % 5 == 2) tint = 0x7a9561u;
            gym.colors.push_back(edge ? 0x39211cu : tint);
        }
    }
    return gym;
}
} // namespace

Adventure::Adventure(HostBridge& bridge) : host(bridge), gym(training_ground()) {
    register_field_pipelines(game.world);
    game.masters.register_defaults();
    game.prototypes = &mods.host().prototypes();
    game.shop = {"village"_id, {}};
    add_stock(game, {kHerb, "Herb", ItemCategory::Consumable, 12});
    add_stock(game, {kSkillInk, "Skill Ink", ItemCategory::Consumable, 100});
    add_stock(game, {3, "Broad Sword", ItemCategory::Weapon, 120, 0, 8});
    add_stock(game, {4, "Leather Armor", ItemCategory::Armor, 90, 0, 0, 6});
    add_stock(game, {5, "Speed Boots", ItemCategory::Accessory, 75, 0, 0, 0, 5});
    for (const auto& entry : host.items) {
        if (entry.category > static_cast<u32>(ItemCategory::KeyItem)) continue;
        const u64 id = (static_cast<u64>(entry.category + 1) << 32u) | entry.id;
        add_stock(game, {id, entry.name, static_cast<ItemCategory>(entry.category), std::max(1, entry.price), 0,
                         entry.pwr, entry.def, entry.agl});
    }
    stock = game.shop;
    locale.register_13_language_defaults();
    settings.rows = {{"speed"_id, "Travel speed", 1, 1, 8},
                     {"language"_id, "Title language", 0, 0, static_cast<i32>(languages.size() - 1)}};
    cheats.rows = {{"safe"_id, "Skip random battles", 0}, {"heal"_id, "Restore party after battle", 0}};
    map.add_node({gym.area_id, "Developer Test Area"});
    for (const auto& area : host.areas) {
        map.add_node({area.area_id, area.area_id, WorldNodeKind::Dungeon});
        map.add_edge(gym.area_id, area.area_id);
        for (const auto& unit : area.units)
            if (unit.hp > 0) opponents.push_back({&unit, area.area_id});
    }
}

bool Adventure::start(bool reload) {
    if (!mods.load(host.mod_path, host.profile_dir)) {
        host.frame.status_banner = mods.status();
        return false;
    }
    game.masters.sync_from_prototypes(*game.prototypes);
    if (reload) {
        settings.rows.front().value = host.frame.menu_committed_speed;
        travel_speed = static_cast<f32>(host.frame.menu_committed_speed);
    }
    if (reload && !host.reload_state.empty()) {
        if (!restore(host.reload_state)) return false;
        host.reload_state.clear();
        notice("Module reloaded");
    }
    return true;
}

void Adventure::notice(Str text) {
    message = std::move(text);
    message_time = 2.5f;
}

void Adventure::new_game(bool training) {
    if (!training && host.areas.empty()) {
        notice("New Game needs BOF3_DISC. Developer Test Area works offline.");
        return;
    }
    history.clear();
    auto& reg = game.world.registry();
    reg.clear();
    game.world.mod_saves().clear();
    mods.host().restore_mod_saves();
    game.inventory = {};
    game.inventory.zenny = 1500;
    game.inventory.items = {{kHerb, 5}, {kSkillInk, 2}, {3, 1}, {4, 1}, {5, 1}};
    game.roster = {};
    game.notes = {};
    game.genes = {};
    game.shop = stock;
    if (training) {
        for (const auto& item : stock.entries) game.inventory.items.try_emplace(item.proto_id, 1);
    }
    for (const StrView id : {"flame", "frost", "thunder", "force"}) game.genes.unlock(id);
    if (training) {
        for (const StrView id : {"defender", "eldritch", "miracle", "shadow", "radiance", "mutant", "gross", "thorn",
                                 "reverse", "failure", "fusion", "infinity", "trance", "question"})
            game.genes.unlock(id);
    }
    for (const StrView name : {"Ryu", "Nina", "Rei"}) {
        const auto actor = reg.create();
        reg.emplace<MemberName>(actor, Str{name});
        reg.emplace<ActorStats>(actor);
        reg.emplace<CharacterProgression>(actor);
        reg.emplace<AbilityBook>(actor).learned_ids.push_back("bmagic001"_id.hash);
        party_add_member(game.world, game.roster, actor);
    }
    mods.apply_party(game.roster, game.masters, game.genes);
    constexpr auto companions = std::to_array<StrView>({"Teepo", "Momo", "Peco", "Garr"});
    usize index = 0;
    for (auto actor : game.roster.active) {
        if (reg.all_of<MemberName>(actor)) continue;
        reg.emplace<MemberName>(actor,
                                index < companions.size() ? Str(companions[index]) : std::format("Ally {}", index + 1));
        ++index;
    }
    const auto first = std::ranges::find(host.areas, "area003", &AreaGridPayload::area_id);
    if (training)
        enter(gym);
    else
        enter(first != host.areas.end() ? *first : host.areas.front());
}

bool Adventure::enter(const AreaGridPayload& data, bool restoring) {
    if (!enter_field(field, game.world, game.area, game.roster, data, restoring)) {
        notice("Cannot enter " + data.area_id);
        return false;
    }
    game.grid = &data;
    map.current_node_id = data.area_id;
    page = Page::Field;
    message_time = 0;
    return true;
}

void Adventure::travel(usize index) {
    const auto& target = index < host.areas.size() ? host.areas[index] : gym;
    if (map.current_node_id != target.area_id) {
        if (!map.can_travel(target.area_id) && !map.travel_to(gym.area_id)) return;
        if (!map.travel_to(target.area_id)) return;
    }
    enter(target);
}

std::vector<byte> Adventure::snapshot() {
    mods.host().persist_mod_saves();
    return write_diary(game);
}

void Adventure::suspend() {
    if (page == Page::Field) host.reload_state = snapshot();
}

bool Adventure::restore(ByteSpan bytes) {
    if (!read_diary(game, bytes, &map)) return false;
    mods.host().restore_mod_saves();
    if (game.area.area_id == gym.area_id) return enter(gym, true);
    const auto it = std::ranges::find(host.areas, game.area.area_id, &AreaGridPayload::area_id);
    return it != host.areas.end() && enter(*it, true);
}

void Adventure::save() {
    const auto bytes = snapshot();
    if (bytes.empty() || host.profile_dir.empty()) {
        notice("Save unavailable");
        return;
    }
    try {
        foundation::host::replace_file(std::filesystem::path(host.profile_dir) / "SaveDiary.dat",
                                       StrView{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        ++host.frame.save_count;
        notice("Diary saved");
    } catch (const std::exception& e) {
        notice(e.what());
    }
}

void Adventure::load() {
    if (host.profile_dir.empty()) {
        notice("No diary found");
        return;
    }
    try {
        const auto bytes =
            foundation::host::read_file(std::filesystem::path(host.profile_dir) / "SaveDiary.dat", 64u * 1024u * 1024u);
        if (!restore(std::as_bytes(std::span{bytes}))) {
            notice("Invalid diary or missing area");
            return;
        }
        history.clear();
        notice("Diary restored");
    } catch (const std::exception&) {
        notice("Cannot read SaveDiary.dat");
    }
}

void Adventure::open(Activity which) {
    back = page;
    page = Page::Activity;
    activity = which;
    activities.open(game, which);
}

void Adventure::encounter(bool boss) {
    if (game.grid == &gym && !boss && !opponents.empty() && page != Page::Enemy) {
        back = page;
        page = Page::Enemy;
        return;
    }
    const auto* foe = page == Page::Enemy ? opponents[opponent].unit : nullptr;
    combat.start(game, clock.total_ticks, boss, foe);
    page = Page::Battle;
    host.frame.audio_triggers.push_back({3});
}

void Adventure::field_step(u32 keys, f32 dt) {
    if (keys & (HostInputMenu | HostInputCancel)) {
        menu_cursor = 0;
        message_time = 0;
        page = Page::Menu;
        return;
    }
    if (keys & HostInputSave) {
        save();
        return;
    }
    if (keys & HostInputLoad) {
        load();
        return;
    }
    if (keys & HostInputShop) {
        open(Activity::Shop);
        return;
    }
    if (keys & HostInputBattle) {
        encounter(false);
        return;
    }
    if (keys & HostInputRewind) {
        std::vector<byte> bytes;
        if (history.step_back(bytes) && restore(bytes)) notice("Rewound");
        return;
    }
    if (clock.total_ticks % 10 == 0) (void)history.push_frame(clock.total_ticks, snapshot());
    const auto event =
        step_field(field, game.world, game.area, game.roster, game.inventory, host.input, dt * travel_speed);
    switch (event) {
    case FieldEvent::Battle:
        if (!skip_encounters) encounter(false);
        break;
    case FieldEvent::Shop:
        open(Activity::Shop);
        break;
    case FieldEvent::Inn:
        open(Activity::Inn);
        break;
    case FieldEvent::Camp:
        open(Activity::Camp);
        break;
    case FieldEvent::Warp: {
        const auto current = std::ranges::find(host.areas, game.area.area_id, &AreaGridPayload::area_id);
        travel((static_cast<usize>(current - host.areas.begin()) + 1) % (host.areas.size() + 1));
        break;
    }
    case FieldEvent::None:
        break;
    }
}

Span<const Adventure::Entry> Adventure::choices(Page screen) {
    static constexpr auto title = std::to_array<Entry>({
        {"New Game", [](Adventure& a) { a.new_game(false); }},
        {"Load Diary", [](Adventure& a) { a.load(); }},
        {"Settings", [](Adventure& a) { a.page = Page::Settings; }},
        {"Mods", [](Adventure& a) { a.page = Page::Mods; }},
        {"Developer Test Area", [](Adventure& a) { a.new_game(true); }},
        {"Quit", [](Adventure& a) { a.host.request_quit = true; }},
    });
    static constexpr auto menu = std::to_array<Entry>({
        {"Party", [](Adventure& a) { a.open(Activity::Party); }},
        {"Items", [](Adventure& a) { a.open(Activity::Items); }},
        {"Equipment", [](Adventure& a) { a.open(Activity::Equipment); }},
        {"Skills", [](Adventure& a) { a.open(Activity::Skills); }},
        {"Master", [](Adventure& a) { a.open(Activity::Master); }},
        {"Shop", [](Adventure& a) { a.open(Activity::Shop); }},
        {"Inn", [](Adventure& a) { a.open(Activity::Inn); }},
        {"Camp", [](Adventure& a) { a.open(Activity::Camp); }},
        {"Fishing", [](Adventure& a) { a.open(Activity::Fishing); }},
        {"Fairy Village", [](Adventure& a) { a.open(Activity::FairyVillage); }},
        {"Minigame", [](Adventure& a) { a.open(Activity::Minigame); }},
        {"World Map",
         [](Adventure& a) {
             const auto& areas = a.host.areas;
             a.destination = static_cast<usize>(
                 std::ranges::find(areas, a.game.grid->area_id, &AreaGridPayload::area_id) - areas.begin());
             a.page = Page::WorldMap;
         }},
        {"Settings", [](Adventure& a) { a.page = Page::Settings; }},
        {"Mods", [](Adventure& a) { a.page = Page::Mods; }},
        {"Cheats", [](Adventure& a) { a.page = Page::Cheats; }},
        {"Battle", [](Adventure& a) { a.encounter(false); }},
        {"Boss", [](Adventure& a) { a.page = Page::Boss; }},
        {"Save", [](Adventure& a) { a.save(); }},
        {"Load", [](Adventure& a) { a.load(); }},
        {"Title",
         [](Adventure& a) {
             a.page = Page::Title;
             a.title_cursor = 0;
         }},
    });
    if (screen == Page::Title) return title;
    return menu;
}

void Adventure::select(u32 keys) {
    if (page == Page::Menu && (keys & (HostInputCancel | HostInputMenu))) {
        page = Page::Field;
        return;
    }
    const auto entries = choices(page);
    auto& cursor = page == Page::Title ? title_cursor : menu_cursor;
    browse(cursor, entries.size(), keys);
    if (keys & HostInputConfirm) {
        back = page;
        entries[cursor].activate(*this);
    }
}

void Adventure::edit(u32 keys) {
    auto& menu = page == Page::Settings ? settings : cheats;
    if (keys & HostInputUp) menu.move_vertical(-1);
    if (keys & HostInputDown) menu.move_vertical(1);
    if (keys & HostInputLeft) menu.adjust_horizontal(-1);
    if (keys & HostInputRight) menu.adjust_horizontal(1);
    if ((keys & HostInputCancel) && !menu.cancel()) page = back;
    if (!(keys & HostInputConfirm)) return;
    const auto commit = menu.confirm();
    if (!commit) return;

    struct Binding {
        StrId id;
        void (*apply)(Adventure&, i32);
    };
    static constexpr auto modifiers = std::to_array<Binding>({
        {"speed"_id, [](Adventure& a, i32 v) { a.travel_speed = static_cast<f32>(v); }},
        {"language"_id, [](Adventure& a, i32 v) { a.locale.set_locale(languages[static_cast<usize>(v)]); }},
        {"safe"_id, [](Adventure& a, i32 v) { a.skip_encounters = v != 0; }},
        {"heal"_id, [](Adventure& a, i32 v) { a.heal_after_battle = v != 0; }},
    });
    const auto* const mod = std::ranges::find(modifiers, commit->row_id, &Binding::id);
    if (mod != modifiers.end()) mod->apply(*this, commit->new_value);
}

void Adventure::restore_party() {
    auto& registry = game.world.registry();
    for (const auto actor : game.roster.active)
        full_restore_actor(registry.get<ActorStats>(actor), registry.try_get<CharacterProgression>(actor));
}

void Adventure::update(u32 keys, f32 dt) {
    if (keys & HostInputReload) {
        if (mods.reload()) ++host.frame.reload_count;
        notice(mods.status());
        return;
    }
    switch (page) {
    case Page::Field:
        field_step(keys, dt);
        break;
    case Page::Title:
    case Page::Menu:
        select(keys);
        break;
    case Page::Activity:
        if (activities.update(game, keys, dt)) page = back;
        break;
    case Page::Battle:
        if (combat.update(game, keys, dt)) {
            page = combat.defeated() ? Page::Title : Page::Field;
            if (heal_after_battle && !combat.defeated()) restore_party();
        }
        break;
    case Page::WorldMap:
        browse(destination, host.areas.size() + 1, keys);
        if (keys & HostInputConfirm) travel(destination);
        if (keys & HostInputCancel) page = back;
        break;
    case Page::Enemy:
        browse(opponent, opponents.size(), keys);
        if (keys & HostInputConfirm) encounter(false);
        if (keys & HostInputCancel) page = back;
        break;
    case Page::Boss:
        browse(combat.boss_index, combat.bosses.bosses.size(), keys);
        if (keys & HostInputConfirm) encounter(true);
        if (keys & HostInputCancel) page = back;
        break;
    case Page::Mods:
        if (!mods.input(keys)) page = back;
        break;
    case Page::Settings:
    case Page::Cheats:
        edit(keys);
        break;
    }
}

namespace {
constexpr Vec4 gold{1, .8f, .42f, 1};
constexpr Vec4 ivory{1, .965f, .86f, 1};
constexpr Vec4 green{.45f, .93f, .83f, 1};
constexpr Vec4 blue{.03f, .075f, .15f, .97f};

void skyline(RenderFrameOutput& frame, f32 aspect) {
    constexpr i32 bands = 100;
    for (i32 i = 0; i < bands; ++i) {
        const f32 y = static_cast<f32>(i) / bands;
        const f32 t = std::min(1.0f, y * 1.65f);
        rect(frame, 0, y, 1, .011f, glm::mix(Vec4{.036f, .079f, .19f, 1}, Vec4{.93f, .46f, .28f, 1}, t * t), 0);
    }
    const auto point = [aspect](f32 a) {
        return Vec2{.72f + .164f * std::cos(a) / aspect, .389f + .164f * std::sin(a)};
    };
    for (i32 i = 0; i < 64; ++i) {
        const auto angle = static_cast<f32>(i) * .098175f;
        triangle(frame, {.72f, .389f}, point(angle), point(angle + .099f), {1, .86f, .55f, 1}, 1);
    }
    for (u32 layer = 2; layer <= 5; ++layer) {
        const f32 depth = static_cast<f32>(layer);
        const Vec4 tint{.22f - .036f * depth, .26f - .03f * depth, .39f - .04f * depth, 1};
        const f32 base = .49f + .09f * depth;
        rect(frame, 0, base, 1, 1 - base, tint, layer);
        for (i32 i = -1; i < 12; ++i) {
            const f32 x = static_cast<f32>(i) * .095f;
            const f32 peak = base - .18f - .105f * std::cos(x * 29 + depth * 4);
            triangle(frame, {x - .2f, base}, {x, peak}, {x + .19f, base}, tint, layer);
        }
    }
    for (u32 i = 0; i < 3; ++i)
        draw_actor(frame, {.76f - static_cast<f32>(i) * .112f / aspect, .864f}, .155f, aspect, i, false, 7);
}

void selection(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, StrView text, bool current) {
    if (current) {
        rect(frame, x, y, width, .061f, {.095f, .28f, .36f, 1}, 12);
        rect(frame, x, y, .004f, .061f, gold, 13);
    }
    label(frame, x + .017f, y + .009f, height, text, current ? gold : ivory);
}

void panel(RenderFrameOutput& f, StrView title, f32 scale) {
    rect(f, .10f, .075f, .8f, .85f, blue);
    rect(f, .10f, .075f, .8f, .004f, gold, 11);
    label(f, .14f, .114f, .049f * scale, title, gold);
}
} // namespace

void Adventure::render() {
    auto& f = host.frame;
    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const auto scale = std::min(1.0f, aspect / 1.53f);
    f.sprites = host.sprites;
    f.menu_committed_speed = settings.rows.front().value;
    f.reload_safe = page == Page::Title || page == Page::Field;
    f.menu_editing = false;
    f.status_banner.clear();
    f.location = game.area.area_id;
    f.position = game.area.player_pos;
    f.party_size = game.roster.active.size();
    f.counters.clear();
    f.counters.emplace_back("masters", game.masters.masters.size());
    f.counters.emplace_back("genes", game.genes.unlocked_genes.size());
    f.currency = game.inventory.zenny;
    if (f.party_size) {
        const auto& stats = game.world.registry().get<ActorStats>(game.roster.active.front());
        f.primary_hp = stats.hp;
        f.level = stats.level;
    }

    if (page == Page::Title ||
        (page != Page::Field && page != Page::Menu && back == Page::Title && page != Page::Battle))
        skyline(f, aspect);
    else if (page != Page::Battle)
        draw_field(field, game.world, game.area, game.roster, f, {host.width, host.height});
    const auto title_rows = choices(Page::Title);
    const auto menu_rows = choices(Page::Menu);
    switch (page) {
    case Page::Title:
        f.active_mode = "Title";
        label(f, .082f, .115f, .028f * scale, "O P E N    B O F   /   I I I", green);
        label(f, .077f, .166f, .087f * scale, "Breath of Fire III", ivory);
        rect(f, .08f, .30f, .39f, .50f, blue);
        rect(f, .08f, .30f, .39f, .004f, gold);
        for (usize i = 0; i < title_rows.size(); ++i) {
            selection(f, .10f, .334f + .073f * static_cast<f32>(i), .35f, .032f * scale,
                      i ? title_rows[i].title : locale.get("title.start"), i == title_cursor);
        }
        label(f, .083f, .85f, .026f * scale, "↑ ↓   Browse       Enter   Select", green);
        break;
    case Page::Field:
        f.active_mode = game.grid == &gym ? "DevGym" : "Field";
        if (message_time > 0) break;
        rect(f, 0, .936f, 1, .064f, blue);
        label(f, .025f, .951f, .025f * scale,
              "WASD   Move      Q / E   Rotate      Enter   Talk      Tab   Menu      B   Battle      H   Shop      F5 "
              "/ F9   Diary",
              ivory);
        break;
    case Page::Menu:
        f.active_mode = "Menu";
        panel(f, game.grid == &gym ? "Developer Test Area" : "Party menu", scale);
        label(f, .655f, .12f, .034f * scale, std::format("{} Zenny", f.currency), green);
        for (usize i = 0; i < menu_rows.size(); ++i)
            selection(f, i < 10 ? .14f : .51f, .20f + .067f * static_cast<f32>(i % 10), .35f, .032f * scale,
                      menu_rows[i].title, i == menu_cursor);
        break;
    case Page::Mods:
        f.active_mode = "Mods";
        mods.draw(f, scale);
        break;
    case Page::Activity: {
        static constexpr auto modes =
            std::to_array<StrView>({"Fishing", "FairyVillage", "Minigame", "Shop", "Inn", "Master", "Equipment",
                                    "Skills", "Party", "Items", "Camp"});
        f.active_mode = modes[static_cast<usize>(activity)];
        activities.draw(game, f, aspect);
        break;
    }
    case Page::Battle:
        f.active_mode = "Battle";
        combat.draw(f, aspect);
        break;
    case Page::Enemy:
    case Page::Boss:
    case Page::WorldMap: {
        usize current = destination;
        usize count = host.areas.size() + 1;
        f.active_mode = "WorldMap";
        StrView title = "World Map";
        if (page == Page::Boss) {
            current = combat.boss_index;
            count = combat.bosses.bosses.size();
            f.active_mode = "Boss";
            title = "Boss battles";
        } else if (page == Page::Enemy) {
            current = opponent;
            count = opponents.size();
            f.active_mode = "Enemy";
            title = "Enemy training";
        }
        panel(f, title, scale);
        const usize first = current > 4 ? current - 4 : 0;
        for (usize i = first; i < std::min(first + 9, count); ++i) {
            Str row;
            if (page == Page::Boss)
                row = combat.bosses.bosses[i].name;
            else if (page == Page::Enemy) {
                const auto& foe = opponents[i];
                row = std::format("{}     {}     {} HP", foe.origin, foe.unit->name, foe.unit->hp);
            } else {
                const auto& data = i < host.areas.size() ? host.areas[i] : gym;
                row = std::format("{}       {} × {}", data.area_id, data.width, data.height);
            }
            selection(f, .14f, .20f + .07f * static_cast<f32>(i - first), .72f, .032f * scale, row, current == i);
        }
        label(f, .14f, .86f, .028f * scale,
              std::format("{} / {}      Enter   Select     Esc   Back", current + 1, count), green);
        break;
    }
    case Page::Settings:
    case Page::Cheats: {
        const bool config = page == Page::Settings;
        f.active_mode = config ? "Settings" : "Cheats";
        panel(f, f.active_mode, scale);
        const auto& menu = config ? settings : cheats;
        f.menu_editing = menu.is_editing();
        for (usize i = 0; i < menu.rows.size(); ++i) {
            const auto& row = menu.rows[i];
            const f32 y = .24f + .085f * static_cast<f32>(i);
            selection(f, .14f, y, .72f, .034f * scale, row.label, menu.cursor == i);
            const auto val = menu.is_editing_row(i) ? row.draft_value : row.value;
            Str value = val ? "On" : "Off";
            if (config && row.id == "speed"_id) value = std::to_string(val) + "×";
            if (config && row.id == "language"_id) value = languages[static_cast<usize>(val)];
            label(f, .65f, y + .01f, .033f * scale, menu.is_editing_row(i) ? "< " + value + " >" : value, green);
        }
        label(f, .15f, .83f, .029f * scale,
              f.menu_editing ? "← →   Adjust      Enter   Apply      Esc   Revert" : "Enter   Edit      Esc   Back",
              ivory);
        break;
    }
    }
    if (message_time > 0 && page != Page::Mods && page != Page::Battle && page != Page::Activity) {
        f.status_banner = message;
        rect(f, .05f, .91f, .90f, .078f, blue, 23);
        label(f, .075f, .927f, .03f * scale, message, gold, 24);
    }
}

void Adventure::tick(f32 dt) {
    auto& f = host.frame;
    f.quads.clear();
    f.triangles.clear();
    f.labels.clear();
    f.images.clear();
    f.audio_triggers.clear();
    clock.step(dt);
    message_time -= dt;
    u32 keys = host.input.pressed_mask;
    if (repeat.step_action(InputAction::Up, (host.input.held_mask & HostInputUp) != 0)) keys |= HostInputUp;
    if (repeat.step_action(InputAction::Down, (host.input.held_mask & HostInputDown) != 0)) keys |= HostInputDown;
    if (keys) {
        u32 cue = keys & HostInputConfirm ? 0u : 1u;
        if (keys & HostInputCancel) cue = 2u;
        f.audio_triggers.push_back({cue});
    }
    update(keys, dt);
    game.world.tick(dt);
    render();
}
} // namespace bof3
