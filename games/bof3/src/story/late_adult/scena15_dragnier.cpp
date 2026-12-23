#include "scena15_dragnier.hpp"

namespace bof3::story::late_adult {
namespace {

constexpr u16 kMemoryEffectTicks = 8u;
constexpr u8 kCharNinaId = 2u;
constexpr u8 kCharMomoId = 5u;
constexpr u8 kCharRyuAdultId = 7u;
constexpr u8 kCharGarrId = 8u;

void StepElderMemories(DragnierState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    auto& mem = state.memories;
    if (mem.complete) return;
    if (mem.timer > 0u) {
        --mem.timer;
        return;
    }
    if (mem.active_index >= ElderMemorySequence::kEffectCount) {
        mem.complete = true;
        ctx.SetFlagBoth(cb, 0x17u);
        state.phase = DragnierPhase::JonoTrial;
        return;
    }
    mem.played[mem.active_index] = true;
    const u32 cue = mem.active_index == 0u ? 13u : 14u;
    if (cb.play_se != nullptr) cb.play_se(cb.user, domain::scenario::AreaSe(cue));
    ++mem.active_index;
    if (mem.active_index >= ElderMemorySequence::kEffectCount) {
        mem.complete = true;
        ctx.SetFlagBoth(cb, 0x17u);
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
    if (flags.Test(0x1Bu)) return domain::scenario::kSlotNone;
    if (!flags.Test(0x18u)) {
        return leader_char_id == kCharNinaId ? 1u : domain::scenario::kSlotNone;
    }
    if (!flags.Test(0x19u)) {
        if (leader_char_id == kCharGarrId) return 4u;
        if (leader_char_id == kCharMomoId) return 3u;
        return 2u;
    }
    if (!flags.Test(0x1Au)) {
        return leader_char_id == kCharRyuAdultId ? domain::scenario::kSlotNone : 5u;
    }
    return leader_char_id == kCharRyuAdultId ? 8u : domain::scenario::kSlotNone;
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
        if (ctx.flags.Test(0x13u) && !ctx.flags.Test(0x14u)) {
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
    if (cb.set_camera_angle != nullptr) cb.set_camera_angle(cb.user, -0x386, 0x3B8);
    if (cb.set_camera_offset_z != nullptr) cb.set_camera_offset_z(cb.user, -0xDFC);
}

void DragnierChapter::AcceptJonoTrial(DragnierState& state, LateAdultContext& ctx,
                                      const ChapterCallbacks& cb) noexcept {
    state.jono_trial_accepted = true;
    state.phase = DragnierPhase::JonoTrial;
    state.elder_boss_started = true;
    ctx.SetFlagBoth(cb, 0x13u);
    ctx.EmitAreaChange(cb, kAreaDragnierElderFight, domain::scenario::TileCoord(35),
                       domain::scenario::TileHalfCoord(29), 0);
    ctx.EmitBattle(cb, kBattleElder);
}

void DragnierChapter::ReportElderVictory(DragnierState& state, LateAdultContext& ctx,
                                         const ChapterCallbacks& cb) noexcept {
    state.elder_boss_defeated = true;
    ctx.SetFlagBoth(cb, 0x1Au);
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
    ctx.SetFlagBoth(cb, 0x1Fu);
    ctx.script_active = false;
    if (cb.grant_gene != nullptr) cb.grant_gene(cb.user, kGeneInfinity);
    if (cb.unlock_dragon_form != nullptr) {
        cb.unlock_dragon_form(cb.user, kDragonFormTrueKaiser);
        cb.unlock_dragon_form(cb.user, kDragonFormFailureKaiser);
        cb.unlock_dragon_form(cb.user, kDragonFormBerserkKaiser);
    }
}

ChapterStatus DragnierChapter::Step(DragnierState& state, LateAdultContext& ctx,
                                    const ChapterCallbacks& cb) noexcept {
    if (state.phase == DragnierPhase::VillageSurface) {
        ScenarioBridge bridge{.ctx = &ctx, .cb = &cb};
        domain::scenario::Host host = bridge.MakeHost();
        const domain::scenario::dragnier_surface::DragnierOps ops = bridge.MakeDragnierOps();
        domain::scenario::dragnier_surface::StepDragnierSurface(host, ops);
        if (ctx.flags.Test(0x16u)) {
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
