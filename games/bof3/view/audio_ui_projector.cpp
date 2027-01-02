#include <bof3/view/audio_ui_projector.hpp>
#include <bof3/view/ui_action_router.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstdio>
#include <format>
#include <utility>

namespace bof3::view {

const data::ShopPrototype* ResolveShopPrototype(const data::PrototypeCatalog* catalog, u32 shop_id) noexcept {
    if (catalog == nullptr) return nullptr;
    const data::ShopPrototype* fallback = nullptr;
    for (const auto& s : catalog->Shops().All()) {
        if (!s.active) continue;
        if (s.retail_index == shop_id) return &s;
        if (fallback == nullptr && shop_id == 0u) fallback = &s;
    }
    return fallback;
}

namespace {

[[nodiscard]] const char* ResolveScreenId(sim_world::GamePhase phase) noexcept {
    const auto screens = UiViewSnapshot::ManagedScreens();
    const auto index = std::to_underlying(phase);
    return index < screens.size() ? screens[index] : "";
}

constexpr usize kKeyBufSize = 48u;
constexpr usize kAreaKeyBufSize = 32u;
constexpr usize kSmallBufSize = 24u;
constexpr u32 kDefaultUiViewportWidth = 320u;
constexpr u32 kDefaultUiViewportHeight = 240u;
constexpr f32 kDefaultTitleSafeMarginPct = 5.0f;

template <typename T> void Bind(UiViewSnapshot& ui, StrView key, const T& value) {
    auto& entry = ui.AcquireBinding();
    entry.key.assign(key.data(), key.size());
    if constexpr (std::same_as<T, bool>) {
        entry.kind = sdk::kUIBool;
        entry.flag_val = value;
    } else if constexpr (std::integral<T>) {
        entry.kind = sdk::kUIInt;
        entry.int_val = static_cast<i64>(value);
    } else if constexpr (std::floating_point<T>) {
        entry.kind = sdk::kUIFloat;
        entry.float_val = value;
    } else {
        const StrView sv{value};
        entry.text_val.assign(sv.data(), sv.size());
    }
}

[[nodiscard]] StrView FormatStackKey(std::array<char, kKeyBufSize>& buf, StrView prefix, StrView suffix) noexcept {
    const usize p = std::min(prefix.size(), buf.size());
    const usize s = std::min(suffix.size(), buf.size() - p);
    std::copy(prefix.begin(), prefix.begin() + static_cast<::core::isize>(p), buf.begin());
    std::copy(suffix.begin(), suffix.begin() + static_cast<::core::isize>(s),
              buf.begin() + static_cast<::core::isize>(p));
    return {buf.data(), p + s};
}

[[nodiscard]] Str Label(const UiProjectionInput& input, const UiViewSnapshot& ui, StrView id, StrView fallback) {
    return ui.i18n_active ? input.i18n_catalog->Resolve(id, fallback) : Str{fallback};
}

[[nodiscard]] Str AreaName(const UiProjectionInput& input, const UiViewSnapshot& ui) {
    const u32 area = input.area_id.value_or(input.world_nav ? input.world_nav->current_area_id : ui.camp.area_id);
    if (ui.i18n_active) {
        std::array<char, kAreaKeyBufSize> key_buf{};
        const int n1 = std::snprintf(key_buf.data(), key_buf.size(), "game.area.%u", area);
        if (n1 > 0) {
            Str name = input.i18n_catalog->Resolve({key_buf.data(), static_cast<usize>(n1)}, {});
            if (!name.empty()) return name;
        }
        const int n2 = std::snprintf(key_buf.data(), key_buf.size(), "area.%u", area);
        if (n2 > 0) {
            std::array<char, kSmallBufSize> fb_buf{};
            const int fn = std::snprintf(fb_buf.data(), fb_buf.size(), "Area %u", area);
            return input.i18n_catalog->Resolve({key_buf.data(), static_cast<usize>(n2)},
                                               {fb_buf.data(), fn > 0 ? static_cast<usize>(fn) : 0u});
        }
    }
    std::array<char, kSmallBufSize> fb_buf{};
    const int fn = std::snprintf(fb_buf.data(), fb_buf.size(), "Area %u", area);
    return Str{fb_buf.data(), fn > 0 ? static_cast<usize>(fn) : 0u};
}

void BindMember(UiViewSnapshot& ui, usize index, const auto& member) {
    constexpr i64 kCriticalHealthDivisor = 10;
    constexpr i64 kLowHealthDivisor = 4;
    std::array<char, kSmallBufSize> base_buf{};
    const int base_len = std::snprintf(base_buf.data(), base_buf.size(), "party[%zu].", index);
    const StrView base{base_buf.data(), base_len > 0 ? static_cast<usize>(base_len) : 0u};
    std::array<char, kKeyBufSize> key_buf{};
    const bool low = member.hp <= member.max_hp / kLowHealthDivisor;
    Bind(ui, FormatStackKey(key_buf, base, "name"), StrView{member.name});
    Bind(ui, FormatStackKey(key_buf, base, "portrait_src"),
         member.character_id < kPartyPortraitSrc.size() ? kPartyPortraitSrc[member.character_id] : StrView{});
    Bind(ui, FormatStackKey(key_buf, base, "portrait_tag"), StrView{member.name});
    Bind(ui, FormatStackKey(key_buf, base, "hp"), member.hp);
    Bind(ui, FormatStackKey(key_buf, base, "max_hp"), member.max_hp);
    Bind(ui, FormatStackKey(key_buf, base, "ap"), member.ap);
    Bind(ui, FormatStackKey(key_buf, base, "max_ap"), member.max_ap);
    Bind(ui, FormatStackKey(key_buf, base, "is_critical_hp"), member.hp <= member.max_hp / kCriticalHealthDivisor);
    StrView status{};
    if (member.hp == 0) {
        status = "KO";
    } else if (low) {
        status = "Low HP";
    }
    Bind(ui, FormatStackKey(key_buf, base, "status_label"), status);
}

void BindFieldAndCamp(const UiProjectionInput& input, UiViewSnapshot& ui) {
    const StrView prefix = ui.camp.active ? StrView{"camp."} : StrView{"field."};
    std::array<char, kKeyBufSize> key_buf{};
    Bind(ui, FormatStackKey(key_buf, prefix, "area_name"), AreaName(input, ui));
    Bind(ui, FormatStackKey(key_buf, prefix, "currency"), ui.zenny);
    Bind(ui, "field.label.zenny", Label(input, ui, "ui.field.zenny", "Zenny"));
    if (!ui.camp.active) {
        Bind(ui, "field.label.play_time", Label(input, ui, "ui.field.play_time", "Play Time"));
        Bind(ui, "field.label.camp", Label(input, ui, "ui.field.camp", "Camp Menu"));
        Bind(ui, "field.label.settings", Label(input, ui, "ui.field.settings", "Settings"));
        Bind(ui, "field.can_camp", true);
        Bind(ui, "field.camp_glyph", StrView{"menu"});
    }
    usize count = 0u;
    if (const auto* party = input.party) {
        std::array<char, kSmallBufSize> clock_buf{};
        const int cn = std::snprintf(
            clock_buf.data(), clock_buf.size(), "%02u:%02u:%02u", static_cast<unsigned>(party->play_hours),
            static_cast<unsigned>(party->play_minutes), static_cast<unsigned>(party->play_seconds));
        Bind(ui, FormatStackKey(key_buf, prefix, "play_clock"),
             StrView{clock_buf.data(), cn > 0 ? static_cast<usize>(cn) : 0u});
        for (u32 id : party->field_order) {
            const auto card =
                std::ranges::find(ui.party_cards, sim_party::ResolveCharacterSlot(id), &PartyMemberCardView::slot);
            if (card == ui.party_cards.end()) continue;
            BindMember(ui, count, *card);
            const int ln = std::snprintf(key_buf.data(), key_buf.size(), "party[%zu].level", count++);
            Bind(ui, StrView{key_buf.data(), ln > 0 ? static_cast<usize>(ln) : 0u}, card->level);
        }
    }
    Bind(ui, "party.size", count);
    Bind(ui, FormatStackKey(key_buf, prefix, "ready"), true);
}

struct TextPlacement {
    f32 y, height;
    u32 layer;
};
constexpr TextPlacement kTitleBanner{0.65f, 0.14f, 110u}, kHudBanner{0.06f, 0.14f, 110u};
constexpr TextPlacement kBattleBanner{0.06f, 0.14f, 115u}, kMenuBanner{0.08f, 0.14f, 115u};
constexpr TextPlacement kDialogueBanner{0.72f, 0.22f, 120u}, kCutsceneBanner{0.80f, 0.14f, 115u};
constexpr TextPlacement kCreditsBanner{0.45f, 0.14f, 115u};

void PushBannerText(UiViewSnapshot& ui, StrView text, TextPlacement placement) {
    if (text.empty()) return;
    const auto width = static_cast<f32>(ui.viewport_width);
    const auto height = static_cast<f32>(ui.viewport_height);
    const f32 margin = width * ui.title_safe_margin_pct * 0.01f;
    auto& cmd = ui.AcquireTextCommand();
    cmd.utf8.assign(text.data(), text.size());
    cmd.x = margin;
    cmd.y = height * placement.y;
    cmd.box_width = width - margin * 2.0f;
    cmd.box_height = height * placement.height;
    cmd.layer = placement.layer;
}

[[nodiscard]] Str ResolveShopItemName(u32 category, u32 item_id, const data::PrototypeCatalog& catalog) {
    const auto fallback = [=] { return std::format("item_{}_{}", category, item_id); };
    const auto lookup = [&](const auto& table) {
        for (const auto& item : table.All()) {
            if (!item.active || item.retail_index != item_id || item.name.empty()) continue;
            if constexpr (requires { item.category_code; }) {
                if (item.category_code != category) continue;
            }
            return item.name;
        }
        return fallback();
    };
    using enum sim_party::ItemCategory;
    switch (static_cast<sim_party::ItemCategory>(category)) {
    case Item:
    case Vital:
        return lookup(catalog.Items());
    case Weapon:
        return lookup(catalog.Weapons());
    case Armor:
        return lookup(catalog.Armors());
    case Accessory:
        return lookup(catalog.Accessories());
    }
    return fallback();
}

void ProjectTitleUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.title.active = (ui.active_phase == sim_world::GamePhase::Title);
    if (ui.title.menu_options.empty()) {
        ui.title.menu_options = {"New Game", "Continue", "Options"};
    }
    ui.title.menu_cursor = input.title_cursor % static_cast<u32>(ui.title.menu_options.size());
    ui.title.elapsed_ticks = input.title_elapsed_ticks;
    ui.title.new_game_started = input.title_new_game_started;
    if (!ui.title.active) return;
    Bind(ui, "title.heading", Label(input, ui, "ui.title.heading", "Breath of Fire III"));
    Bind(ui, "title.new_game", Label(input, ui, "ui.title.new_game", ui.title.menu_options[0]));
    Bind(ui, "title.continue", Label(input, ui, "ui.title.continue", ui.title.menu_options[1]));
    Bind(ui, "title.settings", Label(input, ui, "ui.field.settings", "Settings"));
    Bind(ui, "title.has_save", false);
    Bind(ui, "title.continue_selected", false);
    Bind(ui, "title.ready", true);
    PushBannerText(ui, std::format("Title: {}", ui.title.menu_options[ui.title.menu_cursor]), kTitleBanner);
}

void ProjectPartySummary(const sim_party::PartySimulationState& party, UiViewSnapshot& ui) {
    ui.zenny = party.zenny;
    ui.active_party_count = party.field_order.size();
    ui.party_cards.reserve(party.roster.size());
    ui.unlocked_genes_count =
        static_cast<usize>(std::popcount(party.unlocked_genes_mask)) + party.extra_unlocked_genes.size();

    for (const auto& rec : party.roster) {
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
            .active_in_party =
                std::ranges::contains(party.field_order, rec.record_slot, sim_party::ResolveCharacterSlot),
        });
    }
}

