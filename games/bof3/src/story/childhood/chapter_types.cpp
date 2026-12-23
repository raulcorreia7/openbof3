#include "chapter_types.hpp"

#include <algorithm>
#include <bit>

namespace bof3::story::childhood {
namespace {

constexpr u32 kFlagWordBits = 64u;
constexpr u32 kEventFlagBitCount = static_cast<u32>(kEventFlagWords) * kFlagWordBits;
constexpr i32 kScriptVarByteMask = 0xff;

DomainBridge* AsBridge(void* user) noexcept {
    return static_cast<DomainBridge*>(user);
}

void BridgeSetupParty(void* user, i32 preset) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::SetPartyPreset, .id = static_cast<u32>(preset)});
}

void BridgeRunScenario(void* user, i32 id) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::StartDialogue, .id = static_cast<u32>(id), .label = "run_scenario"});
}

void BridgeScenarioDispatch(void* user, i32 id) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::StartDialogue, .id = static_cast<u32>(id), .label = "scenario_dispatch"});
}

void BridgeStartScroll(void* user, i32 route) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::StartScroll, .id = static_cast<u32>(route)});
}

void BridgeAdvanceScroll(void* user, i32 value) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::StartScroll, .id = static_cast<u32>(value), .aux = 1u});
}

void BridgeBattleEncounter(void* user, i32 x, i32 y, i32 encounter) {
    auto* b = AsBridge(user);
    b->beat->Emit({.kind = ChapterActionKind::StartBattle,
                   .id = static_cast<u32>(encounter),
                   .aux = 0u,
                   .x = static_cast<f32>(domain::scenario::CoordInt(x)),
                   .y = static_cast<f32>(domain::scenario::CoordInt(y)),
                   .label = "encounter"});
}

void BridgeBattleScripted(void* user, i32 scripted_id) {
    auto* b = AsBridge(user);
    b->beat->Emit(
        {.kind = ChapterActionKind::StartBattle, .id = static_cast<u32>(scripted_id), .aux = 1u, .label = "scripted"});
}

void BridgeAreaChange(void* user, i32 area_id, i32 x, i32 y, i32 entry) {
    auto* b = AsBridge(user);
    const f32 tx = static_cast<f32>(x) / static_cast<f32>(1 << domain::scenario::kCoordShift);
    const f32 ty = static_cast<f32>(y) / static_cast<f32>(1 << domain::scenario::kCoordShift);
    b->state->ChangeArea(static_cast<AreaId>(area_id), tx, ty, static_cast<u32>(entry), b->beat);
}

void BridgeClearScript(void* user) {
    auto* b = AsBridge(user);
    b->state->script_active = false;
    b->beat->script_active = false;
    b->beat->Emit({.kind = ChapterActionKind::ClearScriptActive});
}

void BridgeSetScript(void* user) {
    auto* b = AsBridge(user);
    b->state->script_active = true;
    b->beat->script_active = true;
    b->beat->Emit({.kind = ChapterActionKind::SetScriptActive});
}

void BridgeSetFlag(void* user, u32 bit) {
    auto* b = AsBridge(user);
    b->state->SetFlag(bit, b->beat);
}

void BridgeClearFlag(void* user, u32 bit) {
    auto* b = AsBridge(user);
    b->state->ClearFlag(bit, b->beat);
}

u8 BridgeTestFlag(void* user, u32 bit) {
    return AsBridge(user)->state->TestFlag(bit) ? 1u : 0u;
}

void BridgeSetUiMode(void* user, i32 mode) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::SetUiMode, .id = static_cast<u32>(mode)});
}

void BridgeStartMessage(void* user, u32 msg_id) {
    auto* b = AsBridge(user);
    b->state->StartDialogue(msg_id, "message", b->beat);
}

void BridgePlaySe(void* user, u32 se_id) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::PlaySe, .id = se_id});
}

void BridgeBgmPlay(void* user, i32 id, i32 level, i32 shape) {
    auto* b = AsBridge(user);
    b->state->bgm_id = static_cast<u8>(id);
    b->beat->Emit({.kind = ChapterActionKind::PlayBgm,
                   .id = static_cast<u32>(id),
                   .aux = static_cast<u32>(level),
                   .x = static_cast<f32>(shape)});
}

void BridgeBgmPause(void* user, i32 id) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::PauseBgm, .id = static_cast<u32>(id)});
}

void BridgeBgmResume(void* user, i32 id) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::ResumeBgm, .id = static_cast<u32>(id)});
}

void BridgeBgmFadeOut(void* user, i32 id, i32 level, i32 shape) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::FadeOutBgm,
                                .id = static_cast<u32>(id),
                                .aux = static_cast<u32>(level),
                                .x = static_cast<f32>(shape)});
}

