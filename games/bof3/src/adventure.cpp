#include "adventure.hpp"

#include <bof3/field_triggers.hpp>
#include <foundation/host/files.hpp>

#include "custom_area_compiler.hpp"
#include "party_catalog.hpp"
#include "save_diary.hpp"
#include "world_map.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <sstream>
#include <toml++/toml.hpp>

namespace bof3 {
using namespace engine::sim;

namespace {
void add_stock(Session& game, ItemDef item) {
    game.shop.entries.push_back({item.proto_id, item.price, 100});
    game.items.add(std::move(item));
}

FieldMap training_ground(const GameContent& content) {
    FieldMap gym;
    gym.area_id = "dev_gym";
    gym.width = 24;
    gym.height = 24;
    for (u32 z = 0; z < gym.height; ++z) {
        for (u32 x = 0; x < gym.width; ++x) {
            const bool edge = x == 0 || z == 0 || x + 1 == gym.width || z + 1 == gym.height;
            gym.tiles.push_back(edge ? 1 : 0);
        }
    }
    const auto find_area = [&](StrView id) { return std::ranges::find(content.areas, id, &FieldMap::area_id); };
    const auto mine = find_area("area002");
    if (mine != content.areas.end() && mine->width > 38 && mine->height > 29 &&
        mine->grid.size() >= mine->width * mine->height) {
        gym.atlas = mine->atlas;
        gym.atlas_width = mine->atlas_width;
        gym.atlas_height = mine->atlas_height;
        for (u32 row = 0; row < gym.height; ++row) {
            const auto tile = mine->grid[(28 + row % 2) * mine->width + 38];
            gym.grid.insert(gym.grid.end(), gym.width, tile);
        }
    }
    const auto station = [&](StrView id, PlacementKind kind) {
        const auto area = find_area(id);
        if (area == content.areas.end()) return;
        for (const auto& actor : area->placements) {
            if (actor.kind != kind || actor.image.rgba.empty()) continue;
            auto& art = gym.placements.emplace_back();
            art.kind = kind;
            art.image = actor.image;
            art.opened = actor.opened;
            break;
        }
    };
    station("area103", PlacementKind::Chest);
    station("area000", PlacementKind::Shop);
    station("area000", PlacementKind::Inn);
    return gym;
}
void apply_story_party_change(Session& game, u32 change) {
    switch (static_cast<StoryPartyOp>(change)) {
    case StoryPartyOp::JoinWoodsTrio:
        join_woods_party(game);
        break;
    case StoryPartyOp::RemoveRei:
        remove_woods_rei(game);
        break;
    case StoryPartyOp::RejoinRei:
        rejoin_woods_rei(game);
        break;
    case StoryPartyOp::HealParty:
        heal_party(game);
        break;
    case StoryPartyOp::RemoveReiTeepo:
        remove_story_member(game, "Rei");
        remove_story_member(game, "Teepo");
        break;
    case StoryPartyOp::ResetToRyu:
        set_story_party(game, {"ryu"});
        break;
    case StoryPartyOp::JoinNina:
        join_story_member(game, "nina");
        break;
    case StoryPartyOp::RemoveNina:
        remove_story_member(game, "Nina");
        break;
    case StoryPartyOp::JoinMomo:
        join_story_member(game, "momo");
        break;
    case StoryPartyOp::RemoveMomo:
        remove_story_member(game, "Momo");
        break;
    case StoryPartyOp::JoinPeco:
        join_story_member(game, "peco");
        break;
    case StoryPartyOp::RemovePeco:
        remove_story_member(game, "Peco");
        break;
    case StoryPartyOp::JoinGarr:
        join_story_member(game, "garr");
        break;
    case StoryPartyOp::RemoveGarr:
        remove_story_member(game, "Garr");
        break;
    case StoryPartyOp::PartyRyuNinaMomo:
        set_story_party(game, {"ryu", "nina", "momo"});
        break;
    case StoryPartyOp::PartyRyuGarr:
        set_story_party(game, {"ryu", "garr"});
        break;
    case StoryPartyOp::PartyRyuGarrNina:
        set_story_party(game, {"ryu", "garr", "nina"});
        break;
    case StoryPartyOp::PartyRyuNinaRei:
        set_story_party(game, {"ryu", "nina", "rei"});
        break;
    case StoryPartyOp::PartyRyuReiGarr:
        set_story_party(game, {"ryu", "rei", "garr"});
        break;
    case StoryPartyOp::None:
        return;
    }
    game.world.dispatcher().trigger(PartyChangedEvent{game.roster.active.size(), game.roster.reserve.size()});
}
void render_screen_effects(const Session& game, RenderFrameOutput& frame) {
    const auto* fx = game.world.registry().ctx().find<ScreenEffectState>();
    if (!fx || !fx->active()) return;
    if (fx->tint_rgba.a > 0.001f) {
        frame.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, fx->tint_rgba, 0.0f, 88u, fx->blend});
    }
    if (fx->flash_alpha > 0.001f) {
        Vec4 col = fx->flash_color;
        col.a = std::clamp(fx->flash_alpha, 0.0f, 1.0f);
        frame.quads.push_back({0.0f, 0.0f, 1.0f, 1.0f, col, 0.0f, 88u, fx->blend});
    }
    frame.counters.emplace_back("screen_effect", 1u);
}

} // namespace