Str BattleOptionName(const UiProjectionInput& input, StrView command) {
    if (!input.catalog) return {};
    if (command == "item" && input.battle_option) return ResolveShopItemName(0, input.battle_option, *input.catalog);
    const auto name = [&](const auto& table) -> Str {
        for (const auto& entry : table.All())
            if (entry.active && entry.retail_index == input.battle_option) return entry.name;
        return {};
    };
    if (command == "gene") return name(input.catalog->DragonGenes());
    if (command == "ability") return name(input.catalog->Abilities());
    return {};
}

void BindEnemyRoster(const UiProjectionInput& input, UiViewSnapshot& ui) {
    const auto& battle = ui.battle;
    bool has_boss = false;
    i64 selected = -1;
    usize count = 0u;
    for (const auto& enemy : battle.enemy_bars) {
        if (!enemy.alive) continue;
        if ((selected < 0 && input.battle_target < 0) || std::cmp_equal(input.battle_target, enemy.slot))
            selected = enemy.slot;
        const bool boss = enemy.is_boss && !has_boss;
        const Str prefix = boss ? "battle.boss." : std::format("battle.enemies[{}].", count++);
        Bind(ui, prefix + "index", enemy.slot);
        Bind(ui, prefix + "name", enemy.name);
        Bind(ui, prefix + "meter_id", std::format("{}:{}", enemy.slot, enemy.character_id));
        Bind(ui, prefix + "hp", enemy.hp);
        Bind(ui, prefix + "max_hp", enemy.max_hp);
        Bind(ui, prefix + "status_label", "");
        has_boss |= boss;
    }
    Bind(ui, "battle.selected_enemy", selected);
    Bind(ui, "battle.boss.active", has_boss);
    Bind(ui, "battle.enemies.size", count);
}

