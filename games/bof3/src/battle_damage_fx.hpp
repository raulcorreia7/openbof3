#pragma once

// Floating damage/heal/crit/miss popup queue backed by domain damage number policies.

#include <bof3/domain/battle/damage_number_motion.hpp>
#include <bof3/domain/battle/damage_number_view.hpp>
#include <bof3/domain/battle/damage_numbers_policy.hpp>
#include <bof3/types.hpp>

#include <span>
#include <vector>

namespace bof3 {

inline constexpr f64 kDamageFxStepIntervalSec = 1.0 / 60.0;
inline constexpr u16 kEnemyPopupBaseX = 200u;
inline constexpr u16 kEnemyPopupBaseY = 84u;
inline constexpr u16 kHeroPopupBaseX = 96u;
inline constexpr u16 kHeroPopupBaseY = 128u;
inline constexpr u8 kDamageFxPaletteDamage = 0u;
inline constexpr u8 kDamageFxPaletteHeal = 1u;
inline constexpr u8 kDamageFxPaletteCrit = 2u;
inline constexpr u8 kDamageFxPaletteMiss = 3u;
inline constexpr u8 kDamageFxModeHold = 1u;
inline constexpr u8 kDamageFxModeRise = 2u;
inline constexpr u8 kDamageFxModeBounce = 3u;
inline constexpr u8 kDamageFxModeEnd = 4u;

enum class DamagePopupKind : u8 {
    Damage = 0,
    Heal,
    Crit,
    Miss,
};

enum class DamagePopupStage : u8 {
    Start = 0,
    Hold,
    Rise,
    Bounce,
    End,
    Finished,
};

struct DamagePopupSpawn {
    u16 screen_x = 0u;
    u16 screen_y = 0u;
    i64 amount = 0;
    DamagePopupKind kind = DamagePopupKind::Damage;
    i32 target_index = 0;
    i8 panel_offset_x = 0;
    i8 panel_offset_y = 0;
    bool lower_by_nine = false;
};

struct DamagePopupEntry {
    DamagePopupKind kind = DamagePopupKind::Damage;
    DamagePopupStage stage = DamagePopupStage::Start;
    i64 amount = 0;
    i32 pos_x_fp = 0;
    i32 pos_y_fp = 0;
    i32 anchor_x = 0;
    i32 anchor_y = 0;
    i32 vx_fp = 0;
    i32 vy_fp = 0;
    u8 timer = 0u;
    u8 count = 0u;
    u8 mode = 0u;
    u8 palette = 0u;
    i16 rolling_digit = 0;

    [[nodiscard]] constexpr i16 ScreenX() const noexcept { return damage_numbers::CoordInt(pos_x_fp); }
    [[nodiscard]] constexpr i16 ScreenY() const noexcept { return damage_numbers::CoordInt(pos_y_fp); }
    [[nodiscard]] constexpr bool Active() const noexcept { return stage != DamagePopupStage::Finished; }
};

class BattleDamageFxQueue {
public:
    explicit BattleDamageFxQueue(DamageNumbers policy = {}) noexcept;

    void Clear() noexcept;
    void Spawn(const DamagePopupSpawn& req);
    void StepTick();
    void Advance(f64 dt_sec);

    [[nodiscard]] DamageNumbers::DrawPlan BuildDrawPlan(const DamagePopupEntry& entry) const noexcept;
    [[nodiscard]] std::span<const DamagePopupEntry> Entries() const noexcept { return m_entries; }
    [[nodiscard]] usize Size() const noexcept { return m_entries.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }

private:
    void AdvanceEntry(DamagePopupEntry& entry) const noexcept;

    DamageNumbers m_policy{};
    std::vector<DamagePopupEntry> m_entries{};
    f64 m_accum_sec = 0.0;
};

} // namespace bof3
