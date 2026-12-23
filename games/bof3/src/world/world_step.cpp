#include "world/world_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace bof3 {
namespace detail {
namespace {

constexpr u32 kFlagWordShift = 6u;
constexpr u32 kFlagBitMask = 63u;
constexpr u32 kEventFlagBitOffset = 256u;
constexpr u32 kOpeningDaunaScene = 5u;
constexpr u32 kChildhoodFirstChapter = 2u;
constexpr u32 kCedarChapter = 1u;
constexpr u32 kNoMusicScore = std::numeric_limits<u32>::max();
constexpr f32 kFixedCoordScale = static_cast<f32>(1 << domain::scenario::kCoordShift);
constexpr f32 kBgmLevelScale = static_cast<f32>(domain::scenario::kBgmCueLevel);
constexpr u8 kNoCamSlot = domain::scenario::kSlotNone;

struct ScenarioHostContext {
    sim::SimWorld* world = nullptr;
    GameContext* ctx = nullptr;
    Game::ScreenState* scr = nullptr;
    Opt<GameMode> next_mode{};
};

void SetFlagBit(std::vector<u64>& flags, u32 bit) {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) flags.resize(word + 1u, 0u);
    flags[word] |= (u64{1} << (bit & kFlagBitMask));
}

void ClearFlagBit(std::vector<u64>& flags, u32 bit) noexcept {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) return;
    flags[word] &= ~(u64{1} << (bit & kFlagBitMask));
}

[[nodiscard]] bool TestFlagBit(const std::vector<u64>& flags, u32 bit) noexcept {
    const usize word = bit >> kFlagWordShift;
    if (word >= flags.size()) return false;
    return (flags[word] & (u64{1} << (bit & kFlagBitMask))) != 0u;
}

[[nodiscard]] Vec2 FixedToTilePos(i32 x_fixed, i32 y_fixed) noexcept {
    return {static_cast<f32>(x_fixed) / kFixedCoordScale, static_cast<f32>(y_fixed) / kFixedCoordScale};
}

void HandleScenarioAreaChange(void* user, i32 area_id, i32 x, i32 y, i32) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    if (area_id < 0) return;
    EnterFieldArea(*hc->world, *hc->ctx, *hc->scr, static_cast<u32>(area_id), FixedToTilePos(x, y));
}

void HandleScenarioBattleScripted(void* user, i32 scripted_id) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const u32 slot = static_cast<u32>(std::max<i32>(0, scripted_id));
    if (StartBattleFromField(*hc->world, *hc->ctx, *hc->scr, slot, true, false, false)) {
        hc->next_mode = GameMode::Battle;
    }
}

void HandleLateBattleScripted(void* user, u32 encounter_id) {
    HandleScenarioBattleScripted(user, static_cast<i32>(encounter_id));
}

void HandleScenarioBattleEncounter(void* user, i32, i32, i32 encounter) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const u32 slot = static_cast<u32>(std::max<i32>(0, encounter));
    if (StartBattleFromField(*hc->world, *hc->ctx, *hc->scr, slot, false, false, false)) {
        hc->next_mode = GameMode::Battle;
    }
}

void HandleScenarioMessage(void* user, u32 msg_id) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    auto& s = hc->ctx->session;
    hc->world->EventsBus().Emit<DialogueStarted>(s.current_area_index, msg_id);
    DialogueScriptRequest req{};
    req.area_index = s.current_area_index;
    req.message_index = msg_id;
    req.text_key = "story.msg." + std::to_string(msg_id);
    req.fallback_text = "Message " + std::to_string(msg_id);
    if (const FieldMap* area = hc->ctx->areas.Find(s.current_area_index); area != nullptr) {
        if (msg_id < area->messages.size() && !area->messages[msg_id].empty()) {
            req.fallback_text = area->messages[msg_id];
        }
        if (msg_id < area->message_choices.size()) {
            req.choices = area->message_choices[msg_id];
        }
    }
    DialogueTokens tokens{};
    tokens.hero_name = s.hero_name;
    hc->scr->dialogue.Open(req, tokens, nullptr, &hc->scr->menu_bus);
    hc->scr->story_game_request = domain::scenario::kRequestMessage;
    s.return_mode = s.mode;
    hc->next_mode = GameMode::Dialogue;
}

void HandleScenarioSetFlag(void* user, u32 bit) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    SetFlagBit(hc->ctx->flags, bit);
}

void HandleScenarioClearFlag(void* user, u32 bit) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    ClearFlagBit(hc->ctx->flags, bit);
}

u8 HandleScenarioTestFlag(void* user, u32 bit) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    return TestFlagBit(hc->ctx->flags, bit) ? 1u : 0u;
}

void HandleLateSetEventFlag(void* user, u32 bit) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    SetFlagBit(hc->ctx->flags, kEventFlagBitOffset + bit);
}

void HandleLateClearEventFlag(void* user, u32 bit) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    ClearFlagBit(hc->ctx->flags, kEventFlagBitOffset + bit);
}

void HandleScenarioPlaySe(void* user, u32 se_id) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const Vec3 pos = hc->ctx->session.player_position;
    (void)hc->scr->sound.PlaySfx(se_id, 1.0f, 1.0f, pos, false, pos, hc->ctx->services);
}

