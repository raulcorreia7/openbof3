#pragma once

// [bof3:area.adult] Clean-room adult area state and minigame interfaces (AREA105..AREA200).
#include <bof3/story/data/area_program.hpp>

namespace bof3::story {

inline constexpr u32 kAdultAreaMinId = 116u;
inline constexpr u32 kAdultAreaMaxId = 200u;
inline constexpr usize kAdultAreaCount = 85u;

// Key Adult landmark area IDs.
inline constexpr u32 kAreaIdEmitaiHouse = 116u;
inline constexpr u32 kAreaIdShisuParch = 130u;
inline constexpr u32 kAreaIdBlackShipBoost = 136u;
inline constexpr u32 kAreaIdDragnierSurface = 143u;
inline constexpr u32 kAreaIdContainerYard = 146u;
inline constexpr u32 kAreaIdCaerXhanLift = 148u;
inline constexpr u32 kAreaIdMyriaStationRoom = 174u;
inline constexpr u32 kAreaIdDesertOfDeath = 189u;
inline constexpr u32 kAreaIdEndGameSave = 199u;
inline constexpr u32 kAreaIdEndGameEpilogue = 200u;

// Retail area130 (Shisu / Parch) cooking & herb mini-arc constants.
enum class ShisuIngredient : u8 {
    None = 0u,
    Horseradish = 1u,
    Mackerel = 2u,
    Angler = 3u,
    Vinegar = 4u,
    ShalySeed = 5u,
    BadHerb = 6u,
};

enum class ShisuDishGrade : u8 {
    Uncooked = 0u,
    Failed = 1u,
    Good = 2u,
    Perfect = 3u,
};

struct ShisuCookingState {
    u8 ingredient_mask = 0u;
    u8 bad_herb_count = 0u;
    u8 shaly_seed_count = 0u;
    u8 spin_frame = 0u;
    ShisuDishGrade grade = ShisuDishGrade::Uncooked;
    bool parch_ring_active = false;
};

// Desert of Death (AREA189) clock, water, and 12-bit star compass constants.
inline constexpr u16 kDesertOverlayDawnTick = 0x1B0u;
inline constexpr u16 kDesertOverlayDayTick = 0x1E0u;
inline constexpr u16 kDesertOverlayDuskTick = 0x390u;
inline constexpr u16 kDesertOverlayDayLength = 0x3C0u;
inline constexpr u16 kDesertOverlayInitialWater = 0xF0u;
inline constexpr u16 kDesertOverlayDayWaterDrain = 3u;
inline constexpr u16 kDesertOverlayNightWaterDrain = 1u;

inline constexpr i32 kDesertOverlayMinX = 10;
inline constexpr i32 kDesertOverlayMaxX = 30;
inline constexpr i32 kDesertOverlayMinY = 14;
inline constexpr i32 kDesertOverlayMaxY = 24;
inline constexpr i32 kDesertOverlayStartX = 24;
inline constexpr i32 kDesertOverlayStartY = 23;
inline constexpr i32 kDesertOverlayManmoMinX = 22;
inline constexpr i32 kDesertOverlayManmoMaxX = 23;
inline constexpr i32 kDesertOverlayManmoMaxY = 16;

inline constexpr i32 kDesertCompassCircle = 4096;
inline constexpr i32 kDesertCompassMask = 0xFFFu;
inline constexpr i32 kDesertNorthStarAngle = 0x200;
inline constexpr i32 kDesertEveningStarAngle = 0x400;
inline constexpr i32 kDesertFakeStarAngle = -0x200;

enum class DesertSkyPhase : u8 {
    Night = 0u,
    Dawn = 1u,
    Day = 2u,
    Dusk = 3u,
};

struct DesertStarPoint {
    i32 screen_x = 0;
    i32 screen_y = 0;
    bool visible = false;
};

struct DesertStarCompass {
    DesertStarPoint north_star{};
    DesertStarPoint evening_star{};
    DesertStarPoint fake_star{};
    DesertStarPoint oasis_glow{};
};

struct DesertNavState {
    i32 cell_x = kDesertOverlayStartX;
    i32 cell_y = kDesertOverlayStartY;
    i32 camera_yaw = 0;
    u16 clock = 0u;
    u16 water = kDesertOverlayInitialWater;
    u16 days_elapsed = 0u;
    u32 fatigue_hits = 0u;
    u32 hp_drain_ticks = 0u;
    bool manmo_triggered = false;
    bool oasis_returned = false;
};

// area130 Shisu cooking & Parch ring helpers.
void ShisuAddIngredient(ShisuCookingState& state, ShisuIngredient ingredient) noexcept;
[[nodiscard]] ShisuDishGrade ShisuEvaluateDish(ShisuCookingState& state) noexcept;
void Area130EmitParchSpinFx(ShisuCookingState& state, PsxPrimEmitter* emitter);

// area189 Desert of Death navigation, clock, water, and star compass helpers.
[[nodiscard]] DesertSkyPhase ClassifyDesertSky(u16 clock) noexcept;
[[nodiscard]] DesertStarCompass ComputeDesertCompass(const DesertNavState& nav) noexcept;
[[nodiscard]] StrView DesertDirectionsNote(bool fix_desert_notes = false) noexcept;
void StepDesertNavigation(DesertNavState& nav, i32 dx, i32 dy, u16 clock_advance, PsxPrimEmitter* emitter = nullptr);

// Registers all 85 Adult area handlers (area116..area200) in ProgramRegistry<AreaProgram>.
void RegisterAdultAreas(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