void BindBattle(const UiProjectionInput& input, UiViewSnapshot& ui) {
    constexpr std::pair<StrView, StrView> kLabels[] = {
        {"attack", "Attack"},    {"ability", "Ability"}, {"defend", "Defend"},   {"run", "Run"},     {"item", "Item"},
        {"gene", "Splice Gene"}, {"auto", "Auto"},       {"examine", "Examine"}, {"round", "Round"},
    };
    const auto& battle = ui.battle;
    const auto selected_command = kBattleCommands[battle.command_cursor % kBattleCommands.size()];
    const auto option = BattleOptionName(input, selected_command);
    for (const auto& [id, name] : kLabels) {
        const auto text = Label(input, ui, std::format("ui.battle.cmd.{}", id), name);
        Bind(ui, std::format("battle.label.{}", id), id == selected_command && !option.empty() ? option : Str{text});
    }
    Bind(ui, "battle.round", battle.round);
    Bind(ui, "battle.selected_command", Str{selected_command});
    Bind(ui, "battle.active_member", input.active_actor);
    Bind(ui, "battle.option", input.battle_option);
    Bind(ui, "battle.target", input.battle_target);
    Bind(ui, "party.size", battle.party_bars.size());
    for (usize i = 0u; i < battle.party_bars.size(); ++i) {
        const auto& member = battle.party_bars[i];
        BindMember(ui, i, member);
        Bind(ui, std::format("party[{}].slot", i), member.slot);
        const int body = member.is_dragon_form ? member.dragon_form_id : -1;
        Bind(ui, std::format("party[{}].meter_id", i), std::format("{}:{}", member.character_id, body));
    }
    BindEnemyRoster(input, ui);
    ui.document_ready = !battle.party_bars.empty();
    Bind(ui, "battle.ready", ui.document_ready);
    PushBannerText(ui, std::format("Battle Round {} (Encounter {})", ui.battle.round, ui.battle.encounter_id),
                   kBattleBanner);
}