void BridgeSeqFadeOut(void* user, i32 sep, i32 seq, i32 level, i32 ticks) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::FadeOutSeq,
                                .id = static_cast<u32>(seq),
                                .aux = static_cast<u32>(sep),
                                .x = static_cast<f32>(level),
                                .y = static_cast<f32>(ticks)});
}

void BridgeSeqStop(void* user, i32 sep, i32 seq) {
    AsBridge(user)->beat->Emit(
        {.kind = ChapterActionKind::StopSeq, .id = static_cast<u32>(seq), .aux = static_cast<u32>(sep)});
}

void BridgeSeqPlay(void* user, i32 sep, i32 seq, i32 level, i32 shape) {
    AsBridge(user)->beat->Emit({.kind = ChapterActionKind::PlayBgm,
                                .id = static_cast<u32>(seq),
                                .aux = static_cast<u32>(sep),
                                .x = static_cast<f32>(level),
                                .y = static_cast<f32>(shape)});
}

void BridgeXaStart(void* user, i32 track, i32 mode) {
    auto* b = AsBridge(user);
    b->state->xa_idle = false;
    b->beat->Emit({.kind = ChapterActionKind::StartXa, .id = static_cast<u32>(track), .aux = static_cast<u32>(mode)});
}

u8 BridgeXaIdle(void* user) {
    return AsBridge(user)->state->xa_idle ? 1u : 0u;
}

void BridgeRebuildParty(void*) {}

u8 BridgeFindFreeSpawned(void* user) {
    return AsBridge(user)->spawned_slot;
}

void BridgeSpawnCameraActor(void*, u8, const domain::scenario::SpawnCameraSpec&) {}

void BridgeSetAreaDrawFlags(void* user, u8 flags) {
    AsBridge(user)->state->area_draw_flags = flags;
}

u8 BridgeWindowBusy(void* user) {
    return AsBridge(user)->state->window_busy ? 1u : 0u;
}

u8 BridgeGameRequest(void* user) {
    return AsBridge(user)->state->game_request;
}

void BridgeSetGameRequest(void* user, u8 request) {
    AsBridge(user)->state->game_request = request;
}

u16 BridgeGameFlags(void* user) {
    return AsBridge(user)->state->game_flags;
}

void BridgeSetGameFlags(void* user, u16 flags) {
    AsBridge(user)->state->game_flags = flags;
}

void BridgeSetPrevSelection(void* user, u8 value) {
    AsBridge(user)->state->prev_selection = value;
}

void BridgeSetEntryMode(void* user, u8 value) {
    AsBridge(user)->state->entry_mode = value;
}

void BridgeSetRequestType(void* user, u8 value) {
    AsBridge(user)->state->request_type = value;
}

u8 BridgePartySize(void* user) {
    return static_cast<u8>(AsBridge(user)->state->ActivePartySize());
}

u8 BridgeLeadCharId(void* user) {
    return AsBridge(user)->state->leader_id;
}

u8 BridgeEmiCharIndex(void* user) {
    return AsBridge(user)->state->emi_char_index;
}

u8 BridgeBgmId(void* user) {
    return AsBridge(user)->state->bgm_id;
}

u16 BridgeMessageFlags(void* user) {
    return AsBridge(user)->state->message_flags;
}

u16 BridgeMessageRequest(void* user) {
    return AsBridge(user)->state->message_request;
}

void EnsureLocalFlag(FieldStory& story, u32 chapter, u32 bit) {
    const u16 flag = FieldStory::LocalFlag(chapter, bit);
    if (!std::ranges::contains(story.conditions, flag)) {
        story.conditions.push_back(flag);
    }
}

void RemoveLocalFlag(FieldStory& story, u32 chapter, u32 bit) {
    const u16 flag = FieldStory::LocalFlag(chapter, bit);
    const u16 raw = static_cast<u16>(FieldStory::kLocalConditionBase | bit);
    std::erase(story.conditions, flag);
    std::erase(story.conditions, raw);
}

} // namespace

void ChapterBeat::Emit(ChapterAction action) {
    actions.push_back(action);
}

bool ChapterBeat::HasAction(ChapterActionKind kind) const noexcept {
    return std::ranges::any_of(actions, [kind](const ChapterAction& action) { return action.kind == kind; });
}

bool ChapterBeat::HasBattle(EncounterId encounter) const noexcept {
    const u32 target = static_cast<u32>(encounter);
    return std::ranges::any_of(actions, [target](const ChapterAction& action) {
        return action.kind == ChapterActionKind::StartBattle && action.id == target;
    });
}

