#include "command_ring.hpp"

#include "contracts.hpp"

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

void CommandRing::SetTargetPool(Span<const BattlerId> targets) noexcept {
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

        const sdk::SpriteDraw sprite{
            .position = {px, py, 0.0f},
            .size = {atlas.icon_size.x * scale, atlas.icon_size.y * scale},
            .pivot = {0.5f, 0.5f},
            .uv_min = uv.uv_min,
            .uv_max = uv.uv_max,
            .color = selected ? sdk::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f}
                              : sdk::ColorRGBA{0.85f, 0.85f, 0.90f, kUnselectedAlpha},
            .texture_id = tex_id,
            .brightmap_id = 0u,
            .layer = selected ? (layer + 1u) : layer,
            .blend = sdk::kBlendAlpha,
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
        m_target_all = false;
        m_layer = m_pending_action == ActionKind::Examine ? RingLayer::Tactical : RingLayer::Primary;
        SyncTargetAngle();
        return {};
    }
    if (input.toggle_all && m_pending_action == ActionKind::Ability) m_target_all = !m_target_all;
    if (!m_targets.empty()) {
        const usize n = m_targets.size();
        if (input.left || input.up) m_target_cursor = (m_target_cursor + n - 1u) % n;
        if (input.right || input.down) m_target_cursor = (m_target_cursor + 1u) % n;
    }
    if (input.confirm) {
        const BattlerId target = m_targets.empty() ? kInvalidBattlerId : m_targets[m_target_cursor];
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

} // namespace bof3::battle
