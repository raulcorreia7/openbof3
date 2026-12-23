#pragma once

// Authentic BOF3 rotating 4-icon diamond command ring (NO ATB gauge!) + shoulder tactical ring.

#include <bof3/components.hpp>
#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <array>
#include <entt/entity/entity.hpp>

namespace bof3 {

inline constexpr usize kPrimaryRingSlotCount = 4u;
inline constexpr usize kTacticalRingSlotCount = 6u;

enum class RingLayer : u8 {
    Primary = 0,
    Tactical = 1,
    TargetSelect = 2,
};

// Diamond positions: Top=Attack, Right=Ability, Bottom=Item, Left=Defend/Observe.
enum class PrimaryRingSlot : u8 {
    Attack = 0,
    Ability = 1,
    Item = 2,
    DefendOrObserve = 3,
};

// Shoulder tactical ring commands toggled via L1/R1.
enum class TacticalRingSlot : u8 {
    Formation = 0,
    Equip = 1,
    Examine = 2,
    Charge = 3,
    Escape = 4,
    AutoBattle = 5,
};

struct RingInput {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool shoulder_left = false;
    bool shoulder_right = false;
    bool confirm = false;
    bool cancel = false;
    bool toggle_all = false;
    bool toggle_observe = false;
};

struct RingResult {
    bool committed = false;
    bool cancelled_member = false;
    bool open_ability_menu = false;
    bool open_item_menu = false;
    bool open_formation_menu = false;
    bool open_equip_menu = false;
    bool toggle_auto_battle = false;
    CommandChoice choice{};
};

class CommandRing {
public:
    CommandRing() = default;

    void Reset() noexcept;
    void Step(f32 dt_sec) noexcept;
    void SetObserveMode(bool observe) noexcept { m_observe_mode = observe; }
    void SetSelectedAbility(u32 ability_id) noexcept { m_selected_ability_id = ability_id; }
    void SetSelectedItem(u32 item_id) noexcept { m_selected_item_id = item_id; }
    void SetTargetPool(Span<const entt::entity> targets) noexcept;

    [[nodiscard]] RingResult HandleInput(const RingInput& input) noexcept;

    [[nodiscard]] RingLayer Layer() const noexcept { return m_layer; }
    [[nodiscard]] PrimaryRingSlot PrimarySlot() const noexcept { return m_primary; }
    [[nodiscard]] TacticalRingSlot TacticalSlot() const noexcept { return m_tactical; }
    [[nodiscard]] bool ObserveMode() const noexcept { return m_observe_mode; }
    [[nodiscard]] bool TargetAll() const noexcept { return m_target_all; }
    [[nodiscard]] usize TargetCursor() const noexcept { return m_target_cursor; }
    [[nodiscard]] f32 CurrentAngleRad() const noexcept { return m_current_angle_rad; }
    [[nodiscard]] f32 TargetAngleRad() const noexcept { return m_target_angle_rad; }
    [[nodiscard]] StrView ActiveLabel() const noexcept;

    [[nodiscard]] static StrView PrimaryLabel(PrimaryRingSlot slot, bool observe_mode) noexcept;
    [[nodiscard]] static StrView TacticalLabel(TacticalRingSlot slot) noexcept;
    [[nodiscard]] static ActionKind PrimaryAction(PrimaryRingSlot slot, bool observe_mode) noexcept;
    [[nodiscard]] static ActionKind TacticalAction(TacticalRingSlot slot) noexcept;

private:
    void SyncTargetAngle() noexcept;
    RingResult HandlePrimaryInput(const RingInput& input) noexcept;
    RingResult HandleTacticalInput(const RingInput& input) noexcept;
    RingResult HandleTargetInput(const RingInput& input) noexcept;
    RingResult ConfirmPrimary() noexcept;
    RingResult ConfirmTactical() noexcept;

    RingLayer m_layer = RingLayer::Primary;
    PrimaryRingSlot m_primary = PrimaryRingSlot::Attack;
    TacticalRingSlot m_tactical = TacticalRingSlot::Formation;
    bool m_observe_mode = false;
    bool m_target_all = false;
    ActionKind m_pending_action = ActionKind::Attack;
    u32 m_pending_action_id = 0u;
    u32 m_selected_ability_id = 0u;
    u32 m_selected_item_id = 0u;
    Span<const entt::entity> m_targets{};
    usize m_target_cursor = 0u;
    f32 m_current_angle_rad = 0.0f;
    f32 m_target_angle_rad = 0.0f;
};

} // namespace bof3
