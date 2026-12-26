#include <bof3/render/ui/ui_widgets_render.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/core/components.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/party/stats.hpp>

#include "ui_widgets_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::ui {
namespace {

using namespace ::core;

constexpr f32 kQuarterTurnRad = math::kPi * 0.5f;
constexpr f32 kSelectedScale = 1.18f;
constexpr f32 kSelectedBobPx = 2.0f;
constexpr f32 kUnselectedAlpha = 0.72f;
constexpr usize kObserveCellIndex = 7u;
constexpr usize kTacticalCellStart = 8u;
constexpr usize kMaxPartySlots = 3u;
constexpr u8 kMaxWindowSkins = 8u;
constexpr usize kRootMenuRows = 3u;

[[nodiscard]] Viseme MapUiViseme(dialogue::SpeechViseme v) noexcept {
    switch (v) {
    case dialogue::SpeechViseme::Open:
        return Viseme::OpenA;
    case dialogue::SpeechViseme::Wide:
        return Viseme::MidE;
    case dialogue::SpeechViseme::Round:
        return Viseme::RoundU;
    case dialogue::SpeechViseme::Closed:
        return Viseme::ClosedM;
    case dialogue::SpeechViseme::Silence:
        return Viseme::Silence;
    }
    return Viseme::Silence;
}

void RenderBattlePopups(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                        const battle::BattleHudView& hud, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kPopupFontPx = 11.0f;
    constexpr u32 kPopupLayerOffset = 3u;
    constexpr sdk::ColorRGBA kHealColor{0.36f, 0.96f, 0.48f, 1.0f};
    constexpr sdk::ColorRGBA kCritColor{1.0f, 0.88f, 0.28f, 1.0f};
    constexpr sdk::ColorRGBA kDmgColor{1.0f, 1.0f, 1.0f, 1.0f};
    for (const auto& pop : hud.popups) {
        StackText<32> text_buf{};
        StrView text = "MISS";
        sdk::ColorRGBA col = kDmgColor;
        if (!pop.miss) {
            if (pop.heal) {
                text_buf = FormatStack<32>("+{}", pop.amount);
                col = kHealColor;
            } else {
                text_buf = FormatStack<32>("{}", pop.amount);
                if (pop.critical) col = kCritColor;
            }
            text = text_buf.View();
        }
        (void)presenter.DrawText(out, c, pop.logical_x, pop.logical_y, kPopupFontPx, text, col,
                                 kDefaultCursorLayer + kPopupLayerOffset, viewport_w, viewport_h);
    }
}

void RenderDialogueChoices(const RetailUiPresenter& presenter, UiDrawBatch& out, WindowSkin skin,
                           const ViewportCanvas& c, const SkinPalette& pal, Span<const Str> choices,
                           usize choice_cursor, f32 box_y, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kChoiceX = 184.0f;
    constexpr f32 kChoiceW = 116.0f;
    constexpr f32 kChoicePadY = 6.0f;
    constexpr f32 kChoiceRowH = 14.0f;
    constexpr f32 kChoiceGapAboveBox = 6.0f;
    constexpr f32 kChoiceCursorX = 188.0f;
    constexpr f32 kChoiceTextX = 208.0f;
    constexpr f32 kChoiceCursorPx = 10.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr u32 kChoiceWindowLayerOffset = 3u;
    constexpr u32 kChoiceContentLayerOffset = 4u;

    const f32 choice_h = kChoicePadY * 2.0f + static_cast<f32>(choices.size()) * kChoiceRowH;
    const f32 choice_y = box_y - kChoiceGapAboveBox - choice_h;
    presenter.DrawWindow(out, skin, c, {kChoiceX, choice_y, kChoiceW, choice_h},
                         kDefaultWindowLayer + kChoiceWindowLayerOffset);
    for (usize i = 0u; i < choices.size(); ++i) {
        const f32 ry = choice_y + kChoicePadY + static_cast<f32>(i) * kChoiceRowH;
        const bool sel = (i == choice_cursor);
        if (sel) {
            presenter.DrawHandCursor(out, c, kChoiceCursorX, ry + 1.0f, kChoiceCursorPx, tick,
                                     kDefaultCursorLayer + kChoiceContentLayerOffset);
        }
        (void)presenter.DrawText(out, c, kChoiceTextX, ry, kFontPx, choices[i], sel ? pal.accent : pal.text,
                                 kDefaultTextLayer + kChoiceContentLayerOffset, viewport_w, viewport_h);
    }
}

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

void RenderCampStatusTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, sim::Entity member) {
    if (bindings.registry == nullptr || member == sim::kNullEntity) return;
    constexpr usize kRowAglInt = 3u;
    constexpr usize kRowLckAcc = 4u;
    constexpr usize kRowMaster = 5u;
    const auto attrs = party::ComputeResolvedAttributes(*bindings.registry, member);
    const auto* prog = bindings.registry->try_get<party::CharacterProgression>(member);
    const i64 exp = prog != nullptr ? prog->total_exp : 0;
    const i64 next_exp = prog != nullptr ? prog->exp_to_next : 0;
    const auto master = party::MasterRoster::CurrentMaster(*bindings.registry, member);
    RenderCampRow(ctx, 0u, FormatStack("LV  {}  EXP {}", attrs.level, exp).View(), false);
    RenderCampRow(ctx, 1u, FormatStack("NEXT {}", next_exp).View(), false);
    RenderCampRow(ctx, 2u, FormatStack("PWR {}  DEF {}", attrs.power, attrs.defense).View(), false);
    RenderCampRow(ctx, kRowAglInt, FormatStack("AGL {}  INT {}", attrs.agility, attrs.intelligence).View(), false);
    RenderCampRow(ctx, kRowLckAcc,
                  FormatStack("LCK {}  ACC {}%", attrs.luck, static_cast<i64>(attrs.accuracy)).View(), false);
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

constexpr sdk::ColorRGBA kCriticalStatColor{0.95f, 0.32f, 0.32f, 1.0f};
constexpr sdk::ColorRGBA kLowStatColor{1.0f, 0.85f, 0.30f, 1.0f};
constexpr sdk::ColorRGBA kExpBarColor{0.92f, 0.78f, 0.30f, 1.0f};
constexpr sdk::ColorRGBA kBattleHpColor{0.25f, 0.85f, 0.42f, 1.0f};
constexpr sdk::ColorRGBA kBattleApLineColor{0.42f, 0.18f, 0.88f, 1.0f};
constexpr i64 kLowStatDenominator = 4;
constexpr u32 kStatusBlinkShift = 5u;

[[nodiscard]] sdk::ColorRGBA ResolveHpColor(i64 hp, i64 max_hp, sdk::ColorRGBA normal) noexcept {
    if (hp <= 1) return kCriticalStatColor;
    if (max_hp > 0 && hp * kLowStatDenominator < max_hp) return kLowStatColor;
    return normal;
}

[[nodiscard]] sdk::ColorRGBA ResolveApColor(i64 ap, i64 max_ap, bool ko, sdk::ColorRGBA normal) noexcept {
    if (ko || ap <= 0) return kCriticalStatColor;
    if (max_ap > 0 && ap * kLowStatDenominator < max_ap) return kLowStatColor;
    return normal;
}

[[nodiscard]] StrView ResolveCampStatusBadge(const sim::EntityStore& reg, sim::Entity ent, u32 tick) noexcept {
    constexpr u32 kStatusConfusedBit = 1u << 5u;
    constexpr u32 kStatusPoisonedBit = 1u << 7u;
    const auto* ail = reg.try_get<StatusAilments>(ent);
    if (ail == nullptr) return {};
    const bool poisoned = (ail->mask & kStatusPoisonedBit) != 0u;
    const bool confused = (ail->mask & kStatusConfusedBit) != 0u;
    if (poisoned && confused) return ((tick >> kStatusBlinkShift) & 1u) != 0u ? "PSN" : "CNF";
    if (poisoned) return "PSN";
    if (confused) return "CNF";
    return {};
}

void RenderCampPartyCards(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, usize selected_member) {
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kPartyCardX = 180.0f;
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
    constexpr usize kMaxVisiblePartyCards = 3u;

    if (bindings.registry == nullptr || bindings.roster == nullptr) return;
    const usize cards = std::min<usize>(bindings.roster->active_members.size(), kMaxVisiblePartyCards);
    for (usize i = 0u; i < cards; ++i) {
        const sim::Entity ent = bindings.roster->active_members[i];
        const f32 cy = kPartyCardY + static_cast<f32>(i) * kPartyCardStepY;
        ctx.presenter.DrawWindow(ctx.out, ctx.skin, ctx.canvas,
                                 {kPartyCardX, cy, kRetailCharWindowW, kRetailCharWindowH}, kDefaultWindowLayer);

        u32 char_id = static_cast<u32>(i);
        StrView name = "Ryu";
        if (const auto* id = bindings.registry->try_get<CharacterIdentity>(ent)) {
            char_id = id->character_id;
            if (id->name[0] != '\0') name = StrView{id->name.data()};
        }
        const PortraitExpressionState expr{.actor = static_cast<PortraitActor>(char_id % kPortraitActorCount)};
        (void)ctx.presenter.DrawPortrait(ctx.out, ctx.canvas, expr, kPartyCardX + kPartyPortraitOffsetX, cy + 2.0f,
                                         kPartyPortraitH, ctx.tick, kDefaultWindowLayer + 2u);

        const auto attrs = party::ComputeResolvedAttributes(*bindings.registry, ent);
        const auto* vit = bindings.registry->try_get<party::Vitals>(ent);
        const i64 hp = vit != nullptr ? vit->hp : attrs.max_hp;
        const i64 ap = vit != nullptr ? vit->ap : attrs.max_ap;
        const auto* prog = bindings.registry->try_get<party::CharacterProgression>(ent);
        f32 exp_ratio = 0.0f;
        if (prog != nullptr && prog->exp_to_next > 0) {
            const i64 denom = prog->total_exp + prog->exp_to_next;
            if (denom > 0)
                exp_ratio = std::clamp(static_cast<f32>(prog->total_exp) / static_cast<f32>(denom), 0.0f, 1.0f);
        }

        const bool is_sel = (i == selected_member);
        if (is_sel) {
            constexpr f32 kPartyCursorOffsetX = 14.0f;
            constexpr f32 kPartyCursorOffsetY = 18.0f;
            constexpr f32 kPartyCursorPx = 8.5f;
            ctx.presenter.DrawHandCursor(ctx.out, ctx.canvas, kPartyCardX - kPartyCursorOffsetX,
                                         cy + kPartyCursorOffsetY, kPartyCursorPx, ctx.tick, kDefaultCursorLayer);
        }
        const f32 tx = kPartyCardX + kPartyTextOffsetX;
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyNameOffsetY, kSmallFontPx, name,
                                     is_sel ? ctx.pal.accent : ctx.pal.text, kDefaultTextLayer, ctx.viewport_w,
                                     ctx.viewport_h);
        RetailUiPresenter::DrawGauge(ctx.out, ctx.canvas, {tx, cy + kPartyExpBarOffsetY, kPartyExpBarW, kPartyExpBarH},
                                     exp_ratio, kExpBarColor, kDefaultGaugeLayer);
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyLevelOffsetY, kSmallFontPx,
                                     FormatStack("LV {}", attrs.level).View(), ctx.pal.text, kDefaultTextLayer,
                                     ctx.viewport_w, ctx.viewport_h);
        if (const StrView badge = ResolveCampStatusBadge(*bindings.registry, ent, ctx.tick); !badge.empty()) {
            (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx + kPartyStatusOffsetX, cy + kPartyLevelOffsetY,
                                         kSmallFontPx, badge, kLowStatColor, kDefaultTextLayer, ctx.viewport_w,
                                         ctx.viewport_h);
        }
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyHpOffsetY, kSmallFontPx,
                                     FormatStack("HP {}/{}", hp, attrs.max_hp).View(),
                                     ResolveHpColor(hp, attrs.max_hp, ctx.pal.text), kDefaultTextLayer, ctx.viewport_w,
                                     ctx.viewport_h);
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, tx, cy + kPartyApOffsetY, kSmallFontPx,
                                     FormatStack("AP {}/{}", ap, attrs.max_ap).View(),
                                     ResolveApColor(ap, attrs.max_ap, hp <= 0, ctx.pal.text), kDefaultTextLayer,
                                     ctx.viewport_w, ctx.viewport_h);
    }
}

