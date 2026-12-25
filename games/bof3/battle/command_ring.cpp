#include "command_ring.hpp"

#include "battle_contracts.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace bof3::battle {
namespace {

constexpr f32 kQuarterTurnRad = math::kPi * 0.5f;
constexpr f32 kRingTurnSpeed = 12.0f;
constexpr f32 kPulseSpeed = 6.0f;
constexpr f32 kSelectedScale = 1.18f;
constexpr f32 kSelectedBobPx = 2.0f;
constexpr f32 kUnselectedAlpha = 0.82f;
constexpr f32 kAtlasCols = 4.0f;
constexpr f32 kAtlasRows = 3.0f;
constexpr usize kObserveCellIndex = 4u;
constexpr usize kTacticalCellStart = 5u;

[[nodiscard]] f32 ShortestAngleDelta(f32 current, f32 target) noexcept {
    f32 diff = std::fmod(target - current + math::kPi, math::kTwoPi);
    if (diff < 0.0f) diff += math::kTwoPi;
    return diff - math::kPi;
}

[[nodiscard]] RingIconUv GridCellUv(usize cell_index) noexcept {
    constexpr usize kCols = 4u;
    const usize col_idx = cell_index % kCols;
    const usize row_idx = cell_index / kCols;
    const f32 col = static_cast<f32>(col_idx);
    const f32 row = static_cast<f32>(row_idx);
    return {
        .uv_min = {col / kAtlasCols, row / kAtlasRows},
        .uv_max = {(col + 1.0f) / kAtlasCols, (row + 1.0f) / kAtlasRows},
    };
}

} // namespace

CommandRingAtlas CommandRingAtlas::DefaultRetailGrid(u64 tex_id) noexcept {
    CommandRingAtlas atlas{};
    atlas.texture_id = tex_id != 0u ? tex_id : kDefaultCommandRingTextureId;
    for (usize i = 0u; i < kPrimaryRingSlotCount; ++i) {
        atlas.primary_uvs[i] = GridCellUv(i);
    }
    atlas.observe_uv = GridCellUv(kObserveCellIndex);
    for (usize i = 0u; i < kTacticalRingSlotCount; ++i) {
        atlas.tactical_uvs[i] = GridCellUv(kTacticalCellStart + i);
    }
    return atlas;
}

void CommandRing::Reset() noexcept {
    m_layer = RingLayer::Primary;
    m_primary = PrimaryRingSlot::Attack;
    m_tactical = TacticalRingSlot::Formation;
    m_target_all = false;
    m_pending_action = ActionKind::Attack;
    m_pending_action_id = 0u;
    m_target_cursor = 0u;
    m_current_angle_rad = 0.0f;
    m_target_angle_rad = 0.0f;
    m_pulse_phase = 0.0f;
}

void CommandRing::SyncTargetAngle() noexcept {
    if (m_layer == RingLayer::Primary) {
        m_target_angle_rad = static_cast<f32>(static_cast<u8>(m_primary)) * kQuarterTurnRad;
    } else if (m_layer == RingLayer::Tactical) {
        constexpr f32 kTacticalStep = math::kTwoPi / static_cast<f32>(kTacticalRingSlotCount);
        m_target_angle_rad = static_cast<f32>(static_cast<u8>(m_tactical)) * kTacticalStep;
    }
}

void CommandRing::Step(f32 dt_sec) noexcept {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0f) return;
    const f32 delta = ShortestAngleDelta(m_current_angle_rad, m_target_angle_rad);
    const f32 blend = std::min(1.0f, dt_sec * kRingTurnSpeed);
    m_current_angle_rad += delta * blend;
    m_pulse_phase = std::fmod(m_pulse_phase + dt_sec * kPulseSpeed, math::kTwoPi);
}

void CommandRing::SetTargetPool(Span<const entt::entity> targets) noexcept {
    m_targets = targets;
    if (m_targets.empty() || m_target_cursor >= m_targets.size()) {
        m_target_cursor = 0u;
    }
}

