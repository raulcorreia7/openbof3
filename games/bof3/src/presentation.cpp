#include "adventure.hpp"
#include "draw.hpp"
#include "party_catalog.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"
#include "world_map.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

namespace bof3 {
using namespace engine::sim;
namespace {
constexpr Vec4 gold{1, .8f, .42f, 1};
constexpr Vec4 ivory{1, .965f, .86f, 1};
constexpr Vec4 green{.45f, .93f, .83f, 1};
constexpr Vec4 hp_green{.30f, .88f, .46f, 1};
constexpr Vec4 hp_amber{.96f, .76f, .24f, 1};
constexpr Vec4 hp_red{.94f, .28f, .26f, 1};
constexpr Vec4 ap_cyan{.34f, .76f, .98f, 1};
constexpr Vec4 royal_sel{.22f, .42f, .72f, .42f};

f32 fit_text_height(f32 desired, f32 aspect, f32 width_budget, usize chars) {
    const f32 limit = aspect * width_budget / (0.68f * static_cast<f32>(std::max<usize>(1u, chars)));
    return std::min(desired, limit);
}

Vec4 hp_gauge_color(f32 ratio) noexcept {
    if (ratio < 0.25f) return hp_red;
    if (ratio < 0.50f) return hp_amber;
    return hp_green;
}

Str menu_status_badges(const CharacterProgression* prog) {
    if (!prog) return {};
    Str out;
    const auto add = [&](bool active, StrView tag) {
        if (!active) return;
        if (!out.empty()) out += ' ';
        out += tag;
    };
    add(prog->poisoned, "PSN");
    add(prog->blind, "BLD");
    add(prog->confused, "CNF");
    add(prog->asleep, "SLP");
    add(prog->egg, "EGG");
    add(prog->berserk, "BSK");
    return out;
}

void selection(HostBridge& host, f32 x, f32 y, f32 width, f32 height, StrView text, bool current,
               f32 row_height = .054f) {
    auto& frame = host.frame;
    const f32 aspect = static_cast<f32>(host.width) / static_cast<f32>(std::max<u32>(host.height, 1u));
    const f32 cur_h = std::clamp(height * 1.15f, .024f, .036f);
    if (current) {
        rect(frame, x, y, width, row_height, royal_sel, 12);
        draw_cursor(host, x + .004f, y + (row_height - cur_h) * 0.5f, cur_h, 16);
    }
    const f32 text_x = x + .008f + (2.0f * cur_h) / aspect;
    label(frame, text_x, y + (row_height - height) * 0.45f, height, text, current ? gold : ivory);
}

void panel(HostBridge& host, StrView title, f32 scale) {
    auto& f = host.frame;
    draw_window(host, .10f, .075f, .8f, .85f);
    label(f, .14f, .114f, .049f * scale, title, gold);
}
} // namespace

void Adventure::render(f32 alpha) {
    auto& f = host.frame;
    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const auto scale = std::min(1.0f, aspect / 1.53f);
    f.window_style = window_style_;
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
    if (!mod_areas_.empty()) f.counters.emplace_back("mod_areas", mod_areas_.size());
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
    f.counters.emplace_back("master_vol", static_cast<usize>(std::lround(master_vol_ * 100.0f)));
    f.counters.emplace_back("text_speed", text_speed_);
    f.counters.emplace_back("win_style", window_style_);
    f.counters.emplace_back("rumble", rumble_enabled_ ? 1u : 0u);
    f.counters.emplace_back("fade_alpha",
                            static_cast<usize>(std::lround(std::clamp(game.fade.alpha, 0.0f, 1.0f) * 100.0f)));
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

    if (page == Page::NameEntry) {
        f.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    } else if (page == Page::Title ||
               (page != Page::Field && page != Page::Menu && back == Page::Title && page != Page::Battle)) {
        if (page != Page::Title && !content.art.empty()) draw_title_art(host);
    } else if (page != Page::Battle && page != Page::WorldMap) {
        const bool chrysm_visible =
            page == Page::Field && game.story.scenario == 0 && game.area.area_id == "area024" && game.story.scene == 5;
        const bool awakening = chrysm_visible && scenario.active() && game.story.step < 10;
        auto mode = FieldView::Play;
        if (page != Page::Field || (scenario.active() && game.area.area_id == "area025"))
            mode = FieldView::Background;
        else if (awakening)
            mode = FieldView::Awakening;
        else if (scenario.active())
            mode = FieldView::Dialogue;
        const Vec2 player = draw_field(field, game.world, game.area, game.roster, f, {host.width, host.height}, mode,
                                       game.clock.total_seconds, alpha, content.art);
        if (chrysm_visible) {
            const f32 size = .35f * scale;
            const auto base = player.y + size * .47f;
            draw_chrysm(host, player.x, base, size, 5);
            if (awakening && f.sprites.size() > whelp_pose && f.sprites[whelp_pose].height)
                draw_sprite(f, f.sprites[whelp_pose], {player.x, base - size * .29f}, size * .40f, aspect, true, 6);
        }
    }
    const auto menu_rows = choices(Page::Menu, is_dev_ui());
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
        f.counters.emplace_back("title_phase", std::to_underlying(title_phase_));
        draw_title_screen(host, std::to_underlying(title_phase_), title_timer_, title_cursor, title_has_save_,
                          locale.get("title.start"));
        break;
    case Page::Field:
        f.active_mode = game.grid == &gym ? "DevGym" : "Field";
        if (scenario.active()) {
            scenario.draw(host, scale);
            break;
        }
        if (message_time > 0) break;
        if (field.message_timer > 0) f.status_banner = field.message;
        break;
    case Page::Menu: {
        f.active_mode = "Menu";
        const usize active_cursor = menu_cursor < menu_rows.size() ? menu_cursor : 0u;
        f.counters.emplace_back("cursor", active_cursor);
        StrView menu_title = "Party menu";
        if (game.grid == &gym)
            menu_title = "Developer Test Area";
        else if (game.grid && !game.grid->display_name.empty())
            menu_title = game.grid->display_name;
        else if (!game.area.area_id.empty())
            menu_title = game.area.area_id;

        draw_menu_backdrop(host, 9);
        draw_window(host, 0.04f, 0.06f, 0.46f, 0.76f, true);
        draw_window(host, 0.04f, 0.84f, 0.46f, 0.11f, true);
        draw_window(host, 0.52f, 0.06f, 0.44f, 0.89f, true);

        // Left party cards window: up to four active party members with portraits and HP/AP gauges.
        const auto& reg = game.world.registry();
        const bool show_portraits = !content.art.empty() && !is_whelp(game);
        const usize shown = std::min<usize>(4u, game.roster.active.size());
        for (usize i = 0; i < shown; ++i) {
            const auto entity = game.roster.active[i];
            const auto* who = reg.try_get<MemberName>(entity);
            const auto* stats = reg.try_get<ActorStats>(entity);
            if (!stats) continue;
            const auto eff = compute_effective_stats(game.world, entity, game.items, game.roster.formation, i);
            const auto* prog = reg.try_get<CharacterProgression>(entity);
            const Str badges = menu_status_badges(prog);
            const Str name = who ? who->display() : std::format("Ally {}", i + 1u);

            const f32 cx = 0.056f;
            const f32 cy = 0.082f + 0.178f * static_cast<f32>(i);
            const f32 cw = 0.428f;
            const f32 ch = 0.166f;
            rect(f, cx, cy, cw, ch, {0.06f, 0.11f, 0.22f, 0.36f}, 12);

            f32 portrait_advance = 0.008f;
            if (show_portraits && who) {
                constexpr f32 portrait_h = 0.138f;
                draw_portrait(host, actor_index(who->name, static_cast<u32>(i)), cx + 0.008f, cy + 0.014f, portrait_h,
                              15);
                portrait_advance = portrait_h * (40.0f / 48.0f) / aspect + 0.018f;
            }
            const f32 info_x = cx + portrait_advance;
            const f32 info_w = cx + cw - 0.012f - info_x;

            label(f, info_x, cy + 0.010f, fit_text_height(0.029f * scale, aspect, info_w * 0.55f, name.size()), name,
                  stats->hp > 0 ? ivory : hp_red);
            if (!badges.empty()) {
                label(f, info_x + info_w * 0.46f, cy + 0.013f, 0.021f * scale, badges, hp_amber);
            }
            label(f, cx + cw - 0.095f, cy + 0.012f, 0.025f * scale, std::format("Lv {}", stats->level), gold);

            const i64 max_hp = std::max<i64>(1, eff.max_hp);
            const i64 max_ap = std::max<i64>(0, eff.max_ap);
            const f32 hp_ratio = std::clamp(static_cast<f32>(stats->hp) / static_cast<f32>(max_hp), 0.0f, 1.0f);
            const f32 ap_ratio =
                max_ap > 0 ? std::clamp(static_cast<f32>(stats->ap) / static_cast<f32>(max_ap), 0.0f, 1.0f) : 0.0f;

            label(f, info_x, cy + 0.050f, 0.023f * scale, std::format("HP  {} / {}", stats->hp, max_hp), ivory);
            draw_gauge(f, info_x, cy + 0.082f, info_w, 0.013f, hp_ratio, hp_gauge_color(hp_ratio), 14);
            label(f, info_x, cy + 0.104f, 0.023f * scale, std::format("AP  {} / {}", stats->ap, max_ap), green);
            draw_gauge(f, info_x, cy + 0.136f, info_w, 0.013f, ap_ratio, ap_cyan, 14);
        }

        // Bottom-left location, playtime, and Zenny summary window.
        label(f, 0.058f, 0.854f, fit_text_height(0.028f * scale, aspect, 0.42f, menu_title.size()), menu_title, gold);
        const auto total_sec = static_cast<u64>(std::max(0.0, game.clock.total_seconds));
        label(f, 0.058f, 0.900f, 0.025f * scale, std::format("{:02}:{:02}", total_sec / 60u, total_sec % 60u), ivory);
        label(f, 0.255f, 0.900f, 0.026f * scale, std::format("{} Zenny", game.inventory.zenny), green);

        // Right command menu with pointing-hand cursor.
        if (menu_rows.size() <= 8u) {
            for (usize i = 0; i < menu_rows.size(); ++i) {
                const f32 row_y = 0.11f + 0.095f * static_cast<f32>(i);
                selection(host, 0.545f, row_y, 0.39f, 0.030f * scale, menu_rows[i].title, i == active_cursor, 0.072f);
            }
        } else {
            constexpr usize column_rows = 12;
            for (usize i = 0; i < menu_rows.size(); ++i) {
                const f32 col_x = i < column_rows ? 0.538f : 0.746f;
                const f32 row_y = 0.092f + 0.068f * static_cast<f32>(i % column_rows);
                selection(host, col_x, row_y, 0.200f, 0.025f * scale, menu_rows[i].title, i == active_cursor, 0.056f);
            }
        }
        break;
    }
    case Page::Mods:
        f.active_mode = "Mods";
        mods.draw(host, scale);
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
        if (!content.areas.empty()) {
            draw_field(field, game.world, game.area, game.roster, f, {host.width, host.height}, FieldView::Background,
                       game.clock.total_seconds, alpha);
            if (game.story.scenario == 0 && game.area.area_id == "area024" && game.story.scene == 5)
                draw_chrysm(host, 0.56f, 0.62f, 0.36f * scale, 4u);
        }
        combat.draw(f, aspect);
        break;
    case Page::WorldMap:
        draw_world_map(host, content, destination, scale, game.progress.chapter_index, destination_region,
                       destination_spot, mod_areas_);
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
            selection(host, .14f, .20f + .07f * static_cast<f32>(i - first), .72f, .032f * scale, row, current == i);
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
    case Page::Save:
    case Page::Load:
        draw_save_slots(scale);
        break;
    case Page::Controls:
        draw_controls(scale);
        break;
    case Page::Settings:
    case Page::Cheats: {
        const bool config = page == Page::Settings;
        f.active_mode = config ? "Settings" : "Cheats";
        panel(host, f.active_mode, scale);
        const auto& menu = config ? settings : cheats;
        f.counters.emplace_back("cursor", menu.cursor);
        f.menu_editing = menu.is_editing();
        constexpr usize visible_rows = 7u;
        const usize count = menu.rows.size();
        const usize first =
            (count > visible_rows && menu.cursor > 3u) ? std::min(menu.cursor - 3u, count - visible_rows) : 0u;
        const usize end = std::min(first + visible_rows, count);
        static constexpr auto style_names = std::to_array<StrView>({"Classic", "Slate", "Forest", "Crimson", "Royal"});
        for (usize i = first; i < end; ++i) {
            const auto& row = menu.rows[i];
            const f32 y = .22f + .078f * static_cast<f32>(i - first);
            selection(host, .14f, y, .72f, .033f * scale, row.label, menu.cursor == i);
            const auto val = menu.is_editing_row(i) ? row.draft_value : row.value;
            Str value = val ? "On" : "Off";
            if (row.id == "unlock"_id) value = val ? "Apply" : "Ready";
            if (config && (row.id == "speed"_id || row.id == "text_speed"_id)) value = std::to_string(val) + "×";
            if (config && row.id == "language"_id) value = languages[static_cast<usize>(val)];
            if (config && (row.id == "master_vol"_id || row.id == "music_vol"_id || row.id == "sfx_vol"_id))
                value = std::format("{}%", val);
            if (config && row.id == "mono"_id) value = val ? "Mono" : "Stereo";
            if (config && row.id == "win_style"_id) value = style_names[static_cast<usize>(std::clamp(val, 0, 4))];
            if (config && row.id == "controls"_id) value = "Open >";
            label(f, .64f, y + .01f, .032f * scale, menu.is_editing_row(i) ? "< " + value + " >" : value, green);
        }
        if (count > visible_rows) {
            label(f, .78f, .12f, .025f * scale, std::format("{} / {}", menu.cursor + 1u, count), green);
        }
        label(f, .15f, .83f, .029f * scale,
              f.menu_editing ? "← →   Adjust      Enter   Apply      Esc   Revert" : "Enter   Select      Esc   Back",
              ivory);
        break;
    }
    }
    const f32 overlay_fade = std::max(game.fade.alpha, page == Page::Title ? title_fade_alpha_ : 0.0f);
    if (overlay_fade > 0.001f) {
        rect(f, 0.0f, 0.0f, 1.0f, 1.0f, {0.0f, 0.0f, 0.0f, std::clamp(overlay_fade, 0.0f, 1.0f)}, 90u);
    }
    if (message_time > 0 && !scenario.active() && page != Page::Mods && page != Page::Battle &&
        page != Page::Activity) {
        f.status_banner = message;
        draw_window_art(f, content.art, aspect, .05f, .905f, .90f, .082f, 22);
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
        selection(host, .14f, .22f + .067f * static_cast<f32>(i - start), .31f, .031f * scale,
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

void Adventure::draw_save_slots(f32 scale) {
    const bool saving = page == Page::Save;
    auto& frame = host.frame;
    frame.active_mode = saving ? "Save" : "Load";
    const auto& current = slot_views_[save_slot_];
    frame.counters.emplace_back("port", save_port_ + 1u);
    frame.counters.emplace_back("slot", save_slot_ + 1u);
    frame.counters.emplace_back("occupied", current.occupied ? 1u : 0u);
    frame.counters.emplace_back("confirm", (save_confirm_overwrite_ || save_confirm_delete_) ? 1u : 0u);
    panel(host, saving ? "Save Diary" : "Load Diary", scale);
    const StrView card_label = save_port_ == 0u ? "Card A   (Port 1)" : "Card B   (Port 2)";
    label(frame, .58f, .12f, .030f * scale, card_label, green);
    constexpr usize visible = 8u;
    const usize first = save_slot_ > 4u ? std::min(save_slot_ - 4u, kSlotsPerCard - visible) : 0u;
    for (usize i = first; i < first + visible; ++i) {
        const auto& view = slot_views_[i];
        Str text;
        if (!view.occupied) {
            text = std::format("Slot {:02}    Empty", i + 1u);
        } else if (view.corrupt) {
            text = std::format("Slot {:02}    Corrupted diary", i + 1u);
        } else {
            const auto& s = view.summary;
            const auto total_sec = static_cast<u64>(std::max(0.0, s.play_seconds));
            const auto mins = total_sec / 60u;
            const auto secs = total_sec % 60u;
            text = std::format("Slot {:02}    {}   Lv {}   Ch {:02}   {}   {} Z   {:02}:{:02}", i + 1u,
                               s.leader_name.empty() ? StrView{"Ryu"} : StrView{s.leader_name}, s.leader_level,
                               s.chapter + 1u, s.area_id, s.zenny, mins, secs);
        }
        selection(host, .14f, .20f + .068f * static_cast<f32>(i - first), .72f, .026f * scale, text, i == save_slot_);
    }
    StrView hint = "← → Card    ↑ ↓ Slot    Enter Select    B Delete    Esc Back";
    if (save_confirm_overwrite_)
        hint = "Enter   Confirm overwrite     Esc   Cancel";
    else if (save_confirm_delete_)
        hint = "Delete   Confirm erase     Esc   Cancel";
    label(frame, .14f, .83f, .026f * scale, hint, ivory);
}

void Adventure::draw_controls(f32 scale) {
    auto& frame = host.frame;
    frame.active_mode = "Controls";
    frame.counters.emplace_back("cursor", controls_cursor_);
    frame.counters.emplace_back("rebinding", host.rebind_action_bit != 0u ? 1u : 0u);
    panel(host, "Controls", scale);
    const auto action_label = [](u32 bit) -> StrView {
        switch (bit) {
        case HostInputUp:
            return "Move Up";
        case HostInputDown:
            return "Move Down";
        case HostInputLeft:
            return "Move Left";
        case HostInputRight:
            return "Move Right";
        case HostInputConfirm:
            return "Confirm / Talk";
        case HostInputCancel:
            return "Cancel / Menu";
        case HostInputMenu:
            return "Pause Menu";
        case HostInputAuxWest:
            return "Quick Shop";
        case HostInputAuxNorth:
            return "Battle / Delete";
        case HostInputSave:
            return "Quick Save";
        case HostInputLoad:
            return "Quick Load";
        case HostInputRewind:
            return "Rewind";
        case HostInputReload:
            return "Reload Mods";
        case HostInputNext:
            return "Camera Right / Next";
        case HostInputPrevious:
            return "Camera Left / Prev";
        case HostInputAction:
            return "Field Action";
        case HostInputLeader:
            return "Switch Leader";
        default:
            return "Action";
        }
    };
    const usize count = host.action_binding_labels.size() + 1u;
    constexpr usize visible = 8u;
    const usize first =
        (count > visible && controls_cursor_ > 4u) ? std::min(controls_cursor_ - 4u, count - visible) : 0u;
    const usize end = std::min(first + visible, count);
    for (usize i = first; i < end; ++i) {
        const f32 y = .20f + .068f * static_cast<f32>(i - first);
        if (i < host.action_binding_labels.size()) {
            const auto& [bit, keys_text] = host.action_binding_labels[i];
            const bool waiting = host.rebind_action_bit == bit;
            selection(host, .14f, y, .72f, .029f * scale, action_label(bit), i == controls_cursor_);
            label(frame, .56f, y + .01f, .028f * scale, waiting ? StrView{"Press key..."} : StrView{keys_text},
                  waiting ? gold : green);
        } else {
            selection(host, .14f, y, .72f, .029f * scale, "Reset to defaults", i == controls_cursor_);
        }
    }
    label(frame, .14f, .83f, .026f * scale,
          host.rebind_action_bit != 0u ? "Press any key to bind     Esc   Cancel"
                                       : "↑ ↓   Browse     Enter   Rebind     Esc   Back",
          ivory);
}
} // namespace bof3
