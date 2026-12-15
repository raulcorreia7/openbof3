#include "mod_menu.hpp"

#include <bof3/events.hpp>
#include <foundation/host/files.hpp>
#include <openbof3/sdk/pack.hpp>

#include "draw.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <limits>
#include <sstream>
#include <toml++/toml.hpp>

namespace bof3 {

namespace fs = std::filesystem;
using namespace engine::sim;
using namespace openbof3::sdk;

namespace {

// Use the VM budget as the upper bound on source and profile file reads.
Str read_script(const fs::path& path) {
    return fs::exists(path) ? foundation::host::read_file(path, LuauQuotas{}.max_memory_bytes) : Str{};
}

fs::path preferences(const fs::path& profile, StrView mod_id) {
    return profile / ("mod-" + std::to_string(StrId{mod_id}.hash) + ".toml");
}

Str display_value(const LuauOption& option, i32 value) {
    switch (option.kind) {
    case LuauOptionKind::Toggle:
        return value != 0 ? "On" : "Off";
    case LuauOptionKind::Choice:
        return option.choices[static_cast<usize>(value - 1)];
    case LuauOptionKind::Action:
        return "Run";
    case LuauOptionKind::Section:
    case LuauOptionKind::Submenu:
        return "Open  >";
    default:
        return std::to_string(value);
    }
}

} // namespace

bool ModMenu::discover(const fs::path& path) {
    std::vector<fs::path> paths;
    if (fs::exists(path / "mod.toml") || fs::exists(path / "pack.toml")) {
        paths.push_back(path);
    } else {
        for (const auto& entry : fs::directory_iterator(path)) {
            if (fs::exists(entry.path() / "mod.toml")) paths.push_back(entry.path());
        }
    }

    std::vector<PackManifest> manifests;
    auto& base = manifests.emplace_back();
    base.id = "bof3.base";
    base.kind = PackKind::Base;
    base.version = {0, 1, 0};
    base.sdk_api_version = {1, 0, 0};
    for (const auto& dir : paths) {
        const auto file = dir / (fs::exists(dir / "mod.toml") ? "mod.toml" : "pack.toml");
        auto parsed = parse_pack_manifest(read_script(file));
        if (!parsed || parsed->kind != PackKind::Mod || !parsed->replaces.empty()) {
            status_ = parsed ? "Expected an additive mod" : parsed.error().message;
            return false;
        }
        manifests.push_back(std::move(*parsed));
    }
    const auto plan = resolve_pack_load_order(manifests, {1, 0, 0});
    if (!plan) {
        status_ = plan.error().detail;
        return false;
    }
    for (const auto& pack : plan->order) {
        if (pack.kind != PackKind::Mod) continue;
        const auto it = std::ranges::find(manifests, pack.id, &PackManifest::id);
        const auto idx = static_cast<usize>(it - manifests.begin() - 1);
        packs_.push_back(Pack{pack.id, paths[idx] / "scripts", {}, {}, {}});
    }
    return true;
}

bool ModMenu::load(StrView mod_path, StrView profile_dir) {
    if (mod_path.empty()) {
        status_ = "No mod selected";
        return true;
    }
    profile_ = profile_dir;
    try {
        if (!discover(mod_path)) return false;
        std::vector<ModScriptSet> scripts;
        for (auto& pack : packs_) {
            pack.control = read_script(pack.scripts / "control.luau");
            scripts.push_back({pack.id, read_script(pack.scripts / "data.luau"),
                               read_script(pack.scripts / "data-updates.luau"),
                               read_script(pack.scripts / "data-final-fixes.luau"), pack.control});
        }
        auto loaded = host_.run_stage1_data(scripts);
        if (loaded) loaded = host_.run_stage2_control(scripts);
        if (!loaded) {
            status_ = loaded.error().message;
            return false;
        }
        for (auto& pack : packs_) {
            if (!populate(pack)) return false;
        }
    } catch (const std::exception& error) {
        status_ = error.what();
        return false;
    }
    if (packs_.size() == 1) selected_ = 0;
    show_page();
    status_ = packs_.empty() ? "No mod.toml found" : "Loaded " + packs_.front().id;
    return true;
}

bool ModMenu::reload() {
    if (packs_.empty()) return false;
    bool complete = true;
    try {
        for (auto& pack : packs_) {
            const auto path = pack.scripts / "control.luau";
            if (!fs::exists(path) && pack.control.empty()) continue;
            auto next = foundation::host::read_file(path, LuauQuotas{}.max_memory_bytes);
            const auto result = host_.reload_mod(pack.id, next);
            if (!result || !populate(pack)) {
                Str failure = !result ? result.error().message : status_;
                // Roll back to the previous known-good control script so a failed reload never leaves stale hooks.
                if (!pack.control.empty()) {
                    if (const auto rollback = host_.reload_mod(pack.id, pack.control); !rollback) {
                        failure += " (rollback failed: " + rollback.error().message + ")";
                    }
                    (void)populate(pack);
                }
                status_ = std::move(failure);
                complete = false;
                break;
            }
            pack.control = std::move(next);
        }
    } catch (const std::exception& error) {
        status_ = error.what();
        complete = false;
    }
    // Even a partial reload can invalidate page and row indices in earlier packs.
    pages_.clear();
    show_page();
    if (complete) status_ = "Reloaded " + packs_.front().id;
    world_.dispatcher().trigger(ModHotReloadedEvent{complete, status_});
    return complete;
}

bool ModMenu::populate(Pack& pack) {
    const auto settings = profile_.empty() ? toml::table{} : toml::parse(read_script(preferences(profile_, pack.id)));
    auto options = host_.options(pack.id);
    ankerl::unordered_dense::map<StrId, i32> values;
    for (const auto& option : options) {
        if (!option.editable()) continue;
        const auto restored = settings[option.id].value<i32>().value_or(option.initial);
        const auto value = std::clamp(restored, option.minimum, option.maximum);
        if (auto applied = host_.activate_option(pack.id, option.id, value); !applied) {
            status_ = applied.error().message;
            return false;
        }
        values.emplace(StrId{option.id}, value);
    }
    pack.options = std::move(options);
    pack.values = std::move(values);
    return true;
}

void ModMenu::persist(const Pack& pack) {
    if (profile_.empty()) return;
    toml::table settings;
    for (const auto& option : pack.options) {
        if (option.editable()) settings.insert(option.id, pack.values.at(StrId{option.id}));
    }
    std::ostringstream bytes;
    bytes << settings;
    foundation::host::replace_file(preferences(profile_, pack.id), bytes.str());
}

void ModMenu::show_page(StrView cursor_id) {
    editor_ = {};
    visible_.clear();
    if (!selected_) {
        for (const auto& pack : packs_) {
            auto& row = editor_.rows.emplace_back();
            row.label = pack.id;
            row.editable = false;
            if (pack.id == cursor_id) editor_.cursor = editor_.rows.size() - 1;
        }
        return;
    }
    const auto& pack = packs_[*selected_];
    const StrView parent = pages_.empty() ? StrView{} : StrView{pack.options[pages_.back()].id};
    for (usize index = 0; index < pack.options.size(); ++index) {
        const auto& option = pack.options[index];
        if (option.parent != parent) continue;
        if (!option.visible_when.empty() && pack.values.at(StrId{option.visible_when}) != option.equals) continue;
        const StrId id{option.id};
        const auto value = option.editable() ? pack.values.at(id) : 0;
        if (option.id == cursor_id) editor_.cursor = visible_.size();
        visible_.push_back(index);
        const bool wrap = option.kind == LuauOptionKind::Toggle || option.kind == LuauOptionKind::Choice;
        editor_.rows.push_back({id, option.label, value, option.minimum, option.maximum, option.step, value, wrap,
                                option.editable(), false});
    }
}

void ModMenu::activate(usize index) {
    auto& pack = packs_[*selected_];
    const auto& option = pack.options[index];
    if (option.page()) {
        pages_.push_back(index);
        show_page();
        return;
    }
    const auto event = editor_.confirm();
    if (option.editable() && (!event || event->old_value == event->new_value)) return;
    const i32 value = event ? event->new_value : 0;
    const auto result = host_.activate_option(pack.id, option.id, value);
    if (!result) {
        status_ = result.error().message;
        show_page(option.id);
        return;
    }
    status_ = result->empty() ? option.label + " applied" : *result;
    if (!event) return;
    pack.values.at(event->row_id) = value;
    try {
        persist(pack);
    } catch (const std::exception& error) {
        status_ = "Applied, unable to save: " + Str(error.what());
    }
    show_page(option.id);
}

bool ModMenu::input(u32 pressed_mask) {
    if ((pressed_mask & HostInputCancel) != 0) {
        if (editor_.cancel()) return true;
        if (!selected_) return false;
        const auto& pack = packs_[*selected_];
        if (!pages_.empty()) {
            const auto previous = pages_.back();
            pages_.pop_back();
            show_page(pack.options[previous].id);
            return true;
        }
        if (packs_.size() == 1) return false;
        selected_.reset();
        show_page(pack.id);
        return true;
    }
    if (editor_.rows.empty()) return true;
    if ((pressed_mask & HostInputUp) != 0) editor_.move_vertical(-1);
    if ((pressed_mask & HostInputDown) != 0) editor_.move_vertical(1);
    if ((pressed_mask & HostInputLeft) != 0) editor_.adjust_horizontal(-1);
    if ((pressed_mask & HostInputRight) != 0) editor_.adjust_horizontal(1);
    if ((pressed_mask & HostInputConfirm) == 0) return true;
    if (!selected_) {
        selected_ = editor_.cursor;
        show_page();
    } else {
        activate(visible_[editor_.cursor]);
    }
    return true;
}

void ModMenu::draw(engine::sim::HostBridge& host, f32 scale) const {
    auto& frame = host.frame;
    constexpr Vec4 cream{0.98f, 0.94f, 0.82f, 1};
    constexpr Vec4 gold{1, 0.79f, 0.36f, 1};
    constexpr Vec4 teal{0.37f, 0.88f, 0.81f, 1};
    const auto* pack = selected_ ? &packs_[*selected_] : nullptr;
    frame.status_banner = status_;
    frame.menu_editing = editing();
    draw_window(host, 0.12f, 0.1f, 0.76f, 0.8f);
    label(frame, 0.155f, 0.14f, 0.053f * scale, "Mods", gold);
    if (pack)
        label(frame, 0.33f, 0.15f, 0.033f * scale, pages_.empty() ? pack->id : pack->options[pages_.back()].label,
              teal);
    constexpr usize page_size = 8;
    const auto first = editor_.cursor / page_size * page_size;
    if (editor_.rows.size() > page_size) {
        const auto count = std::to_string(editor_.cursor + 1) + " / " + std::to_string(editor_.rows.size());
        label(frame, 0.73f, 0.155f, 0.027f * scale, count, cream);
    }
    for (usize i = first; i < std::min(editor_.rows.size(), first + page_size); ++i) {
        const auto& row = editor_.rows[i];
        const f32 y = 0.24f + static_cast<f32>(i - first) * 0.064f;
        const bool current = i == editor_.cursor;
        if (current) rect(frame, 0.145f, y - 0.01f, 0.71f, 0.056f, {0.08f, 0.24f, 0.33f, 1}, 11);
        label(frame, 0.17f, y, 0.034f * scale, row.label, current ? gold : cream);
        if (!pack) continue;
        const auto& option = pack->options[visible_[i]];
        const bool draft = editor_.is_editing_row(i);
        const auto number = draft ? row.draft_value : row.value;
        const Str value = display_value(option, number);
        if (option.kind == LuauOptionKind::Slider && option.maximum > option.minimum) {
            const auto offset = static_cast<f64>(number) - option.minimum;
            const auto range = static_cast<f64>(option.maximum) - option.minimum;
            rect(frame, 0.475f, y + 0.016f, 0.13f, 0.008f, {0.25f, 0.35f, 0.39f, 1}, 12);
            rect(frame, 0.475f, y + 0.016f, 0.13f * static_cast<f32>(offset / range), 0.008f, teal, 13);
        }
        label(frame, 0.64f, y, 0.034f * scale, draft ? "< " + value + " >" : value, draft ? gold : teal);
    }
    label(frame, 0.16f, 0.773f, 0.028f * scale, status_, cream);
    label(frame, 0.16f, 0.83f, 0.027f * scale,
          editing() ? "Left / Right   Adjust     Confirm   Apply     Cancel   Revert"
                    : "Up / Down   Browse     Confirm   Select     Cancel   Back",
          teal);
}

void ModMenu::apply_party(PartyRoster& party, MasterCatalog& masters, DragonGeneBank& genes) {
    const auto& prototypes = host_.prototypes();
    masters.sync_from_prototypes(prototypes);
    for (const auto& id : prototypes.ids("dragon_gene")) {
        const auto& flags = prototypes.find("dragon_gene", id)->flags;
        if (!flags.contains("base") || !flags.at("base")) genes.unlock(id);
    }
    auto& registry = world_.registry();
    usize slot = 0;
    for (const auto& id : prototypes.ids("party_member")) {
        const auto* member = prototypes.find("party_member", id);
        if (slot >= party.active.size()) {
            const auto entity = registry.create();
            registry.emplace<ActorStats>(entity);
            registry.emplace<CharacterProgression>(entity);
            registry.emplace<AbilityBook>(entity);
            registry.emplace<Transform>(entity);
            party_add_member(world_, party, entity);
        }
        if (slot >= party.active.size()) continue;
        const auto actor = party.active[slot++];
        const auto master = member->strings.find("master");
        if (master != member->strings.end() && masters.find(master->second)) {
            apprentice_to_master(world_, actor, registry.create(), master->second);
        }
        const auto level = member->numbers.find("level");
        if (level != member->numbers.end() && level->second > 1 && level->second <= std::numeric_limits<u32>::max()) {
            const auto required = character_xp_for_level(world_, actor, static_cast<u32>(level->second), prototypes);
            const auto current = registry.get_or_emplace<CharacterProgression>(actor).exp;
            grant_experience(world_, actor, required - current, GrowthProfile{}, masters, &prototypes);
        }
        const auto exp = member->numbers.find("exp");
        if (exp != member->numbers.end() && exp->second > 0 && exp->second < 0x1p53) {
            grant_experience(world_, actor, static_cast<i64>(exp->second), GrowthProfile{}, masters, &prototypes);
        }
    }
}

} // namespace bof3
