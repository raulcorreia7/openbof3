#include <bof3/view/audio_ui_projector.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <format>

namespace bof3::view {

namespace {

inline constexpr f32 kSmpteTitleSafeMarginPct = 5.0f;

// Direct O(1) mapping from GamePhase ordinal to canonical UI screen identifier.
inline constexpr std::array<StrView, 11u> kPhaseScreenIds{{
    "title",
    "field_hud",
    "dialogue_box",
    "camp_menu",
    "shop_menu",
    "battle_hud",
    "world_map",
    "fishing_hud",
    "fairy_village",
    "cutscene",
    "ending",
}};

inline constexpr std::array<StrView, 3u> kTitleMenuOptions{{
    "New Game",
    "Continue",
    "Options",
}};

[[nodiscard]] Str ResolveScreenId(sim_world::GamePhase phase) {
    const auto idx = static_cast<usize>(phase);
    return Str{idx < kPhaseScreenIds.size() ? kPhaseScreenIds[idx] : StrView{"field_hud"}};
}

[[nodiscard]] u32 CountUnlockedGenes(const sim_party::PartySimulationState& party) noexcept {
    return static_cast<u32>(std::popcount(party.unlocked_genes_mask)) +
           static_cast<u32>(party.extra_unlocked_genes.size());
}

void PushBannerText(UiViewSnapshot& ui, u32 viewport_w, u32 viewport_h, Str text, f32 y_frac, u32 layer) {
    if (text.empty()) return;
    const f32 vw = static_cast<f32>(std::max(viewport_w, 320u));
    const f32 vh = static_cast<f32>(std::max(viewport_h, 240u));
    const f32 safe_x = vw * (kSmpteTitleSafeMarginPct * 0.01f);
    ui.text_commands.push_back(UiTextCommand{
        .utf8 = std::move(text),
        .x = safe_x,
        .y = vh * y_frac,
        .box_width = vw - safe_x * 2.0f,
        .box_height = vh * 0.14f,
        .font_scale = 1.0f,
        .color = {0.96f, 0.96f, 0.98f, 1.0f},
        .layer = layer,
    });
}

[[nodiscard]] Str ResolveShopItemName(u32 category, u32 item_id, const data::PrototypeCatalog* catalog) {
    if (catalog != nullptr) {
        const auto lookup = [item_id](const auto& table) -> Str {
            const auto all = table.All();
            const auto it = std::find_if(all.begin(), all.end(), [item_id](const auto& rec) noexcept {
                return rec.active && rec.retail_index == item_id && !rec.name.empty();
            });
            return it != all.end() ? it->name : Str{};
        };
        Str found{};
        switch (static_cast<sim_party::ItemCategory>(category)) {
        case sim_party::ItemCategory::Item:
            found = lookup(catalog->Items());
            break;
        case sim_party::ItemCategory::Weapon:
            found = lookup(catalog->Weapons());
            break;
        case sim_party::ItemCategory::Armor:
            found = lookup(catalog->Armors());
            break;
        case sim_party::ItemCategory::Accessory:
            found = lookup(catalog->Accessories());
            break;
        case sim_party::ItemCategory::Vital:
            break;
        }
        if (!found.empty()) return found;
    }
    return std::format("item_{}_{}", category, item_id);
}

[[nodiscard]] const data::ShopPrototype* LookupActiveShop(const data::PrototypeCatalog* catalog, u32 shop_id) noexcept {
    if (catalog == nullptr) return nullptr;
    const data::ShopPrototype* fallback = nullptr;
    for (const auto& s : catalog->Shops().All()) {
        if (!s.active) continue;
        if (s.retail_index == shop_id) return &s;
        if (fallback == nullptr && shop_id == 0u) fallback = &s;
    }
    return fallback;
}

void ProjectTitleUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.title.active = (ui.active_phase == sim_world::GamePhase::Title);
    ui.title.menu_cursor = input.title_cursor % static_cast<u32>(kTitleMenuOptions.size());
    ui.title.elapsed_ticks = input.title_elapsed_ticks;
    ui.title.new_game_started = input.title_new_game_started;
    ui.title.menu_options.reserve(kTitleMenuOptions.size());
    for (StrView opt : kTitleMenuOptions) ui.title.menu_options.emplace_back(opt);

