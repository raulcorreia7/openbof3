#pragma once

#include "late_adult_types.hpp"
#include "scena14_factory.hpp"
#include "scena15_dragnier.hpp"
#include "scena16_desert.hpp"
#include "scena17_caer_xhan.hpp"
#include "scena18_myria_station.hpp"
#include "scena19_finale.hpp"

namespace bof3::story::late_adult {

struct LateAdultProgress {
    LateAdultChapter chapter = LateAdultChapter::Factory;
    LateAdultContext ctx{};
    FactoryState factory{};
    DragnierState dragnier{};
    DesertState desert{};
    CaerXhanState caer_xhan{};
    MyriaStationState myria_station{};
    FinaleState finale{};
    EndingOutcome ending = EndingOutcome::None;
    GameMode requested_mode = GameMode::Field;
    bool clear_save_requested = false;
    bool clear_save_flag_set = false;
};

// Unified dispatch entry point for late adulthood, Desert of Death, and both
// endings (SCENA14..SCENA19). Safe to wire directly from game_world.cpp.
class LateAdultChapters {
public:
    static constexpr u32 kFirstChapter = static_cast<u32>(LateAdultChapter::Factory);
    static constexpr u32 kLastChapter = static_cast<u32>(LateAdultChapter::Finale);

    [[nodiscard]] static constexpr bool OwnsChapter(u32 chapter_id) noexcept {
        return chapter_id >= kFirstChapter && chapter_id <= kLastChapter;
    }

    static void Reset(LateAdultProgress& state, LateAdultChapter start = LateAdultChapter::Factory,
                      u32 credit_line_count = 0u) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(LateAdultProgress& state, const ChapterCallbacks& cb, u16 area_id,
                                              u8 cell_type = 0u) noexcept;

    [[nodiscard]] static ChapterStatus Step(LateAdultProgress& state, const ChapterCallbacks& cb) noexcept;

    static void AdvanceTo(LateAdultProgress& state, LateAdultChapter next) noexcept;
};

} // namespace bof3::story::late_adult
