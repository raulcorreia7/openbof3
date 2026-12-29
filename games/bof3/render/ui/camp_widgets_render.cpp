#include <bof3/assets/schema/content.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/party/stats.hpp>

#include "widgets_internal.hpp"

#include <algorithm>
#include <array>

namespace bof3::ui {

[[nodiscard]] bool ShouldRenderNativeUiScreen(::core::u32 screen_bit) noexcept;

namespace {

using namespace ::core;

constexpr u32 kUiScreenBitCampMenu = 1u << 2u;

constexpr u8 kMaxWindowSkins = 8u;
constexpr sdk::ColorRGBA kExpBarColor{0.92f, 0.78f, 0.30f, 1.0f};
constexpr u32 kStatusBlinkShift = 5u;

struct CampRenderCtx {
    const RetailUiPresenter& presenter;
    UiDrawBatch& out;
    const ViewportCanvas& canvas;
    WindowSkin skin;
    SkinPalette pal;
    u32 tick = 0u;
    u32 viewport_w = 0u;
    u32 viewport_h = 0u;
};

void RenderCampRow(const CampRenderCtx& ctx, usize idx, StrView text, bool selected, Opt<usize> icon8_idx = {}) {
    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kContentX = 20.0f;
    constexpr f32 kRowTextOffsetX = 22.0f;
    constexpr f32 kIconSizePx = 8.0f;
    constexpr f32 kIconGapPx = 3.0f;
    constexpr usize kIcons8Count = 16u;
    constexpr f32 kRowStartY = 70.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr usize kMaxVisibleRows = 9u;
    if (idx >= kMaxVisibleRows) return;
    const f32 ry = kRowStartY + static_cast<f32>(idx) * kRowStepY;
    if (selected) {
        ctx.presenter.DrawHandCursor(ctx.out, ctx.canvas, kContentX + 2.0f, ry + 1.0f, kCursorPx, ctx.tick,
                                     kDefaultCursorLayer);
    }
    f32 text_x = kContentX + kRowTextOffsetX;
    if (icon8_idx.has_value()) {
        (void)ctx.presenter.DrawArtSprite(ctx.out, UIArt::Icons8, *icon8_idx % kIcons8Count, ctx.canvas,
                                          {text_x, ry + 1.0f, kIconSizePx, kIconSizePx}, {1.0f, 1.0f, 1.0f, 1.0f},
                                          kDefaultTextLayer);
        text_x += kIconSizePx + kIconGapPx;
    }
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, text_x, ry, kFontPx, text,
                                 selected ? ctx.pal.accent : ctx.pal.text, kDefaultTextLayer, ctx.viewport_w,
                                 ctx.viewport_h);
}

void RenderCampStatusTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, CharacterId member) {
    if (bindings.roster == nullptr || !member.Valid()) return;
    const auto* ch = bindings.roster->Find(member);
    if (ch == nullptr) return;
    constexpr usize kRowAglInt = 3u;
    constexpr usize kRowLckAcc = 4u;
    constexpr usize kRowMaster = 5u;
    const auto attrs = party::ComputeResolvedAttributes(*ch);
    const i64 exp = ch->progression.total_exp;
    const i64 next_exp = ch->progression.exp_to_next;
    const auto master = party::MasterRoster::CurrentMaster(*ch);
    RenderCampRow(ctx, 0u, FormatStack("LV  {}  EXP {}", attrs.level, exp).View(), false);
    RenderCampRow(ctx, 1u, FormatStack("NEXT {}", next_exp).View(), false);
    RenderCampRow(ctx, 2u, FormatStack("PWR {}  DEF {}", attrs.power, attrs.defense).View(), false);
    RenderCampRow(ctx, kRowAglInt, FormatStack("AGL {}  INT {}", attrs.agility, attrs.intelligence).View(), false);
    RenderCampRow(ctx, kRowLckAcc, FormatStack("LCK {}  ACC {}%", attrs.luck, static_cast<i64>(attrs.accuracy)).View(),
                  false);
    const auto master_text =
        master.has_value() ? FormatStack("Master #{}", static_cast<u32>(*master) + 1u) : StackText<>{};
    RenderCampRow(ctx, kRowMaster, master.has_value() ? master_text.View() : StrView{"Master: None"}, false);
}

