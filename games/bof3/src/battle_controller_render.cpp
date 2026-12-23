#include "battle_controller.hpp"
#include "ui/canvas.hpp"

#include <array>
#include <format>

namespace bof3 {
namespace {

constexpr u32 kBattleCommandCount = 6u;
constexpr f32 kTransitionPanelX = 68.0f;
constexpr f32 kTransitionPanelY = 96.0f;
constexpr f32 kTransitionPanelW = 184.0f;
constexpr f32 kTransitionPanelH = 44.0f;
constexpr f32 kBattleHudX = 12.0f;
constexpr f32 kBattleHudY = 148.0f;
constexpr f32 kBattleHudW = 296.0f;
constexpr f32 kBattleHudH = 80.0f;
constexpr f32 kBattleCmdX = 24.0f;
constexpr f32 kBattleCmdStartY = 160.0f;
constexpr f32 kBattleCmdStepY = 11.0f;
constexpr f32 kBattleInfoX = 128.0f;
constexpr f32 kBattleEnemyY = 24.0f;
constexpr f32 kBattleTextHeight = 9.0f;
constexpr f32 kVictoryPanelX = 56.0f;
constexpr f32 kVictoryPanelY = 72.0f;
constexpr f32 kVictoryPanelW = 208.0f;
constexpr f32 kVictoryPanelH = 96.0f;
constexpr f32 kVictoryTextX = 76.0f;
constexpr f32 kVictoryLineY = 88.0f;
constexpr f32 kVictoryLineStep = 14.0f;
constexpr Vec4 kBattleBgColor{0.08f, 0.09f, 0.16f, 1.0f};
constexpr Vec4 kBattleTextColor{0.96f, 0.94f, 0.86f, 1.0f};
constexpr Vec4 kBattleHighlightColor{1.0f, 0.9f, 0.45f, 1.0f};
constexpr Vec4 kPopupHealColor{0.42f, 0.96f, 0.56f, 1.0f};
constexpr Vec4 kPopupCritColor{1.0f, 0.84f, 0.25f, 1.0f};
constexpr Vec4 kPopupMissColor{0.72f, 0.78f, 0.90f, 1.0f};
constexpr Vec4 kCritFlashColor{1.0f, 0.96f, 0.80f, 1.0f};
constexpr f32 kPopupCritHeight = 11.0f;
constexpr f32 kCritCueDurationSec = 0.28f;
constexpr f32 kCritFlashPeakAlpha = 0.35f;
constexpr f32 kCritCameraPunchPx = 4.0f;
constexpr f32 kCritBannerX = 116.0f;
constexpr f32 kCritBannerY = 52.0f;
constexpr u32 kCritFlashLayer = 40u;

[[nodiscard]] Vec4 PopupColor(DamagePopupKind kind) noexcept {
    switch (kind) {
    case DamagePopupKind::Heal:
        return kPopupHealColor;
    case DamagePopupKind::Crit:
        return kPopupCritColor;
    case DamagePopupKind::Miss:
        return kPopupMissColor;
    case DamagePopupKind::Damage:
        return kBattleTextColor;
    }
    return kBattleTextColor;
}

[[nodiscard]] Str FormatPopupText(const DamagePopupEntry& entry, const DamageNumbers::DrawPlan& plan) {
    if (plan.kind == DamageNumbers::DrawKind::Label) return "MISS";
    if (entry.kind == DamagePopupKind::Heal) return std::format("+{}", entry.amount);
    if (entry.kind == DamagePopupKind::Crit) return std::format("{}!", entry.amount);
    return std::format("{}", entry.amount);
}

constexpr std::array<const char*, kBattleCommandCount> kCommandNames{
    "Attack", "Skill", "Defend", "Item", "Examine", "Escape",
};

} // namespace

void BattleController::EmitCritFeedback(sim::EventBus* bus, bool is_spell_crit, bool& cast_emitted) {
    if (cast_emitted) return;
    cast_emitted = true;
    ++m_crit_cue_count;
    m_crit_visual = CritVisualState{
        .remaining_sec = kCritCueDurationSec,
        .duration_sec = kCritCueDurationSec,
        .flash_alpha = kCritFlashPeakAlpha,
        .camera_punch_px = kCritCameraPunchPx,
        .banner_visible = true,
        .is_spell_crit = is_spell_crit,
    };
    EmitAudioCue(bus, nullptr, AudioCueKind::CritHit, m_request.encounter_id);
}

void BattleController::AdvanceCritVisual(f64 dt) noexcept {
    if (m_crit_visual.remaining_sec <= 0.0f || dt <= 0.0) return;
    m_crit_visual.remaining_sec = std::max(0.0f, m_crit_visual.remaining_sec - static_cast<f32>(dt));
    const f32 ratio =
        m_crit_visual.duration_sec > 0.0f ? (m_crit_visual.remaining_sec / m_crit_visual.duration_sec) : 0.0f;
    m_crit_visual.flash_alpha = kCritFlashPeakAlpha * ratio;
    m_crit_visual.camera_punch_px = kCritCameraPunchPx * ratio;
    m_crit_visual.banner_visible = m_crit_visual.remaining_sec > 0.0f;
}

void BattleController::RenderTransition(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                        f32 ratio) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kTransitionPanelX), c.Y(kTransitionPanelY), c.W(kTransitionPanelW),
                 c.H(kTransitionPanelH));
    Label(frame, c.X(kTransitionPanelX + kVictoryLineStep), c.Y(kTransitionPanelY + kVictoryLineStep),
          c.H(kBattleTextHeight), m_request.is_boss ? "Boss Encounter!" : "Encounter!", kBattleHighlightColor);
    frame.location = "battle_transition";
}