void HandleScenarioBgmPlay(void* user, i32 id, i32 level, i32) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const f32 gain = kBgmLevelScale > 0.0f ? std::clamp(static_cast<f32>(level) / kBgmLevelScale, 0.0f, 1.0f) : 1.0f;
    if (hc->ctx->content != nullptr && id >= 0 && !hc->ctx->content->score_media_ids.empty()) {
        (void)hc->scr->sound.PlayBgmScore(*hc->ctx->content, static_cast<u32>(id), gain, true, 0u, hc->ctx->services);
        return;
    }
    (void)hc->scr->sound.PlayBgm(static_cast<u64>(std::max<i32>(0, id)), gain, true, 0u, hc->ctx->services);
}

void HandleScenarioBgmPause(void* user, i32) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    (void)hc->scr->sound.StopBgm(0u, hc->ctx->services);
}

void HandleScenarioXaStart(void* user, i32 xa_index, i32) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    if (hc->ctx->content == nullptr || xa_index < 0) return;
    const auto idx = static_cast<usize>(xa_index);
    if (idx < hc->ctx->content->xa_media_ids.size()) {
        (void)hc->scr->sound.PlayVoice(hc->ctx->content->xa_media_ids[idx], 1.0f, hc->ctx->services);
    }
}

void HandleScenarioRebuildParty(void* user) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    if (hc->ctx->party.ActiveCount() == 0u && hc->ctx->content != nullptr) {
        (void)SpawnPartyFromCatalog(*hc->world, *hc->ctx, hc->ctx->session.player_position);
    }
}

void HandleLateBgmRequest(void* user, i32 id) {
    HandleScenarioBgmPlay(user, id, static_cast<i32>(domain::scenario::kBgmCueLevel), 0);
}

void HandleScenarioSetupParty(void* user, i32 preset) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    hc->scr->story_party_preset = preset;
    if (hc->ctx->party.ActiveCount() == 0u && hc->ctx->content != nullptr) {
        (void)SpawnPartyFromCatalog(*hc->world, *hc->ctx, hc->ctx->session.player_position);
    }
}

void HandleScenarioRestoreParty(void* user) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    InnService::RestoreAllMembers(hc->world->Registry(), hc->ctx->party);
}

void HandleLateRequestMode(void* user, GameMode mode) {
    static_cast<ScenarioHostContext*>(user)->next_mode = mode;
}

void HandleLateClearSave(void* user) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    (void)SaveCurrentSlot(*hc->ctx, *hc->scr, hc->world->Registry(), kDefaultSaveSlot);
}

u8 HandleScenarioWindowBusy(void* user) {
    return static_cast<ScenarioHostContext*>(user)->scr->dialogue.Active() ? 1u : 0u;
}

u8 HandleScenarioGameRequest(void* user) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    if (hc->scr->dialogue.Active()) return domain::scenario::kRequestMessage;
    return hc->scr->story_game_request;
}

void HandleScenarioSetGameRequest(void* user, u8 request) {
    static_cast<ScenarioHostContext*>(user)->scr->story_game_request = request;
}

u8 HandleScenarioLeadCharId(void* user) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const entt::entity leader = hc->ctx->leader;
    if (leader != entt::null && hc->world->Registry().valid(leader)) {
        if (const auto* id = hc->world->Registry().try_get<CharacterIdentity>(leader)) {
            return static_cast<u8>(id->character_id);
        }
    }
    return static_cast<u8>(hc->ctx->session.story.leader.value_or(0u));
}

bool HandleLateHasPartyMember(void* user, u8 char_id) {
    auto* hc = static_cast<ScenarioHostContext*>(user);
    const auto& reg = hc->world->Registry();
    const auto matches = [&](entt::entity member) {
        const auto* id = reg.try_get<CharacterIdentity>(member);
        return id != nullptr && id->character_id == char_id;
    };
    return std::ranges::any_of(hc->ctx->party.active_members, matches) ||
           std::ranges::any_of(hc->ctx->party.reserve_members, matches);
}

void HandleScenarioClearScript(void* user) {
    static_cast<ScenarioHostContext*>(user)->scr->story_script_active = false;
}

void HandleScenarioSetScript(void* user) {
    static_cast<ScenarioHostContext*>(user)->scr->story_script_active = true;
}

u8 HandleScenarioPartySize(void* user) {
    return static_cast<u8>(static_cast<ScenarioHostContext*>(user)->ctx->party.ActiveCount());
}

u8 HandleScenarioBgmId(void* user) {
    return static_cast<u8>(static_cast<ScenarioHostContext*>(user)->scr->sound.ActiveTrack());
}

u16 HandleScenarioGameFlags(void* user) {
    return static_cast<ScenarioHostContext*>(user)->scr->story_game_flags;
}

void HandleScenarioSetGameFlags(void* user, u16 flags) {
    static_cast<ScenarioHostContext*>(user)->scr->story_game_flags = flags;
}

void HandleScenarioDrawFlags(void* user, u8 flags) {
    static_cast<ScenarioHostContext*>(user)->scr->story_area_draw_flags = flags;
}

void HandleScenarioPrevSelection(void* user, u8 value) {
    static_cast<ScenarioHostContext*>(user)->scr->story_prev_selection = value;
}

