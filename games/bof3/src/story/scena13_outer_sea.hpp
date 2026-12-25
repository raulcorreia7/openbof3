#pragma once

#include <bof3/domain/scenario/dragnier_surface.hpp>
#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

namespace bof3::story::early_adult {

// Note: in bof3-decomp, SCENA13 covers Kombinat, Colony Portal, Freighter arrival,
// Radio Tuning, Dragnier Surface (reusing domain::scenario::dragnier_surface), Elder Dragon fight,
// and Dragnier exit.
inline constexpr i32 kScena13Id = 13;

inline constexpr u16 kAreaSteelBeachFreighter = 86u;
inline constexpr u16 kAreaRelayPointAPortal = 112u;
inline constexpr u16 kAreaSteelGrave = 127u;
inline constexpr u16 kAreaDragnierElderFight = 144u;
inline constexpr u16 kAreaColonyOutside = 145u;
inline constexpr u16 kAreaKombinatWorldMap = 151u;
inline constexpr u16 kAreaKombinat = 155u;
inline constexpr u16 kAreaKombinatCamp = 194u;

inline constexpr u32 kBattleElder = 37u;
inline constexpr u32 kVitalColonyKey = 0x0Bu;

inline constexpr u32 kRadioAngleStep = 0x10u;
inline constexpr u32 kRadioAngleMask = 0x0FFFu;
inline constexpr u32 kRadioTargetMin = 0x4A0u;
inline constexpr u32 kRadioTargetSpan = 0x41u;

inline constexpr u16 kPadLeft = 0x0080u;
inline constexpr u16 kPadRight = 0x0020u;
inline constexpr u16 kPadConfirm = 0x0040u;

inline constexpr u32 kFlagKombinatDone = 2u;
inline constexpr u32 kFlagSteelGraveSeen = 6u;
inline constexpr u32 kFlagColonyPortalDone = 7u;
inline constexpr u32 kFlagColonyOutsideSeen = 0x0Au;
inline constexpr u32 kFlagFreighterFlag = 0x0Du;
inline constexpr u32 kFlagFreighterMoved = 0x0Eu;
inline constexpr u32 kFlagRelaySeen = 0x0Fu;
inline constexpr u32 kFlagElderIntro = 0x17u;
inline constexpr u32 kFlagElderWon = 0x1Au;
inline constexpr u32 kFlagDragnierExitStart = 0x1Du;
inline constexpr u32 kFlagDragnierExitDone = 0x1Eu;

inline constexpr u32 kMsgFreighterIntro = 18u;
inline constexpr u32 kMsgFreighterArrival = 2u;
inline constexpr u32 kMsgUrkanDeparture = 10u;
inline constexpr u32 kMsgFreighterFade = 20u;
inline constexpr u32 kMsgColonyPortalA = 24u;
inline constexpr u32 kMsgColonyPortalB = 25u;

enum class OuterSeaStep : i8 {
    Idle = 0,
    KombinatArrival = 1,
    KombinatCamp = 2,
    ColonyPortal = 3,
    FreighterArrival = 4,
    RadioTuning = 5,
    DragnierSurface = 6,
    ElderFight = 7,
    DragnierExit = 8,
};

struct RadioTuningDial {
    u32 angle = 0u;

    void Step(i32 dir) noexcept;
    [[nodiscard]] bool InTargetWindow() const noexcept;
    [[nodiscard]] u8 ConfirmSubStep() const noexcept;
};

struct OuterSeaOps {
    domain::scenario::dragnier_surface::DragnierOps dragnier{};

    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type){};
    void (*spawn_cam_spec)(void* user, u8 slot, const domain::scenario::SpawnCameraSpec& spec){};
    void (*remove_vital_item)(void* user, u32 item_id){};
    void (*set_area_scene_mode)(void* user, u8 mode){};
    void (*add_tile_remainder_y)(void* user, i32 delta){};
    void (*set_cell_palette)(void* user, i32 x, i32 y){};
    void (*add_camera_offset_z)(void* user, i32 delta){};
    void (*set_camera_angle)(void* user, i32 angle_x, i32 angle_z){};
    void (*pulse_voice_volume)(void* user, u32 angle){};
    u32 (*radio_angle)(void* user){};
    void (*set_radio_angle)(void* user, u32 angle){};
    u16 (*pad_held)(void* user){};
    u16 (*pad_pressed)(void* user){};
    void (*init_map_renderer)(void* user){};
    void (*show_caption)(void* user, u32 msg_id, u8 frames){};
};

// Matches scena13_dragnier_elder Dragnier door party selection (-1 means no setup_party call).
[[nodiscard]] i32 SelectDragnierDoorParty(u64 flags, u8 leader_char_id) noexcept;

// Advances active SCENA13 step, reusing domain::scenario::dragnier_surface for step 6.
void StepOuterSeaChapter(domain::scenario::Host& host, const OuterSeaOps& ops) noexcept;

} // namespace bof3::story::early_adult