void CaptureBattleInto(const UiProjectionInput& input, sim_world::GamePhase phase, BattleUiView& view) {
    const auto& battle = *input.battle;
    view.active = (battle.phase != sim_battle::BattlePhase::Uninitialized) || (phase == sim_world::GamePhase::Battle);
    view.encounter_id = battle.encounter_id;
    view.round = battle.round;
    view.command_cursor = input.battle_command_cursor;
    view.rounds_stepped = input.battle_rounds_stepped;
    view.elapsed_ticks = input.battle_elapsed_ticks;
    view.phase = battle.phase;
    view.outcome = battle.outcome;
    view.ex_turn_mode = battle.ex_turn_mode;
    view.reward_exp = battle.reward_exp;
    view.reward_zenny = battle.reward_zenny;
    view.turn_order.assign(battle.turn_order.begin(), battle.turn_order.end());
    view.party_bars.clear();
    view.enemy_bars.clear();

    for (const auto& c : battle.combatants) {
        BattleCombatantBarView bar{
            .slot = c.slot,
            .character_id = c.character_id,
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
        auto& bars = bar.is_party ? view.party_bars : view.enemy_bars;
        bars.push_back(std::move(bar));
    }
}

void CaptureShopInto(const UiProjectionInput& input, sim_world::GamePhase phase, ShopUiView& shop) {
    shop.active = (phase == sim_world::GamePhase::Shop);
    shop.shop_id = input.active_shop_id;
    shop.selected_index = input.shop_selected_index;
    shop.sell_mode = input.shop_sell_mode;
    shop.transactions_completed = input.shop_transactions;
    shop.last_zenny_delta = input.shop_last_zenny_delta;
    shop.elapsed_ticks = input.shop_elapsed_ticks;
    shop.discount_percent = 0;
    shop.stock.clear();
    if (!shop.active) return;
    if (const auto* found = ResolveShopPrototype(input.catalog, input.active_shop_id)) {
        shop.stock.reserve(found->stock.size());
        shop.shop_id = found->retail_index;
        const auto limits = input.party ? input.party->limits.rules : sim_rules::RuleLimits::UnlockedModern();
        shop.discount_percent = input.party ? input.party->ComputeActiveShopDiscountPercent(shop.shop_id)
                                            : sim_rules::ComputeShopDiscountPercent({});
        VisitShopStock(*found, input.party, shop.sell_mode, [&](const auto& entry) {
            const auto cat = static_cast<sim_party::ItemCategory>(entry.category);
            const i64 base_price = sim_party::LookupItemBasePrice(cat, entry.item_index, input.catalog);
            const i64 owned = input.party != nullptr
                                  ? sim_party::CountInventoryItem(input.party->inventory, cat, entry.item_index)
                                  : 0;
            shop.stock.push_back(ShopStockItemView{
                .category = entry.category,
                .item_id = entry.item_index,
                .name = ResolveShopItemName(entry.category, entry.item_index, *input.catalog),
                .buy_price = sim_rules::ComputeShopBuyPrice(base_price, shop.discount_percent, limits),
                .sell_price =
                    sim_rules::ComputeShopSellPrice(base_price, entry.category, entry.item_index, false, limits),
                .owned_count = owned,
            });
        });
    }
}

void BindShop(const UiProjectionInput& input, UiViewSnapshot& ui) {
    constexpr usize kShopValues = 7u;
    constexpr usize kItemValues = 4u;
    ui.bindings.reserve(ui.bindings.size() + kShopValues + kItemValues * ui.shop.stock.size());
    ui.document_ready = ui.shop.selected_index < ui.shop.stock.size();
    Bind(ui, "field.currency", ui.zenny);
    Bind(ui, "field.label.zenny", Label(input, ui, "ui.field.zenny", "Zenny"));
    Bind(ui, "shop.title",
         ui.shop.sell_mode ? Label(input, ui, "ui.shop.sell", "Sell") : Label(input, ui, "ui.shop.buy", "Buy"));
    Bind(ui, "shop.owned", Label(input, ui, "ui.shop.owned", "Owned"));
    Bind(ui, "shop.quantity", input.shop_quantity);
    Bind(ui, "shop.confirm_open", false);
    Bind(ui, "shop.items.size", ui.shop.stock.size());
    for (usize i = 0u; i < ui.shop.stock.size(); ++i) {
        const auto& item = ui.shop.stock[i];
        const Str prefix = std::format("shop.items[{}].", i);
        Bind(ui, prefix + "name", item.name);
        Bind(ui, prefix + "count", item.owned_count);
        Bind(ui, prefix + "price", ui.shop.sell_mode ? item.sell_price : item.buy_price);
        Bind(ui, prefix + "selected", i == ui.shop.selected_index);
    }
    PushBannerText(ui, std::format("Shop {} ({})", ui.shop.shop_id, ui.shop.sell_mode ? "Sell" : "Buy"), kMenuBanner);
}

void ProjectDialogueUi(const sim_world::DialogueStepper& dlg, const UiProjectionInput& input, UiViewSnapshot& ui) {
    const auto& st = dlg.State();
    ui.dialogue.active = (st.mode != sim_world::DialogueStepMode::Idle);
    ui.dialogue.dialogue_id = st.dialogue_id;
    ui.dialogue.i18n_key.assign(st.i18n_key.data(), st.i18n_key.size());
    const StrView full_text = dlg.CurrentPageFullText();
    ui.dialogue.full_page_text.assign(full_text.data(), full_text.size());
    if (ui.dialogue.active) {
        ui.dialogue.visible_text = dlg.VisiblePageText();
        ui.dialogue.choices.assign(st.choices.begin(), st.choices.end());
    } else {
        ui.dialogue.visible_text.clear();
        ui.dialogue.choices.clear();
    }
    ui.dialogue.selected_choice = st.selected_choice;
    ui.dialogue.current_page = st.current_page;
    ui.dialogue.page_count = st.pages.size();
    ui.dialogue.mode = st.mode;
    ui.dialogue.translated = st.translated;
    ui.dialogue.fits_text_box = dlg.CurrentPageFitsBox();
    ui.dialogue.catalog_revision = st.catalog_revision;

    if (ui.active_phase != sim_world::GamePhase::Dialogue) return;
    const bool choosing = st.mode == sim_world::DialogueStepMode::WaitingChoice;
    Bind(ui, "dialogue.body", ui.dialogue.visible_text);
    Bind(ui, "dialogue.speaker", "");
    Bind(ui, "dialogue.label.continue", Label(input, ui, "ui.dialogue.continue", "Continue"));
    Bind(ui, "dialogue.label.skip", Label(input, ui, "ui.dialogue.skip", "Skip / Back"));
    Bind(ui, "dialogue.choice_active", choosing);
    Bind(ui, "dialogue.choice_index", ui.dialogue.selected_choice);
    Bind(ui, "dialogue.choices.size", choosing ? st.choices.size() : 0u);
    if (choosing) {
        for (usize i = 0u; i < st.choices.size(); ++i) {
            Bind(ui, std::format("dialogue.choices[{}]", i), st.choices[i]);
        }
    }
    ui.document_ready = choosing || !ui.dialogue.visible_text.empty();
    Bind(ui, "dialogue.ready", ui.document_ready);
    PushBannerText(ui, ui.dialogue.visible_text, kDialogueBanner);
}

void BindCampLists(const UiProjectionInput& input, UiViewSnapshot& ui) {
    usize genes = 0u;
    usize skills = 0u;
    if (input.catalog && input.party) {
        for (const auto& gene : input.catalog->DragonGenes().All()) {
            if (!gene.active || !input.party->HasUnlockedGene(gene.retail_index)) continue;
            const Str key = std::format("camp.genes[{}].", genes++);
            Bind(ui, key + "name", gene.name);
            Bind(ui, key + "ap_cost", gene.ap_cost);
        }
        for (const auto id : input.party->inventory.ability_stock) {
            const auto abilities = input.catalog->Abilities().All();
            const auto ability = std::ranges::find(abilities, id, &data::AbilityPrototype::retail_index);
            if (ability == abilities.end() || !ability->active) continue;
            const Str key = std::format("camp.abilities[{}].", skills++);
            Bind(ui, key + "name", ability->name);
            Bind(ui, key + "ap_cost", ability->ap_cost);
        }
    }
    Bind(ui, "camp.genes.size", genes);
    Bind(ui, "camp.abilities.size", skills);
}

Str SelectedCampItem(const UiProjectionInput& input) {
    if (input.camp_cursor != kCampItem.slot || !input.camp_item || !input.party || !input.catalog ||
        input.camp_member >= input.party->field_order.size())
        return {};
    const auto* member = input.party->FindCharacterById(input.party->field_order[input.camp_member]);
    if (!member) return {};
    return std::format("{} / {}", ResolveShopItemName(0, input.camp_item, *input.catalog), member->name);
}

void ProjectCampUi(const UiProjectionInput& input, UiViewSnapshot& ui) {
    ui.camp.active = (ui.active_phase == sim_world::GamePhase::Camp);
    ui.camp.rest_allowed = !input.camp_rest_blocked;
    ui.camp.menu_cursor = input.camp_cursor;
    ui.camp.rest_count = input.camp_rest_count;
    ui.camp.elapsed_ticks = input.camp_elapsed_ticks;
    ui.camp.unlocked_genes_count = ui.unlocked_genes_count;
    if (input.party != nullptr) {
        ui.camp.area_id = input.area_id.value_or(input.party->area_id);
        usize masters = 0u;
        for (u8 b : input.party->masters_met) masters += static_cast<usize>(std::popcount(b));
        ui.camp.known_masters_count = masters;
    }
    if (!ui.camp.active) return;
    Bind(ui, "camp.label.title", Label(input, ui, "ui.camp.title", "Camp Menu"));
    Bind(ui, "camp.label.genes", Label(input, ui, "ui.camp.genes", "Dragon Genes"));
    Bind(ui, "camp.label.stock", Label(input, ui, "ui.camp.stock", "Skills"));
    BindCampLists(input, ui);
    const auto item = SelectedCampItem(input);
    StrView selected;
    usize count = 0u;
    for (const auto& [slot, label] : kCampCommands) {
        const auto key = std::format("camp.commands[{}].", count++);
        Bind(ui, key + "name", slot == kCampItem.slot && !item.empty() ? StrView{item} : label);
        Bind(ui, key + "disabled", slot == kCampRest.slot && !ui.camp.rest_allowed);
        Bind(ui, key + "selected", slot == ui.camp.menu_cursor);
        if (slot == ui.camp.menu_cursor) selected = label;
    }
    Bind(ui, "camp.active_tab", selected);
    Bind(ui, "camp.commands.size", count);
    PushBannerText(
        ui, std::format("Camp (Genes: {}, Masters: {})", ui.camp.unlocked_genes_count, ui.camp.known_masters_count),
        kMenuBanner);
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
    Bind(ui, "world.region_name", AreaName(input, ui));
    Bind(ui, "world.coords", std::format("{}, {}", ui.world_map.cell_x, ui.world_map.cell_y));
    const bool desert = ui.world_map.travel_mode == sim_world::TravelMode::DesertCrossing;
    Bind(ui, "world.desert_active", desert);
    Bind(ui, "world.desert_water", desert ? input.world_nav->desert.water_reserve : 0u);
    PushBannerText(ui,
                   std::format("World Map Region {} ({}, {})", ui.world_map.region_index, ui.world_map.cell_x,
                               ui.world_map.cell_y),
                   kHudBanner);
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
    constexpr std::array<StrView, 8u> kStates{
        "Ready", "Casting", "In flight", "Floating", "Hooked", "Landed", "Line broke", "Escaped",
    };
    const auto state = static_cast<usize>(ui.fishing.phase);
    Bind(ui, "fishing.state", state < kStates.size() ? Str{kStates[state]} : Str{});
    Bind(ui, "fishing.spot_name", AreaName(input, ui));
    Bind(ui, "fishing.rod_name", input.fishing->equipped_rod_name);
    Bind(ui, "fishing.lure_name", input.fishing->equipped_lure_name);
    Bind(ui, "fishing.lure_count", input.fishing->lure_stock);
    Bind(ui, "fishing.points", ui.fishing.total_score);
    ui.document_ready = !input.fishing->equipped_rod_name.empty() && !input.fishing->equipped_lure_name.empty();
    Bind(ui, "fishing.ready", ui.document_ready);
    PushBannerText(ui, std::format("Fishing Rank {} (Score: {})", ui.fishing.angler_rank, ui.fishing.total_score),
                   kHudBanner);
}

void BindVillageJobs(const sim_minigames::FairyVillageState& village, UiViewSnapshot& ui) {
    constexpr u8 kFirstExtendedRoomJob = 12u;
    constexpr u8 kOnExpedition = 1u;
    usize active_jobs = 0u;
    usize expeditions = 0u;
    const auto& rooms = village.rooms;
    for (const auto& fairy : village.fairies) {
        if (!fairy.active || fairy.job_type == 0u) continue;
        ++active_jobs;
        if (fairy.record_state != kOnExpedition) continue;
        if (fairy.job_type > sim_minigames::kFairyClassicRoomCount && fairy.job_type < kFirstExtendedRoomJob) continue;
        const auto room = fairy.job_type < kFirstExtendedRoomJob
                              ? fairy.job_type - 1u
                              : sim_minigames::kFairyClassicRoomCount + fairy.job_type - kFirstExtendedRoomJob;
        if (room < rooms.size() && rooms[room].type == sim_minigames::FairyRoomType::Explorer) ++expeditions;
    }
    Bind(ui, "fairy.active_jobs", active_jobs);
    Bind(ui, "fairy.expeditions", expeditions);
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
    Bind(ui, "fairy.population", ui.fairy_village.active_fairies);
    Bind(ui, "fairy.culture", ui.fairy_village.culture);
    Bind(ui, "fairy.food", ui.fairy_village.food_stock);
    BindVillageJobs(*input.fairy_village, ui);
    PushBannerText(ui,
                   std::format("Fairy Village (Fairies: {}, Culture: {})", ui.fairy_village.active_fairies,
                               ui.fairy_village.culture),
                   kHudBanner);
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
    Bind(ui, "cutscene.scenario_id", ui.cutscene.scenario_id);
    Bind(ui, "cutscene.cursor", ui.cutscene.sequence_cursor);
    Bind(ui, "cutscene.completed", ui.cutscene.completed);
    PushBannerText(ui, std::format("Cutscene SCENA{:02}", ui.cutscene.scenario_id), kCutsceneBanner);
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
    Bind(ui, "ending.credits_tick", ui.ending.credits_tick);
    Bind(ui, "ending.scroll_progress", ui.ending.scroll_progress);
    Bind(ui, "ending.complete", ui.ending.credits_complete);
    constexpr float kPercentScale = 100.0f;
    PushBannerText(ui, std::format("Ending Credits ({:.0f}%)", ui.ending.scroll_progress * kPercentScale),
                   kCreditsBanner);
}

constexpr u32 kCueTickMs = 16u;
constexpr u32 kMinFadeOutMs = 250u;
constexpr u32 kSequenceFadeInMs = 400u;
constexpr f32 kMaxCueVolume = 127.0f;
constexpr f32 kMinCueGain = 0.05f;
constexpr f32 kFieldCueGain = 0.90f;
constexpr f32 kMusicGain = 0.85f;
constexpr u64 kFishingSoundBase = 0x10000u;
constexpr u64 kFishingSoundStride = 256u;
constexpr f32 kTensionWarningGain = 0.95f;
constexpr f32 kFishingCueGain = 0.80f;
constexpr f32 kFastReelPitch = 1.15f;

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
            .fade_ms = std::max<u32>(static_cast<u32>(cue.arg0) * kCueTickMs, kMinFadeOutMs),
            .loop = false,
        });
        return;
    }
    if (cue.kind == sim_field::AudioCueKind::PlaySe || cue.kind == sim_field::AudioCueKind::QueueSeVolume ||
        cue.kind == sim_field::AudioCueKind::PlayDistanceCue) {
        sdk::SoundCue sc{};
        sc.sound_id = cue.cue_id;
        sc.gain = (cue.kind == sim_field::AudioCueKind::QueueSeVolume && cue.arg0 > 0u)
                      ? std::clamp(static_cast<f32>(cue.arg0) / kMaxCueVolume, kMinCueGain, 1.0f)
                      : kFieldCueGain;
        sc.pitch = 1.0f;
        sc.spatial = (cue.kind == sim_field::AudioCueKind::PlayDistanceCue);
        out.sounds.push_back(sc);
        return;
    }
    out.music_commands.push_back({
        .kind = MusicCommandKind::Play,
        .track_id = cue.cue_id,
        .gain = kMusicGain,
        .fade_ms = (cue.kind == sim_field::AudioCueKind::FadeInSequence) ? kSequenceFadeInMs : 0u,
        .loop = true,
    });
}

} // namespace

