#include <bof3/render/ui/widgets_render.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3::scene {
namespace {

constexpr usize kStackTextCap = 96u;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kHurtFlashColor{1.0f, 0.30f, 0.25f, 1.0f};

template <usize N = kStackTextCap> struct StackText {
    std::array<char, N> buf{};
    usize len = 0u;
    [[nodiscard]] StrView View() const noexcept { return StrView{buf.data(), len}; }
};

template <usize N = kStackTextCap, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) {
    StackText<N> out{};
    const auto res = std::format_to_n(out.buf.data(), static_cast<isize>(N - 1u), fmt, std::forward<Args>(args)...);
    out.len = static_cast<usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

[[nodiscard]] StackText<kStackTextCap> ResolveBattleDropName(const GameContent* content, u32 item_id) {
    if (content != nullptr) {
        for (const Item& item : content->items) {
            if (item.id == item_id && !item.name.empty()) return FormatStack("{}", item.name);
        }
    }
    return FormatStack("Item #{}", item_id);
}

[[nodiscard]] StackText<kStackTextCap> ResolveBattleSkillName(const GameContent* content, u32 skill_id) {
    if (content != nullptr) {
        for (const Ability& ab : content->abilities) {
            if (ab.id == skill_id && !ab.name.empty()) return FormatStack("{}", ab.name);
        }
        if (skill_id < content->abilities.size() && !content->abilities[skill_id].name.empty()) {
            return FormatStack("{}", content->abilities[skill_id].name);
        }
    }
    return FormatStack("Skill #{}", skill_id);
}

struct VictoryDrawCtx {
    const BattleScene& battle;
    const GameContent* content = nullptr;
    const ui::RetailUiPresenter& presenter;
    ui::UiDrawBatch& out;
    ui::WindowSkin skin{};
    const ViewportCanvas& canvas;
    const ui::SkinPalette& pal;
    u32 viewport_w = 0u;
    u32 viewport_h = 0u;
    u32 text_layer = 0u;
};

void RenderBattleVictoryLevelUps(const VictoryDrawCtx& ctx) {
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kBodyFontPx = 9.0f;
    constexpr f32 kTitleFontPx = 10.0f;
    constexpr f32 kVicTextX = 56.0f;
    constexpr f32 kVicTitleY = 70.0f;
    constexpr f32 kVicLevelStartY = 90.0f;
    constexpr f32 kVicLevelStepY = 22.0f;
    constexpr f32 kVicGainOffsetY = 10.0f;
    constexpr f32 kVicSkillY = 144.0f;
    constexpr usize kMaxLevelUpLines = 2u;
    constexpr u32 kPagePeriodTicks = 90u;

    const auto& level_ups = ctx.battle.level_ups;
    const usize pages = std::max<usize>(1u, (level_ups.size() + kMaxLevelUpLines - 1u) / kMaxLevelUpLines);
    const usize page = pages > 1u ? ((ctx.battle.anim_tick / kPagePeriodTicks) % pages) : 0u;
    const usize start = page * kMaxLevelUpLines;
    const usize end = std::min(level_ups.size(), start + kMaxLevelUpLines);
    const auto title = pages > 1u ? FormatStack("Level Up! ({}/{})", page + 1u, pages) : FormatStack("Level Up!");
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicTitleY, kTitleFontPx, title.View(), ctx.pal.accent,
                                 ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
    StackText<kStackTextCap> learned_skill{};
    for (usize i = start; i < end; ++i) {
        const auto& lu = level_ups[i];
        const f32 base_y = kVicLevelStartY + static_cast<f32>(i - start) * kVicLevelStepY;
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, base_y, kBodyFontPx,
                                     FormatStack("{} LV {} -> {}", lu.name, lu.previous_level, lu.new_level).View(),
                                     ctx.pal.accent, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
        const auto gains = FormatStack("HP+{} AP+{} P+{} D+{} A+{} I+{}", lu.hp_gain, lu.ap_gain, lu.pwr_gain,
                                       lu.def_gain, lu.agl_gain, lu.int_gain);
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, base_y + kVicGainOffsetY, kSmallFontPx,
                                     gains.View(), ctx.pal.text, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
        if (learned_skill.len == 0u && !lu.unlocked_skills.empty()) {
            const auto skill_name = ResolveBattleSkillName(ctx.content, lu.unlocked_skills[0]);
            learned_skill = FormatStack("Learned {}!", skill_name.View());
        }
    }
    if (learned_skill.len > 0u) {
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicSkillY, kSmallFontPx, learned_skill.View(),
                                     ctx.pal.accent, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
    }
}

void RenderBattleVictoryDrops(const VictoryDrawCtx& ctx) {
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kBodyFontPx = 9.0f;
    constexpr f32 kTitleFontPx = 10.0f;
    constexpr f32 kVicTextX = 56.0f;
    constexpr f32 kVicTitleY = 70.0f;
    constexpr f32 kVicBodyY = 92.0f;
    constexpr f32 kVicDropStartY = 108.0f;
    constexpr f32 kVicDropStepY = 12.0f;
    constexpr usize kMaxDropLines = 2u;
    constexpr u32 kPagePeriodTicks = 90u;

    const auto& drops = ctx.battle.end_state.rewards.drops;
    const usize pages = std::max<usize>(1u, (drops.size() + kMaxDropLines - 1u) / kMaxDropLines);
    const usize page = pages > 1u ? ((ctx.battle.anim_tick / kPagePeriodTicks) % pages) : 0u;
    const usize start = page * kMaxDropLines;
    const usize end = std::min(drops.size(), start + kMaxDropLines);
    const auto spoils_title =
        pages > 1u ? FormatStack("Spoils of Battle ({}/{})", page + 1u, pages) : FormatStack("Spoils of Battle");
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicTitleY, kTitleFontPx, spoils_title.View(),
                                 ctx.pal.accent, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
    (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                                 FormatStack("Zenny: +{} Z", ctx.battle.end_state.rewards.total_zenny).View(),
                                 ctx.pal.text, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
    for (usize i = start; i < end; ++i) {
        const f32 dy = kVicDropStartY + static_cast<f32>(i - start) * kVicDropStepY;
        const auto drop_name = ResolveBattleDropName(ctx.content, drops[i].first);
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, dy, kSmallFontPx,
                                     FormatStack("Found: {}!", drop_name.View()).View(), ctx.pal.accent, ctx.text_layer,
                                     ctx.viewport_w, ctx.viewport_h);
    }
}

void RenderBattleVictoryWindow(const VictoryDrawCtx& ctx) {
    constexpr f32 kBodyFontPx = 9.0f;
    constexpr f32 kTitleFontPx = 10.0f;
    constexpr u32 kOverlayLayerOffset = 3u;
    constexpr ui::ChromeRect kVicRect{44.0f, 60.0f, 232.0f, 102.0f};
    constexpr f32 kVicTextX = 56.0f;
    constexpr f32 kVicTitleY = 70.0f;
    constexpr f32 kVicBodyY = 92.0f;

    ctx.presenter.DrawWindow(ctx.out, ctx.skin, ctx.canvas, kVicRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
    if (ctx.battle.end_state.step == story::battle::VictoryStep::ExpSplit) {
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicTitleY, kTitleFontPx, "Victory!",
                                     ctx.pal.accent, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
        (void)ctx.presenter.DrawText(ctx.out, ctx.canvas, kVicTextX, kVicBodyY, kBodyFontPx,
                                     FormatStack("EXP Gained: {}", ctx.battle.end_state.rewards.total_xp).View(),
                                     ctx.pal.text, ctx.text_layer, ctx.viewport_w, ctx.viewport_h);
        return;
    }
    if (ctx.battle.end_state.step == story::battle::VictoryStep::LevelUp) {
        RenderBattleVictoryLevelUps(ctx);
        return;
    }
    RenderBattleVictoryDrops(ctx);
}

[[nodiscard]] extras::ExtraHudBossInfo QueryActiveBossHudInfo(const SceneHost& host) noexcept {
    const auto* battle = std::get_if<BattleScene>(&host.ActiveScene());
    if (battle == nullptr || battle->enemies.empty()) return {};
    const bool is_boss = host.Bosses().Find(battle->encounter_id) != nullptr ||
                         (!battle->enemy_defs.empty() && battle->enemy_defs.front().boss);
    if (!is_boss) return {};
    const auto* boss_actor = battle->roster.Find(battle->enemies.front());
    if (boss_actor == nullptr || boss_actor->stats.max_hp <= 0 || boss_actor->vitals.hp <= 0) return {};
    const StrView boss_name = (!battle->enemy_defs.empty() && !battle->enemy_defs.front().name.empty())
                                  ? StrView{battle->enemy_defs.front().name}
                                  : StrView{"Boss"};
    return extras::ExtraHudBossInfo{
        .active = true, .name = boss_name, .hp = boss_actor->vitals.hp, .max_hp = boss_actor->stats.max_hp};
}

} // namespace

void RenderBattleOverlayWindows(const BattleScene& battle, const GameContent* content,
                                const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                                u32 viewport_w, u32 viewport_h) {
    if (!ui::ShouldRenderNativeUiScreen(1u << 1u)) return;
    constexpr ui::ChromeRect kExamineRect{20.0f, 44.0f, 280.0f, 24.0f};
    constexpr f32 kExamineTextX = 28.0f;
    constexpr f32 kExamineTextY = 51.0f;
    constexpr f32 kSmallFontPx = 8.0f;
    constexpr f32 kGameOverFontPx = 11.0f;
    constexpr u32 kOverlayLayerOffset = 3u;
    constexpr ui::ChromeRect kDefRect{64.0f, 84.0f, 192.0f, 56.0f};
    constexpr f32 kDefTitleY = 98.0f;
    constexpr f32 kDefPromptY = 118.0f;

    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto pal = ui::LookupSkinPalette(skin);
    if (battle.examine_ticks > 0u && !battle.examine_report.empty()) {
        presenter.DrawWindow(out, skin, canvas, kExamineRect, ui::kDefaultWindowLayer + 2u);
        (void)presenter.DrawText(out, canvas, kExamineTextX, kExamineTextY, kSmallFontPx, battle.examine_report,
                                 pal.accent, ui::kDefaultTextLayer + 2u, viewport_w, viewport_h);
        if (battle.examine_report.find("Skill") != Str::npos || battle.examine_report.find("Learn") != Str::npos) {
            constexpr f32 kLearnTextX = 246.0f;
            constexpr f32 kLearnFontPx = 7.0f;
            (void)presenter.DrawText(out, canvas, kLearnTextX, kExamineTextY, kLearnFontPx, "[LEARN]", kWhiteColor,
                                     ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        }
    }
    if (battle.phase == BattlePhase::Victory) {
        const VictoryDrawCtx ctx{battle, content, presenter,  out,        skin,
                                 canvas, pal,     viewport_w, viewport_h, ui::kDefaultTextLayer + kOverlayLayerOffset};
        RenderBattleVictoryWindow(ctx);
    } else if (battle.phase == BattlePhase::Defeat) {
        constexpr StrView kDefTitle = "Game Over";
        constexpr StrView kDefPrompt = "Press Confirm to Return";
        const f32 title_w = ui::MeasureProportionalTextPx(presenter.FontMetrics(), kDefTitle, kGameOverFontPx);
        const f32 prompt_w = ui::MeasureProportionalTextPx(presenter.FontMetrics(), kDefPrompt, kSmallFontPx);
        const f32 title_x = kDefRect.x + std::max(8.0f, (kDefRect.w - title_w) * 0.5f);
        const f32 prompt_x = kDefRect.x + std::max(8.0f, (kDefRect.w - prompt_w) * 0.5f);
        presenter.DrawWindow(out, skin, canvas, kDefRect, ui::kDefaultWindowLayer + kOverlayLayerOffset);
        (void)presenter.DrawText(out, canvas, title_x, kDefTitleY, kGameOverFontPx, kDefTitle, kHurtFlashColor,
                                 ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
        (void)presenter.DrawText(out, canvas, prompt_x, kDefPromptY, kSmallFontPx, kDefPrompt, pal.text,
                                 ui::kDefaultTextLayer + kOverlayLayerOffset, viewport_w, viewport_h);
    }
}

void SceneHost::AppendScenePhaseHudOverlays(ui::UiDrawBatch& batch) const {
    const OverlayFramePlan plan = BuildCurrentOverlayPlan(false);
    const extras::ExtraHudOverlayLayout layout =
        extras::BuildExtraHudOverlayLayout(plan, m_enhanced, m_scaling_state, m_toast, QueryActiveBossHudInfo(*this));
    if (!layout.show_dt_badge && !layout.show_encounter_badge && !layout.show_toast && !layout.show_boss_bar) return;

    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    const ui::WindowSkin skin = ActiveWindowSkin();
    constexpr u32 kOverlayWinLayer = ui::kDefaultWindowLayer + 6u;
    constexpr u32 kOverlayTextLayer = ui::kDefaultTextLayer + 6u;
    constexpr f32 kSmallPx = 7.5f;
    constexpr f32 kBadgePadX = 6.0f;
    constexpr f32 kBossTextPadY = 3.0f;

    const auto draw_badge = [&](const auto& r, StrView text) {
        const ui::ChromeRect rect{r.x, r.y, r.w, r.h};
        m_render_subhost->ui_presenter.DrawWindow(batch, skin, canvas, rect, kOverlayWinLayer);
        (void)m_render_subhost->ui_presenter.DrawText(batch, canvas, rect.x + kBadgePadX,
                                                      rect.y + (rect.h - kSmallPx) * 0.5f, kSmallPx, text, kWhiteColor,
                                                      kOverlayTextLayer, m_viewport_w, m_viewport_h);
    };
    const auto* active_battle = std::get_if<BattleScene>(&m_scene);
    const bool battle_has_banner =
        active_battle != nullptr &&
        (!active_battle->banner.empty() || (IsBattleCommandPhase(active_battle->phase) &&
                                            active_battle->ring.Layer() == battle::RingLayer::TargetSelect));

    if (layout.show_encounter_badge && ui::ShouldRenderNativeUiScreen(1u << 0u)) {
        draw_badge(layout.encounter_rect, layout.encounter_text.View());
    }
    if (layout.show_dt_badge && ui::ShouldRenderNativeUiScreen(1u << 0u)) {
        draw_badge(layout.dt_rect, layout.dt_text.View());
    }
    if (layout.show_toast) {
        auto toast_rect = layout.toast_rect;
        if (battle_has_banner) {
            constexpr f32 kBannerSafeToastY = 2.0f;
            constexpr f32 kBannerSafeToastH = 14.0f;
            toast_rect.y = kBannerSafeToastY;
            toast_rect.h = kBannerSafeToastH;
        }
        draw_badge(toast_rect, layout.toast_text);
    }
    if (layout.show_boss_bar && ui::ShouldRenderNativeUiScreen(1u << 1u)) {
        constexpr f32 kBossBarYBanner = 39.0f;
        constexpr f32 kBossBarYToast = 24.0f;
        constexpr f32 kBossBarYTop = 6.0f;
        constexpr f32 kBossBarH = 19.0f;
        constexpr f32 kBossGaugeOffsetY = 12.0f;
        const f32 boss_y = battle_has_banner ? kBossBarYBanner : (layout.show_toast ? kBossBarYToast : kBossBarYTop);
        const ui::ChromeRect rect{layout.boss_rect.x, boss_y, layout.boss_rect.w, kBossBarH};
        const ui::ChromeRect gauge{layout.boss_gauge_rect.x, boss_y + kBossGaugeOffsetY, layout.boss_gauge_rect.w,
                                   layout.boss_gauge_rect.h};
        m_render_subhost->ui_presenter.DrawWindow(batch, skin, canvas, rect, kOverlayWinLayer);
        ui::RetailUiPresenter::DrawGauge(batch, canvas, gauge, layout.boss_hp_ratio, kHurtFlashColor,
                                         kOverlayWinLayer + 1u);
        (void)m_render_subhost->ui_presenter.DrawText(batch, canvas, rect.x + kBadgePadX, rect.y + kBossTextPadY,
                                                      kSmallPx, layout.boss_text.View(), kWhiteColor, kOverlayTextLayer,
                                                      m_viewport_w, m_viewport_h);
    }
}

} // namespace bof3::scene