Adventure::Adventure(HostBridge& bridge) : host(bridge), content(game_content(bridge)), gym(training_ground(content)) {
    register_field_pipelines(game.world);
    game.world.registry().ctx().emplace<ScreenEffectState>();
    if (content.catalog.count("master") == 0) game.masters.register_defaults();
    mods.host().prototypes() = content.catalog;
    game.stores = content.stores;
    game.catalog = content.items;
    game.abilities = content.abilities;
    combat.configure(content);
    game.prototypes = &mods.host().prototypes();
    game.shop = {"village"_id, {}};
    for (const auto& entry : content.items) {
        if (entry.category > static_cast<u32>(ItemCategory::KeyItem)) continue;
        const u64 id = item_id(entry.category, entry.id);
        add_stock(game, {id, entry.name, static_cast<ItemCategory>(entry.category), entry.price, 0, entry.pwr,
                         entry.def, entry.agl, entry.intl});
    }
    stock = game.shop;
    locale.register_13_language_defaults();
    settings.rows = {{"speed"_id, "Travel speed", 1, 1, 8},
                     {"language"_id, "Title language", 0, 0, static_cast<i32>(languages.size() - 1)}};
    if (!content.art.empty()) settings.rows.push_back({"font"_id, "Disc lettering", 1});
    settings.rows.push_back({"master_vol"_id, "Master volume", 100, 0, 100, 10});
    settings.rows.push_back({"music_vol"_id, "Music volume", 100, 0, 100, 10});
    settings.rows.push_back({"sfx_vol"_id, "Effects volume", 100, 0, 100, 10});
    settings.rows.push_back({"mono"_id, "Audio output", 0, 0, 1, 1});
    settings.rows.push_back({"text_speed"_id, "Text speed", 1, 1, 4, 1});
    settings.rows.push_back({"win_style"_id, "Window style", 0, 0, 4, 1, 0, true});
    settings.rows.push_back({"rumble"_id, "Controller rumble", 1, 0, 1, 1});
    settings.rows.push_back({"controls"_id, "Controls", 0, 0, 0, 1, 0, false, false});
    sync_scenario_bindings();
    sync_audio_mix();
    cheats.rows = {{"safe"_id, "Skip random battles", 0}, {"heal"_id, "Restore party after battle", 0}};
    if (!content.abilities.empty()) {
        cheats.rows.push_back({"skills"_id, "All skills", 0});
        cheats.rows.push_back({"lures"_id, "Keep fishing lures", 0});
        cheats.rows.push_back({"unlock"_id, "Unlock party, gear and genes", 0});
    }
    map.add_node({gym.area_id, "Developer Test Area"});
    for (const auto& area : content.areas) {
        map.add_node({area.area_id, area.area_id, WorldNodeKind::Dungeon});
        map.add_edge(gym.area_id, area.area_id);
        for (const auto& unit : area.units)
            if (unit.hp > 0) opponents.push_back({&unit, area.area_id});
    }
    game.world.events().subscribe<engine::sim::LuauNamedEvent>(
        [this](const engine::sim::LuauNamedEvent& ev) { handle_mod_event(ev); });
}

Adventure::~Adventure() {
    async_saver.wait_all();
}

void Adventure::sync_scenario_bindings() {
    auto* fx = game.world.registry().ctx().find<ScreenEffectState>();
    scenario.bind_session(&game.flags, &game.progress, &game.fade, &game.area, &mods.host(), fx, &game.world);
    scenario.set_text_speed(text_speed_);
}

void Adventure::sync_audio_mix() {
    sound.set_mix(master_vol_, music_vol_, sfx_vol_, audio_mono_);
}

void Adventure::trigger_fade_in(f32 start_alpha, f32 rate) noexcept {
    game.fade.alpha = std::clamp(start_alpha, 0.0f, 1.0f);
    game.fade.fade_to(0.0f, rate);
}

void Adventure::emit_rumble(f32 low, f32 high, u32 duration_ms) noexcept {
    if (!rumble_enabled_ || duration_ms == 0u) return;
    host.frame.rumble = {std::clamp(low, 0.0f, 1.0f), std::clamp(high, 0.0f, 1.0f), duration_ms};
}

void Adventure::load_settings() {
    if (host.profile_dir.empty()) return;
    const auto path = std::filesystem::path(host.profile_dir) / "settings.toml";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return;
    try {
        const auto text = foundation::host::read_file(path, 64u * 1024u);
        const auto tbl = toml::parse(text);
        static constexpr std::array<std::pair<StrId, cstr>, 10> keys{{
            {"speed"_id, "speed"},
            {"language"_id, "language"},
            {"font"_id, "font"},
            {"master_vol"_id, "master_vol"},
            {"music_vol"_id, "music_vol"},
            {"sfx_vol"_id, "sfx_vol"},
            {"mono"_id, "mono"},
            {"text_speed"_id, "text_speed"},
            {"win_style"_id, "win_style"},
            {"rumble"_id, "rumble"},
        }};
        for (const auto& [id, name] : keys) {
            const auto node = tbl[name].value<i64>();
            if (!node) continue;
            for (auto& row : settings.rows) {
                if (row.id != id) continue;
                row.value = std::clamp(static_cast<i32>(*node), row.min_value, row.max_value);
                apply_option(id, row.value);
                break;
            }
        }
    } catch (const std::exception&) {
        notice("Using default settings");
    }
}

void Adventure::save_settings() {
    if (host.profile_dir.empty()) return;
    const auto path = std::filesystem::path(host.profile_dir) / "settings.toml";
    static constexpr std::array<std::pair<StrId, cstr>, 10> keys{{
        {"speed"_id, "speed"},
        {"language"_id, "language"},
        {"font"_id, "font"},
        {"master_vol"_id, "master_vol"},
        {"music_vol"_id, "music_vol"},
        {"sfx_vol"_id, "sfx_vol"},
        {"mono"_id, "mono"},
        {"text_speed"_id, "text_speed"},
        {"win_style"_id, "win_style"},
        {"rumble"_id, "rumble"},
    }};
    toml::table tbl;
    for (const auto& [id, name] : keys) {
        for (const auto& row : settings.rows) {
            if (row.id == id) {
                tbl.insert_or_assign(name, static_cast<i64>(row.value));
                break;
            }
        }
    }
    try {
        std::ostringstream out;
        out << tbl << '\n';
        foundation::host::replace_file(path, out.view());
    } catch (const std::exception& e) {
        notice(Str("Settings save failed: ") + e.what());
    }
}

std::filesystem::path Adventure::slot_path(u32 port, u32 slot) const {
    const std::filesystem::path base(host.profile_dir);
    if (port == 0u && slot == 0u) return base / "SaveDiary.dat";
    return base / "saves" / std::format("card_{}_slot_{:02}.dat", port + 1u, slot + 1u);
}

bool Adventure::has_extra_save_slots() const {
    if (host.profile_dir.empty()) return false;
    std::error_code ec;
    for (u32 port = 0u; port < 2u; ++port) {
        for (u32 slot = 0u; slot < kSlotsPerCard; ++slot) {
            if (port == 0u && slot == 0u) continue;
            if (std::filesystem::exists(slot_path(port, slot), ec)) return true;
        }
    }
    return false;
}

bool Adventure::has_any_save() const {
    if (host.profile_dir.empty()) return false;
    std::error_code ec;
    return std::filesystem::exists(slot_path(0u, 0u), ec) || has_extra_save_slots();
}

void Adventure::return_to_title(bool skip_mural) {
    page = Page::Title;
    title_cursor = 0;
    title_has_save_ = has_any_save();
    if (dev_mode_) {
        title_phase_ = TitlePhase::System;
    } else {
        title_phase_ = skip_mural ? TitlePhase::Choices : TitlePhase::Mural;
    }
    title_timer_ = 0.0f;
    title_fade_alpha_ = 0.25f;
}

void Adventure::open_save_slots(bool saving, Page return_page) {
    back = return_page;
    save_confirm_overwrite_ = false;
    save_confirm_delete_ = false;
    refresh_save_slots();
    page = saving ? Page::Save : Page::Load;
}