void RenderCampConfigTab(const CampRenderCtx& ctx, const menu::CampMenuConfig* cfg, usize selected_row,
                         bool allow_dev_room) {
    if (cfg == nullptr) return;
    constexpr usize kRowCursorMemory = 3u;
    constexpr usize kRowVibration = 4u;
    constexpr usize kRowDevRoom = 5u;
    RenderCampRow(ctx, 0u, FormatStack("Window {}", WindowPaletteName(cfg->window_skin)).View(), selected_row == 0u);
    RenderCampRow(ctx, 1u, FormatStack("Msg Spd {}", cfg->message_speed).View(), selected_row == 1u);
    RenderCampRow(ctx, 2u, cfg->stereo ? "Sound Stereo" : "Sound Mono", selected_row == 2u);
    RenderCampRow(ctx, kRowCursorMemory, cfg->cursor_memory ? "Cursor Mem On" : "Cursor Mem Off",
                  selected_row == kRowCursorMemory);
    RenderCampRow(ctx, kRowVibration, cfg->vibration ? "Vibrate On" : "Vibrate Off", selected_row == kRowVibration);
    if (allow_dev_room) {
        RenderCampRow(ctx, kRowDevRoom, "Dev Room", selected_row == kRowDevRoom);
    }
}

[[nodiscard]] StrView ResolveCampStatusBadge(const party::Character& ch, u32 tick) noexcept {
    constexpr u32 kStatusConfusedBit = 1u << 5u;
    constexpr u32 kStatusPoisonedBit = 1u << 7u;
    const bool poisoned = (ch.ailments.mask & kStatusPoisonedBit) != 0u;
    const bool confused = (ch.ailments.mask & kStatusConfusedBit) != 0u;
    if (poisoned && confused) return ((tick >> kStatusBlinkShift) & 1u) != 0u ? "PSN" : "CNF";
    if (poisoned) return "PSN";
    if (confused) return "CNF";
    return {};
}

[[nodiscard]] f32 ComputeExpBarRatio(const party::Character& ch) noexcept {
    if (ch.progression.exp_to_next <= 0) return 0.0f;
    const i64 denom = ch.progression.total_exp + ch.progression.exp_to_next;
    return denom > 0 ? std::clamp(static_cast<f32>(ch.progression.total_exp) / static_cast<f32>(denom), 0.0f, 1.0f)
                     : 0.0f;
}

