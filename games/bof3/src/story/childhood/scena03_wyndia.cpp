#include "scena03_wyndia.hpp"

#include <bof3/domain/scenario/wyndia_castle.hpp>
#include <bof3/domain/scenario/wyndia_lower.hpp>

namespace bof3::story::childhood {
namespace {

constexpr u8 kPedestalOrientations = 4u;
constexpr u32 kMsgHideSeekComplete = 47u;
constexpr u32 kMsgHoneyMeet = 18u;
constexpr u32 kMsgBoumoreGate = 17u;

u8 ZeroCameraMoving(void*) {
    return 0u;
}

u32 RunActiveWyndiaScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::wyndia_castle::CastleOps castle_ops{ZeroCameraMoving};
    switch (state.scene) {
    case 4u:
        domain::scenario::wyndia_lower::StepWyndiaLower(host);
        break;
    case 6u:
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

void TriggerCatacombsBeat(ChapterState& state, CatacombsPuzzle& puzzle, WyndiaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case WyndiaTrigger::CatacombsEnter:
        state.ChangeArea(AreaId::WyndianCatacombs, 16.0f, 24.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case WyndiaTrigger::CatacombsPedestalAlign:
        if (puzzle.SolveIfAligned()) {
            state.SetFlag(kWyndiaFlagCatacombsCleared, &beat);
            state.ChangeArea(AreaId::WyndiaBasementTeleporter, 8.0f, 8.0f, domain::scenario::kAreaEntryLoad, &beat);
        }
        break;
    case WyndiaTrigger::CatacombsZombieFight:
        // Retail catacombs encounters Zombie / Pain guardians on pedestal missteps.
        beat.Emit({.kind = ChapterActionKind::StartBattle, .id = 0x1Fu, .aux = 0u, .label = "catacombs_zombie"});
        break;
    case WyndiaTrigger::CatacombsPainFight:
        beat.Emit({.kind = ChapterActionKind::StartBattle, .id = 0x68u, .aux = 0u, .label = "catacombs_pain"});
        break;
    default:
        break;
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

    switch (trigger) {
    case WyndiaTrigger::MyrnegAwakening:
        state.UnlockGene(GeneId::Flame, &beat);
        state.SetFlag(kWyndiaFlagEscapeWorld, &beat);
        state.ChangeArea(AreaId::WyndiaWorldMap, 40.0f, 53.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case WyndiaTrigger::CastleDungeonEscape:
        state.SetFlag(kWyndiaFlagPrisonDoor, &beat);
        state.SetFlag(kWyndiaFlagDungeonEscape, &beat);
        state.SetFlag(kWyndiaFlagEscapeCastle, &beat);
        state.SetFlag(kWyndiaFlagCastleCleared, &beat);
        state.ChangeArea(AreaId::WyndiaCastleBasement, 35.0f, 45.0f, domain::scenario::kFacingDown, &beat);
        state.ChangeArea(AreaId::WyndiaCastle, 41.0f, 39.0f, domain::scenario::kFacingDown, &beat);
        break;
    case WyndiaTrigger::NinaJoins:
        state.JoinMember(PartyMember::NinaYoung, &beat);
        break;
    case WyndiaTrigger::FindKidFirst:
        RecordKidFound(state, kWyndiaFlagKidFirst, beat);
        break;
    case WyndiaTrigger::FindKidSecond:
        RecordKidFound(state, kWyndiaFlagKidSecond, beat);
        break;
    case WyndiaTrigger::FindKidThird:
        RecordKidFound(state, kWyndiaFlagKidThird, beat);
        break;
    case WyndiaTrigger::FindKidFourth:
        RecordKidFound(state, kWyndiaFlagKidFourth, beat);
        break;
    case WyndiaTrigger::CatacombsEnter:
    case WyndiaTrigger::CatacombsPedestalAlign:
    case WyndiaTrigger::CatacombsZombieFight:
    case WyndiaTrigger::CatacombsPainFight:
        TriggerCatacombsBeat(state, puzzle, trigger, beat);
        break;
    case WyndiaTrigger::MeetHoneyMomo:
        state.SetFlag(kWyndiaFlagEygnockEntered, &beat);
        state.StartDialogue(kMsgHoneyMeet, "honey_momo_meet", &beat);
        break;
    case WyndiaTrigger::BalioSunderRescue:
        state.StartBattle(EncounterId::BalioSunderRescue, "balio_sunder_rescue", &beat);
        state.SetFlag(kWyndiaFlagBoumoreFirst, &beat);
        break;
    case WyndiaTrigger::BoumoreCross:
        state.SetFlag(kWyndiaFlagBoumoreGate, &beat);
        state.SetFlag(kWyndiaFlagBoumoreSecond, &beat);
        state.StartDialogue(kMsgBoumoreGate, "boumore_cross", &beat);
        state.ChangeArea(AreaId::MomoTowerOutside, 30.0f, 36.0f, domain::scenario::kFacingRight, &beat);
        beat.chapter_complete = true;
        break;
    case WyndiaTrigger::None:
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
