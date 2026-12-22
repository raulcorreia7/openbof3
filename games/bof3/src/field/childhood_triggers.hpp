#pragma once

#include "triggers_scena02_manor.hpp"
#include "triggers_scena03_wyndia.hpp"
#include "triggers_scena04_tower.hpp"
#include "triggers_scena05_contest.hpp"
#include "triggers_scena06_rhapala.hpp"
#include "triggers_scena07_angel_tower.hpp"

#include <array>
#include <iterator>

namespace bof3::triggers {

consteval auto MakeChildhoodTriggers() {
    constexpr usize kCount = std::size(kScena02ManorTriggers) + std::size(kScena03WyndiaTriggers) +
                             std::size(kScena04TowerTriggers) + std::size(kScena05ContestTriggers) +
                             std::size(kScena06RhapalaTriggers) + std::size(kScena07AngelTowerTriggers);
    std::array<FieldTrigger, kCount> out{};
    usize index = 0;
    const auto append = [&](const auto& group) {
        for (const auto& entry : group) out[index++] = entry;
    };
    append(kScena02ManorTriggers);
    append(kScena03WyndiaTriggers);
    append(kScena04TowerTriggers);
    append(kScena05ContestTriggers);
    append(kScena06RhapalaTriggers);
    append(kScena07AngelTowerTriggers);
    return out;
}

inline constexpr auto kChildhoodTriggers = MakeChildhoodTriggers();

} // namespace bof3::triggers