StrView CommandRing::PrimaryLabel(PrimaryRingSlot slot, bool observe_mode) noexcept {
    switch (slot) {
    case PrimaryRingSlot::Attack:
        return "Attack";
    case PrimaryRingSlot::Ability:
        return "Ability";
    case PrimaryRingSlot::Item:
        return "Item";
    case PrimaryRingSlot::DefendOrObserve:
        return observe_mode ? "Observe" : "Defend";
    }
    return "Attack";
}

StrView CommandRing::TacticalLabel(TacticalRingSlot slot) noexcept {
    switch (slot) {
    case TacticalRingSlot::Formation:
        return "Formation";
    case TacticalRingSlot::Equip:
        return "Equip";
    case TacticalRingSlot::Examine:
        return "Examine";
    case TacticalRingSlot::Charge:
        return "Charge";
    case TacticalRingSlot::Escape:
        return "Escape";
    case TacticalRingSlot::AutoBattle:
        return "Auto";
    }
    return "Formation";
}

ActionKind CommandRing::PrimaryAction(PrimaryRingSlot slot, bool observe_mode) noexcept {
    switch (slot) {
    case PrimaryRingSlot::Attack:
        return ActionKind::Attack;
    case PrimaryRingSlot::Ability:
        return ActionKind::Ability;
    case PrimaryRingSlot::Item:
        return ActionKind::Item;
    case PrimaryRingSlot::DefendOrObserve:
        return observe_mode ? ActionKind::Observe : ActionKind::Defend;
    }
    return ActionKind::Attack;
}

ActionKind CommandRing::TacticalAction(TacticalRingSlot slot) noexcept {
    switch (slot) {
    case TacticalRingSlot::Examine:
        return ActionKind::Examine;
    case TacticalRingSlot::Charge:
        return ActionKind::Charge;
    case TacticalRingSlot::Escape:
        return ActionKind::Escape;
    case TacticalRingSlot::Formation:
    case TacticalRingSlot::Equip:
    case TacticalRingSlot::AutoBattle:
        return ActionKind::None;
    }
    return ActionKind::None;
}

StrView CommandRing::ActiveLabel() const noexcept {
    if (m_layer == RingLayer::Tactical) return TacticalLabel(m_tactical);
    return PrimaryLabel(m_primary, m_observe_mode);
}

void CommandRing::BuildIconDraws(f32 center_x, f32 center_y, const CommandRingAtlas& atlas,
                                 std::vector<CommandRingIconDraw>& out_draws, u32 layer) const {
    out_draws.clear();
    const u64 tex_id = atlas.texture_id != 0u ? atlas.texture_id : kDefaultCommandRingTextureId;
    const bool tactical = m_layer == RingLayer::Tactical;
    const usize count = tactical ? kTacticalRingSlotCount : kPrimaryRingSlotCount;
    const usize active_idx = tactical ? static_cast<usize>(m_tactical) : static_cast<usize>(m_primary);
    const f32 step_rad = math::kTwoPi / static_cast<f32>(count);
    const f32 bob = std::sin(m_pulse_phase) * kSelectedBobPx;

    out_draws.reserve(count);
    for (usize i = 0u; i < count; ++i) {
        const bool selected = (i == active_idx);
        const f32 angle = (static_cast<f32>(i) * step_rad) - m_current_angle_rad - kQuarterTurnRad;
        const f32 px = center_x + std::cos(angle) * atlas.ring_radius;
        const f32 py = center_y + std::sin(angle) * atlas.ring_radius + (selected ? -bob : 0.0f);
        const f32 scale = selected ? kSelectedScale : 1.0f;

        RingIconUv uv{};
        StrView label{};
        if (tactical) {
            uv = atlas.tactical_uvs[i];
            label = TacticalLabel(static_cast<TacticalRingSlot>(i));
        } else {
            const auto slot = static_cast<PrimaryRingSlot>(i);
            uv = (slot == PrimaryRingSlot::DefendOrObserve && m_observe_mode) ? atlas.observe_uv : atlas.primary_uvs[i];
            label = PrimaryLabel(slot, m_observe_mode);
        }

        const openbof::SpriteDraw sprite{
            .position = {px, py, 0.0f},
            .size = {atlas.icon_size.x * scale, atlas.icon_size.y * scale},
            .pivot = {0.5f, 0.5f},
            .uv_min = uv.uv_min,
            .uv_max = uv.uv_max,
            .color = selected ? openbof::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f}
                              : openbof::ColorRGBA{0.85f, 0.85f, 0.90f, kUnselectedAlpha},
            .texture_id = tex_id,
            .brightmap_id = 0u,
            .layer = selected ? (layer + 1u) : layer,
            .blend = openbof::kBlendAlpha,
            .world_space = false,
            .mirror = false,
            .depth_test = false,
            .depth_write = false,
            .flash = false,
        };
        out_draws.push_back(CommandRingIconDraw{.sprite = sprite, .label = label, .selected = selected});
    }
}

