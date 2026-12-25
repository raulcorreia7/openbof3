#pragma once

// Authentic BOF3 textured rotating 4-icon diamond command ring + 6-slot tactical shoulder ring.

#include <bof3/rules/components.hpp>
#include <bof3/rules/types.hpp>
#include <bof3/ui/retail_ui_presenter.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <openbof/contract.hpp>

#include <array>
#include <entt/entity/entity.hpp>
#include <vector>

namespace bof3::battle {

using namespace core;

inline constexpr usize kPrimaryRingSlotCount = 4u;
inline constexpr usize kTacticalRingSlotCount = 6u;
inline constexpr u64 kDefaultCommandRingTextureId = 0xB0F3'0001'0001ULL;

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

struct RingIconUv {
    openbof::Float2 uv_min{0.0f, 0.0f};
    openbof::Float2 uv_max{1.0f, 1.0f};
};

// Disc UI art texture binding for textured CommandRing rendering (zero untextured boxes).
struct CommandRingAtlas {
    u64 texture_id = kDefaultCommandRingTextureId;
    std::array<RingIconUv, kPrimaryRingSlotCount> primary_uvs{};
    RingIconUv observe_uv{};
    std::array<RingIconUv, kTacticalRingSlotCount> tactical_uvs{};
    openbof::Float2 icon_size{24.0f, 24.0f};
    f32 ring_radius = 28.0f;

    [[nodiscard]] static CommandRingAtlas DefaultRetailGrid(u64 tex_id = kDefaultCommandRingTextureId) noexcept;
};

struct CommandRingIconDraw {
    openbof::SpriteDraw sprite{};
    StrView label{};
    bool selected = false;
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

    // Builds textured SpriteDraws for the active ring layer around (center_x, center_y).
    void BuildIconDraws(f32 center_x, f32 center_y, const CommandRingAtlas& atlas,
                        std::vector<CommandRingIconDraw>& out_draws, u32 layer = 20u) const;

    // Renders the rotating textured CommandRing using GPU-uploaded retail UIArt::Commands icons
    // and a textured 9-slice label pill in 320x240 logical coordinates.
    void Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, f32 center_lx, f32 center_ly,
                ui::WindowSkin skin, u32 tick, u32 viewport_w = 640u, u32 viewport_h = 480u) const;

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
    f32 m_pulse_phase = 0.0f;
};

struct BattlePartyCardView {
    StrView name{};
    ui::PortraitActor actor = ui::PortraitActor::Ryu;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
    bool active_turn = false;
    bool guarding = false;
};

struct BattleSubmenuView {
    StrView title{};
    Span<const StrView> entries{};
    usize selected_index = 0u;
    bool open = false;
};

struct BattleDamagePopup {
    f32 logical_x = 160.0f;
    f32 logical_y = 96.0f;
    i64 amount = 0;
    bool heal = false;
    bool critical = false;
    bool miss = false;
};

struct BattleHudView {
    Span<const BattlePartyCardView> party{};
    BattleSubmenuView submenu{};
    Span<const BattleDamagePopup> popups{};
    StrView banner{};
};

// Renders retail battle party status cards, active battle submenu, banner, and damage popups
// using GPU-uploaded UIArt 9-slice windows, 4bpp portraits, proportional bitmap font, and glove cursor.
void RenderBattleHud(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const BattleHudView& hud,
                     ui::WindowSkin skin, u32 tick, u32 viewport_w = 640u, u32 viewport_h = 480u);

} // namespace bof3::battle