void HandleScenarioEntryMode(void* user, u8 value) {
    static_cast<ScenarioHostContext*>(user)->scr->story_entry_mode = value;
}

void HandleScenarioRequestType(void* user, u8 value) {
    static_cast<ScenarioHostContext*>(user)->scr->story_request_type = value;
}

u8 HandleScenarioReady(void*) {
    return 1u;
}

u8 HandleScenarioNoSlot(void*) {
    return kNoCamSlot;
}

u16 HandleScenarioZeroU16(void*) {
    return 0u;
}

void HandleScenarioNoopI32(void*, i32) {}
void HandleScenarioNoopI32x3(void*, i32, i32, i32) {}
void HandleScenarioNoopI32x4(void*, i32, i32, i32, i32) {}
void HandleScenarioNoopI32x2(void*, i32, i32) {}
void HandleScenarioNoopCam(void*, u8, const domain::scenario::SpawnCameraSpec&) {}

[[nodiscard]] domain::scenario::Host BuildEarlyAdultHost(ScenarioHostContext& host_ctx, Game::ScreenState& scr) {
    domain::scenario::Host host{};
    host.user = &host_ctx;
    host.cursor = &scr.scenario_cursor;
    host.vars = &scr.scenario_vars;
    host.setup_party = &HandleScenarioSetupParty;
    host.run_scenario = &HandleScenarioNoopI32;
    host.scenario_dispatch = &HandleScenarioNoopI32;
    host.start_scroll = &HandleScenarioNoopI32;
    host.advance_scroll = &HandleScenarioNoopI32;
    host.battle_encounter = &HandleScenarioBattleEncounter;
    host.battle_scripted = &HandleScenarioBattleScripted;
    host.area_change = &HandleScenarioAreaChange;
    host.clear_script = &HandleScenarioClearScript;
    host.set_script = &HandleScenarioSetScript;
    host.set_flag = &HandleScenarioSetFlag;
    host.clear_flag = &HandleScenarioClearFlag;
    host.test_flag = &HandleScenarioTestFlag;
    host.set_ui_mode = &HandleScenarioNoopI32;
    host.start_message = &HandleScenarioMessage;
    host.play_se = &HandleScenarioPlaySe;
    host.bgm_play = &HandleScenarioBgmPlay;
    host.bgm_pause = &HandleScenarioBgmPause;
    host.bgm_resume = &HandleScenarioNoopI32;
    host.bgm_fade_out = &HandleScenarioNoopI32x3;
    host.seq_fade_out = &HandleScenarioNoopI32x4;
    host.seq_stop = &HandleScenarioNoopI32x2;
    host.seq_play = &HandleScenarioNoopI32x4;
    host.xa_start = &HandleScenarioXaStart;
    host.xa_idle = &HandleScenarioReady;
    host.rebuild_party = &HandleScenarioRebuildParty;
    host.find_free_spawned = &HandleScenarioNoSlot;
    host.spawn_camera_actor = &HandleScenarioNoopCam;
    host.set_area_draw_flags = &HandleScenarioDrawFlags;
    host.window_busy = &HandleScenarioWindowBusy;
    host.game_request = &HandleScenarioGameRequest;
    host.set_game_request = &HandleScenarioSetGameRequest;
    host.game_flags = &HandleScenarioGameFlags;
    host.set_game_flags = &HandleScenarioSetGameFlags;
    host.set_prev_selection = &HandleScenarioPrevSelection;
    host.set_entry_mode = &HandleScenarioEntryMode;
    host.set_request_type = &HandleScenarioRequestType;
    host.party_size = &HandleScenarioPartySize;
    host.lead_char_id = &HandleScenarioLeadCharId;
    host.emi_char_index = &HandleScenarioNoSlot;
    host.bgm_id = &HandleScenarioBgmId;
    host.message_flags = &HandleScenarioZeroU16;
    host.message_request = &HandleScenarioZeroU16;
    return host;
}

[[nodiscard]] story::late_adult::ChapterCallbacks BuildLateAdultCallbacks(ScenarioHostContext& host_ctx) {
    story::late_adult::ChapterCallbacks cb{};
    cb.user = &host_ctx;
    cb.setup_party = &HandleScenarioSetupParty;
    cb.area_change = &HandleScenarioAreaChange;
    cb.battle_scripted = &HandleLateBattleScripted;
    cb.set_flag = &HandleScenarioSetFlag;
    cb.clear_flag = &HandleScenarioClearFlag;
    cb.set_event_flag = &HandleLateSetEventFlag;
    cb.clear_event_flag = &HandleLateClearEventFlag;
    cb.start_message = &HandleScenarioMessage;
    cb.play_se = &HandleScenarioPlaySe;
    cb.bgm_play = &HandleScenarioBgmPlay;
    cb.bgm_request = &HandleLateBgmRequest;
    cb.restore_party = &HandleScenarioRestoreParty;
    cb.request_mode = &HandleLateRequestMode;
    cb.request_clear_save = &HandleLateClearSave;
    cb.window_busy = &HandleScenarioWindowBusy;
    cb.emi_ready = &HandleScenarioReady;
    cb.xa_idle = &HandleScenarioReady;
    cb.game_request = &HandleScenarioGameRequest;
    cb.set_game_request = &HandleScenarioSetGameRequest;
    cb.lead_char_id = &HandleScenarioLeadCharId;
    cb.has_party_member = &HandleLateHasPartyMember;
    return cb;
}

