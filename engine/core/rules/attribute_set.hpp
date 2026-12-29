#pragma once

// Layered Base/Current attribute modifier stack with explicit duration policy,
// source tracking, and deterministic evaluation order:
//   Override -> (Base + sum(FlatAdd)) * (1 + sum(PercentAdd)/10000) * prod(Multiply/10000).

#include <engine/core/checked.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core::rules {

inline constexpr i64 kModifierScaleUnit = 10000; // 10000 == 100.00% (1.0x)

[[nodiscard]] constexpr i64 MulDivModifierScale(i64 value, i64 factor) noexcept {
    if (value == 0 || factor == 0) return 0;
    if (factor == kModifierScaleUnit) return value;
    if (value == kModifierScaleUnit) return factor;
    return core::SaturatingMul<i64>(value, factor) / kModifierScaleUnit;
}

enum class ModifierOp : u8 {
    FlatAdd,
    PercentAdd,
    Multiply,
    Override,
};

enum class DurationPolicy : u8 {
    Instant,
    Turns,
    Encounter,
    Permanent,
};

struct AttributeModifier {
    StrID source_id{};
    StrID stat_id{};
    ModifierOp op = ModifierOp::FlatAdd;
    DurationPolicy duration = DurationPolicy::Permanent;
    // Flat integer delta for FlatAdd/Override; scaled by kModifierScaleUnit (10000 == 100%) for PercentAdd/Multiply.
    i64 value = 0;
    u32 remaining_turns = 0u;
    i32 priority = 0;
};

struct AttributeBounds {
    bool enabled = false;
    i64 min_value = 0;
    i64 max_value = 0;
};

class AttributeSet {
public:
    AttributeSet() = default;

    void AddModifier(AttributeModifier mod) { m_modifiers.push_back(mod); }

    usize RemoveBySource(StrID source_id) noexcept {
        return std::erase_if(m_modifiers,
                             [source_id](const AttributeModifier& m) noexcept { return m.source_id == source_id; });
    }

    usize ClearEncounterModifiers() noexcept {
        return std::erase_if(m_modifiers, [](const AttributeModifier& m) noexcept {
            return m.duration == DurationPolicy::Encounter || m.duration == DurationPolicy::Turns;
        });
    }

    usize AdvanceTurn() noexcept {
        usize expired = 0u;
        std::erase_if(m_modifiers, [&expired](AttributeModifier& m) noexcept {
            if (m.duration != DurationPolicy::Turns) return false;
            if (m.remaining_turns <= 1u) {
                ++expired;
                return true;
            }
            --m.remaining_turns;
            return false;
        });
        return expired;
    }

    void Clear() noexcept { m_modifiers.clear(); }

    [[nodiscard]] usize ModifierCount() const noexcept { return m_modifiers.size(); }
    [[nodiscard]] const std::vector<AttributeModifier>& Modifiers() const noexcept { return m_modifiers; }

    [[nodiscard]] i64 Resolve(StrID stat_id, i64 base, AttributeBounds bounds = {}) const noexcept {
        i64 flat_sum = 0;
        i64 pct_sum = 0;
        i64 mult_num = kModifierScaleUnit;
        bool has_mult = false;
        bool has_override = false;
        i32 override_priority = 0;
        i64 override_value = base;

        for (const AttributeModifier& mod : m_modifiers) {
            if (mod.stat_id != stat_id) continue;
            switch (mod.op) {
            case ModifierOp::FlatAdd:
                flat_sum = core::SaturatingAdd<i64>(flat_sum, mod.value);
                break;
            case ModifierOp::PercentAdd:
                pct_sum = core::SaturatingAdd<i64>(pct_sum, mod.value);
                break;
            case ModifierOp::Multiply:
                mult_num = has_mult ? MulDivModifierScale(mult_num, mod.value) : mod.value;
                has_mult = true;
                break;
            case ModifierOp::Override:
                if (!has_override || mod.priority >= override_priority) {
                    has_override = true;
                    override_priority = mod.priority;
                    override_value = mod.value;
                }
                break;
            }
        }

        i64 result = has_override ? override_value : core::SaturatingAdd<i64>(base, flat_sum);
        if (!has_override) {
            if (pct_sum != 0) {
                result = MulDivModifierScale(result, core::SaturatingAdd<i64>(kModifierScaleUnit, pct_sum));
            }
            if (has_mult) {
                result = MulDivModifierScale(result, mult_num);
            }
        }
        if (bounds.enabled) {
            if (result < bounds.min_value) {
                result = bounds.min_value;
            } else if (result > bounds.max_value) {
                result = bounds.max_value;
            }
        }
        return result;
    }

private:
    std::vector<AttributeModifier> m_modifiers{};
};

} // namespace core::rules