void AudioProjectionResult::ClearForReuse() noexcept {
    sounds.clear();
    music_commands.clear();
    reverb_mode = sdk::kReverbHardware;
    reverb_preset = 0u;
    mix_quality = sdk::kAudioMixQualityHardware16;
    sfx_ducking_enabled = false;
    vanilla_bypass = false;
}

void AudioUiProjector::ProjectAudioInto(Span<const sim_field::AudioCue> field_cues,
                                        Span<const sim_minigames::FishingAudioCue> fishing_cues,
                                        sim_world::GamePhase phase, const EnhancementPolicy& policy,
                                        AudioProjectionResult& out) {
    out.ClearForReuse();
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
            out.music_commands.push_back({.kind = MusicCommandKind::Play,
                                          .track_id = fcue.bgm_id,
                                          .gain = kMusicGain,
                                          .fade_ms = 0u,
                                          .loop = false});
        }
        sdk::SoundCue sc{};
        sc.sound_id = kFishingSoundBase + static_cast<u64>(fcue.kind) * kFishingSoundStride + fcue.area_se_id;
        sc.gain =
            (fcue.kind == sim_minigames::FishingAudioCueKind::TensionWarning) ? kTensionWarningGain : kFishingCueGain;
        sc.pitch = (fcue.kind == sim_minigames::FishingAudioCueKind::ReelFast) ? kFastReelPitch : 1.0f;
        out.sounds.push_back(sc);
    }
}

