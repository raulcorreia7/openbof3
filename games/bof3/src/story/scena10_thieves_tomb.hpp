#pragma once

#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

#include <array>

namespace bof3::story::early_adult {

// Note: in bof3-decomp, SCENA10 covers Garr flashback, Deis meeting, Guild Dock,
// Ship Parts hunt, Angler boss, Sea Voyage / Tidal Caves, and the Gaist duel.
inline constexpr i32 kScena10Id = 10;

inline constexpr u16 kAreaSteelBeach = 75u;
inline constexpr u16 kAreaCliffGaist = 120u;

inline constexpr u32 kBattleGaist = 35u;
inline constexpr u32 kBattleAngler = 36u;

inline constexpr usize kShipPartSlotCount = 8u;
inline constexpr u32 kItemPartA = 78u;

inline constexpr u32 kFlagAnglerDone = 2u;
inline constexpr u32 kFlagDockDone = 13u;
inline constexpr u32 kFlagPartsShopDone = 14u;
inline constexpr u32 kFlagPartsReady = 15u;
inline constexpr u32 kFlagPartsDeparture = 16u;
inline constexpr u32 kFlagPartsHandedIn = 17u;
inline constexpr u32 kFlagGaistPromptDone = 0x3Au;
inline constexpr u32 kFlagGaistAccepted = 0x3Bu;
inline constexpr u32 kFlagGaistWon = 0x3Cu;
inline constexpr u32 kFlagGaistComplete = 0x3Du;

inline constexpr u32 kMsgTidalCavesIntro = 2u;
inline constexpr u32 kMsgGaistPrompt = 58u;

inline constexpr std::array<u8, kShipPartSlotCount> kRequiredShipParts{
    2u, 0u, 3u, 2u, 0u, 1u, 0u, 2u,
};

enum class ThievesTombChapterStep : i8 {
    Idle = 0,
    GarrFlashback = 1,
    DeisMeeting = 2,
    GuildDock = 3,
    ShipParts = 4,
    AnglerFight = 5,
    SeaVoyage = 6,
    ZigVoyage = 7,
    CaveTrigger = 10,
    TowerEntry = 11,
    TidalCaves = 12,
    GaistDuel = 13,
};

struct ShipPartsStock {
    std::array<u8, kShipPartSlotCount> counts{};

    [[nodiscard]] bool HasEnoughParts() const noexcept;
    [[nodiscard]] u8 FirstPartCount() const noexcept;
    void ConsumeAll() noexcept;
};

struct GarrGateResult {
    bool blocked = false;
    bool start_gaist_event = false;
    ThievesTombChapterStep step = ThievesTombChapterStep::Idle;
    u8 sub_step = 0u;
    u32 set_flag = 0u;
    u8 request_var0 = 0u;
};

struct ThievesTombOps {
    u8 (*part_count)(void* user, usize slot){};
    void (*clear_part_stock)(void* user){};
    i32 (*camera_offset_z)(void* user){};
    void (*set_camera_offset_z)(void* user, i32 value){};
    void (*set_area_draw_mode)(void* user, u8 mode){};
    void (*set_area_scene_mode)(void* user, u8 mode){};
    void (*set_camera_shaking)(void* user, u8 active){};
    u8 (*camera_moving)(void* user){};
    u16 (*pad_held)(void* user){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type, u8 area_slot, u8 owner_slot){};
    u8 (*active_cam_slot)(void* user){};
    void (*set_active_cam_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    i32 (*lead_pos_x)(void* user){};
    i32 (*lead_pos_y)(void* user){};
    u32 (*angler_message)(void* user){};
    void (*clear_event_flag)(void* user, u32 bit){};
};

// Pure Garr gate evaluation matching scena10 dock/cliff checks.
[[nodiscard]] GarrGateResult EvaluateGarrGate(bool has_garr, u64 flags) noexcept;

// Advances active SCENA10 step.
void StepThievesTombChapter(domain::scenario::Host& host, const ThievesTombOps& ops) noexcept;

} // namespace bof3::story::early_adult
