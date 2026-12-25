#include "scena03_wyndia.hpp"

#include <bof3/domain/scenario/wyndia_castle.hpp>
#include <bof3/domain/scenario/wyndia_lower.hpp>

namespace bof3::story::childhood {
namespace {

constexpr u8 kPedestalOrientations = 4u;
constexpr u32 kMsgHideSeekComplete = 47u;
constexpr u32 kMsgHoneyMeet = 18u;
constexpr u32 kMsgBoumoreGate = 17u;
constexpr u32 kSceneWyndiaLower = 4u;
constexpr u32 kSceneWyndiaCastle = 6u;
constexpr u32 kBattleCatacombsZombie = 0x1Fu;
constexpr u32 kBattleCatacombsPain = 0x68u;
constexpr f32 kCatacombsEntryX = 16.0f;
constexpr f32 kCatacombsEntryY = 24.0f;
constexpr f32 kTeleporterEntryX = 8.0f;
constexpr f32 kTeleporterEntryY = 8.0f;
constexpr f32 kWyndiaMapX = 40.0f;
constexpr f32 kWyndiaMapY = 53.0f;
constexpr f32 kCastleBasementX = 35.0f;
constexpr f32 kCastleBasementY = 45.0f;
constexpr f32 kCastleEntryX = 41.0f;
constexpr f32 kCastleEntryY = 39.0f;
constexpr f32 kMomoTowerOutsideX = 30.0f;
constexpr f32 kMomoTowerOutsideY = 36.0f;

u8 BridgeWyndiaCameraMoving(void* user) {
    return static_cast<DomainBridge*>(user)->camera_moving ? 1u : 0u;
}

u32 RunActiveWyndiaScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::wyndia_castle::CastleOps castle_ops{BridgeWyndiaCameraMoving};
    switch (state.scene) {
    case kSceneWyndiaLower:
        domain::scenario::wyndia_lower::StepWyndiaLower(host);
        break;
    case kSceneWyndiaCastle:
        domain::scenario::wyndia_castle::StepWyndiaCastle(host, castle_ops);
        break;
    default:
        return 0u;
    }
    bridge.Commit();
    return 1u;
}

void RecordKidFound(ChapterState& state, u32 flag_bit, ChapterBeat& beat) {
    state.SetFlag(flag_bit, &beat);
    if (AllHideAndSeekKidsFound(state)) {
        state.GrantItem(VitalItemId::Flier, &beat);
        state.StartDialogue(kMsgHideSeekComplete, "hide_and_seek_complete", &beat);
        state.SetFlag(kWyndiaFlagLowerIntro, &beat);
    }
}

bool TryTriggerCatacombsBeat(ChapterState& state, CatacombsPuzzle& puzzle, WyndiaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case WyndiaTrigger::CatacombsEnter:
        state.ChangeArea(AreaId::WyndianCatacombs, kCatacombsEntryX, kCatacombsEntryY, domain::scenario::kAreaEntryLoad,
                         &beat);
        return true;
    case WyndiaTrigger::CatacombsPedestalAlign:
        if (puzzle.SolveIfAligned()) {
            state.SetFlag(kWyndiaFlagCatacombsCleared, &beat);
            state.ChangeArea(AreaId::WyndiaBasementTeleporter, kTeleporterEntryX, kTeleporterEntryY,
                             domain::scenario::kAreaEntryLoad, &beat);
        }
        return true;
    case WyndiaTrigger::CatacombsZombieFight:
        // Retail catacombs encounters Zombie / Pain guardians on pedestal missteps.
        beat.Emit({.kind = ChapterActionKind::StartBattle,
                   .id = kBattleCatacombsZombie,
                   .aux = 0u,
                   .label = "catacombs_zombie"});
        return true;
    case WyndiaTrigger::CatacombsPainFight:
        beat.Emit(
            {.kind = ChapterActionKind::StartBattle, .id = kBattleCatacombsPain, .aux = 0u, .label = "catacombs_pain"});
        return true;
    default:
        return false;
    }
}

bool TryTriggerHideAndSeek(ChapterState& state, WyndiaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case WyndiaTrigger::FindKidFirst:
        RecordKidFound(state, kWyndiaFlagKidFirst, beat);
        return true;
    case WyndiaTrigger::FindKidSecond:
        RecordKidFound(state, kWyndiaFlagKidSecond, beat);
        return true;
    case WyndiaTrigger::FindKidThird:
        RecordKidFound(state, kWyndiaFlagKidThird, beat);
        return true;
    case WyndiaTrigger::FindKidFourth:
        RecordKidFound(state, kWyndiaFlagKidFourth, beat);
        return true;
    default:
        return false;
    }
}

} // namespace