    if (!ui.title.active) return;
    const Str selected{kTitleMenuOptions[ui.title.menu_cursor]};
    ui.bindings.push_back({.key = "title.cursor", .kind = sdk::kUIInt, .int_val = ui.title.menu_cursor});
    ui.bindings.push_back({.key = "title.elapsed_ticks", .kind = sdk::kUIInt, .int_val = ui.title.elapsed_ticks});
    ui.bindings.push_back({.key = "title.selected_option", .kind = sdk::kUIText, .text_val = selected});
    PushBannerText(ui, input.viewport_width, input.viewport_height, std::format("Title: {}", selected), 0.65f, 110u);
}

void ProjectPartySummary(const sim_party::PartySimulationState& party, UiViewSnapshot& ui) {
    ui.zenny = party.zenny;
    ui.active_party_count = party.field_order.size();
    ui.unlocked_genes_count = CountUnlockedGenes(party);

    for (const auto& rec : party.roster) {
        const bool is_active =
            std::find(party.field_order.begin(), party.field_order.end(), rec.record_slot) != party.field_order.end();
        ui.party_cards.push_back(PartyMemberCardView{
            .slot = rec.record_slot,
            .character_id = rec.character_id,
            .name = rec.name,
            .level = rec.level,
            .hp = rec.hp,
            .max_hp = rec.derived_stats.max_hp,
            .ap = rec.ap,
            .max_ap = rec.derived_stats.max_ap,
            .status_mask = rec.status,
            .master_id = rec.master_id,
            .active_in_party = is_active,
        });
    }

    ui.bindings.push_back({.key = "party.zenny", .kind = sdk::kUIInt, .int_val = ui.zenny});
    ui.bindings.push_back(
        {.key = "party.active_count", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.active_party_count)});
    ui.bindings.push_back(
        {.key = "party.genes_unlocked", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.unlocked_genes_count)});
}

void ProjectBattleUi(const sim_battle::BattleState& battle, const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.battle.active =
        (battle.phase != sim_battle::BattlePhase::Uninitialized) || (ui.active_phase == sim_world::GamePhase::Battle);
    ui.battle.encounter_id = battle.encounter_id;
    ui.battle.round = battle.round;
    ui.battle.command_cursor = input.battle_command_cursor;
    ui.battle.rounds_stepped = input.battle_rounds_stepped;
    ui.battle.elapsed_ticks = input.battle_elapsed_ticks;
    ui.battle.phase = battle.phase;
    ui.battle.outcome = battle.outcome;
    ui.battle.ex_turn_mode = battle.ex_turn_mode;
    ui.battle.reward_exp = battle.reward_exp;
    ui.battle.reward_zenny = battle.reward_zenny;
    ui.battle.turn_order = battle.turn_order;

    for (const auto& c : battle.combatants) {
        BattleCombatantBarView bar{
            .slot = c.slot,
            .name = c.name,
            .is_party = c.IsPlayer(),
            .is_boss = c.is_boss,
            .alive = c.IsAlive(),
            .is_dragon_form = c.IsDragonForm(),
            .dragon_form_id = c.dragon.form_id,
            .hp = c.hp,
            .max_hp = c.max_hp,
            .ap = c.ap,
            .max_ap = c.max_ap,
            .status_mask = c.status,
        };
        if (c.IsPlayer()) {
            ui.battle.party_bars.push_back(std::move(bar));
        } else {
            ui.battle.enemy_bars.push_back(std::move(bar));
        }
    }

    ui.bindings.push_back({.key = "battle.round", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.battle.round)});
    ui.bindings.push_back(
        {.key = "battle.encounter_id", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.battle.encounter_id)});
    ui.bindings.push_back(
        {.key = "battle.command_cursor", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.battle.command_cursor)});
    if (ui.active_phase == sim_world::GamePhase::Battle) {
        PushBannerText(ui, input.viewport_width, input.viewport_height,
                       std::format("Battle Round {} (Encounter {})", ui.battle.round, ui.battle.encounter_id), 0.06f,
                       115u);
    }
}

void ProjectShopUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.shop.active = (ui.active_phase == sim_world::GamePhase::Shop);
    ui.shop.shop_id = input.active_shop_id;
    ui.shop.selected_index = input.shop_selected_index;
    ui.shop.sell_mode = input.shop_sell_mode;
    ui.shop.transactions_completed = input.shop_transactions;
    ui.shop.last_zenny_delta = input.shop_last_zenny_delta;
    ui.shop.elapsed_ticks = input.shop_elapsed_ticks;
    if (input.party != nullptr) {
        ui.shop.discount_percent = input.party->ComputeActiveShopDiscountPercent(input.active_shop_id);
    }
    if (const auto* found = LookupActiveShop(input.catalog, input.active_shop_id); found != nullptr) {
        ui.shop.shop_id = found->retail_index;
        for (const auto& entry : found->stock) {
            const auto cat = static_cast<sim_party::ItemCategory>(entry.category);
            const i64 base_price = sim_party::LookupItemBasePrice(cat, entry.item_index, input.catalog);
            const i64 discounted = base_price - (base_price * static_cast<i64>(ui.shop.discount_percent)) / 100;
            const i64 owned = input.party != nullptr
                                  ? sim_party::CountInventoryItem(input.party->inventory, cat, entry.item_index)
                                  : 0;
            ui.shop.stock.push_back(ShopStockItemView{
                .category = entry.category,
                .item_id = entry.item_index,
                .name = ResolveShopItemName(entry.category, entry.item_index, input.catalog),
                .buy_price = discounted,
                .owned_count = owned,
            });
        }
    }
    if (!ui.shop.active) return;
    ui.bindings.push_back({.key = "shop.id", .kind = sdk::kUIInt, .int_val = ui.shop.shop_id});
    ui.bindings.push_back({.key = "shop.cursor", .kind = sdk::kUIInt, .int_val = ui.shop.selected_index});
    ui.bindings.push_back({.key = "shop.sell_mode", .kind = sdk::kUIBool, .flag_val = ui.shop.sell_mode});
    ui.bindings.push_back(
        {.key = "shop.stock_count", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.shop.stock.size())});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("Shop {} ({})", ui.shop.shop_id, ui.shop.sell_mode ? "Sell" : "Buy"), 0.08f, 115u);
}

void ProjectDialogueUi(const sim_world::DialogueStepper& dlg, u32 viewport_w, u32 viewport_h, UiViewSnapshot& ui) {
    const auto& st = dlg.State();
    ui.dialogue.active = (st.mode != sim_world::DialogueStepMode::Idle);
    ui.dialogue.dialogue_id = st.dialogue_id;
    ui.dialogue.i18n_key = st.i18n_key;
    ui.dialogue.visible_text = dlg.VisiblePageText();
    ui.dialogue.full_page_text = Str{dlg.CurrentPageFullText()};
    ui.dialogue.choices = st.choices;
    ui.dialogue.selected_choice = st.selected_choice;
    ui.dialogue.current_page = st.current_page;
    ui.dialogue.page_count = st.pages.size();
    ui.dialogue.mode = st.mode;
    ui.dialogue.translated = st.translated;
    ui.dialogue.fits_text_box = dlg.CurrentPageFitsBox();
    ui.dialogue.catalog_revision = st.catalog_revision;

    if (!ui.dialogue.visible_text.empty()) {
        const f32 vw = static_cast<f32>(std::max(viewport_w, 320u));
        const f32 vh = static_cast<f32>(std::max(viewport_h, 240u));
        const f32 safe_x = vw * (kSmpteTitleSafeMarginPct * 0.01f);
        ui.text_commands.push_back(UiTextCommand{
            .utf8 = ui.dialogue.visible_text,
            .x = safe_x,
            .y = vh * 0.72f,
            .box_width = vw - safe_x * 2.0f,
            .box_height = vh * 0.22f,
            .font_scale = 1.0f,
            .color = {0.96f, 0.96f, 0.98f, 1.0f},
            .layer = 120u,
        });
        ui.bindings.push_back({.key = "dialogue.text", .kind = sdk::kUIText, .text_val = ui.dialogue.visible_text});
        ui.bindings.push_back({.key = "dialogue.translated", .kind = sdk::kUIBool, .flag_val = ui.dialogue.translated});
    }
}

void ProjectCampUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.camp.active = (ui.active_phase == sim_world::GamePhase::Camp);
    ui.camp.rest_allowed = !input.camp_rest_blocked;
    ui.camp.menu_cursor = input.camp_cursor;
    ui.camp.rest_count = input.camp_rest_count;
    ui.camp.elapsed_ticks = input.camp_elapsed_ticks;
    ui.camp.unlocked_genes_count = ui.unlocked_genes_count;
    if (input.party != nullptr) {
        ui.camp.area_id = input.party->area_id;
        usize masters = 0u;
        for (u8 b : input.party->masters_met) masters += static_cast<usize>(std::popcount(b));
        ui.camp.known_masters_count = masters;
    }
    if (!ui.camp.active) return;
    ui.bindings.push_back({.key = "camp.cursor", .kind = sdk::kUIInt, .int_val = ui.camp.menu_cursor});
    ui.bindings.push_back({.key = "camp.rest_allowed", .kind = sdk::kUIBool, .flag_val = ui.camp.rest_allowed});
    ui.bindings.push_back({.key = "camp.rest_count", .kind = sdk::kUIInt, .int_val = ui.camp.rest_count});
    PushBannerText(
        ui, input.viewport_width, input.viewport_height,
        std::format("Camp (Genes: {}, Masters: {})", ui.camp.unlocked_genes_count, ui.camp.known_masters_count), 0.08f,
        115u);
}

void ProjectWorldMapUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    if (input.world_nav == nullptr) return;
    ui.world_map.active = (ui.active_phase == sim_world::GamePhase::WorldMap);
    ui.world_map.area_id = input.world_nav->current_area_id;
    ui.world_map.region_index = sim_world::FindWorldMapRegion(input.world_nav->current_area_id);
    ui.world_map.cell_x = input.world_nav->CellX();
    ui.world_map.cell_y = input.world_nav->CellY();
    ui.world_map.compass_heading = input.world_nav->compass_heading;
    ui.world_map.travel_mode = input.world_nav->travel_mode;
    ui.world_map.voyage_steps_remaining = input.world_nav->voyage_steps_remaining;
    ui.world_map.encounter_steps = input.world_nav->encounter_steps;
    ui.world_map.encounter_threshold = input.world_nav->encounter_threshold;
    ui.world_map.steps_taken = input.world_map_steps_taken;
    ui.world_map.elapsed_ticks = input.world_map_elapsed_ticks;
    ui.world_map.last_encounter_triggered = input.world_map_last_encounter;
    if (!ui.world_map.active) return;
    ui.bindings.push_back({.key = "world_map.area_id", .kind = sdk::kUIInt, .int_val = ui.world_map.area_id});
    ui.bindings.push_back({.key = "world_map.compass", .kind = sdk::kUIInt, .int_val = ui.world_map.compass_heading});
    ui.bindings.push_back({.key = "world_map.steps", .kind = sdk::kUIInt, .int_val = ui.world_map.steps_taken});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("World Map Region {} ({}, {})", ui.world_map.region_index, ui.world_map.cell_x,
                               ui.world_map.cell_y),
                   0.06f, 110u);
}

void ProjectFishingUi(const UiProjectionInput& input, bool unlocked_modern, UiViewSnapshot& ui) {
    if (input.fishing == nullptr) return;
    ui.fishing.active = (ui.active_phase == sim_world::GamePhase::Fishing);
    ui.fishing.phase = input.fishing->phase;
    ui.fishing.rod_index = input.fishing->rod_index;
    ui.fishing.lure_index = input.fishing->lure_index;
    ui.fishing.total_catches = input.fishing->total_catches;
    ui.fishing.total_score = sim_minigames::ComputeTotalFishingScore(input.fishing->best_catches, unlocked_modern);
    ui.fishing.angler_rank = sim_minigames::ComputeFishingRank(ui.fishing.total_score);
    ui.fishing.hooked_fish_index = input.fishing->hooked_fish_index;
    if (!ui.fishing.active) return;
    ui.bindings.push_back({.key = "fishing.phase", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.fishing.phase)});
    ui.bindings.push_back({.key = "fishing.total_catches", .kind = sdk::kUIInt, .int_val = ui.fishing.total_catches});
    ui.bindings.push_back(
        {.key = "fishing.score", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.fishing.total_score)});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("Fishing Rank {} (Score: {})", ui.fishing.angler_rank, ui.fishing.total_score), 0.06f,
                   110u);
}

void ProjectFairyVillageUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    if (input.fairy_village == nullptr) return;
    ui.fairy_village.active = (ui.active_phase == sim_world::GamePhase::FairyVillage);
    ui.fairy_village.active_fairies =
        static_cast<u32>(std::count_if(input.fairy_village->fairies.begin(), input.fairy_village->fairies.end(),
                                       [](const sim_minigames::FairyJobRecord& f) noexcept { return f.active; }));
    ui.fairy_village.food_stock = input.fairy_village->food_stock;
    ui.fairy_village.culture = input.fairy_village->culture;
    ui.fairy_village.job_progress = input.fairy_village->job_progress;
    ui.fairy_village.area_stage = input.fairy_village->area_stage;
    ui.fairy_village.room_count = input.fairy_village->rooms.size();
    ui.fairy_village.selected_fairy_slot = input.fairy_selected_slot;
    ui.fairy_village.selected_room_index = input.fairy_selected_room;
    ui.fairy_village.elapsed_ticks = input.fairy_elapsed_ticks;
    if (!ui.fairy_village.active) return;
    ui.bindings.push_back(
        {.key = "fairy_village.active_fairies", .kind = sdk::kUIInt, .int_val = ui.fairy_village.active_fairies});
    ui.bindings.push_back({.key = "fairy_village.culture", .kind = sdk::kUIInt, .int_val = ui.fairy_village.culture});
    ui.bindings.push_back(
        {.key = "fairy_village.food_stock", .kind = sdk::kUIInt, .int_val = ui.fairy_village.food_stock});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("Fairy Village (Fairies: {}, Culture: {})", ui.fairy_village.active_fairies,
                               ui.fairy_village.culture),
                   0.06f, 110u);
}

void ProjectCutsceneUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.cutscene.active = (ui.active_phase == sim_world::GamePhase::Cutscene);
    ui.cutscene.scenario_id = input.cutscene_scenario_id;
    ui.cutscene.sequence_active = input.cutscene_sequence_active;
    ui.cutscene.sequence_cursor = input.cutscene_sequence_cursor;
    ui.cutscene.elapsed_ticks = input.cutscene_elapsed_ticks;
    ui.cutscene.steps_executed = input.cutscene_steps_executed;
    ui.cutscene.completed = input.cutscene_completed;
    if (!ui.cutscene.active) return;
    ui.bindings.push_back({.key = "cutscene.scenario_id", .kind = sdk::kUIInt, .int_val = ui.cutscene.scenario_id});
    ui.bindings.push_back(
        {.key = "cutscene.cursor", .kind = sdk::kUIInt, .int_val = static_cast<i64>(ui.cutscene.sequence_cursor)});
    ui.bindings.push_back({.key = "cutscene.completed", .kind = sdk::kUIBool, .flag_val = ui.cutscene.completed});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("Cutscene SCENA{:02}", ui.cutscene.scenario_id), 0.80f, 115u);
}

void ProjectEndingUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.ending.active = (ui.active_phase == sim_world::GamePhase::Ending);
    ui.ending.credits_tick = input.ending_credits_tick;
    ui.ending.total_credits_ticks = std::max(input.ending_total_credits_ticks, 1u);
    ui.ending.scroll_progress = std::clamp(input.ending_scroll_progress, 0.0f, 1.0f);
    ui.ending.credits_complete = input.ending_credits_complete;
    if (input.party != nullptr) {
        ui.ending.play_hours = input.party->play_hours;
        ui.ending.play_minutes = input.party->play_minutes;
        ui.ending.play_seconds = input.party->play_seconds;
        ui.ending.battles_won = input.party->battle_count;
    }
    if (!ui.ending.active) return;
    ui.bindings.push_back({.key = "ending.credits_tick", .kind = sdk::kUIInt, .int_val = ui.ending.credits_tick});
    ui.bindings.push_back(
        {.key = "ending.scroll_progress", .kind = sdk::kUIFloat, .float_val = ui.ending.scroll_progress});
    ui.bindings.push_back({.key = "ending.complete", .kind = sdk::kUIBool, .flag_val = ui.ending.credits_complete});
    PushBannerText(ui, input.viewport_width, input.viewport_height,
                   std::format("Ending Credits ({:.0f}%)", ui.ending.scroll_progress * 100.0f), 0.45f, 115u);
}