Span<const char* const> UiViewSnapshot::ManagedScreens() noexcept {
    // The base pack has no document for cutscenes or credits.
    static constexpr auto kDocuments = [] {
        using enum sim_world::GamePhase;
        std::array<const char*, std::to_underlying(Cutscene)> ids{};
        ids[std::to_underlying(Title)] = "title_screen";
        ids[std::to_underlying(Field)] = "field_hud";
        ids[std::to_underlying(Dialogue)] = "dialogue_overlay";
        ids[std::to_underlying(Camp)] = "camp_menu";
        ids[std::to_underlying(Shop)] = "shop_menu";
        ids[std::to_underlying(Battle)] = "battle_hud";
        ids[std::to_underlying(WorldMap)] = "world_map";
        ids[std::to_underlying(Fishing)] = "fishing_hud";
        ids[std::to_underlying(FairyVillage)] = "fairy_village";
        return ids;
    }();
    static_assert(!std::ranges::contains(kDocuments, nullptr));
    return kDocuments;
}

StrView UiViewSnapshot::Document() const noexcept {
    const StrView id = ResolveScreenId(active_phase);
    return rmlui_overlay_enabled && document_ready && id == active_screen_id ? id : StrView{};
}

UiBindingEntry& UiViewSnapshot::AcquireBinding() {
    if (!m_consumed_bindings.empty()) {
        auto& entry = bindings.emplace_back(std::move(m_consumed_bindings.back()));
        m_consumed_bindings.pop_back();
        entry.key.clear();
        entry.text_val.clear();
        entry.kind = sdk::kUIText;
        entry.flag_val = false;
        entry.int_val = 0;
        entry.float_val = 0.0;
        return entry;
    }
    return bindings.emplace_back();
}

