#pragma once

#include <bof3/domain/scenario/desert_lift.hpp>
#include <bof3/domain/scenario/desert_oasis.hpp>
#include <bof3/domain/scenario/dragnier_surface.hpp>
#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/events.hpp>
#include <bof3/types.hpp>

#include <array>

namespace bof3::story::late_adult {

// Late-game area identifiers matching the retail campaign layout.
inline constexpr u16 kAreaFactoryOutside = 138u;
inline constexpr u16 kAreaFactoryOutsideSecond = 139u;
inline constexpr u16 kAreaFactoryBlockRoom = 140u;
inline constexpr u16 kAreaDragnierElderFight = 144u;
inline constexpr u16 kAreaColonyOutside = 145u;
inline constexpr u16 kAreaContainerYard = 146u;
inline constexpr u16 kAreaCaerXhanHoneyRoom = 147u;
inline constexpr u16 kAreaDragnierWorldMap = 152u;
inline constexpr u16 kAreaCaerXhanLock = 157u;
inline constexpr u16 kAreaMyriaStationMainHall = 168u;
inline constexpr u16 kAreaMyriaStationHeal = 169u;
inline constexpr u16 kAreaMyriaStationHeShells = 170u;
inline constexpr u16 kAreaMyriaStationPlantRoom = 171u;
inline constexpr u16 kAreaEdenTeepoFight = 172u;
inline constexpr u16 kAreaMyriaStationAfterSamples = 173u;
inline constexpr u16 kAreaMyriaStationMyriaRoom = 174u;
inline constexpr u16 kAreaDesertOfDeathMap = 189u;
inline constexpr u16 kAreaDesertCampFirst = 191u;
inline constexpr u16 kAreaDesertCampSecond = 192u;
inline constexpr u16 kAreaDesertEntranceCamp = 193u;
inline constexpr u16 kAreaDesertManmo = 196u;
inline constexpr u16 kAreaMyriaStationChimera = 197u;
inline constexpr u16 kAreaMyriaStationMyriaFight = 198u;
inline constexpr u16 kAreaEndGameSave = 199u;

// Late-game scripted encounter identifiers.
inline constexpr u32 kBattleElder = 37u;
inline constexpr u32 kBattleManmo = 49u;
inline constexpr u32 kBattleChimera = 50u;
inline constexpr u32 kBattleArwan = 51u;
inline constexpr u32 kBattleDragonLord = 52u;
inline constexpr u32 kBattleMyria = 55u;

// Dragon gene and form unlock identifiers (matching retail gene tables).
inline constexpr u32 kGeneInfinity = 17u;
inline constexpr u32 kDragonFormTrueKaiser = 4u;
inline constexpr u32 kDragonFormFailureKaiser = 7u;
inline constexpr u32 kDragonFormBerserkKaiser = 8u;

// Item and vital item rewards.
inline constexpr u32 kItemRakdaMeat = 90u;
inline constexpr u32 kVitalItemCardKeyA = 12u;
inline constexpr u32 kVitalItemCardKeyB = 13u;

// Additional UI transition modes beyond domain::scenario::runtime.hpp.
inline constexpr i32 kUiLongWhiteOut = 15;
inline constexpr i32 kUiLongWhiteIn = 16;

// Common event-flag bits shared across late-game overlays.
inline constexpr u32 kEventColonyCraneActive = 0x2Cu;
inline constexpr u32 kEventColonyCalibrated = 0x2Du;
inline constexpr u32 kEventColonyOverride = 0x2Eu;
inline constexpr u32 kEventLiftUnlocked = 0x46u;
inline constexpr u32 kEventEdenEntered = 0x4Eu;
inline constexpr u32 kEventDesertCampCleared = 0x77u;
inline constexpr u32 kEventDesertHorisSeen = 0x8Au;
inline constexpr u32 kEventClearSaveFlag = 146u;

// Late-game BGM cues.
inline constexpr i32 kBgmCaerXhanArrival = 0x8C;
inline constexpr i32 kBgmEden = 0x9F;
inline constexpr i32 kBgmMyriaConfrontation = 0x82;
inline constexpr i32 kBgmMyriaFinal = 0xA2;
inline constexpr i32 kBgmEscape = 0x5F;
inline constexpr i32 kBgmEndingFlyover = 0x96;
inline constexpr i32 kBgmEpilogue = 0xA0;
inline constexpr i32 kBgmClearSave = 0x6F;

// Key message identifiers referenced by retail scripts.
inline constexpr u32 kMsgTeepoFade = 43u;
inline constexpr u32 kMsgBadEndingFinal = 45u;
inline constexpr u32 kMsgMyriaChoicePrompt = 101u;
inline constexpr u32 kMsgCardKeyB = 29u;
inline constexpr u32 kMsgCardKeyA = 42u;
inline constexpr u32 kMsgDragonLordIntro = 34u;
inline constexpr u32 kMsgHorisGuide = 125u;
inline constexpr u32 kMsgEpilogueEnd = 1u;

// Logical chapter slots handled by LateAdultChapters.
enum class LateAdultChapter : u8 {
    Factory = 14u,
    Dragnier = 15u,
    Desert = 16u,
    CaerXhan = 17u,
    MyriaStation = 18u,
    Finale = 19u,
};

enum class EndingOutcome : u8 {
    None = 0u,
    BadEnding = 1u,
    GoodEnding = 2u,
};

enum class ChapterStatus : u8 {
    Running = 0u,
    Advance = 1u,
    BadEnding = 2u,
    ReturnToTitle = 3u,
    OpenClearSave = 4u,
};

struct ChapterFlags {
    static constexpr usize kWordCount = 4u;
    static constexpr usize kBitsPerWord = 64u;
    static constexpr usize kBitCapacity = kWordCount * kBitsPerWord;

