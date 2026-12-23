#include "scena15_dragnier.hpp"

namespace bof3::story::late_adult {
namespace {

constexpr u16 kMemoryEffectTicks = 8u;
constexpr u8 kCharNinaId = 2u;
constexpr u8 kCharMomoId = 5u;
constexpr u8 kCharRyuAdultId = 7u;
constexpr u8 kCharGarrId = 8u;
constexpr u32 kSeMemoryFirst = 13u;
constexpr u32 kSeMemoryNext = 14u;
constexpr u32 kFlagDragnierSurfaceDone = 0x16u;
constexpr u32 kFlagElderMemoriesDone = 0x17u;
constexpr u32 kFlagDoorStage1 = 0x18u;
constexpr u32 kFlagDoorStage2 = 0x19u;
constexpr u32 kFlagDoorStage3 = 0x1Au;
constexpr u32 kFlagDoorComplete = 0x1Bu;
constexpr u32 kFlagJonoTrialAccepted = 0x13u;
constexpr u32 kFlagElderDefeated = 0x14u;
constexpr u32 kFlagDragonLordDefeated = 0x1Fu;
constexpr u8 kDoorPresetMomo = 3u;
constexpr u8 kDoorPresetGarr = 4u;
constexpr u8 kDoorPresetOther = 5u;
constexpr u8 kDoorPresetRyuFinal = 8u;
constexpr i16 kMemoryCamAngleX = -0x386;
constexpr i16 kMemoryCamAngleZ = 0x3B8;
constexpr i32 kMemoryCamOffsetZ = -0xDFC;
constexpr i32 kElderArenaTileX = 35;
constexpr i32 kElderArenaHalfY = 29;

void StepElderMemories(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    auto& mem = state.memories;
    if (mem.complete) return;
    if (mem.timer > 0u) {
        --mem.timer;
        return;
    }
    if (mem.active_index >= ElderMemorySequence::kEffectCount) {
        mem.complete = true;
        ctx.SetFlagBoth(cb, kFlagElderMemoriesDone);
        state.phase = DragnierPhase::JonoTrial;
        return;
    }
    mem.played[mem.active_index] = true;
    const u32 cue = mem.active_index == 0u ? kSeMemoryFirst : kSeMemoryNext;
    if (cb.play_se != nullptr) cb.play_se(cb.user, domain::scenario::AreaSe(cue));
    ++mem.active_index;
    if (mem.active_index >= ElderMemorySequence::kEffectCount) {
        mem.complete = true;
        ctx.SetFlagBoth(cb, kFlagElderMemoriesDone);
        state.phase = DragnierPhase::JonoTrial;
    } else {
        mem.timer = kMemoryEffectTicks;
    }
}

} // namespace

void DragnierChapter::Reset(DragnierState& state) noexcept {
    state = {};
}

// Resolves the party preset for the Dragnier Elder door (scena13_dragnier_elder.hpp).
u8 DragnierChapter::ResolveDragnierDoorParty(const ChapterFlags& flags, u8 leader_char_id) noexcept {
    if (flags.Test(kFlagDoorComplete)) return domain::scenario::kSlotNone;
    if (!flags.Test(kFlagDoorStage1)) {
        return leader_char_id == kCharNinaId ? 1u : domain::scenario::kSlotNone;
    }
    if (!flags.Test(kFlagDoorStage2)) {
        if (leader_char_id == kCharGarrId) return kDoorPresetGarr;
        if (leader_char_id == kCharMomoId) return kDoorPresetMomo;
        return 2u;
    }
    if (!flags.Test(kFlagDoorStage3)) {
        return leader_char_id == kCharRyuAdultId ? domain::scenario::kSlotNone : kDoorPresetOther;
    }
    return leader_char_id == kCharRyuAdultId ? kDoorPresetRyuFinal : domain::scenario::kSlotNone;
}

bool DragnierChapter::HandleAreaEntry(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                      u16 area_id) noexcept {
    if (area_id == domain::scenario::kAreaDragnierSurface || area_id == kAreaDragnierWorldMap) {
        state.entered_village = true;
        const u8 leader = cb.lead_char_id != nullptr ? cb.lead_char_id(cb.user) : kCharRyuAdultId;
        state.dragon_door_party_preset = ResolveDragnierDoorParty(ctx.flags, leader);
        return true;
    }
    if (area_id == kAreaDragnierElderFight) {
        state.entered_village = true;
        if (ctx.flags.Test(kFlagJonoTrialAccepted) && !ctx.flags.Test(kFlagElderDefeated)) {
            state.phase = DragnierPhase::JonoTrial;
            state.elder_boss_started = true;
            ctx.EmitBattle(cb, kBattleElder);
        }
        return true;
    }
    return false;
}

void DragnierChapter::BeginElderMemories(DragnierState& state, LateAdultContext& ctx,
                                         const ChapterCallbacks& cb) noexcept {
    state.phase = DragnierPhase::ElderMemories;
    state.memories = {};
    state.memories.timer = 0u;
    ctx.script_active = true;
    if (cb.set_camera_angle != nullptr) cb.set_camera_angle(cb.user, kMemoryCamAngleX, kMemoryCamAngleZ);
    if (cb.set_camera_offset_z != nullptr) cb.set_camera_offset_z(cb.user, kMemoryCamOffsetZ);
}

void DragnierChapter::AcceptJonoTrial(DragnierState& state, LateAdultContext& ctx,
                                      const ChapterCallbacks& cb) noexcept {
    state.jono_trial_accepted = true;
    state.phase = DragnierPhase::JonoTrial;
    state.elder_boss_started = true;
    ctx.SetFlagBoth(cb, kFlagJonoTrialAccepted);
    ctx.EmitAreaChange(cb, kAreaDragnierElderFight, domain::scenario::TileCoord(kElderArenaTileX),
                       domain::scenario::TileHalfCoord(kElderArenaHalfY), 0);
    ctx.EmitBattle(cb, kBattleElder);
}

void DragnierChapter::ReportElderVictory(DragnierState& state, LateAdultContext& ctx,
                                         const ChapterCallbacks& cb) noexcept {
    state.elder_boss_defeated = true;
    ctx.SetFlagBoth(cb, kFlagDoorStage3);
    ctx.script_active = false;
    state.phase = DragnierPhase::DragonLordFight;
    state.dragon_lord_started = true;
    ctx.EmitMessage(cb, kMsgDragonLordIntro);
    ctx.EmitBattle(cb, kBattleDragonLord);
}

void DragnierChapter::ReportDragonLordVictory(DragnierState& state, LateAdultContext& ctx,
                                              const ChapterCallbacks& cb) noexcept {
    state.dragon_lord_defeated = true;
    state.infinity_gene_granted = true;
    state.kaiser_unlocked = true;
    state.phase = DragnierPhase::Complete;
    ctx.SetFlagBoth(cb, kFlagDragonLordDefeated);
    ctx.script_active = false;
    if (cb.grant_gene != nullptr) cb.grant_gene(cb.user, kGeneInfinity);
    if (cb.unlock_dragon_form != nullptr) {
        cb.unlock_dragon_form(cb.user, kDragonFormTrueKaiser);
        cb.unlock_dragon_form(cb.user, kDragonFormFailureKaiser);
        cb.unlock_dragon_form(cb.user, kDragonFormBerserkKaiser);
    }
}

ChapterStatus DragnierChapter::Step(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (state.phase == DragnierPhase::VillageSurface) {
        ScenarioBridge bridge{.ctx = &ctx, .cb = &cb};
        domain::scenario::Host host = bridge.MakeHost();
        const domain::scenario::dragnier_surface::DragnierOps ops = ScenarioBridge::MakeDragnierOps();
        domain::scenario::dragnier_surface::StepDragnierSurface(host, ops);
        if (ctx.flags.Test(kFlagDragnierSurfaceDone)) {
            BeginElderMemories(state, ctx, cb);
        }
        return ChapterStatus::Running;
    }
    if (state.phase == DragnierPhase::ElderMemories) {
        StepElderMemories(state, ctx, cb);
        return ChapterStatus::Running;
    }
    if (state.phase == DragnierPhase::Complete) {
        return ChapterStatus::Advance;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