void RenderSingleCampPartyCard(const CampRenderCtx& ctx, const party::Character& ch, usize slot_idx, bool is_sel) {
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kPartyCardX = 180.0f;
    constexpr f32 kPartyCardW = 120.0f;
    constexpr f32 kPartyCardY = 64.0f;
    constexpr f32 kPartyCardStepY = 52.0f;
    constexpr f32 kPartyPortraitOffsetX = 80.0f;
    constexpr f32 kPartyPortraitH = 44.0f;
    constexpr f32 kPartyTextOffsetX = 10.0f;
    constexpr f32 kPartyNameOffsetY = 4.0f;
    constexpr f32 kPartyExpBarOffsetY = 15.0f;
    constexpr f32 kPartyExpBarW = 66.0f;
    constexpr f32 kPartyExpBarH = 2.0f;
    constexpr f32 kPartyLevelOffsetY = 20.0f;
    constexpr f32 kPartyStatusOffsetX = 34.0f;
    constexpr f32 kPartyHpOffsetY = 29.0f;
    constexpr f32 kPartyApOffsetY = 38.0f;
    constexpr f32 kPartyCursorOffsetX = 14.0f;
    constexpr f32 kPartyCursorOffsetY = 18.0f;
    constexpr f32 kPartyCursorPx = 8.5f;

    const f32 cy = kPartyCardY + static_cast<f32>(slot_idx) * kPartyCardStepY;
    ctx.presenter.DrawWindow(ctx.out, ctx.skin, ctx.canvas, {kPartyCardX, cy, kPartyCardW, kRetailCharWindowH},
                             kDefaultWindowLayer);

    const u32 char_id = ch.identity.character_id;
    const StrView name = ch.identity.name[0] != '\0' ? StrView{ch.identity.name.data()} : StrView{"Ryu"};
    const PortraitExpressionState expr{.actor = static_cast<PortraitActor>(char_id % kPortraitActorCount)};
    (void)ctx.presenter.DrawPortrait(ctx.out, ctx.canvas, expr, kPartyCardX + kPartyPortraitOffsetX, cy + 2.0f,
                                     kPartyPortraitH, ctx.tick, kDefaultWindowLayer + 2u);

    const auto attrs = party::ComputeResolvedAttributes(ch);
    const i64 hp = ch.vitals.hp;
    const i64 ap = ch.vitals.ap;
    if (is_sel) {
        ctx.presenter.DrawHandCursor(ctx.out, ctx.canvas, kPartyCardX - kPartyCursorOffsetX, cy + kPartyCursorOffsetY,
                                     kPartyCursorPx, ctx.tick, kDefaultCursorLayer);
    }
    const f32 tx = kPartyCardX + kPartyTextOffsetX;
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyNameOffsetY, kSmallFontPx, name,
                                 is_sel ? ctx.pal.accent : ctx.pal.text, kDefaultTextLayer, ctx.viewport_w,
                                 ctx.viewport_h);
    RetailUiPresenter::DrawGauge(ctx.out, ctx.canvas, {tx, cy + kPartyExpBarOffsetY, kPartyExpBarW, kPartyExpBarH},
                                 ComputeExpBarRatio(ch), kExpBarColor, kDefaultGaugeLayer);
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyLevelOffsetY, kSmallFontPx,
                                 FormatStack("LV {}", attrs.level).View(), ctx.pal.text, kDefaultTextLayer,
                                 ctx.viewport_w, ctx.viewport_h);
    if (const StrView badge = ResolveCampStatusBadge(ch, ctx.tick); !badge.empty()) {
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx + kPartyStatusOffsetX, cy + kPartyLevelOffsetY,
                                     kSmallFontPx, badge, kLowStatColor, kDefaultTextLayer, ctx.viewport_w,
                                     ctx.viewport_h);
    }
    (void)ctx.presenter.DrawText(
        ctx.out, ctx.canvas, tx, cy + kPartyHpOffsetY, kSmallFontPx, FormatStack("HP {}/{}", hp, attrs.max_hp).View(),
        ResolveHpColor(hp, attrs.max_hp, ctx.pal.text), kDefaultTextLayer, ctx.viewport_w, ctx.viewport_h);
    (void)ctx.presenter.DrawText(
        ctx.out, ctx.canvas, tx, cy + kPartyApOffsetY, kSmallFontPx, FormatStack("AP {}/{}", ap, attrs.max_ap).View(),
        ResolveApColor(ap, attrs.max_ap, hp <= 0, ctx.pal.text), kDefaultTextLayer, ctx.viewport_w, ctx.viewport_h);
}

void RenderCampPartyCards(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, usize selected_member) {
    constexpr usize kVisibleCardWindow = 3u;
    if (bindings.roster == nullptr) return;
    const usize total = bindings.roster->active_members.size();
    if (total == 0u) return;
    const usize clamped_sel = std::min(selected_member, total - 1u);
    const usize scroll = clamped_sel >= kVisibleCardWindow ? (clamped_sel - kVisibleCardWindow + 1u) : 0u;
    const usize end = std::min(total, scroll + kVisibleCardWindow);
    for (usize i = scroll; i < end; ++i) {
        if (const auto* ch = bindings.roster->Find(bindings.roster->active_members[i])) {
            RenderSingleCampPartyCard(ctx, *ch, i - scroll, i == clamped_sel);
        }
    }
}

[[nodiscard]] StrView EquippedSlotItemName(const party::PartyRoster* roster, const party::Inventory* inventory,
                                           CharacterId member, menu::EquipSlot slot) noexcept {
    if (roster == nullptr || inventory == nullptr || !member.Valid()) return "---";
    const auto* ch = roster->Find(member);
    if (ch == nullptr) return "---";
    const UniqueItemId item_id = ch->unique_gear.Find(menu::CampMenu::EquipSlotId(slot));
    const auto* unique = inventory->FindUnique(item_id);
    if (unique == nullptr || unique->display_name.empty()) return "---";
    return unique->display_name;
}

[[nodiscard]] const Ability* FindAbilityById(const GameContent* content, u32 skill_id) noexcept {
    if (content == nullptr) return nullptr;
    for (const Ability& ab : content->abilities) {
        if (ab.id == skill_id) return &ab;
    }
    return nullptr;
}

void RenderCampItemTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, usize row) {
    constexpr usize kMaxVisibleRows = 9u;
    if (bindings.inventory == nullptr || bindings.inventory->stacks.empty()) {
        RenderCampRow(ctx, 0u, "No Items", false);
        return;
    }
    const auto& stacks = bindings.inventory->stacks;
    const usize clamped_row = std::min(row, stacks.size() - 1u);
    const usize scroll = clamped_row >= kMaxVisibleRows ? (clamped_row - kMaxVisibleRows + 1u) : 0u;
    const usize end = std::min(stacks.size(), scroll + kMaxVisibleRows);
    for (usize i = scroll; i < end; ++i) {
        const auto& st = stacks[i];
        const Item* item = menu::CampMenu::FindItemByStackId(bindings.content, st.item_id);
        const StrView name = item != nullptr ? StrView{item->name} : StrView{"Item"};
        const usize icon_idx = item != nullptr ? static_cast<usize>(item->category) : 0u;
        RenderCampRow(ctx, i - scroll, FormatStack("{} x{}", name, st.quantity).View(), i == clamped_row, icon_idx);
    }
}

void RenderCampEquipTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, CharacterId active_member,
                        menu::EquipSlot equip_slot, bool picker_open, usize picker_row) {
    if (picker_open && bindings.roster != nullptr && bindings.inventory != nullptr && active_member.Valid()) {
        const auto candidates = menu::CampMenu::CollectEquipCandidates(
            *bindings.roster, active_member, *bindings.inventory, bindings.content, equip_slot);
        constexpr usize kMaxPickerRows = 6u;
        const usize count = candidates.size();
        const usize clamped = count > 0u ? std::min(picker_row, count - 1u) : 0u;
        const usize scroll = clamped >= kMaxPickerRows ? (clamped - kMaxPickerRows + 1u) : 0u;
        const usize end = std::min(count, scroll + kMaxPickerRows);
        for (usize i = scroll; i < end; ++i) {
            RenderCampRow(ctx, i - scroll, candidates[i].first->name, i == clamped,
                          static_cast<usize>(candidates[i].first->category));
        }
        if (clamped < count) {
            constexpr usize kEquipPreviewRow = 7u;
            const auto delta =
                menu::CampMenu::PreviewEquipDelta(*bindings.roster, active_member, *candidates[clamped].first,
                                                  equip_slot, bindings.content, bindings.inventory);
            RenderCampRow(ctx, kEquipPreviewRow,
                          FormatStack("Delta P{:+d} D{:+d} A{:+d}", delta.power, delta.defense, delta.agility).View(),
                          false);
        }
        return;
    }
    for (usize i = 0u; i < menu::kRetailEquipSlotCount; ++i) {
        const auto slot = static_cast<menu::EquipSlot>(i);
        const StrView equipped_name = EquippedSlotItemName(bindings.roster, bindings.inventory, active_member, slot);
        RenderCampRow(ctx, i, FormatStack("{}: {}", menu::CampMenu::EquipSlotName(slot), equipped_name).View(),
                      slot == equip_slot, i + 1u);
    }
    if (bindings.roster != nullptr && bindings.inventory != nullptr && active_member.Valid()) {
        if (const Item* cand = menu::CampMenu::FindFirstEquipCandidate(
                *bindings.roster, active_member, *bindings.inventory, bindings.content, equip_slot);
            cand != nullptr) {
            constexpr usize kEquipPreviewRow = 7u;
            const auto delta = menu::CampMenu::PreviewEquipDelta(*bindings.roster, active_member, *cand, equip_slot,
                                                                 bindings.content, bindings.inventory);
            RenderCampRow(ctx, kEquipPreviewRow,
                          FormatStack("Next: {} P{:+d} D{:+d}", cand->name, delta.power, delta.defense).View(), false);
        }
    }
}

void RenderCampSkillTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, CharacterId active_member,
                        usize row) {
    constexpr usize kMaxVisibleRows = 9u;
    const auto* ch =
        (bindings.roster != nullptr && active_member.Valid()) ? bindings.roster->Find(active_member) : nullptr;
    if (ch == nullptr || ch->progression.learned_enemy_skills.empty()) {
        RenderCampRow(ctx, 0u, "No Skills", false);
        return;
    }
    const auto& skills = ch->progression.learned_enemy_skills;
    const usize count = skills.size();
    const usize clamped_row = std::min(row, count - 1u);
    const usize scroll = clamped_row >= kMaxVisibleRows ? (clamped_row - kMaxVisibleRows + 1u) : 0u;
    const usize end = std::min(count, scroll + kMaxVisibleRows);
    for (usize i = scroll; i < end; ++i) {
        const u32 skill_id = skills[i];
        const Ability* ab = FindAbilityById(bindings.content, skill_id);
        const auto label =
            ab != nullptr ? FormatStack("{} ({} AP)", ab->name, ab->cost) : FormatStack("Skill {}", skill_id);
        RenderCampRow(ctx, i - scroll, label.View(), i == clamped_row);
    }
}

void RenderCampTabBody(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, const menu::CampMenu& menu,
                       CharacterId active_member) {
    switch (menu.ActiveTab()) {
    case menu::CampMenuTab::Item:
        RenderCampItemTab(ctx, bindings, menu.SelectedRow());
        break;
    case menu::CampMenuTab::Equip:
        RenderCampEquipTab(ctx, bindings, active_member, menu.SelectedEquipSlot(), menu.IsEquipPickerOpen(),
                           menu.EquipPickerRow());
        break;
    case menu::CampMenuTab::Magic: {
        constexpr usize kRowPurify = 3u;
        constexpr usize kRowRevive = 4u;
        RenderCampRow(ctx, 0u, "Cure (3 AP)", menu.SelectedRow() == 0u);
        RenderCampRow(ctx, 1u, "Warp (8 AP)", menu.SelectedRow() == 1u);
        RenderCampRow(ctx, 2u, "Escape (4 AP)", menu.SelectedRow() == 2u);
        RenderCampRow(ctx, kRowPurify, "Purify (4 AP)", menu.SelectedRow() == kRowPurify);
        RenderCampRow(ctx, kRowRevive, "Revive (10 AP)", menu.SelectedRow() == kRowRevive);
        break;
    }
    case menu::CampMenuTab::Status:
        RenderCampStatusTab(ctx, bindings, active_member);
        break;
    case menu::CampMenuTab::Formation: {
        const auto formation = menu.SelectedFormation();
        for (usize i = 0u; i < battle::kFormationCount; ++i) {
            const auto id = static_cast<battle::FormationId>(i);
            RenderCampRow(ctx, i, menu::CampMenu::FormationName(id), formation == id);
        }
        constexpr usize kFormationSummaryRow = 7u;
        const auto& layout = battle::CombatResolver::FormationSpec(formation);
        RenderCampRow(ctx, kFormationSummaryRow,
                      FormatStack("PWR{:+d}% DEF{:+d}% AGL{:+d}%", layout.slot0_pwr_pct, layout.party_def_pct,
                                  layout.party_agl_pct)
                          .View(),
                      false);
        break;
    }
    case menu::CampMenuTab::Skill:
        RenderCampSkillTab(ctx, bindings, active_member, menu.SelectedRow());
        break;
    case menu::CampMenuTab::Config:
        RenderCampConfigTab(ctx, bindings.config, menu.SelectedRow(), bindings.allow_dev_room);
        break;
    case menu::CampMenuTab::Count:
        break;
    }
}

} // namespace