[[nodiscard]] Opt<GameMode> ApplyChapterBeat(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                             const story::childhood::ChapterBeat& beat) {
    if (!beat.handled) return {};
    Opt<GameMode> next_mode{};
    story::childhood::ApplyBeatToFieldStory(beat, ctx.session.story);
    story::childhood::PublishBeatEvents(beat, ctx.session.current_area_index, world.EventsBus());
    for (const auto& action : beat.actions) {
        if (action.kind == story::childhood::ChapterActionKind::ChangeArea) {
            EnterFieldArea(world, ctx, scr, action.id, Vec2{action.x, action.y});
        } else if (action.kind == story::childhood::ChapterActionKind::StartBattle) {
            if (StartBattleFromField(world, ctx, scr, action.id, true, false, false)) next_mode = GameMode::Battle;
        }
    }
    if (beat.chapter_complete) {
        ++ctx.session.chapter;
        ctx.session.chapter_step = 0u;
    }
    return next_mode;
}

[[nodiscard]] Opt<GameMode> StepChildhoodChapter(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                 u32 pressed) {
    auto& s = ctx.session;
    scr.childhood_state.SyncFromFieldStory(s.story);
    scr.childhood_state.chapter = static_cast<story::childhood::ChapterId>(s.chapter);
    scr.childhood_state.area_id = s.current_area_index;
    story::childhood::StepInput input{};
    input.area_id = s.current_area_index;
    input.position = {s.player_position.x, s.player_position.z};
    input.confirmed = (pressed & openbof::kInputConfirm) != 0u;
    const auto beat = scr.childhood.Step(scr.childhood_state, input);
    scr.childhood_state.SyncToFieldStory(s.story);
    return ApplyChapterBeat(world, ctx, scr, beat);
}

[[nodiscard]] Opt<GameMode> StepEarlyAdultChapter(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr) {
    auto& s = ctx.session;
    scr.scenario_cursor.scenario_id = static_cast<i8>(s.chapter);
    scr.scenario_cursor.step = static_cast<i8>(s.scene);
    scr.scenario_cursor.sub_step = static_cast<u8>(s.chapter_step);
    ScenarioHostContext host_ctx{&world, &ctx, &scr, {}};
    domain::scenario::Host host = BuildEarlyAdultHost(host_ctx, scr);
    if (story::early_adult::EarlyAdultChapters::StepCurrent(host, scr.early_adult_ops)) {
        s.chapter = static_cast<u32>(std::max<i32>(0, scr.scenario_cursor.scenario_id));
        s.scene = static_cast<u32>(std::max<i32>(0, scr.scenario_cursor.step));
        s.chapter_step = scr.scenario_cursor.sub_step;
    }
    return host_ctx.next_mode;
}

[[nodiscard]] Opt<GameMode> StepLateAdultChapter(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                 u32 pressed) {
    auto& s = ctx.session;
    scr.late_adult.chapter = static_cast<story::late_adult::LateAdultChapter>(s.chapter);
    scr.late_adult.ctx.confirm_pressed = (pressed & openbof::kInputConfirm) != 0u;
    ScenarioHostContext host_ctx{&world, &ctx, &scr, {}};
    const story::late_adult::ChapterCallbacks cb = BuildLateAdultCallbacks(host_ctx);
    const auto status = story::late_adult::LateAdultChapters::Step(scr.late_adult, cb);
    s.chapter = static_cast<u32>(scr.late_adult.chapter);
    if (status == story::late_adult::ChapterStatus::BadEnding || scr.late_adult.requested_mode == GameMode::Ending ||
        scr.late_adult.ending != story::late_adult::EndingOutcome::None) {
        return GameMode::Ending;
    }
    return host_ctx.next_mode;
}

[[nodiscard]] Opt<GameMode> StepCampaignChapter(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                u32 pressed) {
    const u32 chapter = ctx.session.chapter;
    if (story::childhood::ChildhoodChapters::OwnsChapter(chapter)) {
        return StepChildhoodChapter(world, ctx, scr, pressed);
    }
    if (story::early_adult::EarlyAdultChapters::SupportsChapter(static_cast<i32>(chapter))) {
        return StepEarlyAdultChapter(world, ctx, scr);
    }
    if (story::late_adult::LateAdultChapters::OwnsChapter(chapter)) {
        return StepLateAdultChapter(world, ctx, scr, pressed);
    }
    return {};
}

[[nodiscard]] Vec2 ReadDirectionalMoveAxis(const FrameInput& input) noexcept {
    f32 mx = input.move_x;
    f32 mz = input.move_y;
    if ((input.held_mask & openbof::kInputLeft) != 0u) mx -= 1.0f;
    if ((input.held_mask & openbof::kInputRight) != 0u) mx += 1.0f;
    if ((input.held_mask & openbof::kInputUp) != 0u) mz -= 1.0f;
    if ((input.held_mask & openbof::kInputDown) != 0u) mz += 1.0f;
    return {mx, mz};
}