void Adventure::refresh_save_slots() {
    slot_views_.fill({});
    if (host.profile_dir.empty()) return;
    std::error_code ec;
    for (u32 i = 0u; i < kSlotsPerCard; ++i) {
        const auto path = slot_path(save_port_, i);
        if (!std::filesystem::exists(path, ec)) continue;
        slot_views_[i].occupied = true;
        try {
            const auto raw = foundation::host::read_file(path, 64u * 1024u * 1024u);
            if (const auto summary = peek_diary_summary(std::as_bytes(std::span{raw}))) {
                slot_views_[i].summary = *summary;
            } else {
                slot_views_[i].corrupt = true;
            }
        } catch (const std::exception&) {
            slot_views_[i].corrupt = true;
        }
    }
}

bool Adventure::start(bool reload) {
    dev_mode_ = host.dev_mode;
    if (!mods.load(host.mod_path, host.profile_dir)) {
        host.frame.status_banner = mods.status();
        return false;
    }
    game.masters.sync_from_prototypes(*game.prototypes);
    auto compiled = compile_custom_areas(*game.prototypes, content);
    if (!compiled) {
        host.frame.status_banner = compiled.error();
        return false;
    }
    mod_areas_ = std::move(*compiled);
    for (const auto& custom : mod_areas_) {
        map.add_node({custom.area_id, custom.display_name.empty() ? custom.area_id : custom.display_name});
        map.add_edge(gym.area_id, custom.area_id);
        map.add_edge(custom.area_id, gym.area_id);
        for (const auto& area : content.areas) {
            map.add_edge(custom.area_id, area.area_id);
            map.add_edge(area.area_id, custom.area_id);
        }
    }
    load_settings();
    if (reload) {
        for (auto* menu : {&settings, &cheats}) {
            for (auto& row : menu->rows) {
                for (const auto& [id, value] : host.reload_options) {
                    if (row.id != id || id == "skills"_id || id == "unlock"_id) continue;
                    row.value = std::clamp(value, row.min_value, row.max_value);
                    apply_option(id, row.value);
                }
            }
        }
    }
    if (reload && !host.reload_state.empty()) {
        if (!restore(host.reload_state)) return false;
        host.reload_state.clear();
        notice("Module reloaded");
        sync_scenario_bindings();
        sync_audio_mix();
        return true;
    }
    if (!reload && !host.start_area.empty()) {
        const auto it = std::ranges::find(mod_areas_, host.start_area, &FieldMap::area_id);
        if (it != mod_areas_.end()) {
            enter_mod_area(static_cast<usize>(it - mod_areas_.begin()));
        } else if (host.start_area == gym.area_id) {
            new_game(true);
        } else {
            const auto retail = std::ranges::find(content.areas, host.start_area, &FieldMap::area_id);
            if (retail != content.areas.end()) {
                new_game(true);
                travel(static_cast<usize>(retail - content.areas.begin()));
            } else {
                host.frame.status_banner = "Unknown start area: " + host.start_area;
                return false;
            }
        }
    }
    sync_scenario_bindings();
    sync_audio_mix();
    if (!reload && page == Page::Title) return_to_title(false);
    return true;
}

void Adventure::notice(Str text) {
    message = std::move(text);
    message_time = 2.5f;
}

// START.EMI row zero begins with the Whelp and empty pockets. Practice
// supplies belong to the gym and to manual jumps out of the mine.
static void practice_supplies(Session& game) {
    game.inventory.zenny += 1500;
    game.inventory.items.insert({{kHerb, 5}, {kSkillInk, 2}, {3, 1}, {4, 1}, {5, 1}});
    if (!game.catalog.empty()) {
        game.inventory.items[item_id(3, 28)] = 5;
        game.inventory.items[item_id(3, 46)] = 1;
    }
}

void Adventure::new_game(bool training) {
    if (!training && content.areas.empty()) {
        notice("Retail Breath of Fire III disc required");
        return;
    }
    history.clear();
    game.reset_campaign();
    if (auto* fx = game.world.registry().ctx().find<ScreenEffectState>()) fx->clear();
    scenario = {};
    sync_scenario_bindings();
    scripted_battle = false;
    auto& reg = game.world.registry();
    reg.clear();
    game.world.mod_saves().clear();
    mods.host().restore_mod_saves();
    game.inventory = {};
    game.roster = {};
    game.notes = {};
    game.genes = {};
    game.shop = stock;
    if (training) {
        practice_supplies(game);
        for (const auto& item : stock.entries) game.inventory.items.try_emplace(item.proto_id, 1);
        if (!content.items.empty()) {
            for (u32 id : {35u, 36u, 77u, 86u, 91u}) game.inventory.items[item_id(0, id)] = 30;
        }
    }
    if (training || !start_whelp(game)) start_party(game, mods, training);
    if (training) {
        enter(gym);
        trigger_fade_in(0.25f, 4.0f);
        return;
    }
    const auto first = std::ranges::find(content.areas, "area004", &FieldMap::area_id);
    game.progress.active_scenario_id = "scena00";
    if (first != content.areas.end() && enter(*first, false, Vec2{59, 5})) {
        trigger_fade_in(0.25f, 4.0f);
        scenario.opening(content, game.inventory.zenny, game.story);
        if (!dev_mode_) {
            names.open_new_game(game);
            page = Page::NameEntry;
            back = Page::Title;
        }
    }
}

bool Adventure::enter(const FieldMap& data, bool restoring, Opt<Vec2> landing) {
    sync_gene_flags(game);
    if (!enter_field(field, game.world, game.area, game.roster, data, restoring, landing, game.story, &game.dispatch)) {
        notice("Cannot enter " + data.area_id);
        return false;
    }
    pending_action.reset();
    pending_gene.reset();
    gene_ticks = 0;
    game.grid = &data;
    map.current_node_id = data.area_id;
    page = Page::Field;
    message_time = 0;
    const u32 area_idx = parse_area_index(data.area_id).value_or(0u);
    game.world.dispatcher().trigger(AreaEnteredEvent{data.area_id, area_idx,
                                                     game.story.chapter.value_or(game.progress.chapter_index),
                                                     Vec2{game.area.player_pos.x, game.area.player_pos.z}, restoring});
    return true;
}

void Adventure::prepare_sandbox_kit() {
    practice_supplies(game);
    for (const auto& item : stock.entries) game.inventory.items.try_emplace(item.proto_id, 1);
    if (!content.items.empty()) {
        for (u32 id : {35u, 36u, 77u, 86u, 91u}) game.inventory.items[item_id(0, id)] = 30;
    }
    game.inventory.items[kSkillInk] = std::max<i64>(game.inventory.items[kSkillInk], 20);
    if (game.roster.active.empty()) {
        start_party(game, mods, true);
    } else {
        unlock();
    }
    restore_party();
    sync_gene_flags(game);
}

