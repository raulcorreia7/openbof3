#include "battle_damage_fx.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace bof3 {
namespace {

constexpr f64 kMaxAdvanceStepSec = 1.0;

[[nodiscard]] constexpr i32 ToFixed(i16 px) noexcept {
    return static_cast<i32>(static_cast<u32>(static_cast<i32>(px)) << damage_numbers::kCoordIntShift);
}

[[nodiscard]] constexpr u8 PaletteForKind(DamagePopupKind kind) noexcept {
    switch (kind) {
    case DamagePopupKind::Damage:
        return kDamageFxPaletteDamage;
    case DamagePopupKind::Heal:
        return kDamageFxPaletteHeal;
    case DamagePopupKind::Crit:
        return kDamageFxPaletteCrit;
    case DamagePopupKind::Miss:
        return kDamageFxPaletteMiss;
    }
    return kDamageFxPaletteDamage;
}

[[nodiscard]] constexpr u16 ClampViewValue(i64 amount) noexcept {
    const i64 abs_val = amount < 0 ? -amount : amount;
    return static_cast<u16>(std::min<i64>(abs_val, std::numeric_limits<u16>::max()));
}

} // namespace

BattleDamageFxQueue::BattleDamageFxQueue(DamageNumbers policy) noexcept
    : m_policy(policy.Valid() ? policy : DamageNumbers{}) {}

void BattleDamageFxQueue::Clear() noexcept {
    m_entries.clear();
    m_accum_sec = 0.0;
}

void BattleDamageFxQueue::Spawn(const DamagePopupSpawn& req) {
    const DamageNumbers::StartInput start_in{
        .screen_x = req.screen_x,
        .screen_y = req.screen_y,
        .panel_offset_x = req.panel_offset_x,
        .panel_offset_y = req.panel_offset_y,
        .lower_by_nine = req.lower_by_nine,
        .target_index = req.target_index,
        .mode = 0u,
    };
    const DamageNumbers::StartResult start = m_policy.start(start_in);
    DamagePopupEntry entry{};
    entry.kind = req.kind;
    entry.stage = DamagePopupStage::Hold;
    entry.amount = req.amount;
    entry.pos_x_fp = ToFixed(start.x);
    entry.pos_y_fp = ToFixed(start.y);
    entry.anchor_x = start.x;
    entry.anchor_y = start.y;
    entry.timer = start.timer;
    entry.count = start.count;
    entry.mode = start.mode;
    entry.palette = PaletteForKind(req.kind);
    m_entries.push_back(entry);
}

void BattleDamageFxQueue::AdvanceEntry(DamagePopupEntry& entry) const noexcept {
    switch (entry.stage) {
    case DamagePopupStage::Start:
        entry.stage = DamagePopupStage::Hold;
        entry.mode = kDamageFxModeHold;
        return;
    case DamagePopupStage::Hold: {
        entry.rolling_digit = m_policy.rolling_advance(entry.rolling_digit);
        const DamageNumbers::HoldResult res = m_policy.hold({.count = entry.count, .mode = entry.mode});
        entry.count = res.count;
        entry.mode = res.mode;
        if (res.advance) entry.stage = DamagePopupStage::Rise;
        return;
    }
    case DamagePopupStage::Rise: {
        entry.rolling_digit = m_policy.rolling_advance(entry.rolling_digit);
        const DamageNumbers::RiseResult res = m_policy.rise({
            .pos_y = entry.pos_y_fp,
            .pos_x_int = entry.ScreenX(),
            .count = entry.count,
            .mode = entry.mode,
        });
        entry.pos_y_fp = res.pos_y;
        entry.count = res.count;
        entry.mode = res.mode;
        if (res.advance) {
            entry.vx_fp = res.vars0;
            entry.vy_fp = res.vars1;
            entry.anchor_y = res.anchor_y;
            entry.anchor_x = res.anchor_x;
            entry.stage = DamagePopupStage::Bounce;
        }
        return;
    }
    case DamagePopupStage::Bounce: {
        const DamageNumbers::BounceResult res = m_policy.bounce({
            .pos_x = entry.pos_x_fp,
            .pos_y = entry.pos_y_fp,
            .anchor_x = entry.anchor_x,
            .anchor_y = entry.anchor_y,
            .vx = entry.vx_fp,
            .vy = entry.vy_fp,
            .mode = entry.mode,
        });
        entry.pos_x_fp = res.pos_x;
        entry.pos_y_fp = res.pos_y;
        entry.vy_fp = res.vy;
        entry.mode = res.mode;
        if (res.advance) {
            entry.count = res.count;
            entry.stage = DamagePopupStage::End;
        }
        return;
    }
    case DamagePopupStage::End: {
        const DamageNumbers::EndResult res = m_policy.end({.count = entry.count});
        entry.count = res.count;
        if (res.finish) entry.stage = DamagePopupStage::Finished;
        return;
    }
    case DamagePopupStage::Finished:
        return;
    }
}

void BattleDamageFxQueue::StepTick() {
    for (DamagePopupEntry& entry : m_entries) {
        AdvanceEntry(entry);
    }
    std::erase_if(m_entries, [](const DamagePopupEntry& entry) { return !entry.Active(); });
}

void BattleDamageFxQueue::Advance(f64 dt_sec) {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0 || m_entries.empty()) return;
    m_accum_sec += std::min(dt_sec, kMaxAdvanceStepSec);
    while (m_accum_sec + std::numeric_limits<f64>::epsilon() >= kDamageFxStepIntervalSec) {
        m_accum_sec -= kDamageFxStepIntervalSec;
        StepTick();
        if (m_entries.empty()) {
            m_accum_sec = 0.0;
            return;
        }
    }
}

DamageNumbers::DrawPlan BattleDamageFxQueue::BuildDrawPlan(const DamagePopupEntry& entry) const noexcept {
    const u8 label = entry.kind == DamagePopupKind::Miss ? damage_numbers::kLabelIdMiss : 0u;
    const DamageNumbers::ViewInput view_in{
        .label = label,
        .mode = entry.mode,
        .x = entry.ScreenX(),
        .y = entry.ScreenY(),
        .palette = entry.palette,
        .value = ClampViewValue(entry.amount),
    };
    return m_policy.view(view_in);
}

} // namespace bof3
