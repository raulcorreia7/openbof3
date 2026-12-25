#pragma once

#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/events.hpp>
#include <bof3/field_triggers.hpp>
#include <bof3/schema/field_story.hpp>
#include <bof3/types.hpp>
#include <engine/sim/event_bus.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::story::childhood {

using namespace core;

inline constexpr u32 kFirstChildhoodChapter = 2u;
inline constexpr u32 kLastChildhoodChapter = 7u;
inline constexpr u32 kTimeskipChapter = 8u;
inline constexpr usize kEventFlagWords = 4u;
inline constexpr usize kScriptVarSlots = 4u;

enum class ChapterId : u8 {
    Manor = 2u,
    Wyndia = 3u,
    MomoTower = 4u,
    Contest = 5u,
    Rhapala = 6u,
    AngelTower = 7u,
};

enum class PartyMember : u8 {
    RyuYoung = 0u,
    NinaYoung = 1u,
    Garr = 2u,
    Teepo = 3u,
    Rei = 4u,
    Momo = 5u,
    Peco = 6u,
    RyuAdult = 7u,
    NinaAdult = 8u,
};

[[nodiscard]] constexpr u32 MemberBit(PartyMember member) noexcept {
    return u32{1} << static_cast<u32>(member);
}

enum class EncounterId : u8 {
    None = 0u,
    Torast = 8u,
    Kassen = 9u,
    Galtel = 10u,
    Doksen = 11u,
    Amalgam = 12u,
    BalioSunderCapture = 13u,
    Rocky = 14u,
    Pooch = 15u,
    BalioSunderRescue = 16u,
    Mutant = 17u,
    ContestClaw = 18u,
    ContestCawer = 19u,
    ContestPatrio = 20u,
    ContestEmitai = 21u,
    ContestGarr = 22u,
    Bully = 23u,
    Stallion = 24u,
    BeydTraining1 = 25u,
    BeydTraining2 = 26u,
    BeydZigDuel = 27u,
    Gazer = 28u,
    Dolphin = 29u,
    Gisshan = 30u,
    GarrAngelTower = 31u,
    Shroom = 54u,
};

enum class GeneId : u8 {
    Flame = 0u,
    Frost = 1u,
    Thunder = 2u,
    Shadow = 3u,
    Radiance = 4u,
    Force = 5u,
    Mutant = 12u,
};

enum class AreaId : u8 {
    Mcneil = 0u,
    CedarWoodsHouse = 5u,
    CedarWoodsBunyan = 8u,
    CedarWoodsHouseBalioSunder = 11u,
    Farm = 13u,
    McneilManorArea = 15u,
    MountGlaus = 23u,
    McneilManorCourtyard = 26u,
    McneilManor = 27u,
    McneilManorRoof = 28u,
    DaunaMineGarr = 32u,
    WyndiaLower = 37u,
    WyndiaUpper = 38u,
    WyndiaCastle = 39u,
    MomoTowerFirstFloor = 40u,
    WyndiaCastleBasement = 41u,
    MomoTowerOutside = 42u,
    MomoTowerUpper = 44u,
    WyndiaWorldMap = 45u,
    RhapalaCheckpoint = 46u,
    WyndiaHoneyBalcony = 47u,
    MomoTowerTop = 48u,
    Plant = 49u,
    Genmel = 50u,
    Dump = 52u,
    CampBeforeAngelTower = 53u,
    RocketLanding = 54u,
    WyndianCatacombs = 56u,
    RhapalaEntrance = 57u,
    CheckpointBridge = 60u,
    MomoTowerWorldMap = 65u,
    MaekyssGorge = 67u,
    Cafe = 68u,
    EygnockRoad = 69u,
    MountBoumoreSecond = 71u,
    RhapalaBattlefield = 72u,
    UrkanBattlefield = 73u,
    UrkanTapa = 74u,
    LighthouseOutside = 76u,
    LighthouseInside = 77u,
    ContestOuter = 78u,
    ContestFirstFight = 79u,
    ContestGarrFight = 80u,
    ContestEmitaiFight = 81u,
    AngelTowerOutside = 82u,
    AngelTowerUpper = 83u,
    AngelTowerLower = 84u,
    AngelTowerGarrFight = 85u,
    RhapalaWorldMap = 87u,
    UrkanTapaWorldMap = 88u,
    BeydTraining = 92u,
    RhapalaHut = 93u,
    RhapalaDock = 94u,
    MountZubloEntrance = 97u,
    MountBoumoreFirst = 99u,
    WyndiaBasementTeleporter = 100u,
    MountZubloEarly = 102u,
    MountZubloGisshan = 103u,
    TidalCavesEntrance = 104u,
    TidalCavesOutside = 105u,
    TidalCavesInner = 106u,
    TidalCavesInnerTidal = 107u,
    FairyVillageDolphin = 175u,
};