[[nodiscard]] Opt<GameMode> DrainOverlayActions(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr) {
    const auto actions = scr.overlay.DrainActions();
    if (actions.warp_area) {
        EnterFieldArea(world, ctx, scr, *actions.warp_area);
        scr.overlay.Close();
        return GameMode::Field;
    }
    if (actions.trigger_encounter &&
        StartBattleFromField(world, ctx, scr, *actions.trigger_encounter, false, false, false)) {
        scr.overlay.Close();
        return GameMode::Battle;
    }
    if (actions.sound_test_track) {
        (void)scr.sound.PlayBgm(*actions.sound_test_track, 1.0f, true, 0u, ctx.services);
    }
    return {};
}

[[nodiscard]] RingInput BuildRingInput(u32 pressed, u32 repeated) noexcept {
    const u32 nav = pressed | repeated;
    RingInput ring_in{};
    ring_in.up = (nav & openbof::kInputUp) != 0u;
    ring_in.down = (nav & openbof::kInputDown) != 0u;
    ring_in.left = (nav & openbof::kInputLeft) != 0u;
    ring_in.right = (nav & openbof::kInputRight) != 0u;
    ring_in.shoulder_left = (pressed & openbof::kInputPrevious) != 0u;
    ring_in.shoulder_right = (pressed & openbof::kInputNext) != 0u;
    ring_in.confirm = (pressed & openbof::kInputConfirm) != 0u;
    ring_in.cancel = (pressed & openbof::kInputCancel) != 0u;
    ring_in.toggle_all = (pressed & openbof::kInputAction) != 0u;
    ring_in.toggle_observe = (pressed & openbof::kInputMenu) != 0u;
    return ring_in;
}

void HandleFieldHotkeys(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 pressed) {
    if ((pressed & openbof::kInputSave) != 0u) {
        (void)SaveCurrentSlot(ctx, scr, world.Registry(), kDefaultSaveSlot);
    } else if ((pressed & openbof::kInputLoad) != 0u) {
        (void)LoadCurrentSlot(world, ctx, scr, kDefaultSaveSlot);
    }
}

[[nodiscard]] Opt<GameMode> HandleFieldStepResult(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                  const FieldStepResult& res) {
    auto& s = ctx.session;
    if (res.music_changed && ctx.content != nullptr) {
        scr.last_field_music_score = scr.field.active_music_track;
        (void)scr.sound.PlayBgmScore(*ctx.content, scr.field.active_music_track, 1.0f, true,
                                     audio::SoundEngine::kDefaultFadeMs, ctx.services);
    }
    if (res.battle_started && StartBattleFromField(world, ctx, scr, 0u, false, false, false)) {
        return GameMode::Battle;
    }
    if (res.shop_opened && ctx.content != nullptr) {
        scr.shop.Open(0u, *ctx.content, {}, &scr.menu_bus, &world.Rules());
        s.return_mode = GameMode::Field;
        return GameMode::Shop;
    }
    if (res.story_trigger_hit && s.current_area_index == kDaunaMineAreaIndex && !scr.scene_runner.Active()) {
        (void)scr.scene_runner.Start(&DaunaMineWhelpScene(), world, ctx, &scr.orbit_camera);
    }
    return {};
}

void AdvanceFinishedAct1Scene(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, core::StrID finished_id) {
    if (finished_id == DaunaMineWhelpScene().id) {
        ctx.session.chapter = kCedarChapter;
        (void)scr.scene_runner.Start(&CedarWoodsCabinScene(), world, ctx, &scr.orbit_camera);
    } else if (finished_id == CedarWoodsCabinScene().id) {
        ctx.session.chapter = kCedarChapter;
        (void)scr.scene_runner.Start(&CedarMcNeilArcScene(), world, ctx, &scr.orbit_camera);
    } else if (finished_id == CedarMcNeilArcScene().id) {
        ctx.session.chapter = kChildhoodFirstChapter;
        ctx.session.chapter_step = 0u;
    }
}

void StepActiveSceneRunner(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 pressed) {
    if (scr.scene_runner.WaitingFor() == SceneWaitKind::CageEscape) {
        CageEscape::Input cage_in{};
        cage_in.frame = static_cast<u32>(ctx.session.tick_count);
        cage_in.window_idle = !scr.dialogue.Active();
        cage_in.up = ((pressed | ctx.input.held_mask) & openbof::kInputUp) != 0u;
        cage_in.right = ((pressed | ctx.input.held_mask) & openbof::kInputRight) != 0u;
        cage_in.down = ((pressed | ctx.input.held_mask) & openbof::kInputDown) != 0u;
        cage_in.left = ((pressed | ctx.input.held_mask) & openbof::kInputLeft) != 0u;
        if ((pressed & openbof::kInputConfirm) != 0u) cage_in.direction = 0;
        scr.scene_runner.FeedCageInput(cage_in);
    }
    const core::StrID active_id = scr.scene_runner.ActiveSceneId();
    const SceneStepReport rep = scr.scene_runner.Tick(dt, world, ctx, &scr.orbit_camera);
    scr.active_fade_alpha = rep.fade_active ? rep.fade_alpha : 0.0f;
    if (rep.finished) {
        scr.active_fade_alpha = 0.0f;
        AdvanceFinishedAct1Scene(world, ctx, scr, active_id);
    }
}