[[nodiscard]] StrView EquippedSlotItemName(const sim::EntityStore* reg, sim::Entity member,
                                           menu::EquipSlot slot) noexcept {
    if (reg == nullptr || member == sim::kNullEntity || !reg->valid(member)) return "---";
    const auto* gear = reg->try_get<party::EquippedGear>(member);
    if (gear == nullptr) return "---";
    const sim::Entity item_ent = gear->find(menu::CampMenu::EquipSlotId(slot));
    if (item_ent == sim::kNullEntity || !reg->valid(item_ent)) return "---";
    const auto* unique = reg->try_get<party::UniqueItem>(item_ent);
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

void RenderCampEquipTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, sim::Entity active_member,
                        menu::EquipSlot equip_slot, bool picker_open, usize picker_row) {
    if (picker_open && bindings.registry != nullptr && bindings.inventory != nullptr &&
        active_member != sim::kNullEntity) {
        const auto candidates = menu::CampMenu::CollectEquipCandidates(
            *bindings.registry, active_member, *bindings.inventory, bindings.content, equip_slot);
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
            const auto delta = menu::CampMenu::PreviewEquipDelta(
                *bindings.registry, active_member, *candidates[clamped].first, equip_slot, bindings.content);
            RenderCampRow(ctx, kEquipPreviewRow,
                          FormatStack("Delta P{:+d} D{:+d} A{:+d}", delta.power, delta.defense, delta.agility).View(),
                          false);
        }
        return;
    }
    for (usize i = 0u; i < menu::kRetailEquipSlotCount; ++i) {
        const auto slot = static_cast<menu::EquipSlot>(i);
        const StrView equipped_name = EquippedSlotItemName(bindings.registry, active_member, slot);
        RenderCampRow(ctx, i, FormatStack("{}: {}", menu::CampMenu::EquipSlotName(slot), equipped_name).View(),
                      slot == equip_slot, i + 1u);
    }
    if (bindings.registry != nullptr && bindings.inventory != nullptr && active_member != sim::kNullEntity) {
        if (const Item* cand = menu::CampMenu::FindFirstEquipCandidate(
                *bindings.registry, active_member, *bindings.inventory, bindings.content, equip_slot);
            cand != nullptr) {
            constexpr usize kEquipPreviewRow = 7u;
            const auto delta = menu::CampMenu::PreviewEquipDelta(*bindings.registry, active_member, *cand, equip_slot,
                                                                 bindings.content);
            RenderCampRow(ctx, kEquipPreviewRow,
                          FormatStack("Next: {} P{:+d} D{:+d}", cand->name, delta.power, delta.defense).View(), false);
        }
    }
}