UiTextCommand& UiViewSnapshot::AcquireTextCommand() {
    if (!m_consumed_text_commands.empty()) {
        auto& cmd = text_commands.emplace_back(std::move(m_consumed_text_commands.back()));
        m_consumed_text_commands.pop_back();
        auto reused = std::move(cmd.utf8);
        reused.clear();
        cmd = UiTextCommand{};
        cmd.utf8 = std::move(reused);
        return cmd;
    }
    return text_commands.emplace_back();
}

void UiViewSnapshot::ClearForReuse() noexcept {
    tick = 0u;
    viewport_width = kDefaultUiViewportWidth;
    viewport_height = kDefaultUiViewportHeight;
    active_phase = sim_world::GamePhase::Title;
    phase_name.clear();
    phase_stack_depth = 0u;
    active_screen_id.clear();
    locale_tag.assign("en-US");
    title_safe_margin_pct = kDefaultTitleSafeMarginPct;
    i18n_active = false;
    rmlui_overlay_enabled = false;
    document_ready = true;
    vanilla_bypass = false;
    zenny = 0;
    active_party_count = 0u;
    unlocked_genes_count = 0u;
    party_cards.clear();
    title.active = false;
    title.menu_cursor = 0u;
    title.elapsed_ticks = 0u;
    title.new_game_started = false;
    battle.active = false;
    battle.party_bars.clear();
    battle.enemy_bars.clear();
    dialogue.active = false;
    dialogue.choices.clear();
    shop.active = false;
    shop.stock.clear();
    camp = {};
    world_map = {};
    fishing = {};
    fairy_village = {};
    cutscene = {};
    ending = {};
    if (!bindings.empty()) {
        for (auto& b : bindings) m_consumed_bindings.push_back(std::move(b));
        bindings.clear();
    }
    if (!text_commands.empty()) {
        for (auto& t : text_commands) m_consumed_text_commands.push_back(std::move(t));
        text_commands.clear();
    }
}