RingResult CommandRing::ConfirmPrimary() noexcept {
    RingResult out{};
    if (m_primary == PrimaryRingSlot::DefendOrObserve) {
        out.committed = true;
        out.choice = {.kind = PrimaryAction(m_primary, m_observe_mode)};
        return out;
    }
    if (m_primary == PrimaryRingSlot::Ability) {
        out.open_ability_menu = true;
        m_pending_action = ActionKind::Ability;
        m_pending_action_id = m_selected_ability_id;
        m_layer = RingLayer::TargetSelect;
        return out;
    }
    if (m_primary == PrimaryRingSlot::Item) {
        out.open_item_menu = true;
        m_pending_action = ActionKind::Item;
        m_pending_action_id = m_selected_item_id;
        m_layer = RingLayer::TargetSelect;
        return out;
    }
    m_pending_action = ActionKind::Attack;
    m_pending_action_id = 0u;
    m_layer = RingLayer::TargetSelect;
    return out;
}

RingResult CommandRing::ConfirmTactical() noexcept {
    RingResult out{};
    switch (m_tactical) {
    case TacticalRingSlot::Formation:
        out.open_formation_menu = true;
        return out;
    case TacticalRingSlot::Equip:
        out.open_equip_menu = true;
        return out;
    case TacticalRingSlot::AutoBattle:
        out.toggle_auto_battle = true;
        return out;
    case TacticalRingSlot::Charge:
        out.committed = true;
        out.choice = {.kind = ActionKind::Charge};
        return out;
    case TacticalRingSlot::Escape:
        out.committed = true;
        out.choice = {.kind = ActionKind::Escape};
        return out;
    case TacticalRingSlot::Examine:
        m_pending_action = ActionKind::Examine;
        m_pending_action_id = 0u;
        m_layer = RingLayer::TargetSelect;
        return out;
    }
    return out;
}

RingResult CommandRing::HandlePrimaryInput(const RingInput& input) noexcept {
    if (input.shoulder_left || input.shoulder_right) {
        m_layer = RingLayer::Tactical;
        SyncTargetAngle();
        return {};
    }
    if (input.toggle_observe) m_observe_mode = !m_observe_mode;
    if (input.up) m_primary = PrimaryRingSlot::Attack;
    if (input.right) m_primary = PrimaryRingSlot::Ability;
    if (input.down) m_primary = PrimaryRingSlot::Item;
    if (input.left) m_primary = PrimaryRingSlot::DefendOrObserve;
    SyncTargetAngle();
    if (input.confirm) return ConfirmPrimary();
    if (input.cancel) return RingResult{.cancelled_member = true};
    return {};
}