void RenderCampSkillTab(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, sim::Entity active_member,
                        usize row) {
    constexpr usize kMaxVisibleRows = 9u;
    const auto* book =
        (bindings.registry != nullptr && active_member != sim::kNullEntity && bindings.registry->valid(active_member))
            ? bindings.registry->try_get<menu::SkillNoteBook>(active_member)
            : nullptr;
    if (book == nullptr || book->skill_ids.empty()) {
        RenderCampRow(ctx, 0u, "No Skills", false);
        return;
    }
    const usize count = book->skill_ids.size();
    const usize clamped_row = std::min(row, count - 1u);
    const usize scroll = clamped_row >= kMaxVisibleRows ? (clamped_row - kMaxVisibleRows + 1u) : 0u;
    const usize end = std::min(count, scroll + kMaxVisibleRows);
    for (usize i = scroll; i < end; ++i) {
        const u32 skill_id = book->skill_ids[i];
        const Ability* ab = FindAbilityById(bindings.content, skill_id);
        const auto label =
            ab != nullptr ? FormatStack("{} ({} AP)", ab->name, ab->cost) : FormatStack("Skill {}", skill_id);
        RenderCampRow(ctx, i - scroll, label.View(), i == clamped_row);
    }
}

void RenderCampTabBody(const CampRenderCtx& ctx, const menu::CampMenuBindings& bindings, const menu::CampMenu& menu,
                       sim::Entity active_member) {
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

[[nodiscard]] const Item* FindItemById(const GameContent& content, u32 item_id) noexcept {
    for (const auto& item : content.items) {
        if (item.id == item_id) return &item;
    }
    return nullptr;
}

[[nodiscard]] StrView FindItemName(const GameContent& content, u32 item_id) noexcept {
    if (const Item* it = FindItemById(content, item_id); it != nullptr) return it->name;
    return "Item";
}

void RenderShopEquipPreview(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                            WindowSkin skin, const SkinPalette& pal, const GameContent& content, const Item& item,
                            const sim::EntityStore& reg, const party::PartyRoster& roster, u32 viewport_w,
                            u32 viewport_h) {
    constexpr ChromeRect kPreviewRect{214.0f, 62.0f, 86.0f, 62.0f};
    constexpr f32 kSmallFontPx = 7.5f;
    constexpr f32 kTextX = 220.0f;
    constexpr f32 kStartY = 68.0f;
    constexpr f32 kStepY = 16.0f;
    constexpr usize kMaxPreviewMembers = 3u;
    constexpr u32 kMaxCharBit = 32u;
    presenter.DrawWindow(out, skin, c, kPreviewRect, kDefaultWindowLayer + 1u);
    const auto slot = static_cast<menu::EquipSlot>(std::min<u32>(item.slot, 5u));
    const usize count = std::min(roster.active_members.size(), kMaxPreviewMembers);
    for (usize i = 0u; i < count; ++i) {
        const sim::Entity m = roster.active_members[i];
        if (!reg.valid(m)) continue;
        StrView name = "Ryu";
        u32 char_bit = 0u;
        if (const auto* id = reg.try_get<CharacterIdentity>(m)) {
            if (id->name[0] != '\0') name = StrView{id->name.data()};
            if (id->character_id < kMaxCharBit) char_bit = 1u << id->character_id;
        }
        const bool ok = menu::CampMenu::IsItemEligible(item, char_bit);
        const f32 ry = kStartY + static_cast<f32>(i) * kStepY;
        if (!ok) {
            (void)presenter.DrawText(out, c, kTextX, ry, kSmallFontPx, FormatStack("{} --", name).View(), pal.text,
                                     kDefaultTextLayer + 1u, viewport_w, viewport_h);
            continue;
        }
        const auto d = menu::CampMenu::PreviewEquipDelta(reg, m, item, slot, &content);
        const sdk::ColorRGBA col = (d.power + d.defense) > 0 ? kBattleHpColor : pal.text;
        (void)presenter.DrawText(out, c, kTextX, ry, kSmallFontPx,
                                 FormatStack("{} P{:+d} D{:+d}", name, d.power, d.defense).View(), col,
                                 kDefaultTextLayer + 1u, viewport_w, viewport_h);
    }
}

void RenderShopQuantityAndConfirm(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                                  WindowSkin skin, const SkinPalette& pal, menu::ShopMode mode, i64 unit_price,
                                  u32 quantity, bool confirm_yes, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kQtyTextX = 220.0f;
    constexpr f32 kQtyLabelY = 70.0f;
    constexpr f32 kQtyTotalY = 88.0f;
    constexpr f32 kConfirmCursorX = 218.0f;
    constexpr f32 kConfirmYesCursorY = 133.0f;
    constexpr f32 kConfirmNoCursorY = 147.0f;
    constexpr f32 kConfirmTextX = 238.0f;
    constexpr f32 kConfirmYesTextY = 132.0f;
    constexpr f32 kConfirmNoTextY = 146.0f;
    constexpr u32 kConfirmLayerOffset = 3u;

    if (mode == menu::ShopMode::Quantity || mode == menu::ShopMode::Confirm) {
        constexpr ChromeRect kQtyRect{214.0f, 62.0f, 86.0f, 56.0f};
        presenter.DrawWindow(out, skin, c, kQtyRect, kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, c, kQtyTextX, kQtyLabelY, kFontPx, FormatStack("Qty {}", quantity).View(),
                                 pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kQtyTextX, kQtyTotalY, kFontPx,
                                 FormatStack("{} Z", unit_price * static_cast<i64>(quantity)).View(), pal.text,
                                 kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    if (mode == menu::ShopMode::Confirm) {
        constexpr ChromeRect kConfirmRect{214.0f, 126.0f, 86.0f, 40.0f};
        presenter.DrawWindow(out, skin, c, kConfirmRect, kDefaultWindowLayer + kConfirmLayerOffset);
        presenter.DrawHandCursor(out, c, kConfirmCursorX, confirm_yes ? kConfirmYesCursorY : kConfirmNoCursorY,
                                 kCursorPx, tick, kDefaultCursorLayer + kConfirmLayerOffset);
        (void)presenter.DrawText(out, c, kConfirmTextX, kConfirmYesTextY, kFontPx, "Yes",
                                 confirm_yes ? pal.accent : pal.text, kDefaultTextLayer + kConfirmLayerOffset,
                                 viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kConfirmTextX, kConfirmNoTextY, kFontPx, "No",
                                 !confirm_yes ? pal.accent : pal.text, kDefaultTextLayer + kConfirmLayerOffset,
                                 viewport_w, viewport_h);
    }
}

} // namespace

void RenderCommandRing(const battle::CommandRing& ring, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       f32 center_lx, f32 center_ly, WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kRingRadiusPx = 28.0f;
    constexpr f32 kBaseIconPx = 24.0f;
    constexpr f32 kTargetCursorOffsetX = 24.0f;
    constexpr f32 kTargetCursorOffsetY = 6.0f;
    constexpr f32 kTargetCursorPx = 12.0f;
    constexpr f32 kPillW = 64.0f;
    constexpr f32 kPillH = 16.0f;
    constexpr f32 kPillGapY = 16.0f;
    constexpr f32 kPillPadX = 10.0f;
    constexpr f32 kPillPadY = 3.0f;
    constexpr f32 kFontPx = 9.0f;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    if (ring.Layer() == battle::RingLayer::TargetSelect) {
        presenter.DrawHandCursor(out, c, center_lx - kTargetCursorOffsetX, center_ly - kTargetCursorOffsetY,
                                 kTargetCursorPx, tick, kDefaultCursorLayer);
        return;
    }

    const bool tactical = (ring.Layer() == battle::RingLayer::Tactical);
    const usize count = tactical ? battle::kTacticalRingSlotCount : battle::kPrimaryRingSlotCount;
    const usize active_idx =
        tactical ? static_cast<usize>(ring.TacticalSlot()) : static_cast<usize>(ring.PrimarySlot());
    const f32 step_rad = math::kTwoPi / static_cast<f32>(count);
    const f32 bob = std::sin(ring.PulsePhase()) * kSelectedBobPx;

    for (usize i = 0u; i < count; ++i) {
        const bool selected = (i == active_idx);
        const f32 angle = (static_cast<f32>(i) * step_rad) - ring.CurrentAngleRad() - kQuarterTurnRad;
        const f32 scale = selected ? kSelectedScale : 1.0f;
        const f32 sz = kBaseIconPx * scale;
        const f32 px = center_lx + std::cos(angle) * kRingRadiusPx - sz * 0.5f;
        const f32 py = center_ly + std::sin(angle) * kRingRadiusPx + (selected ? -bob : 0.0f) - sz * 0.5f;

        usize icon_idx = i;
        if (tactical) {
            icon_idx = kTacticalCellStart + i;
        } else if (i == static_cast<usize>(battle::PrimaryRingSlot::DefendOrObserve) && ring.ObserveMode()) {
            icon_idx = kObserveCellIndex;
        }
        const sdk::ColorRGBA tint =
            selected ? sdk::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f}
                     : sdk::ColorRGBA{kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha};
        const u32 layer = selected ? (kDefaultCursorLayer + 1u) : kDefaultCursorLayer;
        (void)presenter.DrawCommandIcon(out, icon_idx, c, {px, py, sz, sz}, tint, layer);
    }

    const f32 pill_x = center_lx - kPillW * 0.5f;
    const f32 pill_y = center_ly + kRingRadiusPx + kPillGapY;
    presenter.DrawWindow(out, skin, c, {pill_x, pill_y, kPillW, kPillH}, kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, pill_x + kPillPadX, pill_y + kPillPadY, kFontPx, ring.ActiveLabel(), pal.accent,
                             kDefaultTextLayer, viewport_w, viewport_h);
}

void RenderBattleSubmenuWindow(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                               const battle::BattleHudView& hud, WindowSkin skin, const SkinPalette& pal, u32 tick,
                               u32 viewport_w, u32 viewport_h) {
    if (!hud.submenu.open) return;
    constexpr f32 kSmallFontPx = 7.5f;
    constexpr f32 kEntryFontPx = 9.0f;
    constexpr f32 kSubmenuX = 20.0f;
    constexpr f32 kSubmenuY = 92.0f;
    constexpr f32 kSubmenuW = 148.0f;
    constexpr f32 kSubmenuBaseH = 20.0f;
    constexpr f32 kSubmenuTitlePadX = 8.0f;
    constexpr f32 kSubmenuTitlePadY = 4.0f;
    constexpr f32 kSubmenuRowStartY = 16.0f;
    constexpr f32 kSubmenuRowH = 14.0f;
    constexpr f32 kSubmenuTextOffsetX = 22.0f;
    constexpr usize kMaxSubmenuRows = 6u;

    const usize visible = std::min(hud.submenu.entries.size(), kMaxSubmenuRows);
    const f32 h = kSubmenuBaseH + static_cast<f32>(std::max<usize>(1u, visible)) * kSubmenuRowH;
    presenter.DrawWindow(out, skin, c, {kSubmenuX, kSubmenuY, kSubmenuW, h}, kDefaultWindowLayer + 2u);
    if (!hud.submenu.title.empty()) {
        (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTitlePadX, kSubmenuY + kSubmenuTitlePadY, kSmallFontPx,
                                 hud.submenu.title, pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
    const usize scroll =
        hud.submenu.selected_index >= kMaxSubmenuRows ? (hud.submenu.selected_index - kMaxSubmenuRows + 1u) : 0u;
    const usize end = std::min(hud.submenu.entries.size(), scroll + kMaxSubmenuRows);
    for (usize i = scroll; i < end; ++i) {
        const f32 ry = kSubmenuY + kSubmenuRowStartY + static_cast<f32>(i - scroll) * kSubmenuRowH;
        const bool sel = (i == hud.submenu.selected_index);
        if (sel) {
            presenter.DrawHandCursor(out, c, kSubmenuX + 2.0f, ry + 1.0f, kEntryFontPx, tick, kDefaultCursorLayer + 2u);
        }
        (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTextOffsetX, ry, kEntryFontPx, hud.submenu.entries[i],
                                 sel ? pal.accent : pal.text, kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
}

void RenderBattleHud(const RetailUiPresenter& presenter, UiDrawBatch& out, const battle::BattleHudView& hud,
                     WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kCardY = 202.0f;
    constexpr f32 kCardW = 92.0f;
    constexpr f32 kCardH = 24.0f;
    constexpr f32 kCardGap = 4.0f;
    constexpr f32 kCardStartX = 18.0f;
    constexpr f32 kCardPadX = 5.0f;
    constexpr f32 kCardNameOffsetY = 3.0f;
    constexpr f32 kCardStatOffsetX = 50.0f;
    constexpr f32 kCardApOffsetY = 3.0f;
    constexpr f32 kCardHpOffsetY = 13.0f;
    constexpr f32 kCardHpBarOffsetY = 15.0f;
    constexpr f32 kCardApLineOffsetY = 19.0f;
    constexpr f32 kCardGaugeW = 42.0f;
    constexpr f32 kCardHpBarH = 3.0f;
    constexpr f32 kCardApLineH = 1.5f;
    constexpr f32 kSmallFontPx = 7.5f;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    if (!hud.banner.empty()) {
        presenter.DrawHeaderBar(out, skin, c, hud.banner, kDefaultWindowLayer, viewport_w, viewport_h);
    }

    const usize count = std::min<usize>(hud.party.size(), kMaxPartySlots);
    for (usize i = 0u; i < count; ++i) {
        const auto& card = hud.party[i];
        const f32 cx = kCardStartX + static_cast<f32>(i) * (kCardW + kCardGap);
        presenter.DrawWindow(out, skin, c, {cx, kCardY, kCardW, kCardH}, kDefaultWindowLayer);

        const bool ko = (card.hp <= 0);
        const sdk::ColorRGBA name_col = ko ? kCriticalStatColor : (card.active_turn ? pal.accent : pal.text);
        (void)presenter.DrawText(out, c, cx + kCardPadX, kCardY + kCardNameOffsetY, kSmallFontPx, card.name, name_col,
                                 kDefaultTextLayer, viewport_w, viewport_h);
        if (!card.status_tag.empty()) {
            constexpr f32 kCardStatusOffsetX = 32.0f;
            (void)presenter.DrawText(out, c, cx + kCardStatusOffsetX, kCardY + kCardNameOffsetY, kSmallFontPx,
                                     card.status_tag, kLowStatColor, kDefaultTextLayer, viewport_w, viewport_h);
        }

        const f32 hp_ratio = card.max_hp > 0 ? static_cast<f32>(card.hp) / static_cast<f32>(card.max_hp) : 0.0f;
        const f32 ap_ratio =
            card.max_ap > 0 ? std::clamp(static_cast<f32>(card.ap) / static_cast<f32>(card.max_ap), 0.0f, 1.0f) : 0.0f;
        RetailUiPresenter::DrawGauge(out, c, {cx + kCardPadX, kCardY + kCardHpBarOffsetY, kCardGaugeW, kCardHpBarH},
                                     hp_ratio, kBattleHpColor, kDefaultGaugeLayer);
        if (ap_ratio > 0.0f) {
            out.PushQuad(
                {c.X(cx + kCardPadX), c.Y(kCardY + kCardApLineOffsetY), c.W(kCardGaugeW * ap_ratio), c.H(kCardApLineH)},
                kBattleApLineColor, kDefaultGaugeLayer + 1u);
        }

        const f32 sx = cx + kCardStatOffsetX;
        (void)presenter.DrawText(out, c, sx, kCardY + kCardApOffsetY, kSmallFontPx, FormatStack("AP {}", card.ap).View(),
                                 ResolveApColor(card.ap, card.max_ap, ko, pal.text), kDefaultTextLayer, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, sx, kCardY + kCardHpOffsetY, kSmallFontPx, FormatStack("HP {}", card.hp).View(),
                                 ResolveHpColor(card.hp, card.max_hp, pal.text), kDefaultTextLayer, viewport_w,
                                 viewport_h);
    }

    RenderBattleSubmenuWindow(presenter, out, c, hud, skin, pal, tick, viewport_w, viewport_h);
    RenderBattlePopups(presenter, out, c, hud, viewport_w, viewport_h);
}

void RenderDialogueBox(const dialogue::DialogueBox& box, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    if (!box.Active()) return;

    constexpr ChromeRect kBoxRect{20.0f, 168.0f, 280.0f, 56.0f};
    constexpr f32 kPortraitX = 24.0f;
    constexpr f32 kPortraitY = 172.0f;
    constexpr f32 kPortraitH = 48.0f;
    constexpr f32 kTextLeftNoPortrait = 28.0f;
    constexpr f32 kTextLeftWithPortrait = 70.0f;
    constexpr f32 kSpeakerY = 171.0f;
    constexpr f32 kBodyWithSpeakerY = 183.0f;
    constexpr f32 kBodyNoSpeakerY = 174.0f;
    constexpr f32 kLineStepY = 12.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr u32 kBlinkPeriodTicks = 180u;
    constexpr u32 kBlinkStartTick = 174u;
    constexpr u32 kMaxVisibleLines = 3u;

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);
    presenter.DrawWindow(out, skin, c, kBoxRect, kDefaultWindowLayer);

    bool has_portrait = false;
    if (box.PortraitId() >= 0) {
        const auto actor = static_cast<PortraitActor>(static_cast<u32>(box.PortraitId()) % kPortraitActorCount);
        const PortraitExpressionState expr{
            .actor = actor,
            .mood = static_cast<FacialMood>(static_cast<u8>(box.CurrentMood())),
            .viseme = box.State() == dialogue::BoxState::Typing ? MapUiViseme(box.LastViseme()) : Viseme::Silence,
            .blinking = (tick % kBlinkPeriodTicks) >= kBlinkStartTick,
            .flip_horizontal = false,
        };
        has_portrait =
            presenter.DrawPortrait(out, c, expr, kPortraitX, kPortraitY, kPortraitH, tick, kDefaultWindowLayer + 2u);
    }

    const f32 text_x = has_portrait ? kTextLeftWithPortrait : kTextLeftNoPortrait;
    f32 line_y = kBodyNoSpeakerY;
    if (!box.Speaker().empty()) {
        (void)presenter.DrawText(out, c, text_x, kSpeakerY, kFontPx, box.Speaker(), pal.accent, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        line_y = kBodyWithSpeakerY;
    }

    const Str visible = box.VisiblePageText();
    usize pos = 0u;
    u32 line_idx = 0u;
    while (pos < visible.size() && line_idx < kMaxVisibleLines) {
        const usize nl = visible.find('\n', pos);
        const StrView seg = nl == Str::npos ? StrView{visible}.substr(pos) : StrView{visible}.substr(pos, nl - pos);
        if (!seg.empty()) {
            (void)presenter.DrawText(out, c, text_x, line_y + static_cast<f32>(line_idx) * kLineStepY, kFontPx, seg,
                                     pal.text, kDefaultTextLayer, viewport_w, viewport_h);
        }
        ++line_idx;
        if (nl == Str::npos) break;
        pos = nl + 1u;
    }

    if (box.State() == dialogue::BoxState::WaitPage) {
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, kDefaultCursorLayer);
    }
    if (box.State() == dialogue::BoxState::Choosing && !box.Choices().empty()) {
        RenderDialogueChoices(presenter, out, skin, c, pal, box.Choices(), box.SelectedChoice(), kBoxRect.y, tick,
                              viewport_w, viewport_h);
    }
}

void RenderCampMenu(const menu::CampMenu& camp_menu, const RetailUiPresenter& presenter, UiDrawBatch& out,
                    const menu::CampMenuBindings& bindings, u32 tick, u32 play_seconds, u32 viewport_w,
                    u32 viewport_h) {
    if (!camp_menu.IsOpen()) return;

    constexpr u8 kOrnateSkinOffset = 4u;
    constexpr f32 kFontPx = 9.0f;
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kContentX = 20.0f;
    constexpr f32 kContentY = 64.0f;
    constexpr f32 kContentW = 140.0f;
    constexpr f32 kContentH = 150.0f;
    constexpr f32 kMetaWinH = 18.0f;
    constexpr f32 kTextPadX = 6.0f;
    constexpr f32 kTextPadY = 4.5f;
    constexpr f32 kPlayTimeX = 215.0f;
    constexpr u32 kSecondsPerHour = 3600u;
    constexpr u32 kSecondsPerMinute = 60u;
    constexpr ChromeRect kStatusBarRect{20.0f, 220.0f, 280.0f, 16.0f};
    constexpr f32 kStatusBarTextX = 28.0f;
    constexpr f32 kStatusBarTextY = 223.0f;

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

    RenderCampTabBody(ctx, bindings, camp_menu, camp_menu.ActiveMemberEntity(bindings));
    RenderCampPartyCards(ctx, bindings, camp_menu.SelectedMemberIndex());

    if (!camp_menu.StatusText().empty()) {
        presenter.DrawWindow(out, skin, c, kStatusBarRect, kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, c, kStatusBarTextX, kStatusBarTextY, kSmallFontPx, camp_menu.StatusText(),
                                 pal.accent, kDefaultTextLayer + 2u, viewport_w, viewport_h);
    }
}

void RenderInn(const menu::InnController& inn, const RetailUiPresenter& presenter, UiDrawBatch& out,
               const party::PartyRoster& roster, const party::Inventory& inventory, WindowSkin skin, u32 tick,
               u32 viewport_w, u32 viewport_h) {
    if (!inn.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr f32 kZennyTextPadX = 6.0f;
    constexpr f32 kZennyTextPadY = 3.0f;
    constexpr f32 kBodyTextX = 28.0f;
    constexpr f32 kPromptTextY = 176.0f;
    constexpr f32 kRestingTextY = 184.0f;
    constexpr f32 kResultTextY = 180.0f;
    constexpr f32 kChoiceCursorX = 208.0f;
    constexpr f32 kChoiceYesCursorY = 129.0f;
    constexpr f32 kChoiceNoCursorY = 143.0f;
    constexpr f32 kChoiceTextX = 228.0f;
    constexpr f32 kChoiceYesTextY = 128.0f;
    constexpr f32 kChoiceNoTextY = 142.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    presenter.DrawHeaderBar(out, skin, c, "Inn", kDefaultWindowLayer, viewport_w, viewport_h);
    presenter.DrawWindow(out, skin, c,
                         {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kRetailZennyWindowH},
                         kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kZennyTextPadX, kRetailZennyWindowY + kZennyTextPadY,
                             kFontPx, FormatStack("{} Z", inventory.currency).View(), pal.accent, kDefaultTextLayer,
                             viewport_w, viewport_h);

    constexpr ChromeRect kBodyRect{20.0f, 168.0f, 280.0f, 56.0f};
    presenter.DrawWindow(out, skin, c, kBodyRect, kDefaultWindowLayer);

    if (inn.Mode() == menu::InnMode::Prompt) {
        const u32 cost = menu::InnController::CalculateCost(inn.Offer(), roster);
        (void)presenter.DrawText(out, c, kBodyTextX, kPromptTextY, kFontPx,
                                 FormatStack("Rest at the Inn for {} Z?", cost).View(), pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);

        constexpr ChromeRect kChoiceRect{204.0f, 122.0f, 96.0f, 40.0f};
        presenter.DrawWindow(out, skin, c, kChoiceRect, kDefaultWindowLayer + 2u);
        presenter.DrawHandCursor(out, c, kChoiceCursorX, inn.SelectedYes() ? kChoiceYesCursorY : kChoiceNoCursorY,
                                 kCursorPx, tick, kDefaultCursorLayer + 2u);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceYesTextY, kFontPx, "Yes",
                                 inn.SelectedYes() ? pal.accent : pal.text, kDefaultTextLayer + 2u, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceNoTextY, kFontPx, "No",
                                 !inn.SelectedYes() ? pal.accent : pal.text, kDefaultTextLayer + 2u, viewport_w,
                                 viewport_h);
    } else if (inn.Mode() == menu::InnMode::Resting) {
        (void)presenter.DrawText(out, c, kBodyTextX, kRestingTextY, kFontPx, "Resting...", pal.accent,
                                 kDefaultTextLayer, viewport_w, viewport_h);
    } else if (inn.Mode() == menu::InnMode::Result) {
        const StrView msg = inn.StatusText().empty() ? StrView{"HP and AP fully restored!"} : StrView{inn.StatusText()};
        (void)presenter.DrawText(out, c, kBodyTextX, kResultTextY, kFontPx, msg, pal.text, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, kDefaultCursorLayer);
    }
}

void RenderShopListingsWindow(const RetailUiPresenter& presenter, UiDrawBatch& out, const ViewportCanvas& c,
                              const menu::ShopController& shop, const GameContent& content, WindowSkin skin,
                              const SkinPalette& pal, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr f32 kListCursorX = 22.0f;
    constexpr f32 kListTextX = 42.0f;
    constexpr f32 kListPriceX = 152.0f;
    constexpr f32 kListStartY = 70.0f;
    constexpr usize kMaxVisibleListings = 8u;
    constexpr ChromeRect kListRect{20.0f, 62.0f, 188.0f, 134.0f};
    presenter.DrawWindow(out, skin, c, kListRect, kDefaultWindowLayer);

    const auto listings = shop.Listings();
    const usize row = shop.SelectedRow();
    const usize scroll = row >= kMaxVisibleListings ? (row - kMaxVisibleListings + 1u) : 0u;
    const usize end = std::min(listings.size(), scroll + kMaxVisibleListings);
    for (usize i = scroll; i < end; ++i) {
        const auto& entry = listings[i];
        const f32 ry = kListStartY + static_cast<f32>(i - scroll) * kRowStepY;
        const bool sel = (i == row);
        if (sel) {
            presenter.DrawHandCursor(out, c, kListCursorX, ry + 1.0f, kCursorPx, tick, kDefaultCursorLayer);
        }
        constexpr usize kShopIconCount = 16u;
        constexpr f32 kShopIconOffsetX = 10.0f;
        constexpr f32 kShopIconSizePx = 8.0f;
        (void)presenter.DrawArtSprite(out, UIArt::Icons8, entry.item_id % kShopIconCount, c,
                                      {kListTextX - kShopIconOffsetX, ry + 1.0f, kShopIconSizePx, kShopIconSizePx},
                                      {1.0f, 1.0f, 1.0f, 1.0f}, kDefaultTextLayer);
        (void)presenter.DrawText(out, c, kListTextX, ry, kFontPx, FindItemName(content, entry.item_id),
                                 sel ? pal.accent : pal.text, kDefaultTextLayer, viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, kListPriceX, ry, kFontPx, FormatStack("{}Z", entry.unit_price).View(),
                                 pal.text, kDefaultTextLayer, viewport_w, viewport_h);
    }
}

void RenderShop(const menu::ShopController& shop, const RetailUiPresenter& presenter, UiDrawBatch& out,
                const GameContent& content, const party::Inventory& inventory, WindowSkin skin, u32 tick,
                u32 viewport_w, u32 viewport_h, const sim::EntityStore* registry, const party::PartyRoster* roster) {
    if (!shop.IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kRowStepY = 14.0f;
    constexpr f32 kZennyPadX = 6.0f;
    constexpr f32 kZennyPadY = 3.0f;
    constexpr f32 kListCursorX = 22.0f;
    constexpr f32 kListTextX = 42.0f;
    constexpr f32 kRootStartY = 72.0f;
    constexpr ChromeRect kStatusRect{20.0f, 202.0f, 280.0f, 22.0f};
    constexpr f32 kStatusTextX = 28.0f;
    constexpr f32 kStatusTextY = 208.0f;
    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);

    const StrView header_title = shop.Mode() == menu::ShopMode::Root
                                     ? StrView{"Welcome!"}
                                     : (shop.IsBuying() ? StrView{"Buy"} : StrView{"Sell"});
    presenter.DrawHeaderBar(out, skin, c, header_title, kDefaultWindowLayer, viewport_w, viewport_h);

    presenter.DrawWindow(out, skin, c,
                         {kRetailZennyWindowX, kRetailZennyWindowY, kRetailZennyWindowW, kRetailZennyWindowH},
                         kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, kRetailZennyWindowX + kZennyPadX, kRetailZennyWindowY + kZennyPadY, kFontPx,
                             FormatStack("{} Z", inventory.currency).View(), pal.accent, kDefaultTextLayer, viewport_w,
                             viewport_h);

    if (shop.Mode() == menu::ShopMode::Root) {
        constexpr ChromeRect kRootRect{20.0f, 64.0f, 110.0f, 58.0f};
        constexpr std::array<StrView, kRootMenuRows> kRootLabels{"Buy", "Sell", "Leave"};
        presenter.DrawWindow(out, skin, c, kRootRect, kDefaultWindowLayer);
        for (usize i = 0u; i < kRootMenuRows; ++i) {
            const f32 ry = kRootStartY + static_cast<f32>(i) * kRowStepY;
            const bool sel = (i == shop.RootRow());
            if (sel) presenter.DrawHandCursor(out, c, kListCursorX, ry + 1.0f, kCursorPx, tick, kDefaultCursorLayer);
            (void)presenter.DrawText(out, c, kListTextX, ry, kFontPx, kRootLabels[i], sel ? pal.accent : pal.text,
                                     kDefaultTextLayer, viewport_w, viewport_h);
        }
        return;
    }

    RenderShopListingsWindow(presenter, out, c, shop, content, skin, pal, tick, viewport_w, viewport_h);

    const auto listings = shop.Listings();
    const usize row = shop.SelectedRow();
    const i64 unit_price = row < listings.size() ? listings[row].unit_price : 0;
    if (shop.Mode() == menu::ShopMode::Buy && row < listings.size() && registry != nullptr && roster != nullptr) {
        if (const Item* sel_item = FindItemById(content, listings[row].item_id);
            sel_item != nullptr && sel_item->category != 0u) {
            RenderShopEquipPreview(presenter, out, c, skin, pal, content, *sel_item, *registry, *roster, viewport_w,
                                   viewport_h);
        }
    }
    RenderShopQuantityAndConfirm(presenter, out, c, skin, pal, shop.Mode(), unit_price, shop.Quantity(),
                                 shop.ConfirmYes(), tick, viewport_w, viewport_h);

    if (!shop.StatusText().empty()) {
        presenter.DrawWindow(out, skin, c, kStatusRect, kDefaultWindowLayer + 1u);
        (void)presenter.DrawText(out, c, kStatusTextX, kStatusTextY, kFontPx, shop.StatusText(), pal.accent,
                                 kDefaultTextLayer + 1u, viewport_w, viewport_h);
    }
}

} // namespace bof3::ui