    std::array<u64, kWordCount> chapter_bits{};
    std::array<u64, kWordCount> event_bits{};

    [[nodiscard]] bool Test(u32 bit) const noexcept { return TestWord(chapter_bits, bit); }
    void Set(u32 bit) noexcept { SetWord(chapter_bits, bit); }
    void Clear(u32 bit) noexcept { ClearWord(chapter_bits, bit); }

    [[nodiscard]] bool TestEvent(u32 bit) const noexcept { return TestWord(event_bits, bit); }
    void SetEvent(u32 bit) noexcept { SetWord(event_bits, bit); }
    void ClearEvent(u32 bit) noexcept { ClearWord(event_bits, bit); }

    void ResetChapter() noexcept { chapter_bits = {}; }

private:
    [[nodiscard]] static bool TestWord(const std::array<u64, kWordCount>& words, u32 bit) noexcept {
        if (bit >= kBitCapacity) return false;
        return (words[bit / kBitsPerWord] & (u64{1} << (bit % kBitsPerWord))) != 0u;
    }

    static void SetWord(std::array<u64, kWordCount>& words, u32 bit) noexcept {
        if (bit >= kBitCapacity) return;
        words[bit / kBitsPerWord] |= (u64{1} << (bit % kBitsPerWord));
    }

    static void ClearWord(std::array<u64, kWordCount>& words, u32 bit) noexcept {
        if (bit >= kBitCapacity) return;
        words[bit / kBitsPerWord] &= ~(u64{1} << (bit % kBitsPerWord));
    }
};

struct ChapterCallbacks {
    void* user{};

