#include <bof3/extras/hud_overlays.hpp>

#include <algorithm>
#include <format>

namespace bof3::extras {
namespace {

template <class... Args>
void FormatInto(ExtraHudTextBuf& out, std::format_string<Args...> fmt, Args&&... args) noexcept {
    try {
        const auto res = std::format_to_n(out.data.data(), static_cast<::core::isize>(ExtraHudTextBuf::kCapacity - 1u),
                                          fmt, std::forward<Args>(args)...);
        out.length = static_cast<usize>(res.out - out.data.data());
        out.data[out.length] = '\0';
    } catch (...) {
        out.length = 0u;
        out.data[0] = '\0';
    }
}

} // namespace

ExtraHudOverlayLayout BuildExtraHudOverlayLayout(const OverlayFramePlan& plan, const EnhancedSettings& settings,
                                                 const ScalingRuntimeState& scaling, const HudToastState& toast,
                                                 const ExtraHudBossInfo& boss,
                                                 const ExtraHudEncounterInfo& encounter) noexcept {
    ExtraHudOverlayLayout out{};
    const bool enhanced_allowed = !settings.vanilla_caps;
    if (enhanced_allowed && plan.allow_dragon_tier_badge && settings.show_dragon_tier_badge &&
        (scaling.dragon_tier > 0 || scaling.active_curve != sim::scaling::ScaleCurve::Off)) {
        out.show_dt_badge = true;
        FormatInto(out.dt_text, "DT {}", scaling.dragon_tier);
    }
    if (enhanced_allowed && plan.allow_gameplay_hud && encounter.enabled && encounter.active) {
        out.show_encounter_badge = true;
        out.encounter_danger_ratio = std::clamp(encounter.danger_ratio, 0.0f, 1.0f);
        constexpr f32 kEncounterDangerThreshold = 0.8f;
        if (encounter.encounter_rate_pct == 0u) {
            FormatInto(out.encounter_text, "ENC OFF");
        } else if (out.encounter_danger_ratio >= kEncounterDangerThreshold) {
            FormatInto(out.encounter_text, "DANGER!");
        } else {
            FormatInto(out.encounter_text, "ENC {}%", encounter.encounter_rate_pct);
        }
    }
    if (plan.allow_gameplay_notices && toast.Active()) {
        out.show_toast = true;
        out.toast_text = toast.View();
    }
    if (enhanced_allowed && plan.allow_gameplay_hud && settings.show_boss_hp_bar && boss.active && boss.max_hp > 0 &&
        boss.hp > 0) {
        out.show_boss_bar = true;
        out.boss_hp_ratio = std::clamp(static_cast<f32>(boss.hp) / static_cast<f32>(boss.max_hp), 0.0f, 1.0f);
        const StrView name = boss.name.empty() ? StrView{"Boss"} : boss.name;
        FormatInto(out.boss_text, "{} {}/{}", name, boss.hp, boss.max_hp);
    }
    return out;
}

} // namespace bof3::extras
