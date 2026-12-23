#pragma once

#include "chapter_types.hpp"
#include "scena02_manor.hpp"
#include "scena03_wyndia.hpp"
#include "scena04_momo_tower.hpp"
#include "scena05_contest.hpp"
#include "scena06_rhapala.hpp"
#include "scena07_angel_tower.hpp"

namespace bof3::story::childhood {

// Unified childhood chapter dispatch covering SCENA02 through SCENA07.
struct ChildhoodChapters {
    CatacombsPuzzle catacombs{};
    TowerTrapState tower_traps{};
    RhapalaProgress rhapala{};
    AngelTowerProgress angel_tower{};

    void Reset() noexcept;

    [[nodiscard]] static bool OwnsChapter(u32 chapter) noexcept;
    [[nodiscard]] static bool OwnsArea(u32 area_id) noexcept;
    [[nodiscard]] static Opt<ChapterId> ChapterForArea(u32 area_id) noexcept;

    [[nodiscard]] ChapterBeat Step(ChapterState& state, const StepInput& input);
    [[nodiscard]] ChapterBeat DispatchTrigger(ChapterState& state, u32 chapter, u32 area_id, u32 trigger_id);
    [[nodiscard]] static ChapterBeat EvaluateFieldStep(ChapterState& state, u32 area_id, TriggerPhase phase,
                                                       Vec2 position, const TriggerContext& ctx);
};

} // namespace bof3::story::childhood