enum class VitalItemId : u8 {
    None = 0u,
    Flier = 1u,
    GuildLetter = 2u,
    FlameChrysm = 3u,
};

enum class ChapterActionKind : u8 {
    None = 0u,
    SetFlag,
    ClearFlag,
    SetEventFlag,
    ClearEventFlag,
    ChangeArea,
    StartBattle,
    StartDialogue,
    JoinParty,
    LeaveParty,
    SplitParty,
    SetPartyPreset,
    GrantZenny,
    GrantItem,
    UnlockGene,
    ApplyStats,
    SetUiMode,
    PlayBgm,
    PlaySe,
    PauseBgm,
    ResumeBgm,
    StopSeq,
    FadeOutBgm,
    FadeOutSeq,
    StartScroll,
    StartXa,
    SetScriptActive,
    ClearScriptActive,
    AdvanceToTimeskip,
};

struct ChapterAction {
    ChapterActionKind kind = ChapterActionKind::None;
    u32 id = 0u;
    u32 aux = 0u;
    f32 x = 0.0f;
    f32 y = 0.0f;
    u32 party_mask = 0u;
    StrView label{};
};

struct ChapterBeat {
    ChapterId chapter = ChapterId::Manor;
    u32 scene = 0u;
    u32 sub_step = 0u;
    bool handled = false;
    bool script_active = false;
    bool blocks_step = false;
    bool chapter_complete = false;
    std::vector<ChapterAction> actions{};

    void Emit(ChapterAction action);
    [[nodiscard]] bool HasAction(ChapterActionKind kind) const noexcept;
    [[nodiscard]] bool HasBattle(EncounterId encounter) const noexcept;
    [[nodiscard]] bool HasLabel(StrView label) const noexcept;
};

struct StepInput {
    u32 area_id = 0u;
    u32 trigger_id = 0u;
    Vec2 position{0.0f, 0.0f};
    u32 room = 0u;
    u32 facing = 0u;
    TriggerPhase phase = TriggerPhase::Step;
    u16 pad_pressed = 0u;
    bool confirmed = false;
};

struct ChapterState {
    ChapterId chapter = ChapterId::Manor;
    u32 area_id = 0u;
    u32 scene = 0u;
    u32 sub_step = 0u;
    u16 timer = 0u;
    u64 flags = 0u;
    std::array<u64, kEventFlagWords> event_flags{};
    u64 gene_flags = 0u;
    u32 party_mask = MemberBit(PartyMember::RyuYoung);
    u32 active_party_mask = MemberBit(PartyMember::RyuYoung);
    u8 leader_id = 0u;
    u8 emi_char_index = 1u;
    u8 bgm_id = 0u;
    u8 entry_mode = 0u;
    u8 request_type = 0u;
    u8 prev_selection = 0u;
    u8 area_draw_flags = domain::scenario::kAreaDrawAll;
    u8 game_request = 0u;
    u16 game_flags = 0u;
    u16 message_flags = 0u;
    u16 message_request = 0u;
    i64 zenny = 0;
    std::array<u8, kScriptVarSlots> script_vars{};
    bool script_active = false;
    bool window_busy = false;
    bool xa_idle = true;
    bool has_flame_chrysm = false;
    bool timeskip_ready = false;