    void (*setup_party)(void* user, i32 preset){};
    void (*run_scenario)(void* user, i32 id){};
    void (*area_change)(void* user, i32 area_id, i32 x, i32 y, i32 entry){};
    void (*battle_scripted)(void* user, u32 encounter_id){};
    void (*set_flag)(void* user, u32 bit){};
    void (*clear_flag)(void* user, u32 bit){};
    void (*set_event_flag)(void* user, u32 bit){};
    void (*clear_event_flag)(void* user, u32 bit){};
    void (*set_ui_mode)(void* user, i32 mode){};
    void (*start_message)(void* user, u32 msg_id){};
    void (*play_se)(void* user, u32 se_id){};
    void (*bgm_play)(void* user, i32 id, i32 level, i32 shape){};
    void (*bgm_request)(void* user, i32 id){};
    void (*bgm_pause)(void* user, i32 id){};
    void (*bgm_resume)(void* user, i32 id){};
    void (*seq_fade_out)(void* user, i32 sep, i32 seq, i32 level, i32 ticks){};
    void (*seq_stop)(void* user, i32 sep, i32 seq){};
    void (*xa_start)(void* user, i32 track, i32 mode){};
    u8 (*xa_idle)(void* user){};
    void (*rebuild_party)(void* user){};
    void (*grant_item)(void* user, u32 category, u32 item_id, u32 count){};
    void (*grant_vital_item)(void* user, u32 vital_item_id){};
    void (*grant_gene)(void* user, u32 gene_id){};
    void (*unlock_dragon_form)(void* user, u32 form_id){};
    void (*restore_party)(void* user){};
    void (*drain_party_hp)(void* user, u32 amount){};
    void (*add_party_fatigue)(void* user, u32 amount){};
    void (*set_character_vital)(void* user, u8 char_id, u32 hp, u8 fatigue){};
    void (*clear_nina_fatigue)(void* user){};
    void (*apply_grayscale)(void* user, bool snap_final){};
    void (*set_camera_shake)(void* user, bool active, u8 shift){};
    void (*set_camera_offset_z)(void* user, i32 offset_z){};
    void (*set_camera_angle)(void* user, i16 angle_x, i16 angle_z){};
    void (*request_mode)(void* user, GameMode mode){};
    void (*request_clear_save)(void* user){};
    u8 (*window_busy)(void* user){};
    u8 (*emi_ready)(void* user){};
    u8 (*game_request)(void* user){};
    void (*set_game_request)(void* user, u8 request){};
    u8 (*lead_char_id)(void* user){};
    bool (*has_party_member)(void* user, u8 char_id){};
    void (*wrap_lift_scroll)(void* user){};
    u8 (*spawn_lift_camera)(void* user, i16 angle_x, i16 angle_z, u8 layer){};
    void (*spawn_lift_actor)(void* user, u8 slot){};
    void (*set_lift_actor_mode)(void* user, u8 slot, u8 mode){};
    void (*halve_camera_speed)(void* user){};
    void (*spawn_cut_actor)(void* user, u8 slot){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 type){};
    void (*spawn_cam_current)(void* user, u8 slot, i32 angle_z, u8 layer){};
    void (*snap_member2)(void* user){};
};

inline constexpr u32 kRngDefaultSeed = 0x5EED19A7u;
inline constexpr u32 kXorshiftA = 13u;
inline constexpr u32 kXorshiftB = 17u;
inline constexpr u32 kXorshiftC = 5u;

// Lightweight host state shared by chapter modules and domain::scenario helpers.
struct LateAdultContext {
    domain::scenario::Cursor cursor{};
    domain::scenario::ScriptVars vars{};
    ChapterFlags flags{};
    u16 game_flags = 0u;
    u8 area_draw_flags = domain::scenario::kAreaDrawAll;
    u8 game_request = domain::scenario::kRequestIdle;
    u8 prev_selection = domain::scenario::kSlotNone;
    u8 entry_mode = domain::scenario::kSlotNone;
    u8 request_type = domain::scenario::kSlotNone;
    u8 bgm_id = 0u;
    u8 actor_slot = domain::scenario::kSlotNone;
    bool script_active = false;
    u32 last_area_id = 0u;
    i32 last_spawn_x = 0;
    i32 last_spawn_y = 0;
    i32 last_spawn_entry = 0;
    i32 last_ui_mode = 0;
    u32 last_message_id = 0u;
    u32 last_battle_id = 0u;
    bool confirm_pressed = false;
    bool start_pressed = false;
    u32 rng_state = kRngDefaultSeed;

    [[nodiscard]] u32 NextRandomMod(u32 bound) noexcept {
        if (bound == 0u) return 0u;
        u32 x = rng_state;
        x ^= x << kXorshiftA;
        x ^= x >> kXorshiftB;
        x ^= x << kXorshiftC;
        rng_state = x == 0u ? kRngDefaultSeed : x;
        return rng_state % bound;
    }

    void SetFlagBoth(const ChapterCallbacks& cb, u32 bit) noexcept {
        flags.Set(bit);
        if (cb.set_flag != nullptr) cb.set_flag(cb.user, bit);
    }