void CatacombsPuzzle::Rotate(usize index) noexcept {
    if (index >= kCatacombsPedestalCount) return;
    orientations[index] = static_cast<u8>((orientations[index] + 1u) % kPedestalOrientations);
}

bool CatacombsPuzzle::IsAligned() const noexcept {
    return orientations == target;
}

bool CatacombsPuzzle::SolveIfAligned() noexcept {
    if (!IsAligned()) return false;
    solved = true;
    return true;
}

bool IsWyndiaArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::WyndiaLower:
    case AreaId::WyndiaUpper:
    case AreaId::WyndiaCastle:
    case AreaId::WyndiaCastleBasement:
    case AreaId::WyndiaWorldMap:
    case AreaId::Genmel:
    case AreaId::WyndianCatacombs:
    case AreaId::EygnockRoad:
    case AreaId::MountBoumoreSecond:
    case AreaId::MountBoumoreFirst:
    case AreaId::WyndiaBasementTeleporter:
        return true;
    default:
        return false;
    }
}

bool AllHideAndSeekKidsFound(const ChapterState& state) noexcept {
    return (state.flags & kWyndiaHideSeekMask) == kWyndiaHideSeekMask;
}

ChapterBeat TriggerWyndia(ChapterState& state, CatacombsPuzzle& puzzle, WyndiaTrigger trigger) {
    state.chapter = ChapterId::Wyndia;
    ChapterBeat beat{.chapter = ChapterId::Wyndia, .scene = state.scene, .sub_step = state.sub_step};

    if (TryTriggerHideAndSeek(state, trigger, beat) || TryTriggerCatacombsBeat(state, puzzle, trigger, beat)) {
        beat.handled = true;
        return beat;
    }

    switch (trigger) {
    case WyndiaTrigger::MyrnegAwakening:
        state.UnlockGene(GeneId::Flame, &beat);
        state.SetFlag(kWyndiaFlagEscapeWorld, &beat);
        state.ChangeArea(AreaId::WyndiaWorldMap, kWyndiaMapX, kWyndiaMapY, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case WyndiaTrigger::CastleDungeonEscape:
        state.SetFlag(kWyndiaFlagPrisonDoor, &beat);
        state.SetFlag(kWyndiaFlagDungeonEscape, &beat);
        state.SetFlag(kWyndiaFlagEscapeCastle, &beat);
        state.SetFlag(kWyndiaFlagCastleCleared, &beat);
        state.ChangeArea(AreaId::WyndiaCastleBasement, kCastleBasementX, kCastleBasementY,
                         domain::scenario::kFacingDown, &beat);
        state.ChangeArea(AreaId::WyndiaCastle, kCastleEntryX, kCastleEntryY, domain::scenario::kFacingDown, &beat);
        break;
    case WyndiaTrigger::NinaJoins:
        state.JoinMember(PartyMember::NinaYoung, &beat);
        break;
    case WyndiaTrigger::MeetHoneyMomo:
        state.SetFlag(kWyndiaFlagEygnockEntered, &beat);
        state.StartDialogue(kMsgHoneyMeet, "honey_momo_meet", &beat);
        break;
    case WyndiaTrigger::BalioSunderRescue:
        ChapterState::StartBattle(EncounterId::BalioSunderRescue, "balio_sunder_rescue", &beat);
        state.SetFlag(kWyndiaFlagBoumoreFirst, &beat);
        break;
    case WyndiaTrigger::BoumoreCross:
        state.SetFlag(kWyndiaFlagBoumoreGate, &beat);
        state.SetFlag(kWyndiaFlagBoumoreSecond, &beat);
        state.StartDialogue(kMsgBoumoreGate, "boumore_cross", &beat);
        state.ChangeArea(AreaId::MomoTowerOutside, kMomoTowerOutsideX, kMomoTowerOutsideY,
                         domain::scenario::kFacingRight, &beat);
        beat.chapter_complete = true;
        break;
    default:
        return beat;
    }

    beat.handled = true;
    return beat;
}

ChapterBeat StepWyndia(ChapterState& state, CatacombsPuzzle& puzzle, const StepInput& input) {
    state.chapter = ChapterId::Wyndia;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerWyndia(state, puzzle, static_cast<WyndiaTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::Wyndia, .scene = state.scene, .sub_step = state.sub_step};
    if (state.script_active) {
        DomainBridge bridge{};
        if (RunActiveWyndiaScript(state, bridge, beat) != 0u) {
            beat.handled = true;
            return beat;
        }
    }

    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::Wyndia), state.area_id, input.phase,
                                                      input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