void DrainSpellSfxCues(const GameContext& ctx, Game::ScreenState& scr) {
    const Vec3 pos = ctx.session.player_position;
    for (const u16 cue : scr.battle.DrainSpellSoundCues()) {
        (void)scr.sound.PlaySfx(cue, 1.0f, 1.0f, pos, false, pos, ctx.services);
    }
}

[[nodiscard]] Opt<GameMode> StepEndingMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr) {
    ScenarioHostContext host_ctx{&world, &ctx, &scr, {}};
    const story::late_adult::ChapterCallbacks cb = BuildLateAdultCallbacks(host_ctx);
    const auto status = story::late_adult::LateAdultChapters::Step(scr.late_adult, cb);
    if (status == story::late_adult::ChapterStatus::ReturnToTitle) {
        scr.opening.Reset(ctx.session.hero_name, true);
        return GameMode::Title;
    }
    return host_ctx.next_mode;
}

[[nodiscard]] Opt<GameMode> StepOverlayIfOpen(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                              u32 pressed) {
    auto& s = ctx.session;
    if ((pressed & openbof::kInputSelect) != 0u && (s.mode == GameMode::Field || scr.overlay.IsOpen())) {
        scr.overlay.Toggle();
        if (scr.overlay.IsOpen()) scr.overlay.SyncFromConfig(s.config);
    }
    if (!scr.overlay.IsOpen()) return {};
    scr.overlay.HandleInput(pressed, &s.config, &scr.sound);
    scr.overlay.ApplyToConfig(s.config);
    s.menu_editing = true;
    return DrainOverlayActions(world, ctx, scr);
}

enum class StepGroup : u8 {
    Opening = 0u,
    Field,
    Battle,
    Dialogue,
    Service,
    WorldMap,
    Minigame,
    Ending,
};

constexpr std::array<StepGroup, static_cast<usize>(GameMode::Ending) + 1u> kStepGroups{{
    StepGroup::Opening,  // Logo
    StepGroup::Opening,  // OpeningMovie
    StepGroup::Opening,  // Title
    StepGroup::Opening,  // StartMenu
    StepGroup::Opening,  // NameEntry
    StepGroup::Opening,  // Config
    StepGroup::Field,    // Field
    StepGroup::Battle,   // Battle
    StepGroup::Dialogue, // Dialogue
    StepGroup::Service,  // Menu
    StepGroup::Service,  // Shop
    StepGroup::Service,  // Inn
    StepGroup::Service,  // Camp
    StepGroup::WorldMap, // WorldMap
    StepGroup::Minigame, // Fishing
    StepGroup::Minigame, // FairyVillage
    StepGroup::Minigame, // Cutscene
    StepGroup::Ending,   // Ending
}};

[[nodiscard]] Opt<GameMode> DispatchModeStep(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                             u32 repeated, u32 pressed) {
    const auto idx = static_cast<usize>(ctx.session.mode);
    const StepGroup group = idx < kStepGroups.size() ? kStepGroups[idx] : StepGroup::Ending;
    switch (group) {
    case StepGroup::Opening:
        return StepOpeningModes(world, ctx, scr, repeated, pressed);
    case StepGroup::Field:
        return StepFieldMode(world, ctx, scr, dt, pressed);
    case StepGroup::Battle:
        return StepBattleMode(world, ctx, scr, dt, repeated, pressed);
    case StepGroup::Dialogue:
        return StepDialogueMode(world, ctx, scr, dt, repeated, pressed);
    case StepGroup::Service:
        return StepMenuAndServiceModes(world, ctx, scr, dt, repeated, pressed);
    case StepGroup::WorldMap:
        return StepWorldMapMode(world, ctx, scr, dt, pressed);
    case StepGroup::Minigame:
        return StepMinigameModes(world, ctx, scr, dt, pressed);
    case StepGroup::Ending:
        return StepEndingMode(world, ctx, scr);
    }
    return {};
}

} // namespace

Opt<GameMode> StepOpeningModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 repeated,
                               u32 pressed) {
    auto& s = ctx.session;
    const OpeningOutcome out = scr.opening.Tick(repeated, pressed, s);
    s.title_state = out.title_state;
    if (out.result == OpeningResult::EnterField) {
        EnterFieldArea(world, ctx, scr, kDaunaMineAreaIndex);
        s.scene = kOpeningDaunaScene;
        s.step = 0u;
        return GameMode::Field;
    }
    if (out.result == OpeningResult::LoadSlot) {
        if (!LoadCurrentSlot(world, ctx, scr, kDefaultSaveSlot)) EnterFieldArea(world, ctx, scr, s.current_area_index);
        return GameMode::Field;
    }
    return out.mode != s.mode ? Opt<GameMode>{out.mode} : Opt<GameMode>{};
}