void AppendFieldAudioCue(const sim_field::AudioCue& cue, AudioProjectionResult& out) {
    if (cue.kind == sim_field::AudioCueKind::StopSequence) {
        out.music_commands.push_back(
            {.kind = MusicCommandKind::Stop, .track_id = cue.cue_id, .gain = 0.0f, .loop = false});
        return;
    }
    if (cue.kind == sim_field::AudioCueKind::FadeOutBgm || cue.kind == sim_field::AudioCueKind::Decrescendo) {
        out.music_commands.push_back({
            .kind = MusicCommandKind::FadeOut,
            .track_id = cue.cue_id,
            .gain = 0.0f,
            .fade_ms = std::max<u32>(static_cast<u32>(cue.arg0) * 16u, 250u),
            .loop = false,
        });
        return;
    }
    if (cue.kind == sim_field::AudioCueKind::PlaySe || cue.kind == sim_field::AudioCueKind::QueueSeVolume ||
        cue.kind == sim_field::AudioCueKind::PlayDistanceCue) {
        sdk::SoundCue sc{};
        sc.sound_id = cue.cue_id;
        sc.gain = (cue.kind == sim_field::AudioCueKind::QueueSeVolume && cue.arg0 > 0u)
                      ? std::clamp(static_cast<f32>(cue.arg0) / 127.0f, 0.05f, 1.0f)
                      : 0.90f;
        sc.pitch = 1.0f;
        sc.spatial = (cue.kind == sim_field::AudioCueKind::PlayDistanceCue);
        out.sounds.push_back(sc);
        return;
    }
    out.music_commands.push_back({
        .kind = MusicCommandKind::Play,
        .track_id = cue.cue_id,
        .gain = 0.85f,
        .fade_ms = (cue.kind == sim_field::AudioCueKind::FadeInSequence) ? 400u : 0u,
        .loop = true,
    });
}

} // namespace

AudioProjectionResult AudioUiProjector::ProjectAudio(Span<const sim_field::AudioCue> field_cues,
                                                     Span<const sim_minigames::FishingAudioCue> fishing_cues,
                                                     sim_world::GamePhase phase,
                                                     const EnhancementPolicy& policy) const {
    AudioProjectionResult out{};
    const bool vanilla = policy.IsVanilla();
    out.vanilla_bypass = vanilla;
    out.reverb_mode = vanilla ? static_cast<u8>(sdk::kReverbHardware) : static_cast<u8>(sdk::kReverbStudio);
    out.reverb_preset = (phase == sim_world::GamePhase::Battle) ? 2u : 1u;
    out.mix_quality = vanilla ? sdk::kAudioMixQualityHardware16 : sdk::kAudioMixQualityStudioFloat32;
    out.sfx_ducking_enabled = !vanilla;

    for (const auto& cue : field_cues) {
        AppendFieldAudioCue(cue, out);
    }
    for (const auto& fcue : fishing_cues) {
        if (fcue.bgm_id != 0u) {
            out.music_commands.push_back(
                {.kind = MusicCommandKind::Play, .track_id = fcue.bgm_id, .gain = 0.85f, .fade_ms = 0u, .loop = false});
        }
        sdk::SoundCue sc{};
        sc.sound_id = 0x10000u + static_cast<u64>(fcue.kind) * 256u + fcue.area_se_id;
        sc.gain = (fcue.kind == sim_minigames::FishingAudioCueKind::TensionWarning) ? 0.95f : 0.80f;
        sc.pitch = (fcue.kind == sim_minigames::FishingAudioCueKind::ReelFast) ? 1.15f : 1.0f;
        out.sounds.push_back(sc);
    }
    return out;
}

