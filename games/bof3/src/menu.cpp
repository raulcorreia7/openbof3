#include "adventure.hpp"
#include "party_catalog.hpp"

#include <algorithm>

namespace bof3 {
using namespace engine::sim;
void Adventure::browse(usize& cursor, usize size, u32 keys) {
    if (!size) return;
    if (keys & HostInputUp) cursor = (cursor + size - 1) % size;
    if (keys & HostInputDown) cursor = (cursor + 1) % size;
}

Span<const Adventure::Entry> Adventure::choices(Page screen, bool dev_mode) {
    static constexpr auto title = std::to_array<Entry>({
        {"New Game", [](Adventure& a) { a.new_game(false); }},
        {"Load Diary",
         [](Adventure& a) {
             if (a.has_extra_save_slots())
                 a.open_save_slots(false, Page::Title);
             else
                 a.load();
         }},
        {"Settings", [](Adventure& a) { a.page = Page::Settings; }},
        {"Mods", [](Adventure& a) { a.page = Page::Mods; }},
        {"Developer Test Area", [](Adventure& a) { a.new_game(true); }},
        {"Quit", [](Adventure& a) { a.host.request_quit = true; }},
    });
    static constexpr auto retail_menu = std::to_array<Entry>({
        {"Items", [](Adventure& a) { a.open(Activity::Items); }},
        {"Equipment", [](Adventure& a) { a.open(Activity::Equipment); }},
        {"Skills", [](Adventure& a) { a.open(Activity::Skills); }},
        {"Party", [](Adventure& a) { a.open(Activity::Party); }},
        {"Settings", [](Adventure& a) { a.page = Page::Settings; }},
        {"Mods", [](Adventure& a) { a.page = Page::Mods; }},
        {"Save", [](Adventure& a) { a.open_save_slots(true, Page::Menu); }},
        {"Title", [](Adventure& a) { a.return_to_title(true); }},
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
             const auto& areas = a.content.areas;
             a.destination_spot = a.destination_region = 0;
             const auto mod_it = std::ranges::find(a.mod_areas_, a.game.grid->area_id, &FieldMap::area_id);
             if (mod_it != a.mod_areas_.end()) {
                 a.destination = areas.size() + 1u + static_cast<usize>(mod_it - a.mod_areas_.begin());
             } else {
                 a.destination = static_cast<usize>(std::ranges::find(areas, a.game.grid->area_id, &FieldMap::area_id) -
                                                    areas.begin());
             }
             a.page = Page::WorldMap;
         }},
        {"Settings", [](Adventure& a) { a.page = Page::Settings; }},
        {"Mods", [](Adventure& a) { a.page = Page::Mods; }},
        {"Cheats",
         [](Adventure& a) {
             for (auto& row : a.cheats.rows)
                 if (row.id == "skills"_id) row.value = all_skills(a.game);
             a.page = Page::Cheats;
         }},
        {"Media",
         [](Adventure& a) {
             if (a.host.media_names.empty())
                 a.notice("No media loaded");
             else
                 a.page = Page::Media;
         }},
        {"Battle", [](Adventure& a) { a.encounter(false); }},
        {"Boss", [](Adventure& a) { a.page = Page::Boss; }},
        {"Save", [](Adventure& a) { a.open_save_slots(true, Page::Menu); }},
        {"Load", [](Adventure& a) { a.open_save_slots(false, Page::Menu); }},
        {"Title", [](Adventure& a) { a.return_to_title(true); }},
        {"Name Entry",
         [](Adventure& a) {
             a.names.open(a.game);
             a.page = Page::NameEntry;
         }},
        {"Chapters",
         [](Adventure& a) {
             if (a.content.campaign.chapters.empty())
                 a.notice("Insert a game disc to browse chapters");
             else
                 a.page = Page::Chapters;
         }},
    });
    if (screen == Page::Title) return title;
    return dev_mode ? Span<const Entry>{menu} : Span<const Entry>{retail_menu};
}