Opt<GameMode> StepFieldMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 pressed) {
    auto& s = ctx.session;
    HandleFieldHotkeys(world, ctx, scr, pressed);
    if ((pressed & openbof::kInputMenu) != 0u) {
        scr.menu.Open();
        s.return_mode = GameMode::Field;
        return GameMode::Menu;
    }
    if (const FieldMap* area = ctx.areas.Find(s.current_area_index)) {
        const FieldStepResult res = StepField(world, ctx, scr.orbit_camera, scr.field, *area, dt);
        s.camera_yaw_deg = static_cast<f32>(scr.orbit_camera.TargetYawDegrees());
        s.camera_cut_epoch = scr.orbit_camera.CutEpoch();
        if (const auto next = HandleFieldStepResult(world, ctx, scr, res)) return next;
    }
    if (scr.luau) (void)scr.luau->StepCustomTriggers(s.current_area_index, {s.player_position.x, s.player_position.z});
    s.scene_script_active = scr.story_script_active || scr.scene_runner.Active();
    s.camera_look_or_shop = (s.mode == GameMode::Shop);
    if (scr.scene_runner.Active()) {
        StepActiveSceneRunner(world, ctx, scr, dt, pressed);
        return {};
    }
    scr.active_fade_alpha = 0.0f;
    return StepCampaignChapter(world, ctx, scr, pressed);
}

Opt<GameMode> StepDialogueMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 repeated,
                               u32 pressed) {
    const usize msg_idx = scr.dialogue.MessageIndex();
    scr.dialogue.Tick(dt, repeated, pressed, ctx.session.config.message_speed, &scr.menu_bus);
    if (scr.dialogue.Active()) return {};
    const i32 choice = scr.dialogue.LastChoice();
    if (choice >= 0) {
        scr.scenario_vars.bytes[0] = static_cast<u8>(choice);
        world.EventsBus().Emit<ChoicePicked>(msg_idx, choice);
    }
    world.EventsBus().Emit<DialogueFinished>(msg_idx, choice);
    scr.scene_runner.AdvanceDialogue();
    scr.story_game_request = domain::scenario::kRequestIdle;
    return ctx.session.return_mode;
}

Opt<GameMode> StepBattleMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 repeated,
                             u32 pressed) {
    if (!scr.battle.Active()) return GameMode::Field;
    (void)scr.battle.HandleRingInput(world.Registry(), BuildRingInput(pressed, repeated), &world.EventsBus());
    scr.battle.Step(world.Registry(), dt, &world.EventsBus(), &world.Rules());
    DrainSpellSfxCues(ctx, scr);
    if (!scr.battle.Status().finished) return {};
    const auto status = scr.battle.Status();
    const auto boss_ending = scr.battle.BossEnding();
    const auto boss_end = scr.battle.BossEndBattle();
    if (status.victory) scr.scene_runner.NotifyBattleWon();
    if (boss_ending.set_script_var0) scr.scenario_vars.bytes[0] = boss_ending.script_var0;
    if (boss_ending.set_sub_step) ctx.session.chapter_step = boss_ending.sub_step;
    if (boss_end.set_scene_record) ctx.session.scene_record = static_cast<i8>(boss_end.scene_record);
    scr.battle.Exit(world.Registry());
    if (!status.party_wiped && ctx.content != nullptr) {
        if (boss_ending.set_bgm) {
            (void)scr.sound.PlayBgmScore(*ctx.content, boss_ending.bgm_id, 1.0f, true,
                                         audio::SoundEngine::kDefaultFadeMs, ctx.services);
        } else if (scr.last_field_music_score != detail::kNoMusicScore) {
            (void)scr.sound.PlayBgmScore(*ctx.content, scr.last_field_music_score, 1.0f, true,
                                         audio::SoundEngine::kDefaultFadeMs, ctx.services);
        }
    }
    return status.party_wiped ? GameMode::Title : GameMode::Field;
}

Opt<GameMode> StepMenuAndServiceModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                      u32 repeated, u32 pressed) {
    auto& s = ctx.session;
    if (s.mode == GameMode::Menu) {
        MenuBindings bind{&world.Registry(), &ctx.party, &ctx.inventory, ctx.content, &s.config};
        return scr.menu.Tick(repeated, pressed, bind) == MenuResult::Closed ? Opt<GameMode>{s.return_mode}
                                                                            : Opt<GameMode>{};
    }
    if (s.mode == GameMode::Shop) {
        if (ctx.content != nullptr) {
            scr.shop.Tick(repeated, pressed, *ctx.content, ctx.inventory, &world.Registry(), ctx.leader,
                          &world.Rules());
        }
        return scr.shop.IsOpen() ? Opt<GameMode>{} : Opt<GameMode>{s.return_mode};
    }
    if (s.mode == GameMode::Inn) {
        (void)InnService::Rest(world.Registry(), ctx.party, ctx.inventory, {}, &scr.menu_bus);
        return GameMode::Field;
    }
    const Vec2 axis = ReadDirectionalMoveAxis(ctx.input);
    const CampOutcome out = scr.camp.Tick(dt, axis.x, axis.y, pressed, world.Registry(), ctx.party, s.chapter);
    if (out.action == CampAction::OpenDiary) {
        (void)SaveCurrentSlot(ctx, scr, world.Registry(), kDefaultSaveSlot);
    } else if (out.action == CampAction::ExitCamp) {
        scr.camp.Leave();
        return s.return_mode;
    }
    return {};
}