UiViewSnapshot AudioUiProjector::ProjectUi(const UiProjectionInput& input, const EnhancementPolicy& policy) const {
    UiViewSnapshot ui{};
    const bool vanilla = policy.IsVanilla();
    ui.tick = input.tick;
    ui.vanilla_bypass = vanilla;
    ui.i18n_active = !vanilla && policy.i18n && input.i18n_catalog != nullptr;
    ui.rmlui_overlay_enabled = !vanilla && policy.rmlui_overlay;
    ui.title_safe_margin_pct = kSmpteTitleSafeMarginPct;

    const Str active_tag = ui.i18n_active ? input.i18n_catalog->ActiveLocaleTag() : Str{};
    ui.locale_tag = active_tag.empty() ? Str{"en-US"} : active_tag;

    if (input.phases != nullptr) {
        ui.active_phase = input.phases->Current();
        ui.phase_stack_depth = input.phases->Depth();
    }
    ui.phase_name = Str{sim_world::GamePhaseName(ui.active_phase)};
    ui.active_screen_id = ResolveScreenId(ui.active_phase);

    ui.bindings.push_back({.key = "phase.name", .kind = sdk::kUIText, .text_val = ui.phase_name});
    ui.bindings.push_back({.key = "ui.locale", .kind = sdk::kUIText, .text_val = ui.locale_tag});
    ui.bindings.push_back({.key = "ui.vanilla_bypass", .kind = sdk::kUIBool, .flag_val = ui.vanilla_bypass});

    ProjectTitleUi(input, ui);
    if (input.party != nullptr) ProjectPartySummary(*input.party, ui);
    if (input.battle != nullptr) ProjectBattleUi(*input.battle, input, ui);
    if (input.dialogue != nullptr) ProjectDialogueUi(*input.dialogue, input.viewport_width, input.viewport_height, ui);
    ProjectShopUi(input, ui);
    ProjectCampUi(input, ui);
    ProjectWorldMapUi(input, ui);
    ProjectFishingUi(input, !vanilla && policy.extended_limits, ui);
    ProjectFairyVillageUi(input, ui);
    ProjectCutsceneUi(input, ui);
    ProjectEndingUi(input, ui);
    return ui;
}

bool AudioUiProjector::SubmitToAudio(const sdk::HostServiceTable& services,
                                     const AudioProjectionResult& audio) const noexcept {
    if (!sdk::SupportsAudio(&services)) return false;
    const auto* a = services.audio;
    void* host = services.host;
    bool ok = (a->set_reverb == nullptr || a->set_reverb(host, audio.reverb_mode, audio.reverb_preset));
    if (sdk::SupportsAudioMixQuality(&services)) {
        sdk::SetAudioMixQuality(&services, audio.mix_quality, audio.sfx_ducking_enabled);
    }
    for (const auto& mc : audio.music_commands) {
        const bool is_play = (mc.kind == MusicCommandKind::Play);
        if (is_play && a->play_music != nullptr) {
            ok = a->play_music(host, mc.track_id, mc.gain, mc.loop) && ok;
        } else if (!is_play && a->stop_music != nullptr) {
            ok = a->stop_music(host, mc.fade_ms) && ok;
        }
    }
    if (a->play_sound != nullptr) {
        for (const auto& sc : audio.sounds) {
            ok = a->play_sound(host, &sc) && ok;
        }
    }
    return ok;
}

bool AudioUiProjector::SubmitToUi(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) const noexcept {
    if (!sdk::SupportsUI(&services)) return false;
    const auto* u = services.ui;
    void* host = services.host;
    bool ok =
        (!ui.rmlui_overlay_enabled || u->show_screen == nullptr || u->show_screen(host, ui.active_screen_id.c_str()));

    if (u->set_value != nullptr) {
        for (const auto& b : ui.bindings) {
            sdk::UIValue val{};
            val.kind = b.kind;
            val.flag = b.flag_val;
            val.integer = b.int_val;
            val.number = b.float_val;
            val.text = b.text_val.c_str();
            ok = u->set_value(host, b.key.c_str(), &val) && ok;
        }
    }
    if (sdk::SupportsUiDrawText(&services)) {
        for (const auto& tc : ui.text_commands) {
            sdk::UiTextDraw desc{};
            desc.struct_size = static_cast<u32>(sizeof(sdk::UiTextDraw));
            desc.flags = sdk::kUiTextFlagShadow | sdk::kUiTextFlagWrap;
            desc.utf8 = tc.utf8.data();
            desc.utf8_size = tc.utf8.size();
            desc.x = tc.x;
            desc.y = tc.y;
            desc.box_width = tc.box_width;
            desc.box_height = tc.box_height;
            desc.font_scale = tc.font_scale;
            desc.line_height = 20.0f;
            desc.color = tc.color;
            desc.shadow_color = {0.04f, 0.04f, 0.06f, 0.85f};
            desc.layer = tc.layer;
            ok = u->draw_text(host, &desc) && ok;
        }
    }
    return ok;
}

} // namespace bof3::view
