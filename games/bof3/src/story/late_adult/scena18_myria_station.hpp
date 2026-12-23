#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

enum class MyriaSector : u8 {
    Workers = 0u,
    MainHall = 1u,
    PlantRoom = 2u,
    ChimeraLab = 3u,
    EdenGardens = 4u,
    Laboratory = 5u,
    TeepoHall = 6u,
    MyriaChamber = 7u,
};

enum class MyriaChoice : u8 {
    Undecided = 0u,
    Accept = 1u, // Bad Ending branch
    Resist = 2u, // Leads to Final Boss in SCENA19
};

struct MyriaStationState {
    MyriaSector sector = MyriaSector::Workers;
    MyriaChoice choice = MyriaChoice::Undecided;
    bool card_key_b = false;
    bool card_key_a = false;
    bool chimera_started = false;
    bool chimera_defeated = false;
    bool eden_flashback_done = false;
    bool arwan_started = false;
    bool arwan_defeated = false;
    bool teepo_confronted = false;
    bool dragon_lord_rematch_started = false;
    bool dragon_lord_rematch_defeated = false;
    bool party_restored_for_rematch = false;
    bool bad_ending_grayscale_done = false;
    bool bad_ending_message_shown = false;
    bool bad_ending_complete = false;
    u16 grayscale_step = 0u;
    u32 eden_reply_speaker = 0u;
};

// SCENA18 logical chapter: Myria Station sectors (Workers, Eden gardens,
// laboratory), Chimera boss, Arwan/Dragon Hybrid boss, Teepo confrontation,
// Dragon Lord rematch, and Myria's choice -> Bad Ending branch.
class MyriaStationChapter {
public:
    static void Reset(MyriaStationState& state) noexcept;

    [[nodiscard]] static u8 PickEdenSpeaker(Span<u8> order, const ChapterCallbacks& cb) noexcept;

    static void CollectCardKeyB(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void CollectCardKeyA(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void TriggerChimera(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void ReportChimeraVictory(MyriaStationState& state, LateAdultContext& ctx,
                                     const ChapterCallbacks& cb) noexcept;

    static void RunEdenFlashback(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void TriggerArwan(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void ReportArwanVictory(MyriaStationState& state) noexcept;

    static void TriggerTeepoAndRematch(MyriaStationState& state, LateAdultContext& ctx,
                                       const ChapterCallbacks& cb) noexcept;
    static void ReportDragonLordRematchVictory(MyriaStationState& state, LateAdultContext& ctx,
                                               const ChapterCallbacks& cb) noexcept;

    static void ChooseMyriaOffer(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                 MyriaChoice choice) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(MyriaStationState& state, LateAdultContext& ctx,
                                              const ChapterCallbacks& cb, u16 area_id) noexcept;

    [[nodiscard]] static ChapterStatus Step(MyriaStationState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