void Adventure::enter_mod_area(usize mod_index) {
    if (mod_index >= mod_areas_.size()) return;
    const auto& target = mod_areas_[mod_index];
    if (game.roster.active.empty()) {
        history.clear();
        game.reset_campaign();
        scenario = {};
        sync_scenario_bindings();
        scripted_battle = false;
        game.world.registry().clear();
        game.world.mod_saves().clear();
        mods.host().restore_mod_saves();
        game.inventory = {};
        game.roster = {};
        game.notes = {};
        game.genes = {};
        game.shop = stock;
        if (target.unlock_sandbox_kit) {
            prepare_sandbox_kit();
        } else {
            practice_supplies(game);
            start_party(game, mods, false);
        }
    } else if (target.unlock_sandbox_kit) {
        prepare_sandbox_kit();
    }
    if (map.current_node_id.empty() || !game.grid) {
        (void)enter(target);
    } else {
        travel(content.areas.size() + 1u + mod_index);
    }
}

void Adventure::spawn_wildcard_boss() {
    if (combat.bosses.bosses.empty()) {
        notice("No bosses available");
        return;
    }
    combat.boss_index = wildcard_boss_cursor_ % combat.bosses.bosses.size();
    ++wildcard_boss_cursor_;
    encounter(true);
}

void Adventure::open_activity_by_name(StrView name, Opt<u32> service) {
    if (name == "fishing") {
        open(Activity::Fishing, service);
    } else if (name == "fairy_village") {
        open(Activity::FairyVillage);
    } else if (name == "shisu") {
        open(Activity::Minigame, 1u);
    } else if (name == "desert") {
        open(Activity::Minigame, 2u);
    } else if (name == "casino") {
        open(Activity::Minigame, 3u);
    } else if (name == "numbers") {
        open(Activity::Minigame, 4u);
    } else if (name == "well") {
        open(Activity::Minigame, 5u);
    } else if (name == "minigame") {
        open(Activity::Minigame, service);
    } else if (name == "shop") {
        open(Activity::Shop, service);
    } else if (name == "inn") {
        open(Activity::Inn, service);
    } else if (name == "master") {
        open(Activity::Master);
    } else if (name == "skills" || name == "skill_ink") {
        open(Activity::Skills);
    } else if (name == "party") {
        open(Activity::Party);
    } else if (name == "camp") {
        open(Activity::Camp);
    } else if (name == "chapters") {
        if (content.campaign.chapters.empty())
            notice("Insert a game disc to browse chapters");
        else
            page = Page::Chapters;
    } else if (name == "world_map") {
        destination_spot = destination_region = 0;
        destination = content.areas.size();
        page = Page::WorldMap;
    }
}

void Adventure::warp_to_chapter(u32 chapter, u32 sequence) {
    const auto& chapters = content.campaign.chapters;
    if (chapter >= chapters.size()) {
        notice("Chapter unavailable");
        return;
    }
    chapter_index = chapter;
    sequence_index = 0;
    const auto& ch = chapters[chapter];
    // Find the requested (or first verified static) checkpoint in this chapter.
    for (usize offset = 0; offset < ch.entries.size(); ++offset) {
        const usize idx = (static_cast<usize>(sequence) + offset) % ch.entries.size();
        const auto& [area, target] = ch.entries[idx];
        if (area >= content.areas.size() || target.scene >= ch.scenes.size()) continue;
        const auto& steps = ch.scenes[target.scene].steps;
        if (target.step >= steps.size() || steps[target.step].dynamic) continue;
        sequence_index = idx;
        game.story = {};
        game.dispatch.return_stack.clear();
        game.set_chapter(chapter);
        game.progress.active_scenario_id = ch.id;
        travel(area);
        scenario.set_hero_name(hero_name(game));
        scenario.run(content, game.inventory.zenny, game.story, area, chapter, target.scene, target.step);
        return;
    }
    // Chapters without static entry scripts (e.g. SCENA17..19): still warp into a playable retail area
    // with the chapter index active so modders can inspect the chapter state immediately.
    game.story = {};
    game.dispatch.return_stack.clear();
    game.set_chapter(chapter);
    game.progress.active_scenario_id = ch.id;
    if (!ch.entries.empty() && ch.entries.front().first < content.areas.size()) {
        travel(ch.entries.front().first);
    } else if (!content.areas.empty()) {
        travel(std::min<usize>(chapter, content.areas.size() - 1u));
    }
    notice("Chapter " + ch.id);
}

void Adventure::handle_mod_event(const engine::sim::LuauNamedEvent& ev) {
    if (ev.name == "bof3.enter_area"_id) {
        const usize idx =
            ev.payload >= 0.0 && ev.payload < static_cast<f64>(mod_areas_.size()) ? static_cast<usize>(ev.payload) : 0u;
        enter_mod_area(idx);
    } else if (ev.name == "bof3.unlock_all"_id) {
        prepare_sandbox_kit();
        notice("Party, 18 Dragon Genes & Sandbox Kit Unlocked");
    } else if (ev.name == "bof3.heal_party"_id) {
        if (!game.roster.active.empty()) {
            restore_party();
            notice("Party fully restored");
        }
    } else if (ev.name == "bof3.spawn_battle"_id) {
        if (!game.grid) {
            if (!mod_areas_.empty())
                enter_mod_area(0u);
            else
                new_game(true);
        } else if (game.roster.active.empty()) {
            prepare_sandbox_kit();
        }
        const i32 mode = static_cast<i32>(ev.payload);
        if (mode == 0 && !opponents.empty()) {
            back = page == Page::Mods ? Page::Field : page;
            page = Page::Enemy;
        } else if (mode == 1 && !combat.bosses.bosses.empty()) {
            back = page == Page::Mods ? Page::Field : page;
            page = Page::Boss;
        } else if (mode == 2) {
            spawn_wildcard_boss();
        } else {
            encounter(false);
        }
    } else if (ev.name == "bof3.open_activity"_id) {
        if (!game.grid) {
            if (!mod_areas_.empty())
                enter_mod_area(0u);
            else
                new_game(true);
        } else if (game.roster.active.empty()) {
            prepare_sandbox_kit();
        }
        static constexpr auto names =
            std::to_array<StrView>({"fishing", "fairy_village", "shisu", "desert", "casino", "shop", "inn", "master",
                                    "skills", "party", "camp", "chapters", "world_map"});
        const i32 idx = static_cast<i32>(ev.payload);
        if (idx >= 0 && static_cast<usize>(idx) < names.size()) {
            open_activity_by_name(names[static_cast<usize>(idx)]);
        }
    } else if (ev.name == "bof3.warp_chapter"_id) {
        if (game.roster.active.empty()) prepare_sandbox_kit();
        if (ev.payload >= 0.0) warp_to_chapter(static_cast<u32>(ev.payload), 0u);
    } else if (ev.name == "bof3.warp_retail_area"_id) {
        if (game.roster.active.empty()) prepare_sandbox_kit();
        const auto idx = static_cast<usize>(std::max(0.0, ev.payload));
        if (idx < content.areas.size()) travel(idx);
    }
}

