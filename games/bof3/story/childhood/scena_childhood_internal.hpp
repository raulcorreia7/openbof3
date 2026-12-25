#pragma once

// [bof3:scena.childhood_internal] Source: SCENA02..SCENA07 (emi/scenario/scena02..07/00 :: ChildhoodBeatDef,
// ChildhoodScenarioTable)
#include <bof3/story/childhood/scena_childhood.hpp>

#include <array>

namespace bof3::story::internal {

inline constexpr u32 kNoBattle = 0u;
inline constexpr u32 kNoWarp = 0xFFFFFFFFu;
inline constexpr u32 kNoPalette = 0u;
inline constexpr u32 kNoPartyPreset = 0u;
inline constexpr u32 kNoAdvance = 0u;
inline constexpr u32 kNoMessage = 0u;
inline constexpr u32 kNoSe = 0u;
inline constexpr u32 kNoXa = 0u;

inline constexpr u32 kPartyPresetRyuSolo = 1u;
inline constexpr usize kBeatsPerScenario = 4u;

struct ChildhoodBeatDef {
    u8 step = 0u;
    u32 trigger_area = 0u;
    u32 alt_trigger_area = 0u;
    u16 trigger_x = 0u;
    u16 trigger_y = 0u;
    u32 completion_flag = 0u;
    u32 secondary_flag = 0u;
    u32 message_id = kNoMessage;
    u32 battle_id = kNoBattle;
    u32 warp_area = kNoWarp;
    u32 warp_x = 0u;
    u32 warp_y = 0u;
    u32 party_preset = kNoPartyPreset;
    u32 palette_id = kNoPalette;
    u32 se_id = kNoSe;
    u32 xa_id = kNoXa;
    u32 advance_scenario = kNoAdvance;
    bool shake_camera = false;
    bool fade_out = false;
};

struct ChildhoodScenarioTable {
    u32 scenario_id = 0u;
    u32 bgm_id = 0u;
    std::array<ChildhoodBeatDef, kBeatsPerScenario> beats{};
};

void InitChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table);
void DispatchChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table, u8 step);
[[nodiscard]] i32 ProbeChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table, u16 x, u16 y);
void FrameChildhoodTable(ScenarioHost& host, const ChildhoodScenarioTable& table);

} // namespace bof3::story::internal
