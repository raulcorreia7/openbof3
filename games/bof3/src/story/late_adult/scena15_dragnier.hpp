#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

// The four Elder memory visual overlays (sce15ef0..sce15ef3).
enum class ElderMemoryId : u8 {
    FanBeam = 0u,    // sce15ef0
    OrbPulse = 1u,   // sce15ef1
    PillarRise = 2u, // sce15ef2
    RedScan = 3u,    // sce15ef3
};

struct ElderMemorySequence {
    static constexpr usize kEffectCount = 4u;
    std::array<bool, kEffectCount> played{};
    u8 active_index = 0u;
    u16 timer = 0u;
    bool complete = false;
};

enum class DragnierPhase : u8 {
    VillageSurface = 0u,
    ElderMemories = 1u,
    JonoTrial = 2u,
    DragonLordFight = 3u,
    Complete = 4u,
};

struct DragnierState {
    DragnierPhase phase = DragnierPhase::VillageSurface;
    ElderMemorySequence memories{};
    bool entered_village = false;
    bool jono_trial_accepted = false;
    bool elder_boss_started = false;
    bool elder_boss_defeated = false;
    bool dragon_lord_started = false;
    bool dragon_lord_defeated = false;
    bool infinity_gene_granted = false;
    bool kaiser_unlocked = false;
    u8 dragon_door_party_preset = 0u;
};

// SCENA15 logical chapter: Dragnier underground village (reusing
// domain::scenario::dragnier_surface::StepDragnierSurface), Elder memories
// (sce15ef0..3), Jono's trial, and Dragon Lord boss awarding Infinity gene and
// unlocking Kaiser forms.
class DragnierChapter {
public:
    static void Reset(DragnierState& state) noexcept;

    [[nodiscard]] static u8 ResolveDragnierDoorParty(const ChapterFlags& flags, u8 leader_char_id) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id) noexcept;

    static void BeginElderMemories(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void AcceptJonoTrial(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void ReportElderVictory(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;
    static void ReportDragonLordVictory(DragnierState& state, LateAdultContext& ctx,
                                        const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static ChapterStatus Step(DragnierState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