void Adventure::travel(usize index, Opt<Vec2> landing, bool returning) {
    const FieldMap* target_ptr = &gym;
    if (index < content.areas.size()) {
        target_ptr = &content.areas[index];
    } else if (index > content.areas.size() && (index - content.areas.size() - 1u) < mod_areas_.size()) {
        target_ptr = &mod_areas_[index - content.areas.size() - 1u];
    }
    const auto& target = *target_ptr;
    if (index < content.areas.size() && scenario.commit_pending_chapter_advance(content, game.story)) {
        const auto next = game.story.chapter.value_or(game.progress.chapter_index);
        if (next < content.campaign.chapters.size()) {
            const u32 previous = game.progress.chapter_index;
            SceneDispatch::advance_chapter(game.progress, content.campaign.chapters[next].id);
            game.progress.chapter_index = previous;
            game.set_chapter(next);
        }
    }
    if (map.current_node_id != target.area_id) {
        if (!map.can_travel(target.area_id) && !map.travel_to(gym.area_id)) return;
        if (!map.travel_to(target.area_id)) return;
    }
    const bool record = !returning && game.area.area_id != target.area_id &&
                        std::ranges::any_of(target.placements, [&](const Placement& placement) {
                            return placement.return_to_previous && placement.active(game.story, target);
                        });
    if (record) game.dispatch.push_return_point(game.area.area_id, game.area.player_pos);
    const auto previous = returning ? game.dispatch.pop_return_point() : Opt<ReturnPoint>{};
    if (enter(target, false, landing)) {
        trigger_fade_in(0.20f, 4.0f);
        return;
    }
    if (record) (void)game.dispatch.pop_return_point();
    if (previous) game.dispatch.return_stack.push_back(*previous);
    map.current_node_id = game.area.area_id;
}

std::vector<byte> Adventure::snapshot() {
    mods.host().persist_mod_saves();
    return write_diary(game);
}

void Adventure::suspend() {
    async_saver.wait_all();
    host.reload_options.clear();
    for (const auto* menu : {&settings, &cheats})
        for (const auto& row : menu->rows) host.reload_options.emplace_back(row.id, row.value);
    if (page == Page::Field) host.reload_state = snapshot();
}

bool Adventure::restore(ByteSpan bytes) {
    if (!read_diary(game, bytes, &map)) return false;
    mods.host().restore_mod_saves();
    const auto mod_it = std::ranges::find(mod_areas_, game.area.area_id, &FieldMap::area_id);
    if (mod_it != mod_areas_.end()) return enter(*mod_it, true);
    if (game.area.area_id == gym.area_id) return enter(gym, true);
    const auto it = std::ranges::find(content.areas, game.area.area_id, &FieldMap::area_id);
    return it != content.areas.end() && enter(*it, true);
}

