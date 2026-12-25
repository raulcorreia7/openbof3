#pragma once

#include "chapter_types.hpp"

#include <array>

namespace bof3::story::childhood {

enum class WyndiaTrigger : u8 {
    None = 0u,
    MyrnegAwakening,
    CastleDungeonEscape,
    NinaJoins,
    FindKidFirst,
    FindKidSecond,
    FindKidThird,
    FindKidFourth,
    CatacombsEnter,
    CatacombsPedestalAlign,
    CatacombsZombieFight,
    CatacombsPainFight,
    MeetHoneyMomo,
    BalioSunderRescue,
    BoumoreCross,
};

inline constexpr u32 kWyndiaFlagPrisonDoor = 0u;
inline constexpr u32 kWyndiaFlagEscapeWorld = 1u;
inline constexpr u32 kWyndiaFlagEscapeCastle = 2u;
inline constexpr u32 kWyndiaFlagCastleCleared = 3u;
inline constexpr u32 kWyndiaFlagDungeonEscape = 7u;
inline constexpr u32 kWyndiaFlagCatacombsCleared = 0x0Fu;
inline constexpr u32 kWyndiaFlagKidFirst = 0x10u;
inline constexpr u32 kWyndiaFlagKidSecond = 0x11u;
inline constexpr u32 kWyndiaFlagKidThird = 0x12u;
inline constexpr u32 kWyndiaFlagKidFourth = 0x13u;
inline constexpr u32 kWyndiaFlagLowerIntro = 0x15u;
inline constexpr u32 kWyndiaFlagEygnockEntered = 0x16u;
inline constexpr u32 kWyndiaFlagBoumoreFirst = 0x1Bu;
inline constexpr u32 kWyndiaFlagBoumoreGate = 0x1Cu;
inline constexpr u32 kWyndiaFlagBoumoreSecond = 0x1Eu;
inline constexpr u32 kWyndiaHideSeekMask = 0x0Fu << 0x10u;
inline constexpr usize kCatacombsPedestalCount = 4u;
inline constexpr std::array<u8, kCatacombsPedestalCount> kCatacombsTargetOrientations{1u, 2u, 3u, 0u};

struct CatacombsPuzzle {
    std::array<u8, kCatacombsPedestalCount> orientations{};
    std::array<u8, kCatacombsPedestalCount> target = kCatacombsTargetOrientations;
    bool solved = false;

    void Rotate(usize index) noexcept;
    [[nodiscard]] bool IsAligned() const noexcept;
    bool SolveIfAligned() noexcept;
};

[[nodiscard]] bool IsWyndiaArea(u32 area_id) noexcept;
[[nodiscard]] bool AllHideAndSeekKidsFound(const ChapterState& state) noexcept;
[[nodiscard]] ChapterBeat StepWyndia(ChapterState& state, CatacombsPuzzle& puzzle, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerWyndia(ChapterState& state, CatacombsPuzzle& puzzle, WyndiaTrigger trigger);

} // namespace bof3::story::childhood