bool ChapterBeat::HasLabel(StrView label) const noexcept {
    return std::ranges::any_of(actions, [label](const ChapterAction& action) { return action.label == label; });
}

bool ChapterState::TestFlag(u32 bit) const noexcept {
    if (bit >= kFlagWordBits) return false;
    return (flags & (u64{1} << bit)) != 0u;
}

void ChapterState::SetFlag(u32 bit, ChapterBeat* beat) noexcept {
    if (bit >= kFlagWordBits) return;
    flags |= (u64{1} << bit);
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::SetFlag, .id = bit, .aux = static_cast<u32>(chapter)});
    }
}

void ChapterState::ClearFlag(u32 bit, ChapterBeat* beat) noexcept {
    if (bit >= kFlagWordBits) return;
    flags &= ~(u64{1} << bit);
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::ClearFlag, .id = bit, .aux = static_cast<u32>(chapter)});
    }
}

bool ChapterState::TestEventFlag(u32 bit) const noexcept {
    if (bit >= kEventFlagBitCount) return false;
    return (event_flags[bit / kFlagWordBits] & (u64{1} << (bit % kFlagWordBits))) != 0u;
}

void ChapterState::SetEventFlag(u32 bit, ChapterBeat* beat) noexcept {
    if (bit >= kEventFlagBitCount) return;
    event_flags[bit / kFlagWordBits] |= (u64{1} << (bit % kFlagWordBits));
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::SetEventFlag, .id = bit});
    }
}

void ChapterState::ClearEventFlag(u32 bit, ChapterBeat* beat) noexcept {
    if (bit >= kEventFlagBitCount) return;
    event_flags[bit / kFlagWordBits] &= ~(u64{1} << (bit % kFlagWordBits));
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::ClearEventFlag, .id = bit});
    }
}

bool ChapterState::HasMember(PartyMember member) const noexcept {
    return (party_mask & MemberBit(member)) != 0u;
}

void ChapterState::JoinMember(PartyMember member, ChapterBeat* beat) noexcept {
    const u32 bit = MemberBit(member);
    party_mask |= bit;
    active_party_mask |= bit;
    if (beat != nullptr) {
        beat->Emit(
            {.kind = ChapterActionKind::JoinParty, .id = static_cast<u32>(member), .party_mask = active_party_mask});
    }
}

void ChapterState::LeaveMember(PartyMember member, ChapterBeat* beat) noexcept {
    const u32 bit = MemberBit(member);
    party_mask &= ~bit;
    active_party_mask &= ~bit;
    if (beat != nullptr) {
        beat->Emit(
            {.kind = ChapterActionKind::LeaveParty, .id = static_cast<u32>(member), .party_mask = active_party_mask});
    }
}

void ChapterState::SplitParty(u32 active_mask, ChapterBeat* beat) noexcept {
    active_party_mask = active_mask;
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::SplitParty, .party_mask = active_party_mask});
    }
}

u32 ChapterState::ActivePartySize() const noexcept {
    return static_cast<u32>(std::popcount(active_party_mask));
}

void ChapterState::UnlockGene(GeneId gene, ChapterBeat* beat) noexcept {
    const u32 bit = static_cast<u32>(gene);
    if (bit >= kFlagWordBits) return;
    gene_flags |= (u64{1} << bit);
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::UnlockGene, .id = bit, .label = "gene"});
    }
}

bool ChapterState::HasGene(GeneId gene) const noexcept {
    const u32 bit = static_cast<u32>(gene);
    if (bit >= kFlagWordBits) return false;
    return (gene_flags & (u64{1} << bit)) != 0u;
}

void ChapterState::GrantZenny(i64 amount, ChapterBeat* beat) noexcept {
    zenny += amount;
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::GrantZenny, .id = static_cast<u32>(amount), .label = "zenny"});
    }
}

void ChapterState::GrantItem(VitalItemId item, ChapterBeat* beat) noexcept {
    if (item == VitalItemId::FlameChrysm) {
        has_flame_chrysm = true;
    }
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::GrantItem, .id = static_cast<u32>(item), .label = "vital_item"});
    }
}

void ChapterState::ChangeArea(AreaId area, f32 x, f32 y, u32 entry_flags, ChapterBeat* beat) noexcept {
    area_id = static_cast<u32>(area);
    if (beat != nullptr) {
        beat->Emit(
            {.kind = ChapterActionKind::ChangeArea, .id = static_cast<u32>(area), .aux = entry_flags, .x = x, .y = y});
    }
}

