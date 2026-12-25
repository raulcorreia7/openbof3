#pragma once

#include <bof3/systems/battle/examine_command.hpp>

namespace bof3::core::battle::attack_command {

inline constexpr u16 kPadUp = 0x1000u;
inline constexpr u16 kPadDown = 0x4000u;
inline constexpr u8 kCommandAttack = 1u;

struct Host : examine_command::Host {
    u8 (*ui_mode)(void* user){};
    void (*set_ui_mode)(void* user, u8 mode){};
    u8 (*party_count)(void* user){};
};

void ShowName(Host& h) noexcept;
void StartTarget(Host& h) noexcept;
void SelectEnemyTarget(Host& h) noexcept;
void SelectPartyTarget(Host& h) noexcept;
void Confirm(Host& h) noexcept;
void Cancel(Host& h) noexcept;

} // namespace bof3::core::battle::attack_command
