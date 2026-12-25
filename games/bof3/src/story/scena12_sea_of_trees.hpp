#pragma once

#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

#include <span>

namespace bof3::story::early_adult {

// Note: in bof3-decomp, SCENA12 covers Black Ship boarding, boost counter mini-game,
// ship switch deck/cabins, and the Ammonite boss battle.
inline constexpr i32 kScena12Id = 12;

inline constexpr u16 kAreaBoatFromJunkTown = 132u;
inline constexpr u16 kAreaBoatAfterBlackShip = 133u;
inline constexpr u16 kAreaBlackShipAmmonite = 134u;
inline constexpr u16 kAreaBlackShipEarly = 135u;
inline constexpr u16 kAreaBlackShipBoostCounter = 136u;
inline constexpr u16 kAreaBlackShip = 188u;

inline constexpr u32 kBattleAmmonite = 38u;

inline constexpr u8 kBoostTarget = 100u;
inline constexpr u8 kBoostTolerance = 2u;

inline constexpr u8 kCharGarrId = 2u;
inline constexpr u8 kCharReiId = 4u;
inline constexpr u8 kCharMomoId = 5u;
inline constexpr u8 kCharNinaAdultId = 8u;

inline constexpr u32 kFlagShipBoarded = 0u;
inline constexpr u32 kFlagAmmoniteCellLocked = 1u;
inline constexpr u32 kFlagAmmoniteStarted = 2u;
inline constexpr u32 kFlagBoostIntroDone = 0x14u;
inline constexpr u32 kFlagShipLaunched = 0x15u;
inline constexpr u32 kFlagShipEntered = 0x16u;
inline constexpr u32 kFlagMarinerHut = 0x17u;
inline constexpr u32 kFlagBoatAfterShip = 0x18u;
inline constexpr u32 kFlagShopDone = 0x19u;
inline constexpr u32 kFlagBoostStarted = 0x24u;
inline constexpr u32 kFlagBoostReady = 0x25u;
inline constexpr u32 kFlagBoostWon = 0x26u;
inline constexpr u32 kFlagBoostDone = 0x27u;
inline constexpr u32 kFlagLaunchDone = 0x28u;
inline constexpr u32 kFlagLaunchMid = 0x29u;
inline constexpr u32 kFlagDeckDone = 0x2Au;
inline constexpr u32 kFlagSwitchComplete = 0x2Bu;
inline constexpr u32 kFlagCabinsDone = 0x2Cu;
inline constexpr u32 kFlagAmmoniteDone = 0x2Du;
inline constexpr u32 kFlagAmmoniteTriggered = 0x2Fu;
inline constexpr u32 kFlagAmmonitePreDone = 0x30u;

inline constexpr u32 kMsgBoostIntro = 2u;
inline constexpr u32 kMsgBeachPromptA = 6u;
inline constexpr u32 kMsgBeachPromptB = 7u;
inline constexpr u32 kMsgBoardingIntro = 11u;
inline constexpr u32 kMsgBoostCounter = 13u;
inline constexpr u32 kMsgMarinerFlashback = 17u;
inline constexpr u32 kMsgBoostWarning = 19u;

enum class BlackShipStep : i8 {
    Idle = 0,
    ShipTalk = 1,
    BeachPrompt = 2,
    ShipBoarding = 4,
    BoostGame = 5,
    ShipLaunch = 6,
    ShipDeck = 7,
    ShipCabins = 8,
    Ammonite = 9,
};

struct BlackShipOps {
    u8 (*boost_counter)(void* user){};
    void (*set_event_flag)(void* user, u32 bit){};
    void (*apply_greyscale_palette)(void* user){};
    u8 (*camera_moving)(void* user){};
    u8 (*member2_field_mode)(void* user){};
    i32 (*member2_pos_x)(void* user){};
    usize (*party_order)(void* user, std::span<u8> out_order){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type, u8 mode){};
    void (*spawn_cam_spec)(void* user, u8 slot, const domain::scenario::SpawnCameraSpec& spec){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    u8 (*script_var3_slot)(void* user){};
    void (*set_script_var3_slot)(void* user, u8 slot){};
};

// Pure Black Ship boost counter window check: [BOOST_TARGET - 2, BOOST_TARGET + 2] == [98, 102].
[[nodiscard]] bool EvaluateBoostCounter(u8 counter_value) noexcept;

// Returns sub_step 5 if Momo leads (CHAR_ID_MOMO), 0 otherwise.
[[nodiscard]] u8 CheckBoostConsole(u8 lead_char_id) noexcept;

// Returns true when ship switch flag 42 is still unset and toggling should activate step 7.
[[nodiscard]] bool CanToggleShipSwitch(u64 flags) noexcept;

// Collects Ammonite pre-battle party remark message IDs (Garr->5, NinaAdult->4, Momo->3, Rei->2).
[[nodiscard]] usize CollectAmmonitePartyMessages(std::span<const u8> party_order, std::span<u32> out_msgs) noexcept;

// Advances active SCENA12 step.
void StepBlackShipChapter(domain::scenario::Host& host, const BlackShipOps& ops) noexcept;

} // namespace bof3::story::early_adult