void ChapterState::StartBattle(EncounterId encounter, StrView label, ChapterBeat* beat) noexcept {
    if (beat != nullptr) {
        beat->Emit(
            {.kind = ChapterActionKind::StartBattle, .id = static_cast<u32>(encounter), .aux = 1u, .label = label});
    }
}

void ChapterState::StartDialogue(u32 message_id, StrView label, ChapterBeat* beat) noexcept {
    game_request = domain::scenario::kRequestMessage;
    if (beat != nullptr) {
        beat->Emit({.kind = ChapterActionKind::StartDialogue, .id = message_id, .label = label});
    }
}

TriggerContext ChapterState::ToTriggerContext(const StepInput& input) const noexcept {
    return {
        .room = input.room,
        .facing = input.facing,
        .party_size = ActivePartySize(),
        .leader_id = leader_id,
        .script_var1 = script_vars[1],
        .current_step = scene,
        .flags = flags,
        .event_flags = event_flags[0],
        .has_garr = HasMember(PartyMember::Garr),
        .has_flame_chrysm = has_flame_chrysm,
    };
}

void ChapterState::SyncFromFieldStory(const FieldStory& story) noexcept {
    const u32 ch = story.chapter.value_or(static_cast<u32>(chapter));
    if (IsChildhoodChapter(ch)) {
        chapter = static_cast<ChapterId>(ch);
    }
    scene = story.scene;
    sub_step = story.step;
    flags = ChapterFlagMask(story, static_cast<u32>(chapter));
    if (story.leader.has_value()) {
        leader_id = static_cast<u8>(*story.leader);
    }
    for (usize i = 0u; i < kScriptVarSlots; ++i) {
        script_vars[i] = static_cast<u8>(story.script_vars[i] & kScriptVarByteMask);
    }
}

void ChapterState::SyncToFieldStory(FieldStory& story) const {
    const u32 ch = static_cast<u32>(chapter);
    story.chapter = ch;
    story.scene = scene;
    story.step = sub_step;
    story.leader = leader_id;
    for (u32 bit = 0u; bit < kFlagWordBits; ++bit) {
        if (TestFlag(bit)) {
            EnsureLocalFlag(story, ch, bit);
        } else {
            RemoveLocalFlag(story, ch, bit);
        }
    }
    for (usize i = 0u; i < kScriptVarSlots; ++i) {
        story.SetScriptVar(static_cast<u32>(i), static_cast<i32>(script_vars[i]));
    }
    if (timeskip_ready) {
        story.chapter = kTimeskipChapter;
        story.scene = 0u;
        story.step = 0u;
    }
}

domain::scenario::Host DomainBridge::Bind(ChapterState& target_state, ChapterBeat& target_beat) noexcept {
    state = &target_state;
    beat = &target_beat;
    cursor = {
        .scenario_id = static_cast<i8>(target_state.chapter),
        .flags = 0u,
        .mode = 2u,
        .staged_actor_slot = domain::scenario::kSlotNone,
        .step = static_cast<i8>(target_state.scene),
        .sub_step = static_cast<u8>(target_state.sub_step),
        .timer = target_state.timer,
    };
    vars.bytes = target_state.script_vars;

    domain::scenario::Host host{};
    host.user = this;
    host.cursor = &cursor;
    host.vars = &vars;
    host.setup_party = BridgeSetupParty;
    host.run_scenario = BridgeRunScenario;
    host.scenario_dispatch = BridgeScenarioDispatch;
    host.start_scroll = BridgeStartScroll;
    host.advance_scroll = BridgeAdvanceScroll;
    host.battle_encounter = BridgeBattleEncounter;
    host.battle_scripted = BridgeBattleScripted;
    host.area_change = BridgeAreaChange;
    host.clear_script = BridgeClearScript;
    host.set_script = BridgeSetScript;
    host.set_flag = BridgeSetFlag;
    host.clear_flag = BridgeClearFlag;
    host.test_flag = BridgeTestFlag;
    host.set_ui_mode = BridgeSetUiMode;
    host.start_message = BridgeStartMessage;
    host.play_se = BridgePlaySe;
    host.bgm_play = BridgeBgmPlay;
    host.bgm_pause = BridgeBgmPause;
    host.bgm_resume = BridgeBgmResume;
    host.bgm_fade_out = BridgeBgmFadeOut;
    host.seq_fade_out = BridgeSeqFadeOut;
    host.seq_stop = BridgeSeqStop;
    host.seq_play = BridgeSeqPlay;
    host.xa_start = BridgeXaStart;
    host.xa_idle = BridgeXaIdle;
    host.rebuild_party = BridgeRebuildParty;
    host.find_free_spawned = BridgeFindFreeSpawned;
    host.spawn_camera_actor = BridgeSpawnCameraActor;
    host.set_area_draw_flags = BridgeSetAreaDrawFlags;
    host.window_busy = BridgeWindowBusy;
    host.game_request = BridgeGameRequest;
    host.set_game_request = BridgeSetGameRequest;
    host.game_flags = BridgeGameFlags;
    host.set_game_flags = BridgeSetGameFlags;
    host.set_prev_selection = BridgeSetPrevSelection;
    host.set_entry_mode = BridgeSetEntryMode;
    host.set_request_type = BridgeSetRequestType;
    host.party_size = BridgePartySize;
    host.lead_char_id = BridgeLeadCharId;
    host.emi_char_index = BridgeEmiCharIndex;
    host.bgm_id = BridgeBgmId;
    host.message_flags = BridgeMessageFlags;
    host.message_request = BridgeMessageRequest;
    return host;
}