    void ClearFlagBoth(const ChapterCallbacks& cb, u32 bit) noexcept {
        flags.Clear(bit);
        if (cb.clear_flag != nullptr) cb.clear_flag(cb.user, bit);
    }

    void SetEventBoth(const ChapterCallbacks& cb, u32 bit) noexcept {
        flags.SetEvent(bit);
        if (cb.set_event_flag != nullptr) cb.set_event_flag(cb.user, bit);
    }

    void ClearEventBoth(const ChapterCallbacks& cb, u32 bit) noexcept {
        flags.ClearEvent(bit);
        if (cb.clear_event_flag != nullptr) cb.clear_event_flag(cb.user, bit);
    }

    void EmitAreaChange(const ChapterCallbacks& cb, u16 area_id, i32 x, i32 y, i32 entry) noexcept {
        last_area_id = area_id;
        last_spawn_x = x;
        last_spawn_y = y;
        last_spawn_entry = entry;
        if (cb.area_change != nullptr) cb.area_change(cb.user, static_cast<i32>(area_id), x, y, entry);
    }

    void EmitMessage(const ChapterCallbacks& cb, u32 msg_id) noexcept {
        last_message_id = msg_id;
        game_request = domain::scenario::kRequestMessage;
        if (cb.set_game_request != nullptr) cb.set_game_request(cb.user, game_request);
        if (cb.start_message != nullptr) cb.start_message(cb.user, msg_id);
    }

    void EmitBattle(const ChapterCallbacks& cb, u32 encounter_id) noexcept {
        last_battle_id = encounter_id;
        if (cb.battle_scripted != nullptr) cb.battle_scripted(cb.user, encounter_id);
    }

    void EmitUiMode(const ChapterCallbacks& cb, i32 mode) noexcept {
        last_ui_mode = mode;
        if (cb.set_ui_mode != nullptr) cb.set_ui_mode(cb.user, mode);
    }

    void EmitBgmRequest(const ChapterCallbacks& cb, i32 id) noexcept {
        bgm_id = static_cast<u8>(id);
        if (cb.bgm_request != nullptr) cb.bgm_request(cb.user, id);
    }

    void EmitBgmPlay(const ChapterCallbacks& cb, i32 id) noexcept {
        bgm_id = static_cast<u8>(id);
        if (cb.bgm_play != nullptr) {
            cb.bgm_play(cb.user, id, static_cast<i32>(domain::scenario::kBgmCueLevel),
                        static_cast<i32>(domain::scenario::kBgmCueShape));
        }
    }

    [[nodiscard]] static bool WindowBusy(const ChapterCallbacks& cb) noexcept {
        return cb.window_busy != nullptr && cb.window_busy(cb.user) != 0u;
    }

    [[nodiscard]] static bool EmiReady(const ChapterCallbacks& cb) noexcept {
        return cb.emi_ready == nullptr || cb.emi_ready(cb.user) != 0u;
    }

    [[nodiscard]] static bool XaIdle(const ChapterCallbacks& cb) noexcept {
        return cb.xa_idle == nullptr || cb.xa_idle(cb.user) != 0u;
    }

    [[nodiscard]] u8 CurrentRequest(const ChapterCallbacks& cb) const noexcept {
        return cb.game_request != nullptr ? cb.game_request(cb.user) : game_request;
    }
};

// Bundles a LateAdultContext and ChapterCallbacks so pure domain::scenario helpers
// can execute directly against chapter state without duplicating step logic.
struct ScenarioBridge {
    LateAdultContext* ctx{};
    const ChapterCallbacks* cb{};
    u8 spawned_flags_value = 0u;

    [[nodiscard]] domain::scenario::Host MakeHost() noexcept;
    [[nodiscard]] static domain::scenario::dragnier_surface::DragnierOps MakeDragnierOps() noexcept;
    [[nodiscard]] static domain::scenario::desert_lift::LiftOps MakeLiftOps() noexcept;
    [[nodiscard]] static domain::scenario::desert_lift::OasisOps MakeOasisOps() noexcept;
};

} // namespace bof3::story::late_adult
