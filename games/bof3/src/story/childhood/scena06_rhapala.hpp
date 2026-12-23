#pragma once

#include "chapter_types.hpp"

namespace bof3::story::childhood {

enum class RhapalaTrigger : u8 {
    None = 0u,
    SinkarGuildCheckpoint,
    DockArrival,
    BeydStartTraining,
    BeydTrainNight,
    BeydSparringFirst,
    BeydSparringSecond,
    BeydZigDuel,
    LighthousePickupChrysm,
    LighthouseInsertChrysm,
    LighthouseLightBeacon,
    LighthouseGazerBoss,
    ZubloEnter,
    ZubloStepLava,
    ZubloVulcanBoss,
};

inline constexpr u32 kRhapalaFlagDockReached = 13u;
inline constexpr u32 kRhapalaFlagDockResolved = 14u;
inline constexpr u32 kRhapalaFlagShisuUnlocked = 16u;
inline constexpr u32 kRhapalaFlagBeydActive = 0x15u;
inline constexpr u32 kRhapalaFlagBeydGearReady = 0x1Au;
inline constexpr u32 kRhapalaFlagBeydTrained = 0x1Bu;
inline constexpr u32 kRhapalaFlagBeydCleared = 28u;
inline constexpr u32 kRhapalaFlagZigActive = 29u;
inline constexpr u32 kRhapalaFlagZigWon = 31u;
inline constexpr u32 kRhapalaFlagZigDone = 32u;
inline constexpr u32 kRhapalaFlagFlamePicked = 37u;
inline constexpr u32 kRhapalaFlagGeneratorArmed = 38u;
inline constexpr u32 kRhapalaFlagGeneratorPowered = 39u;
inline constexpr u32 kRhapalaFlagLighthouseFloor1 = 40u;
inline constexpr u32 kRhapalaFlagLighthouseFloor2 = 41u;
inline constexpr u32 kRhapalaFlagGazerCleared = 42u;
inline constexpr u32 kRhapalaFlagBeaconReady = 45u;
inline constexpr u32 kRhapalaFlagCheckpointCleared = 0x3Du;
inline constexpr u32 kRhapalaEventBeaconLeft = 5u;
inline constexpr u32 kRhapalaEventBeaconRight = 6u;
inline constexpr u32 kRhapalaEventBeaconLit = 7u;
inline constexpr u32 kRhapalaEventGeneratorFuel = 47u;
inline constexpr u32 kZubloFlagVulcanCleared = 3u;

inline constexpr i64 kBeydTrainingRewardZenny = 1000;
inline constexpr i32 kBeydBaseHp = 50;
inline constexpr i32 kBeydBasePower = 30;
inline constexpr i32 kBeydBaseDefense = 24;
inline constexpr i32 kBeydBaseAgility = 0;
inline constexpr i32 kBeydBaseIntelligence = 12;
inline constexpr i32 kZubloLavaStepDamage = 8;
inline constexpr i32 kBeydDefaultNightHpGain = 10;

struct LighthousePuzzle {
    bool has_flame_chrysm = false;
    bool generator_powered = false;
    bool beacon_left_lit = false;
    bool beacon_right_lit = false;

    [[nodiscard]] bool BeaconReady() const noexcept { return generator_powered && beacon_left_lit && beacon_right_lit; }
};

struct BeydTrainingState {
    // Base stats match retail g_SceneBeydStats: {50, 50, 30, 24, 0, 12, 0, 0}.
    i32 hp = kBeydBaseHp;
    i32 max_hp = kBeydBaseHp;
    i32 power = kBeydBasePower;
    i32 defense = kBeydBaseDefense;
    i32 agility = kBeydBaseAgility;
    i32 intelligence = kBeydBaseIntelligence;
    bool weapon_equipped = false;
    bool armor_equipped = false;
    u32 nights_trained = 0u;

    [[nodiscard]] bool IsProperlyEquipped() const noexcept { return weapon_equipped && armor_equipped; }
    void TrainNight(i32 power_gain, i32 defense_gain, i32 hp_gain = kBeydDefaultNightHpGain) noexcept;
};

struct ZubloLavaState {
    i32 heat_damage_taken = 0;
    u32 lava_steps = 0u;
    bool heat_ward_active = false;

    i32 StepTile(bool is_lava) noexcept;
};

struct RhapalaProgress {
    LighthousePuzzle lighthouse{};
    BeydTrainingState beyd{};
    ZubloLavaState zublo{};
};

[[nodiscard]] bool IsRhapalaArea(u32 area_id) noexcept;
[[nodiscard]] ChapterBeat StepRhapala(ChapterState& state, RhapalaProgress& progress, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerRhapala(ChapterState& state, RhapalaProgress& progress, RhapalaTrigger trigger);

} // namespace bof3::story::childhood
