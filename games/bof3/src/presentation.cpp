#include "adventure.hpp"
#include "draw.hpp"
#include "party_catalog.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"
#include "world_map.hpp"

#include <algorithm>
#include <format>

namespace bof3 {
using namespace engine::sim;
namespace {
constexpr Vec4 gold{1, .8f, .42f, 1};
constexpr Vec4 ivory{1, .965f, .86f, 1};
constexpr Vec4 green{.45f, .93f, .83f, 1};
constexpr Vec4 blue{.03f, .075f, .15f, .97f};

void selection(RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, StrView text, bool current) {
    if (current) {
        rect(frame, x, y, width, .056f, {.095f, .28f, .36f, 1}, 12);
        rect(frame, x, y, .004f, .056f, gold, 13);
    }
    label(frame, x + .017f, y + .009f, height, text, current ? gold : ivory);
}

void panel(HostBridge& host, StrView title, f32 scale) {
    auto& f = host.frame;
    draw_window(host, .10f, .075f, .8f, .85f);
    label(f, .14f, .114f, .049f * scale, title, gold);
}
} // namespace

void Adventure::render() {
    auto& f = host.frame;
    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const auto scale = std::min(1.0f, aspect / 1.53f);
    f.sprites = content.sprites;
    f.reload_safe = page == Page::Title || (page == Page::Field && !scenario.active() && !gene_ticks);
    f.menu_editing = false;
    f.status_banner.clear();
    f.location = game.area.area_id;
    f.position = game.area.player_pos;
    f.counters.clear();
    f.counters.emplace_back("ticks", game.clock.total_ticks);
    f.counters.emplace_back("chapter", game.progress.chapter_index);
    f.counters.emplace_back("scene", game.story.scene);
    f.counters.emplace_back("step", game.story.step);
    f.counters.emplace_back("all_skills", all_skills(game));
    f.counters.emplace_back("areas", content.areas.size());
    f.counters.emplace_back("items", content.items.size());

    f.counters.emplace_back("masters", game.masters.masters.size());
    f.counters.emplace_back("genes", game.genes.unlocked_genes.size());
    f.counters.emplace_back("found_genes", game.dispatch.gene_banners_shown.size());
    f.counters.emplace_back("held", game.inventory.items.size());
    f.counters.emplace_back("stores", content.stores.size());
    f.counters.emplace_back("abilities", content.abilities.size());
    f.counters.emplace_back("media", host.media_names.size());
    f.counters.emplace_back("art", content.art.size());
    f.counters.emplace_back("placements", game.grid ? game.grid->placements.size() : 0);
    f.counters.emplace_back("speed", settings.rows.front().value);
    f.counters.emplace_back("currency", game.inventory.zenny);
    f.counters.emplace_back("notes", game.notes.stored_skills.size());
    f.counters.emplace_back("inn_rests", game.dispatch.inn_rests);
    f.counters.emplace_back("fishing_catches", game.flags.get("activity.fishing.catches"_id, 0));
    f.counters.emplace_back("village_days", game.flags.get("activity.village.days"_id, 0));
    f.counters.emplace_back("village_rooms", game.flags.get("activity.village.rooms"_id, 0));
    f.counters.emplace_back("shisu_cleared", game.flags.get("activity.shisu.cleared"_id, 0));
    f.counters.emplace_back("desert_oasis", game.flags.get("activity.desert.oasis"_id, 0));
    f.counters.emplace_back("party", game.roster.active.size());
    if (!game.roster.active.empty()) {
        const auto leader = game.roster.active.front();
        const auto& stats = game.world.registry().get<ActorStats>(leader);
        if (page != Page::Battle) f.counters.emplace_back("hp", stats.hp);
        f.counters.emplace_back("level", stats.level);
        f.counters.emplace_back("equipped", stats.equipment.size());
        const auto* app = game.world.registry().try_get<Apprenticeship>(leader);
        f.counters.emplace_back("apprentice_levels", app ? app->levels_gained : 0u);
    } else {
        f.counters.emplace_back("hp", 0);
        f.counters.emplace_back("level", 0);
        f.counters.emplace_back("equipped", 0);
        f.counters.emplace_back("apprentice_levels", 0);
    }

    if (page == Page::Title ||
        (page != Page::Field && page != Page::Menu && back == Page::Title && page != Page::Battle)) {
        if (!content.art.empty()) draw_title_art(host);
    } else if (page != Page::Battle && page != Page::WorldMap) {
        const bool awakening = page == Page::Field && scenario.active() && game.story.scenario == 0 &&
                               game.area.area_id == "area024" && game.story.scene == 5 && game.story.step < 10;
        auto mode = FieldView::Play;
        if (page != Page::Field || (scenario.active() && game.area.area_id == "area025"))
            mode = FieldView::Background;
        else if (awakening)
            mode = FieldView::Awakening;
        else if (scenario.active())
            mode = FieldView::Dialogue;
        const Vec2 player = draw_field(field, game.world, game.area, game.roster, f, {host.width, host.height}, mode,
                                       game.clock.total_ticks);
        if (awakening) {
            const float size = .35f * scale;
            const auto base = player.y + size * .47f;
            draw_chrysm(host, player.x, base, size, 5);
            if (f.sprites.size() > whelp_pose && f.sprites[whelp_pose].height)
                draw_sprite(f, f.sprites[whelp_pose], {player.x, base - size * .29f}, size * .40f, aspect, true, 6);
        }
    }
    const auto title_rows = choices(Page::Title);
    const auto menu_rows = choices(Page::Menu);
    switch (page) {
    case Page::Chapters:
        draw_chapters(scale);
        break;
    case Page::NameEntry:
        f.menu_editing = names.editing();
        names.draw(game, host, scale);
        break;
    case Page::Title:
        f.active_mode = "Title";
        f.counters.emplace_back("cursor", title_cursor);
        if (!content.art.empty()) {
            draw_title_menu(host, title_cursor, locale.get("title.start"));
            break;
        }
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
        if (scenario.active()) {
            scenario.draw(host, scale);
            break;
        }
        if (message_time > 0) break;
        if (field.message_timer > 0) f.status_banner = field.message;
        rect(f, 0, .936f, 1, .064f, blue);
        label(f, .025f, .951f, .025f * scale,
              "WASD Move   Q/E Turn   F Action   L Lead   Enter Talk   Tab Menu   B Battle   H Shop   F5 "
              "/ F9   Diary",
              ivory);
        break;
    case Page::Menu: {
        f.active_mode = "Menu";
        f.counters.emplace_back("cursor", menu_cursor);
        panel(host, game.grid == &gym ? "Developer Test Area" : "Party menu", scale);
        label(f, .655f, .12f, .034f * scale, std::format("{} Zenny", game.inventory.zenny), green);
        if (!content.art.empty() && !is_whelp(game)) {
            const auto& reg = game.world.registry();
            for (usize i = 0; i < std::min<usize>(3, game.roster.active.size()); ++i) {
                const auto& who = reg.get<MemberName>(game.roster.active[i]);
                draw_portrait(host, actor_index(who.name, static_cast<u32>(i)), .438f + .067f * static_cast<f32>(i),
                              .10f, .075f * scale);
            }
        }
        constexpr usize column_rows = 12;
        for (usize i = 0; i < menu_rows.size(); ++i)
            selection(f, i < column_rows ? .14f : .51f, .193f + .058f * static_cast<f32>(i % column_rows), .35f,
                      .029f * scale, menu_rows[i].title, i == menu_cursor);
        break;
    }
    case Page::Mods:
        f.active_mode = "Mods";
        mods.draw(f, scale);
        break;
    case Page::Activity: {
        static constexpr auto modes =
            std::to_array<StrView>({"Fishing", "FairyVillage", "Minigame", "Shop", "Inn", "Master", "Equipment",
                                    "Skills", "Party", "Items", "Camp"});
        f.active_mode = modes[static_cast<usize>(activity)];
        activities.draw(game, f, aspect, &host);
        break;
    }
    case Page::Battle:
        f.active_mode = "Battle";
        if (!content.areas.empty())
            draw_field(field, game.world, game.area, game.roster, f, {host.width, host.height}, FieldView::Background,
                       game.clock.total_ticks);
        combat.draw(f, aspect);
        break;
    case Page::WorldMap:
        draw_world_map(host, content, destination, scale, game.progress.chapter_index, destination_region,
                       destination_spot);
        break;
    case Page::Enemy:
    case Page::Boss:
    case Page::Media: {
        usize current = media_index;
        usize count = host.media_names.size();
        f.active_mode = "Media";
        StrView title = "Disc media";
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
        panel(host, title, scale);
        const usize first = current > 4 ? current - 4 : 0;
        for (usize i = first; i < std::min(first + 9, count); ++i) {
            Str row;
            if (page == Page::Media)
                row = host.media_names[i];
            else if (page == Page::Boss)
                row = combat.bosses.bosses[i].name;
            else {
                const auto& foe = opponents[i];
                row = std::format("{}     {}     {} HP", foe.origin, foe.unit->name, foe.unit->hp);
            }
            selection(f, .14f, .20f + .07f * static_cast<f32>(i - first), .72f, .032f * scale, row, current == i);
        }
        if (page == Page::Media) {
            f.counters.emplace_back("track", current + 1);
            label(f, .14f, .86f, .025f * scale,
                  std::format("{} / {}    ← → Page    Q/E 100    Enter Play    Esc Back", current + 1, count), green);
            break;
        }
        label(f, .14f, .86f, .028f * scale,
              std::format("{} / {}      Enter   Select     Esc   Back", current + 1, count), green);
        break;
    }
    case Page::Settings:
    case Page::Cheats: {
        const bool config = page == Page::Settings;
        f.active_mode = config ? "Settings" : "Cheats";
        panel(host, f.active_mode, scale);
        const auto& menu = config ? settings : cheats;
        f.counters.emplace_back("cursor", menu.cursor);
        f.menu_editing = menu.is_editing();
        for (usize i = 0; i < menu.rows.size(); ++i) {
            const auto& row = menu.rows[i];
            const f32 y = .24f + .085f * static_cast<f32>(i);
            selection(f, .14f, y, .72f, .034f * scale, row.label, menu.cursor == i);
            const auto val = menu.is_editing_row(i) ? row.draft_value : row.value;
            Str value = val ? "On" : "Off";
            if (row.id == "unlock"_id) value = val ? "Apply" : "Ready";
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
    if (message_time > 0 && !scenario.active() && page != Page::Mods && page != Page::Battle &&
        page != Page::Activity) {
        f.status_banner = message;
        rect(f, .05f, .91f, .90f, .078f, blue, 23);
        label(f, .075f, .927f, .03f * scale, message, gold, 24);
    }
    if (disc_font) apply_menu_font(host);
}

void Adventure::draw_chapters(f32 scale) {
    const auto& chapters = content.campaign.chapters;
    const auto& selected = chapters[chapter_index];
    auto& frame = host.frame;
    frame.active_mode = "Chapters";
    frame.counters.emplace_back("chapters", chapters.size());
    frame.counters.emplace_back("sequences", selected.entries.size());
    frame.counters.emplace_back("sequence", sequence_index);
    frame.counters.emplace_back("overlay", chapter_index);
    frame.counters.emplace_back("transitions", selected.transition_count);
    frame.counters.emplace_back("warps", selected.warp_count);
    frame.counters.emplace_back("encounters", selected.encounter_count);
    frame.counters.emplace_back("messages", selected.message_count);
    panel(host, "Chapters", scale);
    const auto start = chapter_index > 4 ? chapter_index - 4 : 0;
    for (usize i = start; i < std::min(start + 9, chapters.size()); ++i) {
        selection(frame, .14f, .22f + .067f * static_cast<f32>(i - start), .31f, .031f * scale,
                  std::format("Chapter {:02}", i + 1), chapter_index == i);
    }
    label(frame, .5f, .24f, .033f * scale, selected.id, gold);
    label(frame, .5f, .33f, .027f * scale, std::format("{} scenes", selected.scenes.size()), ivory);
    if (!selected.entries.empty()) {
        const auto& [area, target] = selected.entries[sequence_index];
        frame.counters.emplace_back("destination", area);
        label(frame, .5f, .43f, .029f * scale,
              std::format("Sequence {} / {}", sequence_index + 1, selected.entries.size()), green);
        label(frame, .5f, .51f, .027f * scale, std::format("Area {:03}   Scene {}", area, target.scene), ivory);
    } else {
        label(frame, .5f, .44f, .025f * scale, "No verified starting scene", ivory);
    }
    label(frame, .14f, .85f, .026f * scale, "Up/Down Chapter    Left/Right Sequence    Enter Play    Esc Back", green);
}
} // namespace bof3