void BattleController::RenderBattle(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                                    const entt::registry& reg, const RuntimeSessionState& session) const {
    frame.clear_color = kBattleBgColor;
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    const Str enemy_line = std::format("Enemies: {}", ActiveEnemyCount(reg));
    Label(frame, c.X(kBattleInfoX), c.Y(kBattleEnemyY), c.H(kBattleTextHeight), enemy_line, kBattleTextColor);
    DrawPanelBox(frame, art, ratio, c.X(kBattleHudX), c.Y(kBattleHudY), c.W(kBattleHudW), c.H(kBattleHudH));

    for (u32 i = 0u; i < kBattleCommandCount; ++i) {
        const Vec4 color = (i == static_cast<u32>(m_selected_cmd)) ? kBattleHighlightColor : kBattleTextColor;
        Label(frame, c.X(kBattleCmdX), c.Y(kBattleCmdStartY + static_cast<f32>(i) * kBattleCmdStepY),
              c.H(kBattleTextHeight), kCommandNames[i], color);
    }
    if (const entt::entity hero = FirstAliveEntity(reg, true); hero != entt::null) {
        const auto* v = reg.try_get<systems::Vitals>(hero);
        const Str status = std::format("HP {}  AP {}  {}z", v != nullptr ? v->hp : 0, v != nullptr ? v->ap : 0,
                                       session.inventory.currency);
        Label(frame, c.X(kBattleInfoX), c.Y(kBattleCmdStartY), c.H(kBattleTextHeight), status, kBattleTextColor);
    }
    for (const DamagePopupEntry& entry : m_damage_fx.Entries()) {
        const DamageNumbers::DrawPlan plan = m_damage_fx.BuildDrawPlan(entry);
        if (plan.kind == DamageNumbers::DrawKind::None) continue;
        const f32 px = static_cast<f32>(plan.kind == DamageNumbers::DrawKind::RollingDigits ? entry.ScreenX() : plan.x);
        const f32 py = static_cast<f32>(plan.kind == DamageNumbers::DrawKind::RollingDigits ? entry.ScreenY() : plan.y);
        const f32 text_h = entry.kind == DamagePopupKind::Crit ? kPopupCritHeight : kBattleTextHeight;
        Label(frame, c.X(px), c.Y(py), c.H(text_h), FormatPopupText(entry, plan), PopupColor(entry.kind),
              kCanvasLabelLayer + 1u);
    }
    if (m_crit_visual.banner_visible) {
        Vec4 flash = kCritFlashColor;
        flash.w = m_crit_visual.flash_alpha;
        Rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, flash, kCritFlashLayer);
        Label(frame, c.X(kCritBannerX + m_crit_visual.camera_punch_px), c.Y(kCritBannerY), c.H(kPopupCritHeight),
              "CRITICAL!", kPopupCritColor, kCanvasLabelLayer + 2u);
    }
    frame.location = "battle";
}

void BattleController::RenderVictory(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = kBattleBgColor;
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kVictoryPanelX), c.Y(kVictoryPanelY), c.W(kVictoryPanelW), c.H(kVictoryPanelH));
    Label(frame, c.X(kVictoryTextX), c.Y(kVictoryLineY), c.H(kBattleTextHeight), "Victory!", kBattleHighlightColor);
    Label(frame, c.X(kVictoryTextX), c.Y(kVictoryLineY + kVictoryLineStep), c.H(kBattleTextHeight),
          std::format("EXP +{}", m_reward_exp), kBattleTextColor);
    Label(frame, c.X(kVictoryTextX), c.Y(kVictoryLineY + kVictoryLineStep * 2.0f), c.H(kBattleTextHeight),
          std::format("Zenny +{}", m_reward_zenny), kBattleTextColor);
    frame.location = "battle_victory";
}

} // namespace bof3
