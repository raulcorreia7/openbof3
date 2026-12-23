#pragma once

#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

#include "scena08_adult_mine.hpp"
#include "scena09_ogre_road.hpp"
#include "scena10_thieves_tomb.hpp"
#include "scena11_shisu.hpp"
#include "scena12_sea_of_trees.hpp"
#include "scena13_outer_sea.hpp"

namespace bof3::story::early_adult {

struct EarlyAdultOps {
    AdultMineOps scena08{};
    OgreRoadChapterOps scena09{};
    ThievesTombOps scena10{};
    ShisuChapterOps scena11{};
    BlackShipOps scena12{};
    OuterSeaOps scena13{};
};

// Unified dispatch entry point for early adulthood chapters (SCENA08..SCENA13).
struct EarlyAdultChapters {
    static constexpr i32 kFirstChapter = kScena08Id;
    static constexpr i32 kLastChapter = kScena13Id;

    [[nodiscard]] static constexpr bool SupportsChapter(i32 chapter_id) noexcept {
        return chapter_id >= kFirstChapter && chapter_id <= kLastChapter;
    }

    static bool Step(i32 chapter_id, domain::scenario::Host& host, const EarlyAdultOps& ops) noexcept;
    static bool StepCurrent(domain::scenario::Host& host, const EarlyAdultOps& ops) noexcept;
};

} // namespace bof3::story::early_adult