void DomainBridge::Commit() const noexcept {
    if (state == nullptr || beat == nullptr) return;
    state->scene = cursor.step < 0 ? 0u : static_cast<u32>(cursor.step);
    state->sub_step = cursor.sub_step;
    state->timer = cursor.timer;
    state->script_vars = vars.bytes;
    beat->scene = state->scene;
    beat->sub_step = state->sub_step;
}

void ApplyTriggerEffect(ChapterState& state, const TriggerEffect& effect, ChapterBeat& beat) {
    if (!effect.Active()) return;
    beat.handled = true;
    beat.blocks_step = effect.blocks_step;
    if (effect.script_active) {
        state.script_active = true;
        beat.script_active = true;
        beat.Emit({.kind = ChapterActionKind::SetScriptActive});
    }
    if (effect.scene != 0u) {
        state.scene = effect.scene;
        beat.scene = effect.scene;
    }
    if (!effect.preserve_sub_step && (effect.scene != 0u || effect.sub_step != 0u)) {
        state.sub_step = effect.sub_step;
        beat.sub_step = effect.sub_step;
    }
    if (effect.set_flag != 0u) state.SetFlag(effect.set_flag, &beat);
    if (effect.clear_flag != 0u) state.ClearFlag(effect.clear_flag, &beat);
    if (effect.event_flag != 0u) state.SetEventFlag(effect.event_flag, &beat);
    if (effect.write_script_var0) state.script_vars[0] = static_cast<u8>(effect.script_var0);
    if (effect.script_var2 >= 0) state.script_vars[2] = static_cast<u8>(effect.script_var2);
    if (effect.message_id != kNoMessage) state.StartDialogue(effect.message_id, "trigger_message", &beat);
    if (effect.warp_area != 0u) {
        state.ChangeArea(static_cast<AreaId>(effect.warp_area), effect.warp_pos.x, effect.warp_pos.y,
                         effect.warp_facing, &beat);
    }
}

void ApplyBeatToFieldStory(const ChapterBeat& beat, FieldStory& story) {
    const u32 default_chapter = static_cast<u32>(beat.chapter);
    const u32 ch = story.chapter.value_or(default_chapter);
    story.scene = beat.scene;
    story.step = beat.sub_step;
    for (const ChapterAction& action : beat.actions) {
        switch (action.kind) {
        case ChapterActionKind::SetFlag:
            EnsureLocalFlag(story, action.aux != 0u ? action.aux : ch, action.id);
            break;
        case ChapterActionKind::ClearFlag:
            RemoveLocalFlag(story, action.aux != 0u ? action.aux : ch, action.id);
            break;
        case ChapterActionKind::AdvanceToTimeskip:
            story.chapter = kTimeskipChapter;
            story.scene = 0u;
            story.step = 0u;
            break;
        default:
            break;
        }
    }
}

void PublishBeatEvents(const ChapterBeat& beat, u32 current_area, sim::EventBus& bus) {
    for (const ChapterAction& action : beat.actions) {
        switch (action.kind) {
        case ChapterActionKind::ChangeArea:
            bus.Emit<AreaRequested>(AreaRequested{
                .area_index = action.id,
                .spawn = {action.x, action.y},
                .push_return = false,
            });
            break;
        case ChapterActionKind::StartBattle:
            bus.Emit<BattleStarted>(BattleStarted{
                .area_index = current_area,
                .encounter_slot = action.id,
                .scripted = action.aux != 0u,
            });
            break;
        case ChapterActionKind::StartDialogue:
            bus.Emit<DialogueStarted>(DialogueStarted{
                .area_index = current_area,
                .message_index = action.id,
            });
            break;
        default:
            break;
        }
    }
}

} // namespace bof3::story::childhood