void RenderCampMenu(const menu::CampMenu& camp_menu, const RetailUiPresenter& presenter, UiDrawBatch& out,
                    const menu::CampMenuBindings& bindings, u32 tick, u32 play_seconds, u32 viewport_w,
                    u32 viewport_h) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitCampMenu)) return;
    if (!camp_menu.IsOpen()) return;

    constexpr u8 kOrnateSkinOffset = 4u;
    constexpr f32 kFontPx = 9.0f;
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kContentX = 20.0f;
    constexpr f32 kContentY = 64.0f;
    constexpr f32 kContentW = 140.0f;
    constexpr f32 kContentH = 144.0f;
    constexpr f32 kMetaWinH = 18.0f;
    constexpr f32 kTextPadX = 6.0f;
    constexpr f32 kTextPadY = 4.5f;
    constexpr f32 kPlayTimeX = 215.0f;
    constexpr u32 kSecondsPerHour = 3600u;
    constexpr u32 kSecondsPerMinute = 60u;
    constexpr ChromeRect kStatusBarRect{20.0f, 220.0f, 280.0f, 16.0f};
    constexpr f32 kStatusBarTextX = 28.0f;
    constexpr f32 kStatusBarTextY = 224.0f;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const u8 style = bindings.config != nullptr ? bindings.config->window_skin : 0u;
    const WindowSkin skin = SkinFromIndex(static_cast<u8>((style % kMaxWindowSkins) + kOrnateSkinOffset), 0u);
    const SkinPalette pal = LookupSkinPalette(skin);
    const CampRenderCtx ctx{presenter, out, c, skin, pal, tick, viewport_w, viewport_h};

    presenter.DrawBackdrop(out, skin, c, kDefaultBackdropLayer);

    const auto tab_titles = std::to_array<StrView>({
        menu::CampMenu::TabName(menu::CampMenuTab::Item),
        menu::CampMenu::TabName(menu::CampMenuTab::Equip),
        menu::CampMenu::TabName(menu::CampMenuTab::Magic),
        menu::CampMenu::TabName(menu::CampMenuTab::Status),
        menu::CampMenu::TabName(menu::CampMenuTab::Formation),
        menu::CampMenu::TabName(menu::CampMenuTab::Skill),
        menu::CampMenu::TabName(menu::CampMenuTab::Config),
    });
    const ChromeRect tabs_rect{kRetailMenuHeaderX, kRetailMenuHeaderY, kRetailMenuHeaderW, kRetailMenuHeaderH};
    presenter.DrawTabs(out, skin, c, tabs_rect, tab_titles, static_cast<usize>(camp_menu.ActiveTab()),
                       kDefaultTabsLayer, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c, {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kMetaWinH},
                         kDefaultWindowLayer);
    const i64 zenny = bindings.inventory != nullptr ? bindings.inventory->currency : 0;
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kTextPadX, kRetailZennyWindowY + kTextPadY, kFontPx,
                             FormatStack("{} Z", zenny).View(), pal.accent, kDefaultTextLayer, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c, {kPlayTimeX, kRetailZennyWindowY, kRetailPlayTimeWindowW, kMetaWinH},
                         kDefaultWindowLayer);
    const u32 hrs = play_seconds / kSecondsPerHour;
    const u32 mins = (play_seconds % kSecondsPerHour) / kSecondsPerMinute;
    const u32 secs = play_seconds % kSecondsPerMinute;
    (void)presenter.DrawText(out, c, kPlayTimeX + kTextPadX, kRetailZennyWindowY + kTextPadY, kFontPx,
                             FormatStack("{:02}:{:02}:{:02}", hrs, mins, secs).View(), pal.text, kDefaultTextLayer,
                             viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c, {kContentX, kContentY, kContentW, kContentH}, kDefaultWindowLayer);

    RenderCampTabBody(ctx, bindings, camp_menu, camp_menu.ActiveMemberId(bindings));
    RenderCampPartyCards(ctx, bindings, camp_menu.SelectedMemberIndex());

    if (!camp_menu.StatusText().empty()) {
        presenter.DrawWindow(out, skin, c, kStatusBarRect, kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, c, kStatusBarTextX, kStatusBarTextY, kSmallFontPx, camp_menu.StatusText(),
                                 pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
    } else if (camp_menu.IsEquipPickerOpen()) {
        const auto hints = std::to_array<RetailUiPresenter::FooterHint>({
            {"[X]", "Equip"},
            {"[O]", "Back"},
        });
        presenter.DrawFooterHints(out, skin, c, hints, kDefaultWindowLayer + 2u, viewport_w, viewport_h);
    } else if (camp_menu.ActiveTab() == menu::CampMenuTab::Status) {
        const auto hints = std::to_array<RetailUiPresenter::FooterHint>({
            {"[L1/R1]", "Tab"},
            {"[O]", "Close"},
        });
        presenter.DrawFooterHints(out, skin, c, hints, kDefaultWindowLayer + 2u, viewport_w, viewport_h);
    } else {
        const auto hints = std::to_array<RetailUiPresenter::FooterHint>({
            {"[L1/R1]", "Tab"},
            {"[X]", "Confirm"},
            {"[O]", "Close"},
        });
        presenter.DrawFooterHints(out, skin, c, hints, kDefaultWindowLayer + 2u, viewport_w, viewport_h);
    }
}

} // namespace bof3::ui