void Adventure::select(u32 keys) {
    if (page == Page::Menu && (keys & (HostInputCancel | HostInputMenu))) {
        page = Page::Field;
        return;
    }
    if (page == Page::Title && !dev_mode_) {
        switch (title_phase_) {
        case TitlePhase::Mural:
            if (keys & (HostInputConfirm | HostInputMenu)) {
                title_phase_ = TitlePhase::Logo;
                title_timer_ = 0.0f;
            }
            return;
        case TitlePhase::Logo:
            if (keys & (HostInputConfirm | HostInputMenu)) {
                title_has_save_ = has_any_save();
                title_phase_ = TitlePhase::Choices;
                title_cursor = 0;
                title_timer_ = 0.0f;
            }
            return;
        case TitlePhase::Choices: {
            if (keys & HostInputCancel) {
                title_phase_ = TitlePhase::Logo;
                title_timer_ = 0.0f;
                return;
            }
            const usize count = title_has_save_ ? 2u : 1u;
            if (title_cursor >= count) title_cursor = 0u;
            browse(title_cursor, count, keys);
            if (keys & (HostInputConfirm | HostInputMenu)) {
                back = Page::Title;
                if (title_cursor == 0u)
                    new_game(false);
                else if (has_extra_save_slots())
                    open_save_slots(false, Page::Title);
                else
                    load();
            }
            return;
        }
        case TitlePhase::System:
            break;
        }
    }
    const auto entries = choices(page, is_dev_ui());
    auto& cursor = page == Page::Title ? title_cursor : menu_cursor;
    if (cursor >= entries.size()) cursor = 0u;
    browse(cursor, entries.size(), keys);
    const u32 activate_mask = page == Page::Title ? (HostInputConfirm | HostInputMenu) : HostInputConfirm;
    if (keys & activate_mask) {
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
    if (page == Page::Settings && menu.cursor < menu.rows.size() && menu.rows[menu.cursor].id == "controls"_id) {
        controls_cursor_ = 0u;
        page = Page::Controls;
        return;
    }
    const auto commit = menu.confirm();
    if (commit) {
        apply_option(commit->row_id, commit->new_value);
        if (page == Page::Settings) save_settings();
    }
}

void Adventure::unlock() {
    unlock_party(game);
    sync_gene_flags(game);
    for (const auto& item : stock.entries) {
        auto& count = game.inventory.items[item.proto_id];
        if (!count) count = 1;
    }
    apply_caps_to_inventory(game.world, game.inventory);
    for (auto& row : cheats.rows) {
        if (row.id == "skills"_id) row.value = 1;
        if (row.id == "unlock"_id) row.value = 0;
    }
    notice(is_whelp(game) ? "Items, genes and skills unlocked. Recruit allies after the train."
                          : "Party, items, genes and skills unlocked");
}

void Adventure::apply_option(StrId id, i32 value) {
    struct Binding {
        StrId id;
        void (*apply)(Adventure&, i32);
    };
    static constexpr auto modifiers = std::to_array<Binding>({
        {"speed"_id, [](Adventure& a, i32 v) { a.travel_speed = static_cast<f32>(v); }},
        {"language"_id, [](Adventure& a, i32 v) { a.locale.set_locale(languages[static_cast<usize>(v)]); }},
        {"font"_id, [](Adventure& a, i32 v) { a.disc_font = v != 0; }},
        {"master_vol"_id,
         [](Adventure& a, i32 v) {
             a.master_vol_ = static_cast<f32>(std::clamp(v, 0, 100)) * 0.01f;
             a.sync_audio_mix();
         }},
        {"music_vol"_id,
         [](Adventure& a, i32 v) {
             a.music_vol_ = static_cast<f32>(std::clamp(v, 0, 100)) * 0.01f;
             a.sync_audio_mix();
         }},
        {"sfx_vol"_id,
         [](Adventure& a, i32 v) {
             a.sfx_vol_ = static_cast<f32>(std::clamp(v, 0, 100)) * 0.01f;
             a.sync_audio_mix();
         }},
        {"mono"_id,
         [](Adventure& a, i32 v) {
             a.audio_mono_ = v != 0;
             a.sync_audio_mix();
         }},
        {"text_speed"_id,
         [](Adventure& a, i32 v) {
             a.text_speed_ = static_cast<usize>(std::clamp(v, 1, 4));
             a.scenario.set_text_speed(a.text_speed_);
         }},
        {"win_style"_id, [](Adventure& a, i32 v) { a.window_style_ = static_cast<u8>(std::clamp(v, 0, 4)); }},
        {"rumble"_id, [](Adventure& a, i32 v) { a.rumble_enabled_ = v != 0; }},
        {"safe"_id, [](Adventure& a, i32 v) { a.skip_encounters = v != 0; }},
        {"lures"_id, [](Adventure& a, i32 v) { a.activities.set_keep_lures(v != 0); }},
        {"skills"_id, [](Adventure& a, i32 v) { set_all_skills(a.game, v != 0); }},
        {"unlock"_id,
         [](Adventure& a, i32 v) {
             if (v) a.unlock();
         }},
        {"heal"_id, [](Adventure& a, i32 v) { a.heal_after_battle = v != 0; }},
    });
    const auto* const mod = std::ranges::find(modifiers, id, &Binding::id);
    if (mod != modifiers.end()) mod->apply(*this, value);
}

void Adventure::chapter_step(u32 keys) {
    if (keys & HostInputCancel) {
        page = Page::Menu;
        return;
    }
    const auto& chapters = content.campaign.chapters;
    const auto last = chapter_index;
    browse(chapter_index, chapters.size(), keys);
    if (last != chapter_index) sequence_index = 0;
    const auto& chapter = chapters[chapter_index];
    const auto count = chapter.entries.size();
    if (!count) return;
    if (keys & HostInputLeft) sequence_index = (sequence_index + count - 1) % count;
    if (keys & HostInputRight) sequence_index = (sequence_index + 1) % count;
    if (!(keys & HostInputConfirm)) return;
    const auto& [area, target] = chapter.entries[sequence_index];
    if (area >= content.areas.size() || target.scene >= chapter.scenes.size()) return;
    const auto& steps = chapter.scenes[target.scene].steps;
    if (target.step >= steps.size() || steps[target.step].dynamic) {
        notice("This scene needs a story event");
        return;
    }
    game.story = {};
    game.dispatch.return_stack.clear();
    game.set_chapter(static_cast<u32>(chapter_index));
    game.progress.active_scenario_id = chapter.id;
    travel(area);
    scenario.set_hero_name(hero_name(game));
    scenario.run(content, game.inventory.zenny, game.story, area, static_cast<u32>(chapter_index), target.scene,
                 target.step);
}

void Adventure::save_slots_step(u32 keys) {
    const bool saving = page == Page::Save;
    if (keys & HostInputCancel) {
        if (save_confirm_overwrite_ || save_confirm_delete_) {
            save_confirm_overwrite_ = false;
            save_confirm_delete_ = false;
            notice("Cancelled");
            return;
        }
        page = back;
        return;
    }
    if (keys & (HostInputLeft | HostInputRight | HostInputPrevious | HostInputNext)) {
        save_port_ ^= 1u;
        save_confirm_overwrite_ = false;
        save_confirm_delete_ = false;
        refresh_save_slots();
        return;
    }
    const usize prev_slot = save_slot_;
    browse(save_slot_, kSlotsPerCard, keys);
    if (save_slot_ != prev_slot) {
        save_confirm_overwrite_ = false;
        save_confirm_delete_ = false;
    }
    const auto& view = slot_views_[save_slot_];
    if (keys & HostInputAuxNorth) {
        save_confirm_overwrite_ = false;
        if (!view.occupied) {
            notice("Slot is empty");
            return;
        }
        if (!save_confirm_delete_) {
            save_confirm_delete_ = true;
            notice("Press Delete again to erase slot");
            return;
        }
        async_saver.wait_all();
        std::error_code ec;
        (void)std::filesystem::remove(slot_path(save_port_, static_cast<u32>(save_slot_)), ec);
        save_confirm_delete_ = false;
        refresh_save_slots();
        notice(ec ? "Delete failed" : "Slot deleted");
        return;
    }
    if (!(keys & HostInputConfirm)) return;
    save_confirm_delete_ = false;
    const auto dest = slot_path(save_port_, static_cast<u32>(save_slot_));
    if (saving) {
        if (view.occupied && !save_confirm_overwrite_) {
            save_confirm_overwrite_ = true;
            notice("Press Confirm again to overwrite");
            return;
        }
        save_confirm_overwrite_ = false;
        save_to_path(dest, true);
        return;
    }
    if (!view.occupied) {
        notice("Slot is empty");
        return;
    }
    if (view.corrupt) {
        notice("Invalid diary");
        return;
    }
    (void)load_from_path(dest, dest.filename().string());
}

void Adventure::controls_step(u32 keys) {
    const usize row_count = host.action_binding_labels.size() + 1u;
    if (controls_cursor_ >= row_count) controls_cursor_ = 0u;
    if (host.rebind_action_bit != 0u) {
        if (keys & HostInputCancel) {
            host.rebind_action_bit = 0u;
            notice("Rebind cancelled");
        }
        return;
    }
    if (keys & HostInputCancel) {
        page = Page::Settings;
        return;
    }
    browse(controls_cursor_, row_count, keys);
    if (!(keys & HostInputConfirm)) return;
    if (controls_cursor_ < host.action_binding_labels.size()) {
        host.rebind_action_bit = host.action_binding_labels[controls_cursor_].first;
        notice("Press a key... (Esc cancels)");
    } else {
        host.reset_bindings = true;
        notice("Controls reset to defaults");
    }
}
} // namespace bof3