void Adventure::save_to_path(const std::filesystem::path& dest, bool refresh_slots) {
    auto bytes = snapshot();
    if (bytes.empty() || host.profile_dir.empty()) {
        notice("Save unavailable");
        return;
    }
    std::error_code ec;
    if (dest.has_parent_path()) std::filesystem::create_directories(dest.parent_path(), ec);
    Opt<DiarySummary> summary;
    if (refresh_slots) summary = peek_diary_summary(bytes);
    const bool async_compress = host.perf.effective().async_save_compression;
    if (async_compress) {
        engine::sim::WorldSnapshotBinary raw{std::move(bytes)};
        auto err_state = async_save_error_;
        async_saver.submit(
            std::move(raw),
            [dest, err_state = std::move(err_state)](engine::sim::WorldSnapshotBinary compressed) {
                try {
                    foundation::host::replace_file(
                        dest, StrView{reinterpret_cast<const char*>(compressed.bytes.data()), compressed.bytes.size()});
                } catch (const std::exception& e) {
                    const std::scoped_lock lock(err_state->mutex);
                    err_state->error = Str("Save failed: ") + e.what();
                }
            },
            true);
        ++host.frame.save_count;
        if (refresh_slots && save_slot_ < kSlotsPerCard) {
            slot_views_[save_slot_] = {true, !summary.has_value(), summary.value_or(DiarySummary{})};
        }
        notice("Diary saved");
        return;
    }
    try {
        foundation::host::replace_file(dest, StrView{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        ++host.frame.save_count;
        if (refresh_slots && save_slot_ < kSlotsPerCard) {
            slot_views_[save_slot_] = {true, !summary.has_value(), summary.value_or(DiarySummary{})};
        }
        notice("Diary saved");
    } catch (const std::exception& e) {
        notice(e.what());
    }
}

bool Adventure::load_from_path(const std::filesystem::path& src, StrView missing_label) {
    async_saver.wait_all();
    if (host.profile_dir.empty()) {
        notice("No diary found");
        return false;
    }
    try {
        const auto bytes = foundation::host::read_file(src, 64u * 1024u * 1024u);
        if (!restore(std::as_bytes(std::span{bytes}))) {
            notice("Invalid diary or missing area");
            return false;
        }
        history.clear();
        trigger_fade_in(0.25f, 4.0f);
        notice("Diary restored");
        return true;
    } catch (const std::exception&) {
        notice(Str("Cannot read ") + Str(missing_label));
        return false;
    }
}

void Adventure::save() {
    save_to_path(std::filesystem::path(host.profile_dir) / "SaveDiary.dat", false);
}

void Adventure::load() {
    (void)load_from_path(std::filesystem::path(host.profile_dir) / "SaveDiary.dat", "SaveDiary.dat");
}

void Adventure::open(Activity which, Opt<u32> service) {
    back = page == Page::WorldMap ? Page::Menu : page;
    page = Page::Activity;
    activity = which;
    activities.open(game, which, service);
}

void Adventure::encounter(bool boss) {
    if ((game.grid == &gym || (game.grid && game.grid->is_mod_area)) && !boss && !opponents.empty() &&
        page != Page::Enemy) {
        back = page;
        page = Page::Enemy;
        return;
    }
    const auto* foe = page == Page::Enemy ? opponents[opponent].unit : nullptr;
    field.camera.encounter_zoom = true;
    combat.set_adult_era(game.story.chapter.value_or(game.progress.chapter_index) >= 10u);
    combat.start(game, field.rng.encounter().next_u64(), boss, foe);
    page = Page::Battle;
    game.world.dispatcher().trigger(BattleStartedEvent{boss, false, game.roster.active.size()});
}

void Adventure::run_action() {
    const auto action = std::exchange(pending_action, {});
    if (!action) return;
    const auto current = std::ranges::find(content.areas, game.area.area_id, &FieldMap::area_id);
    if (current != content.areas.end())
        scenario.interact(content, game.inventory.zenny, game.story, static_cast<u32>(current - content.areas.begin()),
                          *action);
}

// Scene_RunGeneFound commits after the voice of the Brood, then waits for
// both the discovery text and XA stream before returning control.
void Adventure::finish_gene() {
    const auto index = std::exchange(pending_gene, {});
    if (!index || content.system_messages.size() <= 0xfa) return;
    const auto name = discover_gene(game, *index);
    if (!name) return;
    auto text = content.system_messages[0xfa];
    const auto marker = text.find("{gene}");
    if (marker != Str::npos) text.replace(marker, 6, *name);
    scenario.message(std::move(text), game.inventory.zenny);
    sound.gene_found(host);
    gene_ticks = GameAudio::gene_ticks;
}

void Adventure::field_step(u32 keys, f32 dt) {
    if (gene_ticks) --gene_ticks;
    if (gene_ticks && !scenario.active()) return;
    if (scenario.active()) {
        scenario.update(keys, dt);
        if (keys & HostInputCancel) pending_action.reset();
        if (const auto reward = scenario.take_reward_item()) {
            const u64 id = item_id(reward->first, reward->second);
            game.inventory.items[id] += 1;
            apply_caps_to_inventory(game.world, game.inventory);
        }
        if (const auto z = scenario.take_reward_zenny()) {
            game.inventory.zenny = std::max<i64>(0, game.inventory.zenny + *z);
            apply_caps_to_inventory(game.world, game.inventory);
        }
        if (const auto gene_idx = scenario.take_reward_gene()) (void)discover_gene(game, *gene_idx);
        while (const auto change = scenario.take_party_change()) apply_story_party_change(game, *change);
        if (!scenario.active() && pending_gene) {
            finish_gene();
            return;
        }
        if (!scenario.active() && !scenario.lift_destination()) run_action();
        if (const auto warp = scenario.take_warp()) {
            const auto chapter = game.story.chapter.value_or(game.progress.chapter_index);
            if (chapter != game.progress.chapter_index && chapter < content.campaign.chapters.size()) {
                if (chapter == 1 && is_whelp(game)) start_child(game);
                const u32 previous = game.progress.chapter_index;
                SceneDispatch::advance_chapter(game.progress, content.campaign.chapters[chapter].id);
                game.progress.chapter_index = previous;
                game.set_chapter(chapter);
            }
            while (const auto change = scenario.take_party_change()) apply_story_party_change(game, *change);
            if (warp->area < content.areas.size()) {
                travel(warp->area, warp->position);
                if (!scenario.active() && game.grid) {
                    scenario.set_hero_name(hero_name(game));
                    (void)scenario.enter_chapter(content, game.inventory.zenny, game.story, game.grid->area_id, {},
                                                 field.story.room.value_or(0),
                                                 static_cast<u32>(game.roster.active.size()));
                    while (const auto change = scenario.take_party_change()) apply_story_party_change(game, *change);
                }
            }
        }
        if (const auto script = scenario.take_encounter()) {
            scripted_battle = true;
            combat.set_adult_era(game.story.chapter.value_or(game.progress.chapter_index) >= 10u);
            combat.start(game, game.clock.total_ticks, false, nullptr, game.grid, *script);
            page = Page::Battle;
            game.world.dispatcher().trigger(BattleStartedEvent{false, true, game.roster.active.size()});
            return;
        }
        if (const auto id = scenario.lift_destination()) {
            const auto dest = std::ranges::find(content.areas, *id, &FieldMap::area_id);
            if (dest == content.areas.end()) return;
            const auto panel = std::ranges::find(dest->placements, Opt<usize>{32}, &Placement::message_index);
            if (panel != dest->placements.end())
                travel(static_cast<usize>(dest - content.areas.begin()), panel->position + Vec2{1, 0});
        }
        return;
    }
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
    if (keys & HostInputAuxWest) {
        open(Activity::Shop);
        return;
    }
    if (keys & HostInputAuxNorth) {
        encounter(false);
        return;
    }
    if (keys & HostInputRewind) {
        std::vector<byte> bytes;
        if (history.step_back(bytes) && restore(bytes)) notice("Rewound");
        return;
    }
    if (game.grid && field.story.room &&
        scenario.enter_mine(content, game.inventory.zenny, game.story, game.grid->area_id, *field.story.room))
        return;
    if (game.grid) {
        scenario.set_hero_name(hero_name(game));
        if (scenario.enter_chapter(content, game.inventory.zenny, game.story, game.grid->area_id, {},
                                   field.story.room.value_or(0), static_cast<u32>(game.roster.active.size())))
            return;
        while (const auto change = scenario.take_party_change()) apply_story_party_change(game, *change);
    }
    if (game.clock.total_ticks % 10 == 0) (void)history.push_frame(game.clock.total_ticks, snapshot());
    const auto event = step_field(field, game.world, game.area, game.roster, game.inventory, host.input,
                                  dt * travel_speed, &game.items, game.story, &game.dispatch);
    for (const auto& trig : field.pending_audio) host.frame.audio_triggers.push_back(trig);
    field.pending_audio.clear();
    if (const auto rumble = std::exchange(field.pending_rumble, std::nullopt)) {
        emit_rumble(rumble->low_frequency, rumble->high_frequency, rumble->duration_ms);
    }
    switch (event) {
    case FieldEvent::Scenario:
        scenario.set_hero_name(hero_name(game));
        game.story.leader = field.story.leader;
        if (field.trigger_scene) {
            const auto current = std::ranges::find(content.areas, game.area.area_id, &FieldMap::area_id);
            if (current != content.areas.end()) {
                const auto overlay = game.story.scenario.value_or(current->initial_chapter);
                const auto area_index = static_cast<u32>(current - content.areas.begin());
                game.world.dispatcher().trigger(FieldTriggerFiredEvent{
                    overlay, area_index, field.trigger_scene->scene, field.trigger_scene->step,
                    field.trigger_pos.value_or(Vec2{game.area.player_pos.x, game.area.player_pos.z})});
                scenario.run(content, game.inventory.zenny, game.story, area_index, overlay, field.trigger_scene->scene,
                             field.trigger_scene->step);
            }
        } else if (field.trigger_pos) {
            scenario.enter_chapter(content, game.inventory.zenny, game.story, game.area.area_id, field.trigger_pos,
                                   field.story.room.value_or(0), static_cast<u32>(game.roster.active.size()));
        } else {
            scenario.enter_mine(content, game.inventory.zenny, game.story, game.area.area_id,
                                field.story.room.value_or(0), field.trigger_x);
        }
        break;
    case FieldEvent::Battle: {
        // Scene_RunWakingCabin sets g_GameFlags |= 0x60 (suppressing random
        // encounters via Area_EncounterCanStart) until Scene_RunMcneilArrival
        // clears it when flag 28 is set at the farm.
        const bool pajamas_safe =
            game.story.scenario == 1 && game.story.test(0x0201, 1, 0) && !game.story.test(0x021c, 1, 0);
        if (!skip_encounters && !pajamas_safe) encounter(false);
        break;
    }
    case FieldEvent::Shop:
        open(Activity::Shop, field.service_id);
        break;
    case FieldEvent::Inn:
        open(Activity::Inn, field.service_id);
        break;
    case FieldEvent::Camp:
        open(Activity::Camp);
        break;
    case FieldEvent::Master:
        open(Activity::Master);
        break;
    case FieldEvent::Skills:
        open(Activity::Skills);
        break;
    case FieldEvent::PartyStation:
        prepare_sandbox_kit();
        open(Activity::Party);
        break;
    case FieldEvent::BattleSpawner:
        if (field.spawner_mode == "enemy_id" && field.service_id) {
            const auto foe = std::ranges::find_if(
                opponents, [&](const Opponent& o) { return o.unit && o.unit->id == *field.service_id; });
            if (foe != opponents.end()) {
                combat.set_adult_era(game.story.chapter.value_or(game.progress.chapter_index) >= 10u);
                combat.start(game, game.clock.total_ticks, false, foe->unit);
                page = Page::Battle;
                game.world.dispatcher().trigger(BattleStartedEvent{false, false, game.roster.active.size()});
                break;
            }
        }
        encounter(false);
        break;
    case FieldEvent::BossSpawner:
        if (field.spawner_mode == "wildcard_boss") {
            spawn_wildcard_boss();
        } else if (field.spawner_mode == "chapter_boss" && field.service_id &&
                   *field.service_id < combat.bosses.bosses.size()) {
            combat.boss_index = *field.service_id;
            encounter(true);
        } else if (!combat.bosses.bosses.empty()) {
            back = page;
            page = Page::Boss;
        } else {
            encounter(true);
        }
        break;
    case FieldEvent::ActivityPortal:
        open_activity_by_name(field.target_activity, field.service_id);
        break;
    case FieldEvent::ChapterPortal:
        if (field.target_chapter) warp_to_chapter(*field.target_chapter, field.target_sequence);
        break;
    case FieldEvent::Gene:
        if (field.message_index < content.system_messages.size()) {
            pending_gene = field.gene;
            scenario.set_hero_name(hero_name(game));
            scenario.message(content.system_messages[field.message_index], game.inventory.zenny);
        }
        break;
    case FieldEvent::Talk:
        scenario.set_hero_name(hero_name(game));
        pending_action = field.action_index;
        if (game.grid && field.message_index < game.grid->messages.size())
            scenario.start(*game.grid, field.message_index, game.inventory.zenny);
        if (!scenario.active()) run_action();
        break;
    case FieldEvent::Warp: {
        if (!field.destination.empty()) {
            const Opt<Vec2> landing =
                field.destination_position != Vec2{} ? Opt<Vec2>{field.destination_position} : std::nullopt;
            const auto mod_next = std::ranges::find(mod_areas_, field.destination, &FieldMap::area_id);
            if (mod_next != mod_areas_.end()) {
                travel(content.areas.size() + 1u + static_cast<usize>(mod_next - mod_areas_.begin()), landing,
                       field.return_to_previous);
                return;
            }
            if (field.destination == gym.area_id) {
                travel(content.areas.size(), landing, field.return_to_previous);
                return;
            }
            const auto next = std::ranges::find(content.areas, field.destination, &FieldMap::area_id);
            if (next != content.areas.end()) {
                travel(static_cast<usize>(next - content.areas.begin()), landing, field.return_to_previous);
                if (!scenario.active() && game.grid) {
                    scenario.set_hero_name(hero_name(game));
                    (void)scenario.enter_chapter(content, game.inventory.zenny, game.story, game.grid->area_id, {},
                                                 field.story.room.value_or(0),
                                                 static_cast<u32>(game.roster.active.size()));
                    while (const auto change = scenario.take_party_change()) apply_story_party_change(game, *change);
                }
            }
            return;
        }
        const auto current = std::ranges::find(content.areas, game.area.area_id, &FieldMap::area_id);
        travel((static_cast<usize>(current - content.areas.begin()) + 1) % (content.areas.size() + 1));
        break;
    }
    case FieldEvent::None:
        break;
    }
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
    case Page::Chapters:
        chapter_step(keys);
        break;
    case Page::NameEntry: {
        const auto result = names.step(game, keys);
        if (result == NameResult::Confirmed) {
            if (back == Page::Title) {
                page = Page::Field;
                trigger_fade_in(0.45f, 2.5f);
            } else {
                page = Page::Menu;
            }
        } else if (result == NameResult::Cancelled) {
            if (back == Page::Title)
                return_to_title(true);
            else
                page = Page::Menu;
        }
        break;
    }
    case Page::Field:
        field_step(keys, dt);
        break;
    case Page::Title:
        if (title_phase_ != TitlePhase::System && std::isfinite(dt) && dt > 0.0f) {
            title_timer_ += dt;
            if (title_phase_ == TitlePhase::Mural && title_timer_ >= 20.0f) {
                title_phase_ = TitlePhase::Logo;
                title_timer_ = 0.0f;
            }
        }
        select(keys);
        break;
    case Page::Menu:
        select(keys);
        break;
    case Page::Activity:
        if (activities.update(game, keys, dt)) {
            page = back;
            break;
        }
        if (activities.take_inn_rested()) {
            trigger_fade_in(0.32f, 2.5f);
            sound.inn_rest(host);
        }
        switch (activities.take_action()) {
        case ActivityAction::SaveDiary:
            open_save_slots(true, Page::Activity);
            break;
        case ActivityAction::OpenParty:
            open(Activity::Party);
            back = Page::Field;
            break;
        case ActivityAction::OpenSkills:
            open(Activity::Skills);
            back = Page::Field;
            break;
        case ActivityAction::None:
            break;
        }
        break;
    case Page::Battle: {
        const bool finished = combat.update(game, keys, dt);
        if (const auto flash = combat.take_screen_flash()) {
            if (auto* fx = game.world.registry().ctx().find<ScreenEffectState>()) {
                fx->trigger_flash(flash->color, flash->alpha, flash->decay, flash->blend);
            }
        }
        if (finished) {
            field.camera.encounter_zoom = false;
            const bool was_scripted = scripted_battle;
            const bool allow_defeat = scripted_battle && scenario.defeat_continues();
            if (combat.defeated() && !allow_defeat)
                return_to_title(true);
            else
                page = Page::Field;
            if (combat.victory()) activities.on_battle_victory(game);
            if (scripted_battle) {
                if (combat.victory())
                    scenario.victory(game.story);
                else if (allow_defeat)
                    scenario.defeat(game.story);
                scripted_battle = false;
            }
            if (heal_after_battle && !combat.defeated()) restore_party();
            game.world.dispatcher().trigger(
                BattleEndedEvent{combat.victory(), combat.defeated(), allow_defeat, was_scripted});
        }
        break;
    }
    case Page::WorldMap:
        if (keys & (HostInputAction | HostInputAuxWest)) {
            if (!game.area.area_id.empty()) {
                game.dispatch.push_return_point(game.area.area_id, game.area.player_pos);
            }
            open(Activity::Camp);
            back = Page::WorldMap;
            break;
        }
        browse(destination, content.areas.size() + 1 + mod_areas_.size(), keys);
        destination = world_map_step(content, destination, keys, destination_region, destination_spot);
        if (keys & HostInputConfirm) {
            if (destination_spot) {
                open(Activity::Fishing, static_cast<u32>(destination_spot - 1));
                break;
            }
            if (world_map_is_fairy_village(destination, destination_region)) {
                if (!game.area.area_id.empty()) {
                    game.dispatch.push_return_point(game.area.area_id, game.area.player_pos);
                }
                open(Activity::FairyVillage);
                back = Page::WorldMap;
                break;
            }
            if (is_whelp(game) && destination != 2 && destination != 4 && destination != 24 && destination != 31) {
                practice_supplies(game);
                start_party(game, mods, false);
            }
            travel(destination);
        }
        if (keys & HostInputCancel) page = (back == Page::WorldMap ? Page::Menu : back);
        break;
    case Page::Media: {
        const auto count = host.media_names.size();
        browse(media_index, count, keys);
        if (keys & HostInputLeft) media_index = (media_index + count - 9 % count) % count;
        if (keys & HostInputRight) media_index = (media_index + 9) % count;
        if (keys & HostInputNext) media_index = (media_index + 100) % count;
        if (keys & HostInputPrevious) media_index = (media_index + count - 100 % count) % count;
        if (keys & HostInputConfirm) host.frame.media_selection = static_cast<u32>(media_index + 1);
        if (keys & HostInputCancel) page = (back == Page::WorldMap ? Page::Menu : back);
        break;
    }
    case Page::Enemy:
        browse(opponent, opponents.size(), keys);
        if (keys & HostInputConfirm) encounter(false);
        if (keys & HostInputCancel) page = (back == Page::WorldMap ? Page::Menu : back);
        break;
    case Page::Boss:
        browse(combat.boss_index, combat.bosses.bosses.size(), keys);
        if (keys & HostInputConfirm) encounter(true);
        if (keys & HostInputCancel) page = (back == Page::WorldMap ? Page::Menu : back);
        break;
    case Page::Mods:
        if (!mods.input(keys)) page = back;
        break;
    case Page::Settings:
    case Page::Cheats:
        edit(keys);
        break;
    case Page::Save:
    case Page::Load:
        save_slots_step(keys);
        break;
    case Page::Controls:
        controls_step(keys);
        break;
    }
}

void Adventure::on_render_extract(const RenderExtractEvent& ev) {
    auto& f = host.frame;
    f.quads.clear();
    f.triangles.clear();
    f.labels.clear();
    f.images.clear();
    render(static_cast<f32>(ev.alpha));
    render_screen_effects(game, f);
}

void Adventure::tick(f32 dt) {
    auto& f = host.frame;
    f.quads.clear();
    f.triangles.clear();
    f.labels.clear();
    f.images.clear();
    f.audio_triggers.clear();
    f.rumble = {};
    f.media_selection = 0;
    {
        Str async_err;
        {
            const std::scoped_lock lock(async_save_error_->mutex);
            if (!async_save_error_->error.empty()) async_err = std::move(async_save_error_->error);
        }
        if (!async_err.empty()) notice(std::move(async_err));
    }
    if (!host.last_rebind_status.empty()) notice(std::move(host.last_rebind_status));
    game.clock.step(dt);
    game.fade.step(dt);
    if (auto* fx = game.world.registry().ctx().find<ScreenEffectState>()) fx->step(dt);
    if (title_fade_alpha_ > 0.0f) title_fade_alpha_ = std::max(0.0f, title_fade_alpha_ - 2.5f * dt);
    if (game.scene_lock_ticks > 0u) --game.scene_lock_ticks;
    message_time -= dt;
    u32 keys = host.input.pressed_mask;
    if (page == Page::Field) {
        repeat.reset_all();
    } else {
        const auto repeat_dir = [&](InputAction action, u32 bit) {
            const bool held = (host.input.held_mask & bit) != 0;
            if ((host.input.pressed_mask & bit) != 0) repeat.reset_action(action);
            if (repeat.step_action_dt(action, held, dt)) keys |= bit;
        };
        repeat_dir(InputAction::Up, HostInputUp);
        repeat_dir(InputAction::Down, HostInputDown);
        repeat_dir(InputAction::Left, HostInputLeft);
        repeat_dir(InputAction::Right, HostInputRight);
        repeat_dir(InputAction::NextPage, HostInputNext);
        repeat_dir(InputAction::PrevPage, HostInputPrevious);
    }
    if (game.scene_lock_ticks == 0u) update(keys, dt);
    if (scenario.take_cage_rocked()) emit_rumble(0.35f, 0.20f, 65u);
    if (page == Page::Battle) {
        if (combat.impacts() != last_battle_impacts_) {
            last_battle_impacts_ = combat.impacts();
            emit_rumble(0.55f, 0.35f, 110u);
        }
    } else {
        last_battle_impacts_ = 0u;
    }
    sound.tick(host, game, combat, page, keys);
    game.world.tick(dt);
    render(1.0f);
    render_screen_effects(game, f);
}
} // namespace bof3