Opt<GameMode> StepWorldMapMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 pressed) {
    auto& s = ctx.session;
    const Vec2 axis = ReadDirectionalMoveAxis(ctx.input);
    const auto wm = scr.world_map.Tick(dt, axis.x, axis.y, pressed, s.config.encounter_rate_scale, &scr.menu_bus);
    if (wm.action == WorldMapAction::EnterLocation) {
        EnterFieldArea(world, ctx, scr, wm.target_area);
        return GameMode::Field;
    }
    if (wm.action == WorldMapAction::EnterCamp) {
        scr.camp.Enter(s.current_area_index, world.Registry(), ctx.party, &scr.menu_bus);
        s.return_mode = GameMode::WorldMap;
        return GameMode::Camp;
    }
    if (wm.action == WorldMapAction::EnterFairyVillage) return GameMode::FairyVillage;
    if (wm.action == WorldMapAction::StartEncounter &&
        StartBattleFromField(world, ctx, scr, wm.encounter_slot, false, false, false)) {
        return GameMode::Battle;
    }
    return {};
}

Opt<GameMode> StepMinigameModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt, u32 pressed) {
    const GameMode mode = ctx.session.mode;
    if (mode == GameMode::Fishing) {
        fishing::FishingInput fi{ctx.input.move_x, ctx.input.move_y, pressed, ctx.input.held_mask};
        scr.fishing.Step(fi, static_cast<f32>(dt), &world.EventsBus(), &scr.audio_cues, &world.Rules());
        const bool exit =
            (pressed & openbof::kInputCancel) != 0u && scr.fishing.State() == fishing::FishingState::SpotSelect;
        return exit ? Opt<GameMode>{GameMode::Field} : Opt<GameMode>{};
    }
    if (mode == GameMode::FairyVillage) {
        scr.fairy_village.StepTicks(1u, &world.EventsBus(), &scr.audio_cues, &world.Rules());
        return (pressed & openbof::kInputCancel) != 0u ? Opt<GameMode>{GameMode::Field} : Opt<GameMode>{};
    }
    if (scr.scene_runner.Active()) {
        (void)scr.scene_runner.Tick(dt, world, ctx, &scr.orbit_camera);
        return {};
    }
    return GameMode::Field;
}

} // namespace detail

void Game::StepInput(f64) {
    auto& ctx = Context();
    if (!openbof::SupportsPlay(ctx.services)) return;
    openbof::GameInput raw{};
    if (!ctx.services->read_input(ctx.services->host, &raw)) return;
    const u32 masked_pressed = raw.pressed_mask & detail::kRepeatButtonsMask;
    const u32 masked_held = raw.held_mask & detail::kRepeatButtonsMask;
    u32 repeated = masked_pressed;
    if (masked_pressed != 0u) {
        m_repeat_held_mask = masked_held;
        m_repeat_timer = detail::kRepeatDelayFrames;
    } else if ((masked_held & m_repeat_held_mask) != 0u && masked_held != 0u) {
        if (m_repeat_timer > 0u) --m_repeat_timer;
        if (m_repeat_timer == 0u) {
            repeated |= masked_held;
            m_repeat_timer = detail::kRepeatIntervalFrames;
        }
    } else {
        m_repeat_held_mask = 0u;
        m_repeat_timer = 0u;
    }
    ctx.input = {raw.held_mask, raw.pressed_mask, repeated, raw.move_x, raw.move_y, raw.width, raw.height};
}

void Game::StepPreSim(f64) {
    m_world.EventsBus().Flush();
}

void Game::StepSim(f64 dt) {
    auto& ctx = Context();
    auto& s = ctx.session;
    auto& scr = *m_screens;
    ++s.tick_count;
    s.play_seconds += dt;
    const u32 pressed = ctx.input.pressed_mask;
    const u32 repeated = ctx.input.repeated_mask;
    if (const auto overlay_next = detail::StepOverlayIfOpen(m_world, ctx, scr, pressed)) {
        TransitionMode(*overlay_next);
        return;
    }
    if (scr.overlay.IsOpen()) return;
    s.menu_editing = (s.mode == GameMode::Menu || s.mode == GameMode::Shop || s.mode == GameMode::NameEntry);
    if (const auto next = detail::DispatchModeStep(m_world, ctx, scr, dt, repeated, pressed)) {
        TransitionMode(*next);
    }
}

void Game::StepPostSim(f64) {
    m_world.EventsBus().Flush();
    auto& scr = *m_screens;
    auto& ctx = Context();
    scr.sound.ConsumeCueRing(scr.audio_cues, ctx.services);
    ui::HudExtras extras{};
    detail::PopulateHudExtras(m_world.Registry(), ctx, scr, extras);
    scr.hud.SyncFromContext(ctx, ctx.services, extras);
}

void Game::StepCleanup(f64) {}

void Game::StepAudio(f64 dt) {
    m_screens->sound.Tick(dt, Context().services);
}

void Game::Tick(const openbof::HostServiceTable* services, f64 dt) {
    Context().services = services;
    detail::RefreshCookedVfsServices(Context(), services);
    m_screens->sound.AttachServices(services);
    m_world.BeginFrame(dt);
    m_world.Tick(dt);
    StepAudio(dt);
    m_world.EndFrame();
}

} // namespace bof3