void AudioUiProjector::ProjectUiInto(const UiProjectionInput& input, const EnhancementPolicy& policy,
                                     UiViewSnapshot& ui) {
    ui.ClearForReuse();
    ui.tick = input.tick;
    ui.viewport_width = std::max(input.viewport_width, ui.viewport_width);
    ui.viewport_height = std::max(input.viewport_height, ui.viewport_height);
    ui.vanilla_bypass = policy.IsVanilla();
    ui.i18n_active = !ui.vanilla_bypass && policy.i18n && input.i18n_catalog != nullptr;
    ui.rmlui_overlay_enabled = !ui.vanilla_bypass && policy.rmlui_overlay;

    if (ui.i18n_active) {
        const Str active_tag = input.i18n_catalog->ActiveLocaleTag();
        if (!active_tag.empty()) ui.locale_tag = active_tag;
    }

    if (input.phases != nullptr) {
        ui.active_phase = input.phases->Current();
        ui.phase_stack_depth = input.phases->Depth();
    }
    const StrView phase_sv = sim_world::GamePhaseName(ui.active_phase);
    ui.phase_name.assign(phase_sv.data(), phase_sv.size());
    ui.active_screen_id.assign(ResolveScreenId(ui.active_phase));
    constexpr usize kBaseValues = 32u;
    if (ui.bindings.capacity() < kBaseValues) ui.bindings.reserve(kBaseValues);

    Bind(ui, "phase.name", StrView{ui.phase_name});
    Bind(ui, "ui.locale", StrView{ui.locale_tag});
    Bind(ui, "ui.vanilla_bypass", ui.vanilla_bypass);
    Bind(ui, "menu.text_layout", ui.rmlui_overlay_enabled);

    ProjectTitleUi(input, ui);
    if (input.party != nullptr) ProjectPartySummary(*input.party, ui);
    if (input.battle) {
        CaptureBattleInto(input, ui.active_phase, ui.battle);
        if (ui.active_phase == sim_world::GamePhase::Battle) BindBattle(input, ui);
    }
    if (input.dialogue != nullptr) ProjectDialogueUi(*input.dialogue, input, ui);
    CaptureShopInto(input, ui.active_phase, ui.shop);
    if (ui.shop.active) BindShop(input, ui);
    ProjectCampUi(input, ui);
    if (ui.active_phase == sim_world::GamePhase::Field || ui.camp.active) BindFieldAndCamp(input, ui);
    ProjectWorldMapUi(input, ui);
    ProjectFishingUi(input, !ui.vanilla_bypass && policy.extended_limits, ui);
    ProjectFairyVillageUi(input, ui);
    ProjectCutsceneUi(input, ui);
    ProjectEndingUi(input, ui);
}

bool AudioUiProjector::SubmitToAudio(const sdk::HostServiceTable& services,
                                     const AudioProjectionResult& audio) noexcept {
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

namespace {

bool SubmitValues(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) noexcept {
    if (!services.ui->set_value) return false;
    for (const auto& b : ui.bindings) {
        const sdk::UIValue val{b.kind, b.flag_val, b.int_val, b.float_val, b.text_val.c_str()};
        if (!services.ui->set_value(services.host, b.key.c_str(), &val)) return false;
    }
    return true;
}

bool SubmitFallback(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) noexcept {
    if (!sdk::SupportsUiDrawText(&services)) return ui.text_commands.empty();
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
        desc.line_height = UiTextCommand::kLineHeight;
        desc.viewport_w = ui.viewport_width;
        desc.viewport_h = ui.viewport_height;
        desc.color = tc.color;
        desc.shadow_color = UiTextCommand::kShadowColor;
        desc.layer = tc.layer;
        if (!services.ui->draw_text(services.host, &desc)) return false;
    }
    return true;
}

} // namespace

bool AudioUiProjector::SubmitUiBindings(const sdk::HostServiceTable& services,
                                        const UiViewSnapshot& ui) const noexcept {
    if (!sdk::SupportsUI(&services)) return false;
    m_ui_host = services.host;
    m_visible_screen = nullptr;
    if (!ui.rmlui_overlay_enabled) return true;
    if (!services.ui->set_value) return sdk::SupportsUiDrawText(&services);
    // The host discovers data-model roots when it attaches the hidden pack documents.
    constexpr const char* kInitialFields[] = {
        "title.cursor",          "party.size",       "field.currency",   "battle.enemies.size", "camp.items.size",
        "dialogue.choices.size", "shop.items.size",  "world.nodes.size", "fishing.points",      "fairy.population",
        "save_slots.size",       "mod_widgets.size",
    };
    constexpr sdk::UIValue kZero{sdk::kUIInt, false, 0, 0.0, nullptr};
    for (const char* key : kInitialFields) {
        if (!services.ui->set_value(services.host, key, &kZero)) return false;
    }
    return SubmitValues(services, ui);
}

bool AudioUiProjector::SubmitToUi(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) const noexcept {
    if (!sdk::SupportsUI(&services)) return false;
    const auto* u = services.ui;
    const StrView target = u->show_screen && u->hide_screen && u->set_value ? ui.Document() : StrView{};
    if (m_ui_host != services.host) {
        m_ui_host = services.host;
        m_visible_screen = nullptr;
    }
    if (m_visible_screen && m_visible_screen != target) {
        if (!u->hide_screen || !u->hide_screen(services.host, m_visible_screen)) return false;
        m_visible_screen = nullptr;
    }
    if (target.empty()) return SubmitFallback(services, ui);
    if (!SubmitValues(services, ui)) return false;
    if (m_visible_screen) return true;
    if (!sdk::HostServices{&services}.UI().ShowScreen(ui.active_screen_id.c_str())) {
        return !ui.text_commands.empty() && SubmitFallback(services, ui);
    }
    m_visible_screen = ResolveScreenId(ui.active_phase);
    return true;
}

} // namespace bof3::view
