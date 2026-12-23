#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

enum class FinaleStage : u8 {
    FinalBossIntro = 0u,
    FinalBossBattle = 1u,
    CollapseEscape = 2u,
    LiftWhiteOut = 3u,
    GoodEndingFlyover = 4u,
    CreditsRoll = 5u,
    Epilogue = 6u,
    ClearSavePrompt = 7u,
    Complete = 8u,
};

struct CreditsRollState {
    static constexpr u32 kVisibleRows = 16u;
    static constexpr u32 kLineHeightPx = 22u;

    u32 line_index = 0u;
    u32 scroll_px = 0u;
    u32 total_lines = 0u;
    bool finished = false;
};

struct FinaleState {
    FinaleStage stage = FinaleStage::FinalBossIntro;
    CreditsRollState credits{};
    u8 collapse_pulse_timer = 0u;
    u32 collapse_pulses = 0u;
    u8 shake_shift = 0u;
    bool shake_active = false;
    bool myria_boss_started = false;
    bool myria_boss_defeated = false;
    bool white_out_done = false;
    bool good_ending_done = false;
    bool epilogue_iris_open = false;
    bool epilogue_emblem_shown = false;
    bool open_clear_save = false;
    u16 iris_scale = 0u;
    u8 emblem_alpha = 0u;
};

// SCENA19 logical chapter: Myria Final Boss trigger, escaping Myria Station
// collapse, Good Ending cutscene sequence, and full Staff Roll Credits state
// machine returning cleanly to GameMode::Title / Clear Save prompt.
// Credits text itself is loaded from mounted game data / localization tables;
// this state machine tracks only line count and pixel scroll progress.
class FinaleChapter {
public:
    static void Reset(FinaleState& state, u32 credit_line_count = 0u) noexcept;

    static void BeginFinalBoss(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void ReportMyriaVictory(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void TickCollapsePulse(FinaleState& state, LateAdultContext& ctx) noexcept;
    [[nodiscard]] static bool AdvanceCreditsLine(CreditsRollState& credits) noexcept;

    static void ChoosePostCreditsAction(FinaleState& state, bool open_clear_save) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id) noexcept;

    [[nodiscard]] static ChapterStatus Step(FinaleState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