    [[nodiscard]] bool TestFlag(u32 bit) const noexcept;
    void SetFlag(u32 bit, ChapterBeat* beat = nullptr) noexcept;
    void ClearFlag(u32 bit, ChapterBeat* beat = nullptr) noexcept;

    [[nodiscard]] bool TestEventFlag(u32 bit) const noexcept;
    void SetEventFlag(u32 bit, ChapterBeat* beat = nullptr) noexcept;
    void ClearEventFlag(u32 bit, ChapterBeat* beat = nullptr) noexcept;

    [[nodiscard]] bool HasMember(PartyMember member) const noexcept;
    void JoinMember(PartyMember member, ChapterBeat* beat = nullptr) noexcept;
    void LeaveMember(PartyMember member, ChapterBeat* beat = nullptr) noexcept;
    void SplitParty(u32 active_mask, ChapterBeat* beat = nullptr) noexcept;
    [[nodiscard]] u32 ActivePartySize() const noexcept;

    void UnlockGene(GeneId gene, ChapterBeat* beat = nullptr) noexcept;
    [[nodiscard]] bool HasGene(GeneId gene) const noexcept;

    void GrantZenny(i64 amount, ChapterBeat* beat = nullptr) noexcept;
    void GrantItem(VitalItemId item, ChapterBeat* beat = nullptr) noexcept;
    void ChangeArea(AreaId area, f32 x, f32 y, u32 entry_flags, ChapterBeat* beat = nullptr) noexcept;
    static void StartBattle(EncounterId encounter, StrView label, ChapterBeat* beat = nullptr) noexcept;
    void StartDialogue(u32 message_id, StrView label, ChapterBeat* beat = nullptr) noexcept;

    [[nodiscard]] TriggerContext ToTriggerContext(const StepInput& input) const noexcept;
    void SyncFromFieldStory(const FieldStory& story) noexcept;
    void SyncToFieldStory(FieldStory& story) const;
};

struct DomainBridge {
    ChapterState* state = nullptr;
    ChapterBeat* beat = nullptr;
    domain::scenario::Cursor cursor{};
    domain::scenario::ScriptVars vars{};
    u8 spawned_slot = 0u;
    i32 lead_tile_x = 0;
    i32 lead_tile_y = 0;
    u16 pad_pressed = 0u;
    i16 camera_offset_z = 0;
    i16 camera_angle_x = 0;
    i16 camera_angle_y = 0;
    i32 lead_script_id = 0;
    u8 field_mode = 0u;
    u8 member2_field_mode = 0u;
    u8 scene_mode = 0u;
    u8 last_spawned_type = 0u;
    u16 member0_script_pc = 0u;
    u8 member0_anim_delay = 0u;
    std::array<u8, 4> member_flags{};
    i8 voice16_target = 0;
    bool voice23_active = false;
    bool camera_moving = false;
    bool slug_spawned = false;

    [[nodiscard]] domain::scenario::Host Bind(ChapterState& target_state, ChapterBeat& target_beat) noexcept;
    void Commit() const noexcept;
};

void ApplyTriggerEffect(ChapterState& state, const TriggerEffect& effect, ChapterBeat& beat);
void ApplyBeatToFieldStory(const ChapterBeat& beat, FieldStory& story);
void PublishBeatEvents(const ChapterBeat& beat, u32 current_area, sim::EventBus& bus);

[[nodiscard]] constexpr bool IsChildhoodChapter(u32 chapter) noexcept {
    return chapter >= kFirstChildhoodChapter && chapter <= kLastChildhoodChapter;
}

} // namespace bof3::story::childhood
