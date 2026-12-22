#pragma once

#include <bof3/domain/battle/battler_slots.hpp>
#include <bof3/domain/party/ability_gate.hpp>
#include <bof3/domain/party/equipment_bonuses.hpp>
#include <bof3/domain/party/item_filter.hpp>
#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/party/level_growth.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>

namespace bof3::party_ops {

using namespace domain::party;
using domain::battle::battlers_clear_active;
using domain::battle::battlers_clear_state;
using domain::battle::battlers_reset;
using domain::state::TableBaseFn;

inline constexpr usize kCharHpOffset = kCharCurrentHpOffset;

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    return domain::state::read_at<i16>(ptr);
}

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    return domain::state::read_at<u16>(ptr);
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    domain::state::write_at<u16>(ptr, 0u, value);
}

[[nodiscard]] inline u32 read_u32(const u8* ptr) noexcept {
    return domain::state::read_at<u32>(ptr);
}

} // namespace bof3::party_ops