RingResult CommandRing::HandleTacticalInput(const RingInput& input) noexcept {
    if (input.cancel) {
        m_layer = RingLayer::Primary;
        SyncTargetAngle();
        return {};
    }
    i32 idx = static_cast<i32>(static_cast<u8>(m_tactical));
    if (input.left || input.up || input.shoulder_left) --idx;
    if (input.right || input.down || input.shoulder_right) ++idx;
    const i32 count = static_cast<i32>(kTacticalRingSlotCount);
    idx = (idx % count + count) % count;
    m_tactical = static_cast<TacticalRingSlot>(static_cast<u8>(idx));
    SyncTargetAngle();
    if (input.confirm) return ConfirmTactical();
    return {};
}

RingResult CommandRing::HandleTargetInput(const RingInput& input) noexcept {
    if (input.cancel) {
        m_layer = m_pending_action == ActionKind::Examine ? RingLayer::Tactical : RingLayer::Primary;
        SyncTargetAngle();
        return {};
    }
    if (input.toggle_all) m_target_all = !m_target_all;
    if (!m_targets.empty()) {
        const usize n = m_targets.size();
        if (input.left || input.up) m_target_cursor = (m_target_cursor + n - 1u) % n;
        if (input.right || input.down) m_target_cursor = (m_target_cursor + 1u) % n;
    }
    if (input.confirm) {
        const entt::entity target = m_targets.empty() ? entt::null : m_targets[m_target_cursor];
        m_layer = RingLayer::Primary;
        SyncTargetAngle();
        return RingResult{
            .committed = true,
            .choice =
                {
                    .kind = m_pending_action,
                    .action_id = m_pending_action_id,
                    .target = target,
                    .target_all = m_target_all,
                },
        };
    }
    return {};
}

RingResult CommandRing::HandleInput(const RingInput& input) noexcept {
    switch (m_layer) {
    case RingLayer::Primary:
        return HandlePrimaryInput(input);
    case RingLayer::Tactical:
        return HandleTacticalInput(input);
    case RingLayer::TargetSelect:
        return HandleTargetInput(input);
    }
    return {};
}

void CommandRing::Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, f32 center_lx, f32 center_ly,
                         ui::WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) const {
    constexpr f32 kRingRadiusPx = 28.0f;
    constexpr f32 kBaseIconPx = 24.0f;
    constexpr f32 kTargetCursorOffsetX = 24.0f;
    constexpr f32 kTargetCursorOffsetY = 6.0f;
    constexpr f32 kTargetCursorPx = 12.0f;
    constexpr f32 kPillW = 76.0f;
    constexpr f32 kPillH = 16.0f;
    constexpr f32 kPillGapY = 16.0f;
    constexpr f32 kPillPadX = 8.0f;
    constexpr f32 kPillPadY = 3.0f;
    constexpr f32 kFontPx = 9.0f;

    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    if (m_layer == RingLayer::TargetSelect) {
        presenter.DrawHandCursor(out, c, center_lx - kTargetCursorOffsetX, center_ly - kTargetCursorOffsetY,
                                 kTargetCursorPx, tick, ui::kDefaultCursorLayer);
        return;
    }

    const bool tactical = (m_layer == RingLayer::Tactical);
    const usize count = tactical ? kTacticalRingSlotCount : kPrimaryRingSlotCount;
    const usize active_idx = tactical ? static_cast<usize>(m_tactical) : static_cast<usize>(m_primary);
    const f32 step_rad = math::kTwoPi / static_cast<f32>(count);
    const f32 bob = std::sin(m_pulse_phase) * kSelectedBobPx;

    for (usize i = 0u; i < count; ++i) {
        const bool selected = (i == active_idx);
        const f32 angle = (static_cast<f32>(i) * step_rad) - m_current_angle_rad - kQuarterTurnRad;
        const f32 scale = selected ? kSelectedScale : 1.0f;
        const f32 sz = kBaseIconPx * scale;
        const f32 px = center_lx + std::cos(angle) * kRingRadiusPx - sz * 0.5f;
        const f32 py = center_ly + std::sin(angle) * kRingRadiusPx + (selected ? -bob : 0.0f) - sz * 0.5f;

        usize icon_idx = i;
        if (tactical) {
            icon_idx = kTacticalCellStart + i;
        } else if (i == static_cast<usize>(PrimaryRingSlot::DefendOrObserve) && m_observe_mode) {
            icon_idx = kObserveCellIndex;
        }
        const openbof::ColorRGBA tint =
            selected ? openbof::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f}
                     : openbof::ColorRGBA{kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha, kUnselectedAlpha};
        const u32 layer = selected ? (ui::kDefaultCursorLayer + 1u) : ui::kDefaultCursorLayer;
        (void)presenter.DrawCommandIcon(out, icon_idx, c, {px, py, sz, sz}, tint, layer);
    }

    const f32 pill_x = center_lx - kPillW * 0.5f;
    const f32 pill_y = center_ly + kRingRadiusPx + kPillGapY;
    presenter.DrawWindow(out, skin, c, {pill_x, pill_y, kPillW, kPillH}, ui::kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, pill_x + kPillPadX, pill_y + kPillPadY, kFontPx, ActiveLabel(), pal.accent,
                             ui::kDefaultTextLayer, viewport_w, viewport_h);
}

namespace {

void RenderBattlePopups(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const ViewportCanvas& c,
                        const BattleHudView& hud, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kPopupFontPx = 11.0f;
    constexpr u32 kPopupLayerOffset = 3u;
    constexpr openbof::ColorRGBA kHealColor{0.36f, 0.96f, 0.48f, 1.0f};
    constexpr openbof::ColorRGBA kCritColor{1.0f, 0.88f, 0.28f, 1.0f};
    constexpr openbof::ColorRGBA kDmgColor{1.0f, 1.0f, 1.0f, 1.0f};
    for (const auto& pop : hud.popups) {
        Str text;
        openbof::ColorRGBA col = kDmgColor;
        if (pop.miss) {
            text = "MISS";
        } else if (pop.heal) {
            text = std::format("+{}", pop.amount);
            col = kHealColor;
        } else {
            text = std::format("{}", pop.amount);
            if (pop.critical) col = kCritColor;
        }
        (void)presenter.DrawText(out, c, pop.logical_x, pop.logical_y, kPopupFontPx, text, col,
                                 ui::kDefaultCursorLayer + kPopupLayerOffset, viewport_w, viewport_h);
    }
}

} // namespace

void RenderBattleHud(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const BattleHudView& hud,
                     ui::WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kCardY = 186.0f;
    constexpr f32 kCardW = 94.0f;
    constexpr f32 kCardH = 46.0f;
    constexpr f32 kCardGap = 6.0f;
    constexpr f32 kCardStartX = 13.0f;
    constexpr f32 kCardPortraitOffsetY = 4.0f;
    constexpr f32 kCardPortraitH = 36.0f;
    constexpr f32 kCardTextOffsetX = 34.0f;
    constexpr f32 kCardNameOffsetY = 4.0f;
    constexpr f32 kCardHpOffsetY = 15.0f;
    constexpr f32 kCardHpBarOffsetY = 24.0f;
    constexpr f32 kCardApOffsetY = 30.0f;
    constexpr f32 kCardApBarOffsetY = 39.0f;
    constexpr f32 kCardGaugeW = 54.0f;
    constexpr f32 kCardGaugeH = 4.0f;
    constexpr f32 kSmallFontPx = 8.0f;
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
    constexpr openbof::ColorRGBA kHpColor{0.25f, 0.85f, 0.42f, 1.0f};
    constexpr openbof::ColorRGBA kApColor{0.32f, 0.62f, 0.96f, 1.0f};

    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    if (!hud.banner.empty()) {
        presenter.DrawHeaderBar(out, skin, c, hud.banner, ui::kDefaultWindowLayer, viewport_w, viewport_h);
    }

    const usize count = std::min<usize>(hud.party.size(), kMaxPartySlots);
    for (usize i = 0u; i < count; ++i) {
        const auto& card = hud.party[i];
        const f32 cx = kCardStartX + static_cast<f32>(i) * (kCardW + kCardGap);
        presenter.DrawWindow(out, skin, c, {cx, kCardY, kCardW, kCardH}, ui::kDefaultWindowLayer);

        const ui::PortraitExpressionState expr{.actor = card.actor};
        (void)presenter.DrawPortrait(out, c, expr, cx + 2.0f, kCardY + kCardPortraitOffsetY, kCardPortraitH, tick,
                                     ui::kDefaultWindowLayer + 2u);

        const f32 tx = cx + kCardTextOffsetX;
        const openbof::ColorRGBA name_col = card.active_turn ? pal.accent : pal.text;
        (void)presenter.DrawText(out, c, tx, kCardY + kCardNameOffsetY, kSmallFontPx, card.name, name_col,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);
        (void)presenter.DrawText(out, c, tx, kCardY + kCardHpOffsetY, kSmallFontPx, std::format("HP {}", card.hp),
                                 pal.text, ui::kDefaultTextLayer, viewport_w, viewport_h);
        const f32 hp_ratio = card.max_hp > 0 ? static_cast<f32>(card.hp) / static_cast<f32>(card.max_hp) : 0.0f;
        ui::RetailUiPresenter::DrawGauge(out, c, {tx, kCardY + kCardHpBarOffsetY, kCardGaugeW, kCardGaugeH}, hp_ratio,
                                         kHpColor, ui::kDefaultGaugeLayer);

        (void)presenter.DrawText(out, c, tx, kCardY + kCardApOffsetY, kSmallFontPx, std::format("AP {}", card.ap),
                                 pal.text, ui::kDefaultTextLayer, viewport_w, viewport_h);
        const f32 ap_ratio = card.max_ap > 0 ? static_cast<f32>(card.ap) / static_cast<f32>(card.max_ap) : 0.0f;
        ui::RetailUiPresenter::DrawGauge(out, c, {tx, kCardY + kCardApBarOffsetY, kCardGaugeW, kCardGaugeH}, ap_ratio,
                                         kApColor, ui::kDefaultGaugeLayer);
    }

    if (hud.submenu.open) {
        const usize visible = std::min(hud.submenu.entries.size(), kMaxSubmenuRows);
        const f32 h = kSubmenuBaseH + static_cast<f32>(std::max<usize>(1u, visible)) * kSubmenuRowH;
        presenter.DrawWindow(out, skin, c, {kSubmenuX, kSubmenuY, kSubmenuW, h}, ui::kDefaultWindowLayer + 2u);
        if (!hud.submenu.title.empty()) {
            (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTitlePadX, kSubmenuY + kSubmenuTitlePadY, kSmallFontPx,
                                     hud.submenu.title, pal.accent, ui::kDefaultTextLayer + 2u, viewport_w, viewport_h);
        }
        const usize scroll =
            hud.submenu.selected_index >= kMaxSubmenuRows ? (hud.submenu.selected_index - kMaxSubmenuRows + 1u) : 0u;
        const usize end = std::min(hud.submenu.entries.size(), scroll + kMaxSubmenuRows);
        for (usize i = scroll; i < end; ++i) {
            const f32 ry = kSubmenuY + kSubmenuRowStartY + static_cast<f32>(i - scroll) * kSubmenuRowH;
            const bool sel = (i == hud.submenu.selected_index);
            if (sel) {
                presenter.DrawHandCursor(out, c, kSubmenuX + 2.0f, ry + 1.0f, kEntryFontPx, tick,
                                         ui::kDefaultCursorLayer + 2u);
            }
            (void)presenter.DrawText(out, c, kSubmenuX + kSubmenuTextOffsetX, ry, kEntryFontPx, hud.submenu.entries[i],
                                     sel ? pal.accent : pal.text, ui::kDefaultTextLayer + 2u, viewport_w, viewport_h);
        }
    }

    RenderBattlePopups(presenter, out, c, hud, viewport_w, viewport_h);
}

} // namespace bof3::battle
