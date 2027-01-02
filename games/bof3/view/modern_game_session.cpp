#include <bof3/sim/battle/spell_pipeline.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/view/modern_game_session.hpp>
#include <bof3/view/spell_visuals.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <utility>

namespace bof3::view {

namespace {

inline constexpr u32 kTitleMenuOptionCount = 3u;
inline constexpr u32 kBattleCommandCount = kBattleCommands.size();
inline constexpr u16 kSeCursor = 1u;
inline constexpr u16 kSeConfirm = 2u;
inline constexpr u16 kSeCancel = 3u;
inline constexpr u16 kSeCampRest = 14u;
inline constexpr u16 kSeShopCoin = 15u;
inline constexpr u16 kSeBattleAction = 21u;
inline constexpr u16 kSeWorldStep = 25u;
inline constexpr u16 kSeVillageChime = 28u;
inline constexpr u16 kBgmFieldStart = 10u;
inline constexpr u16 kBgmVictoryFanfare = 42u;
inline constexpr u16 kBgmEndingTheme = 60u;

void HashU64(::core::SHA256Hasher& h, u64 value) noexcept {
    ::core::byte buf[sizeof(value)]{};
    std::memcpy(buf, &value, sizeof(buf));
    h.Update(::core::Span<const ::core::byte>{buf, sizeof(buf)});
}

template <typename T> void HashScalar(::core::SHA256Hasher& h, T value) noexcept {
    if constexpr (std::is_same_v<T, bool>) {
        HashU64(h, value ? 1u : 0u);
    } else if constexpr (std::is_signed_v<T>) {
        HashU64(h, static_cast<u64>(static_cast<i64>(value)));
    } else {
        HashU64(h, static_cast<u64>(value));
    }
}

template <typename... Args> void HashScalars(::core::SHA256Hasher& h, Args... vals) noexcept {
    (HashScalar(h, vals), ...);
}

void HashStr(::core::SHA256Hasher& h, StrView sv) noexcept {
    HashU64(h, static_cast<u64>(sv.size()));
    if (!sv.empty()) {
        h.Update(::core::Span<const ::core::byte>{reinterpret_cast<const ::core::byte*>(sv.data()), sv.size()});
    }
}

void HashPartyAndWorld(::core::SHA256Hasher& h, const sim_party::PartySimulationState& party,
                       const sim_world::WorldNavState& ws, const sim_field::FieldEngine& field) noexcept {
    HashScalars(h, party.zenny, party.formation, party.battle_count, party.unlocked_genes_mask, party.roster.size());
    for (const auto& c : party.roster) {
        HashScalars(h, c.character_id, c.level, c.exp, c.hp, c.ap, c.status, c.master_id);
    }
    HashScalars(h, ws.current_area_id, ws.x_fixed, ws.y_fixed, ws.compass_heading, static_cast<u64>(ws.travel_mode),
                field.CurrentAreaId(), field.Sequencer().State().scenario_id);
    const auto& camera = field.Camera().State();
    if (field.GameFlags() & sim_field::kGameFlagScriptActive) {
        const auto& sc = field.Sequencer().State();
        HashScalars(h, sc.step, sc.sub_step, sc.timer, camera.cam_x, camera.cam_y, camera.height, camera.offset_z);
    }
    for (const auto& a : field.Actors().Values()) {
        if (a.route)
            HashScalars(h, a.route->setup_index, a.route->pose_ticks, a.script_index, a.script_cursor, a.script_steps,
                        a.timer, a.direction, a.x_fixed, a.y_fixed, a.z_fixed, a.vel_x, a.vel_y, a.vel_z);
    }
    if (const auto& p = camera.pan; p.active) {
        HashScalars(h, camera.angle.vx, camera.angle.vy, camera.angle.vz, camera.offset_z, p.with_zoom,
                    p.remaining_frames, p.origin_x_fixed, p.origin_y_fixed, p.origin_z_fixed, p.step_x_fixed,
                    p.step_y_fixed, p.step_z_fixed, p.target_angle.vx, p.target_angle.vy, p.target_angle.vz,
                    p.target_offset_z, p.zoom_vel_fixed);
    }
    if (const auto* leader = field.Leader(); leader != nullptr) {
        HashScalars(h, leader->x_fixed, leader->y_fixed, leader->z_fixed, leader->facing, leader->timer,
                    leader->speed_index, static_cast<u8>(leader->motion_mode));
    }
}

void HashBattleAndSubsystems(::core::SHA256Hasher& h, const sim_battle::BattleState& bs,
                             const sim_minigames::FishingState& fs, const sim_minigames::FairyVillageState& fv,
                             const sim_world::DialogueStepper& dlg) noexcept {
    HashScalars(h, static_cast<u64>(bs.phase), static_cast<u64>(bs.outcome), bs.round, bs.rng.state,
                bs.combatants.size());
    for (const auto& c : bs.combatants) {
        HashScalars(h, c.slot, c.hp, c.ap, c.status);
    }
    HashScalars(h, static_cast<u64>(fs.phase), fs.total_catches, fs.frame_count, fv.culture, fv.food_stock,
                fv.job_progress, static_cast<u64>(dlg.State().mode), static_cast<u64>(dlg.State().current_page),
                static_cast<u64>(dlg.State().revealed_clusters), dlg.State().selected_choice);
    HashStr(h, dlg.State().resolved_text);
}

struct PhaseUiStateRefs {
    const TitlePhaseState& title;
    const CampPhaseState& camp;
    const ShopPhaseState& shop;
    const BattlePhaseState& battle;
    const WorldMapPhaseState& world_map;
    const FairyVillagePhaseState& fairy;
    const CutscenePhaseState& cutscene;
    const EndingPhaseState& ending;
    const sim_field::FieldEngine& field;
};

void FillPhaseUiTelemetry(UiProjectionInput& uin, const PhaseUiStateRefs& s) noexcept {
    uin.title_cursor = s.title.menu_cursor;
    uin.title_elapsed_ticks = s.title.elapsed_ticks;
    uin.title_new_game_started = s.title.new_game_started;
    uin.camp_cursor = s.camp.menu_cursor;
    uin.camp_item = s.camp.item;
    uin.camp_member = s.camp.member;
    uin.camp_rest_count = s.camp.rest_count;
    uin.camp_elapsed_ticks = s.camp.elapsed_ticks;
    uin.shop_selected_index = s.shop.selected_stock_index;
    uin.shop_sell_mode = s.shop.sell_mode;
    uin.shop_quantity = s.shop.quantity;
    uin.battle_option = s.battle.option;
    uin.battle_target = s.battle.target;
    uin.shop_transactions = s.shop.transactions_completed;
    uin.shop_last_zenny_delta = s.shop.last_zenny_delta;
    uin.shop_elapsed_ticks = s.shop.elapsed_ticks;
    uin.battle_command_cursor = s.battle.command_cursor;
    uin.battle_rounds_stepped = s.battle.rounds_stepped;
    uin.battle_elapsed_ticks = s.battle.elapsed_ticks;
    uin.world_map_steps_taken = s.world_map.steps_taken;
    uin.world_map_elapsed_ticks = s.world_map.elapsed_ticks;
    uin.world_map_last_encounter = s.world_map.last_encounter_triggered;
    uin.fairy_selected_slot = s.fairy.selected_fairy_slot;
    uin.fairy_selected_room = s.fairy.selected_room_index;
    uin.fairy_elapsed_ticks = s.fairy.elapsed_ticks;
    uin.cutscene_scenario_id = s.field.Sequencer().State().scenario_id;
    uin.cutscene_sequence_active = s.field.Sequencer().CutsceneActive();
    uin.cutscene_sequence_cursor = s.field.Sequencer().CutsceneCursor();
    uin.cutscene_elapsed_ticks = s.cutscene.elapsed_ticks;
    uin.cutscene_steps_executed = s.cutscene.steps_executed;
    uin.cutscene_completed = s.cutscene.completed;
    uin.ending_credits_tick = s.ending.credits_tick;
    uin.ending_total_credits_ticks = s.ending.total_credits_ticks;
    uin.ending_scroll_progress = s.ending.scroll_progress;
    uin.ending_credits_complete = s.ending.credits_complete;
}

void PreparePartyWalk(sim_field::FieldEngine& field, sim_field::FieldPartyMember& leader) {
    using sim_field::MemberMotionMode;
    // Walk plans are in 30 Hz frames. Split each velocity across the two 60 Hz session ticks.
    const auto ticks = static_cast<u8>(leader.timer * 2u);
    if (!ticks) return;
    leader.timer = ticks;
    leader.vel_x /= 2;
    leader.vel_y /= 2;
    for (usize i = 1u; i < field.PartyMembers().size(); ++i) {
        auto& follower = field.PartyMembers()[i];
        const auto before = follower;
        if (!field.StepFollowerFollow(i) || follower.motion_mode != MemberMotionMode::Walking) continue;
        follower.timer = ticks;
        follower.vel_x = (follower.x_fixed - before.x_fixed) / ticks;
        follower.vel_y = (follower.y_fixed - before.y_fixed) / ticks;
        follower.vel_z = 2 * (follower.PosZInt() - before.PosZInt()) / ticks;
        follower.x_fixed = before.x_fixed;
        follower.y_fixed = before.y_fixed;
        follower.z_fixed = before.z_fixed;
    }
}

void AdvancePartyWalk(sim_field::FieldEngine& field) {
    using sim_field::MemberMotionMode;
    for (auto& pm : field.PartyMembers()) {
        if (pm.motion_mode != MemberMotionMode::Walking || !pm.timer) continue;
        pm.x_fixed += pm.vel_x;
        pm.y_fixed += pm.vel_y;
        pm.z_fixed += pm.vel_z * (sim_field::kCoordOne / 2);
        if (--pm.timer == 0u && !field.Map().Empty())
            pm.SetPosZInt(field.Map().SampleHeight(pm.x_fixed, pm.y_fixed, pm.height_offset_enabled));
    }
}

[[nodiscard]] sim_world::GamePhase ScenePhase(const sim_world::PhaseStack& phases, u32 field_area) noexcept {
    using sim_world::GamePhase;
    const auto& top = phases.Top();
    const auto stack = phases.Entries();
    // Opening the field menu keeps its scene. Travelling to a campsite from the map loads a different area.
    if (top.phase == GamePhase::Camp && top.context_id == field_area && stack.size() > 1u &&
        stack[stack.size() - 2u].phase == GamePhase::Field)
        return GamePhase::Field;
    return top.phase;
}

[[nodiscard]] i8 ResolveMenuDelta(const SessionInput& input) noexcept {
    if (input.menu_delta != 0) return input.menu_delta;
    if (!input.move_active) return 0;
    const auto facing = static_cast<sim_field::Facing>(input.move_facing & 7u);
    if (facing == sim_field::Facing::Up || facing == sim_field::Facing::Left) return -1;
    if (facing == sim_field::Facing::Down || facing == sim_field::Facing::Right) return 1;
    return 0;
}

[[nodiscard]] u32 WrapCursor(u32 current, i8 delta, u32 count) noexcept {
    if (count == 0u) return 0u;
    const i64 next = (static_cast<i64>(current) + static_cast<i64>(delta)) % static_cast<i64>(count);
    return static_cast<u32>(next < 0 ? (next + static_cast<i64>(count)) : next);
}

[[nodiscard]] sim_battle::TargetSpec DefaultSpellTarget(const sim_battle::SpellPipelineRunner& spells, u32 ability,
                                                        const sim_battle::Combatant& caster, u32 opponent) {
    using namespace sim_battle;
    const auto spec = spells.ResolveSpec(ability);
    if (!spec) return TargetSpec::SingleSlot(opponent);
    const auto flags = spec->targeting_flags;
    const bool offense = (flags & kAbilityTargetOpponent) != 0u;
    if ((flags & kAbilityTargetAll) == 0u)
        return offense ? TargetSpec::SingleSlot(opponent) : TargetSpec::SelfTarget(caster.slot);
    if ((flags & kAbilityTargetBothSides) != 0u && (flags & kAbilityTargetSelect) == 0u) return TargetSpec::Everyone();
    return offense ? TargetSpec::AllEnemies() : TargetSpec::AllParty();
}

constexpr u32 kRunCommand = 3u;
constexpr u32 kAbilityCommand = 1, kItemCommand = 4, kGeneCommand = 5, kExamineCommand = 6;

const sim_battle::Combatant* NextActor(const sim_battle::BattleState& battle, usize queued) {
    for (const auto& actor : battle.combatants) {
        if (!actor.IsPlayer() || !actor.CanAct()) continue;
        if (!queued) return &actor;
        --queued;
    }
    return nullptr;
}

u32 SelectItem(const sim_party::InventoryBag& bag, u32 selected, i8 delta) {
    const auto& items = bag.categories.front();
    if (items.empty()) return 0;
    const auto found = std::ranges::find(items, selected, &sim_party::InventoryStack::item_id);
    auto index = found == items.end() ? 0u : static_cast<u32>(found - items.begin());
    const auto count = static_cast<u32>(items.size());
    for (usize i = 0; i < items.size(); ++i) {
        index = WrapCursor(index, delta, count);
        const auto& stack = items[index];
        if (stack.item_id && stack.count > 0) return stack.item_id;
        if (!delta) delta = 1;
    }
    return 0;
}

void SelectOption(BattlePhaseState& plan, const sim_battle::Combatant& actor,
                  const sim_party::PartySimulationState& party, i8 delta) {
    if (plan.command_cursor == kItemCommand) {
        plan.option = SelectItem(party.inventory, plan.option, delta);
    } else if (plan.command_cursor == kGeneCommand) {
        for (usize i = 0; i < sim_rules::kDragonGeneCount; ++i) {
            plan.option = WrapCursor(plan.option, delta, sim_rules::kDragonGeneCount);
            if (party.HasUnlockedGene(plan.option)) break;
            if (!delta) delta = 1;
        }
    } else if (plan.command_cursor == kAbilityCommand && !actor.known_abilities.empty()) {
        const auto& abilities = actor.known_abilities;
        const auto found = std::ranges::find(abilities, plan.option);
        const auto index = found == abilities.end() ? 0u : static_cast<u32>(found - abilities.begin());
        plan.option = abilities[WrapCursor(index, delta, static_cast<u32>(abilities.size()))];
    }
}

void SelectTarget(BattlePhaseState& plan, const sim_battle::BattleState& state, i8 delta) {
    if (!delta || state.combatants.empty()) return;
    const auto& actors = state.combatants;
    const auto current = std::ranges::find(actors, static_cast<u32>(plan.target), &sim_battle::Combatant::slot);
    auto index = current == actors.end() ? 0u : static_cast<u32>(current - actors.begin());
    for (usize i = 0; i < actors.size(); ++i) {
        index = WrapCursor(index, delta, static_cast<u32>(actors.size()));
        const auto& actor = actors[index];
        if (!actor.active || actor.escaped) continue;
        if (plan.command_cursor == kItemCommand && !actor.IsPlayer()) continue;
        if (plan.command_cursor != kItemCommand && plan.command_cursor != kAbilityCommand && actor.IsPlayer()) continue;
        plan.target = static_cast<i32>(actor.slot);
        return;
    }
}

sim_battle::BattleAction AimedCommand(const sim_battle::Combatant& actor, const SessionInput& input,
                                      const BattlePhaseState& plan, const sim_battle::BattleMachine& battle,
                                      i32 selected) {
    using sim_battle::BattleCommandType;
    using sim_battle::TargetSpec;
    const auto cursor = plan.command_cursor;
    const auto& actors = battle.State().combatants;
    const auto enemy = std::ranges::find_if(actors, [](const auto& c) { return !c.IsPlayer() && c.IsAlive(); });
    if (enemy == actors.end()) return {};
    const auto target = TargetSpec::SingleSlot(selected >= 0 ? static_cast<u32>(selected) : enemy->slot);
    if (!input.battle_ability_id && cursor != kAbilityCommand)
        return {actor.slot, cursor == kExamineCommand ? BattleCommandType::Examine : BattleCommandType::Attack, target};
    const auto ability = input.battle_ability_id ? input.battle_ability_id : plan.option;
    const auto aim = DefaultSpellTarget(battle.Spells(), ability, actor, enemy->slot);
    return {actor.slot, BattleCommandType::Ability,
            selected >= 0 &&
                    (aim.scope == sim_battle::TargetScope::Single || aim.scope == sim_battle::TargetScope::Self)
                ? target
                : aim,
            ability};
}

sim_battle::BattleAction PartyCommand(const sim_battle::Combatant& actor, const SessionInput& input,
                                      const BattlePhaseState& plan, const sim_battle::BattleMachine& battle) {
    using sim_battle::BattleCommandType;
    using sim_battle::TargetSpec;
    const auto self = TargetSpec::SelfTarget(actor.slot);
    const auto cursor = plan.command_cursor;
    if (input.battle_escape || cursor == kRunCommand) return {actor.slot, BattleCommandType::Escape, self};
    if (input.battle_defend || cursor == 2u) return {actor.slot, BattleCommandType::Defend, self};
    const auto selected = input.battle_target_slot >= 0 ? input.battle_target_slot : plan.target;
    if (input.battle_item_id || cursor == kItemCommand)
        return {.actor_slot = actor.slot,
                .command = BattleCommandType::Item,
                .target = selected < 0 ? self : TargetSpec::SingleSlot(static_cast<u32>(selected)),
                .item_id = input.battle_item_id ? input.battle_item_id : plan.option};
    if (cursor == kGeneCommand) {
        if (actor.IsDragonForm()) return {actor.slot, BattleCommandType::DragonRevert, self};
        return {.actor_slot = actor.slot,
                .command = BattleCommandType::DragonAccession,
                .target = self,
                .dragon_genes = {static_cast<u8>(plan.option)}};
    }
    return AimedCommand(actor, input, plan, battle, selected);
}

void AdvanceSpellPresentation(SceneActorStateSnapshot& current, SceneActorStateSnapshot& previous, bool same_round,
                              std::vector<SpellImpact>&& hits) {
    if (!hits.empty()) {
        current.spells.start_tick = current.tick;
        current.spells.hits = std::move(hits);
        if (std::ranges::any_of(current.actors, [](const auto& actor) { return !actor.visible; }))
            current.spells.prior_actors = previous.actors;
        return;
    }
    auto& prior = previous.spells;
    if (!same_round || prior.hits.empty()) return;
    const auto age = current.tick - prior.start_tick;
    std::erase_if(prior.hits, [age](const SpellImpact& hit) {
        const auto& recipes = visuals::kSpellVisualRecipes;
        return hit.ability_id >= recipes.size() || age >= recipes[hit.ability_id].active_ticks;
    });
    if (!prior.hits.empty()) current.spells = std::move(prior);
}

void AppendSpellImpacts(const sim_battle::BattleTurnResult& turn, std::vector<SpellImpact>& impacts) {
    if (!turn.executed || turn.command != sim_battle::BattleCommandType::Ability) return;
    for (const auto& hit : turn.hits) {
        if (hit.hit_landed) impacts.push_back({turn.resolved_ability_id, turn.actor_slot, hit.target_slot});
    }
}

bool QueueOrder(const sim_battle::BattleMachine& battle, BattlePhaseState& plan, const SessionInput& input,
                const sim_party::PartySimulationState& party) {
    using sim_battle::BattleCommandType;
    const auto& state = battle.State();
    const auto* actor = NextActor(state, plan.orders.size());
    if (actor) SelectOption(plan, *actor, party, input.option_delta);
    SelectTarget(plan, state, input.target_delta);
    if (input.cancel && !plan.orders.empty()) {
        plan.orders.pop_back();
        return false;
    }
    if (!input.confirm && !input.battle_defend && !input.battle_escape && !input.battle_ability_id &&
        !input.battle_item_id)
        return false;
    if (!actor) return state.living_party_count != 0;
    auto order = PartyCommand(*actor, input, plan, battle);
    if (order.command == BattleCommandType::Item) {
        const auto reserved = std::ranges::count(plan.orders, order.item_id, &sim_battle::BattleAction::item_id);
        if (sim_party::CountInventoryItem(party.inventory, sim_party::ItemCategory::Item, order.item_id) <= reserved)
            return false;
    }
    if (order.command == BattleCommandType::DragonAccession && !party.HasUnlockedGene(plan.option)) return false;
    if (!battle.Query(order).allowed) return false;
    plan.orders.push_back(std::move(order));
    plan.command_cursor = 0;
    plan.option = 0;
    plan.target = -1;
    return !NextActor(state, plan.orders.size());
}

void AdvancePlayClock(sim_party::PartySimulationState& party) noexcept {
    constexpr u32 kSecondsPerMinute = 60u;
    constexpr u32 kMinutesPerHour = 60u;
    constexpr u32 kMaxPlayHours = 9999u;
    ++party.play_frames;
    if (party.play_frames >= kSimulationHz) {
        party.play_frames = 0u;
        ++party.play_seconds;
        if (party.play_seconds >= kSecondsPerMinute) {
            party.play_seconds = 0u;
            ++party.play_minutes;
            if (party.play_minutes >= kMinutesPerHour) {
                party.play_minutes = 0u;
                if (party.play_hours < kMaxPlayHours) ++party.play_hours;
            }
        }
    }
}

void AppendAudioFrame(const AudioProjectionResult& audio, sim::RenderFrameOutput& out) {
    using Kind = sim::AudioCommand::Kind;
    out.audio_mix_quality = audio.mix_quality;
    out.audio_sfx_ducking = audio.sfx_ducking_enabled ? 1u : 0u;
    out.audio_commands.reserve(1u + audio.music_commands.size() + audio.sounds.size());
    out.audio_commands.push_back({.kind = Kind::SetReverb, .param = audio.reverb_preset, .mode = audio.reverb_mode});
    for (const auto& music : audio.music_commands) {
        if (music.kind == MusicCommandKind::Play) {
            out.audio_commands.push_back({
                .kind = Kind::PlayMusic,
                .id = music.track_id,
                .gain = music.gain,
                .param = music.fade_ms,
                .loop = music.loop,
            });
        } else {
            out.audio_commands.push_back({.kind = Kind::StopMusic, .param = music.fade_ms});
        }
    }
    for (const auto& sound : audio.sounds) {
        out.audio_commands.push_back({
            .kind = Kind::PlaySound,
            .id = sound.sound_id,
            .gain = sound.gain,
            .pitch = sound.pitch,
            .pan = sound.pan,
            .position = {sound.position.x, sound.position.y, sound.position.z},
            .spatial = sound.spatial,
        });
    }
}

void AppendUiFrame(UiViewSnapshot&& ui, sim::RenderFrameOutput& out) {
    // A standalone frame has no record of the destination's previous document.
    out.active_mode = std::move(ui.phase_name);
    const StrView document = ui.Document();
    out.ui_commands.hide_screens.reserve(UiViewSnapshot::ManagedScreens().size());
    for (const StrView id : UiViewSnapshot::ManagedScreens()) {
        if (id != document) out.ui_commands.hide_screens.emplace_back(id);
    }
    if (!document.empty()) {
        out.ui_commands.show_screens.push_back(std::move(ui.active_screen_id));
    } else {
        const f32 width = static_cast<f32>(ui.viewport_width);
        const f32 height = static_cast<f32>(ui.viewport_height);
        constexpr auto kShadow = UiTextCommand::kShadowColor;
        for (auto& text : ui.text_commands) {
            out.labels.push_back({
                .x = text.x / width,
                .y = text.y / height,
                .height = UiTextCommand::kLineHeight * text.font_scale / height,
                .text = std::move(text.utf8),
                .rgba = {text.color.r, text.color.g, text.color.b, text.color.a},
                .layer = text.layer,
                .has_explicit_shadow = true,
                .shadow_enabled = true,
                .shadow_rgba = {kShadow.r, kShadow.g, kShadow.b, kShadow.a},
            });
        }
    }
    out.ui_commands.bindings.reserve(ui.bindings.size());
    for (auto& b : ui.bindings) {
        auto& upd = out.ui_commands.bindings.emplace_back();
        upd.key = std::move(b.key);
        if (b.kind == sdk::kUIBool) {
            upd.kind = sim::UIBindingUpdate::Kind::Bool;
            upd.flag = b.flag_val;
        } else if (b.kind == sdk::kUIInt) {
            upd.kind = sim::UIBindingUpdate::Kind::Int;
            upd.integer = b.int_val;
        } else if (b.kind == sdk::kUIFloat) {
            upd.kind = sim::UIBindingUpdate::Kind::Float;
            upd.number = b.float_val;
        } else {
            upd.kind = sim::UIBindingUpdate::Kind::Text;
            upd.text = std::move(b.text_val);
        }
    }
}

constexpr u8 kMinePanFrames = 144u;
constexpr i16 kZoomStep = 8;
constexpr u16 kZoomTicks = 2u * (kMinePanFrames + 1u);
constexpr i32 kMineStartX = MineEntrance::kX * sim_field::kCoordOne;
constexpr i32 kMineStartY = MineEntrance::kY * sim_field::kCoordOne;

i32 ScrollFrames(const assets::import::ScrollRamp& route) {
    if (route.mode >= sim_field::kRouteSpeedScaleCount || route.facing >= sim_field::kFacingCount) return 0;
    const auto offset = sim_field::kFacingOffsets[route.facing];
    const i32 speed = std::max(std::abs(offset.x), std::abs(offset.y)) * sim_field::kRouteSpeedScale[route.mode];
    return speed ? (sim_field::kCoordOne / 2 / speed) * route.steps : 0;
}

// Game_ChangeArea runs the field during the 16-frame fade (0x7fff at -0x800 per frame).
// Scene_RunWhelpAwakening starts the zoom only after that wait. Timers here are 60 Hz session ticks.
void AdvanceMineCamera(sim_field::FieldEngine& field, const assets::import::ScrollRamp& route) {
    auto& sc = field.Sequencer().State();
    constexpr u8 kAwaitEvent = 3u;
    --sc.timer;
    if (sc.timer % 2u != 0u) return;
    auto& camera = field.Camera();
    auto& cam = camera.State();
    const auto duration = ScrollFrames(route);
    const i32 elapsed = (MineEntrance::kFadeTicks + (sc.sub_step ? kZoomTicks : 0) - sc.timer) / 2;
    if (elapsed > 0 && elapsed <= duration) {
        // F3 interpolates the scroll actor in signed 16.16, including fractions lost by integer height_delta.
        const i64 origin = field.Map().SampleHeight(kMineStartX, kMineStartY);
        const i64 velocity = (route.height - origin) * sim_field::kCoordOne / duration;
        const i64 height = origin * sim_field::kCoordOne + velocity * elapsed;
        camera.AdvanceScrollHeight(
            static_cast<i16>(static_cast<u32>(height) >> static_cast<u32>(sim_field::kCoordShift)));
    }
    (void)camera.Step();
    if (!sc.sub_step && !sc.timer) {
        sc.sub_step = 1u;
        sc.timer = kZoomTicks;
    } else if (sc.sub_step) {
        cam.offset_z = static_cast<i16>(sc.timer / 2 * kZoomStep);
        if (!sc.timer) sc.sub_step = kAwaitEvent;
    }
}

void AdvanceFieldRoutes(sim_field::FieldEngine& field, const CachedEmiAreaAsset& area, bool first) {
    auto& pool = field.Actors();
    sim_field::ScriptRuntimeContext ctx{.map = &field.Map(), .actors = &pool};
    for (const auto& live : pool.Values()) {
        if (!live.route || live.route->setup_index >= area.setup.size()) continue;
        const auto& entry = area.setup[live.route->setup_index];
        if (entry.actor.script_index != live.script_index || entry.actor.scene_record_id != live.scene_record_id)
            continue;
        auto& actor = *pool.FindBySlot(live.slot_index);
        auto& ticks = actor.route->pose_ticks;
        if (!first && ++ticks % 2u != 0u) continue;
        const auto old = actor.direction;
        sim_field::ActorScriptVm::AdvanceRoute(actor, entry.route, ctx);
        if (!first && actor.direction != old) {
            // Script_Request retains the current step on a reflection and restarts a different clip.
            constexpr u8 kMirroredWalkSum = 3u * sim_field::kFacingCount;
            ticks = old + actor.direction == kMirroredWalkSum ? ticks - 2u : 0u;
        }
    }
}

bool StepMineEntrance(sim_field::FieldEngine& field, const SceneProjector& scene) {
    const auto& sc = field.Sequencer().State();
    if (!(field.GameFlags() & sim_field::kGameFlagScriptActive) || field.CurrentAreaId() != MineEntrance::kArea ||
        sc.scenario_id || sc.step != MineEntrance::kStep || !sc.timer || sc.sub_step > 1u)
        return false;
    const auto route = scene.EntryScroll(MineEntrance::kArea);
    if (!route) return false;
    AdvanceMineCamera(field, *route);
    return true;
}

} // namespace

Opt<sim_field::FieldCamera> MineEntrance::Camera(const sim_field::FieldMapGrid& map, const SceneProjector& scene) {
    const auto route = scene.EntryScroll(kArea);
    if (!route || map.Width() <= kX || map.Height() <= kY) return {};
    const i32 frames = ScrollFrames(*route);
    if (frames <= 0 || frames > (kFadeTicks + kZoomTicks) / 2) return {};
    const auto offset = sim_field::kFacingOffsets[route->facing];
    const auto scale = sim_field::kRouteSpeedScale[route->mode];
    sim_field::FieldCamera camera;
    camera.Reset(kMineStartX, kMineStartY, map.SampleHeight(kMineStartX, kMineStartY));
    camera.ConfigureWalkScroll(kMineStartX, kMineStartY, offset.x * scale, offset.y * scale, 0, static_cast<u8>(frames),
                               route->facing, route->mode);
    auto& cam = camera.State();
    if (cam.scroll_x_fixed < 0 || cam.scroll_y_fixed < 0 || cam.scroll_x_fixed >= map.Width() * sim_field::kCoordOne ||
        cam.scroll_y_fixed >= map.Height() * sim_field::kCoordOne)
        return {};
    constexpr i16 kInitialYaw = 848;
    cam.moving = true;
    cam.angle.vz = kInitialYaw;
    cam.offset_z = kMinePanFrames * kZoomStep;
    camera.BeginPanAngle({cam.angle.vx, cam.angle.vy, sim_field::kCameraRestYaw}, kMinePanFrames);
    return camera;
}

ModernGameSession::ModernGameSession(EnhancementPolicy policy, u32 rng_seed)
    : m_policy(policy), m_runtime(), m_luau(m_runtime),
      m_rules(&m_runtime.Rules(), sim_rules::RuleLimits::UnlockedModern()),
      m_party(sim_party::PartyLimits::UnlockedModern()), m_battle(sim_rules::RuleLimits::UnlockedModern(), &m_catalog,
                                                                  &m_runtime.Rules(), &m_runtime.EventsBus(), &m_luau),
      m_fishing(&m_catalog, sim_rules::RuleLimits::UnlockedModern(), &m_runtime.EventsBus()),
      m_fairy_village(&m_catalog, sim_rules::RuleLimits::UnlockedModern(), &m_runtime.Rules(), &m_runtime.EventsBus()),
      m_field(sim_field::FieldLimits::UnlockedModern()), m_rng(rng_seed) {
    BindInternalServices();
    SyncSubsystemPolicies();
}

void ModernGameSession::BindInternalServices() {
    m_dialogue.AttachCatalog(&m_i18n_catalog);
    m_battle.SetCatalog(&m_catalog);
    m_battle.SetRuleRegistry(&m_runtime.Rules());
    m_battle.SetEventBus(&m_runtime.EventsBus());

    sim_field::FieldEngineServices fsvc{};
    fsvc.catalog = &m_catalog;
    fsvc.party = &m_party;
    fsvc.world = &m_world;
    fsvc.phases = &m_phases;
    fsvc.rules = &m_rules;
    fsvc.luau = (!m_policy.IsVanilla() && m_policy.mod_hooks) ? &m_luau : nullptr;
    m_field.BindServices(fsvc);
}

void ModernGameSession::SyncSubsystemPolicies() {
    const bool classic = m_policy.IsVanilla() || !m_policy.extended_limits;
    const auto rule_limits = classic ? sim_rules::RuleLimits::Classic1to1() : sim_rules::RuleLimits::UnlockedModern();
    const auto party_limits =
        classic ? sim_party::PartyLimits::Classic1to1() : sim_party::PartyLimits::UnlockedModern();
    const auto field_limits =
        classic ? sim_field::FieldLimits::Classic1to1() : sim_field::FieldLimits::UnlockedModern();

    m_rules.SetLimits(rule_limits);
    m_party.limits = party_limits;
    m_battle.SetLimits(rule_limits);
    m_fishing.SetLimits(rule_limits);
    m_fairy_village.SetLimits(rule_limits);
    m_field.SetLimits(field_limits);

    const bool use_luau = !m_policy.IsVanilla() && m_policy.mod_hooks;
    m_battle.SetLuauHost(use_luau ? &m_luau : nullptr);
    m_dialogue.SetVanillaBypass(m_policy.IsVanilla() || !m_policy.i18n);
    BindInternalServices();
}

void ModernGameSession::SetPolicy(EnhancementPolicy policy) {
    m_policy = policy;
    SyncSubsystemPolicies();
}

void ModernGameSession::LoadCatalog(data::PrototypeCatalog catalog) {
    m_catalog = std::move(catalog);
    (void)m_catalog.RecomputeDigest();
    sim_party::SeedRosterFromCatalog(m_party, m_catalog);
    m_fishing.SyncCatalogMetadata();
    BindInternalServices();
}

::core::Expected<void, Str> ModernGameSession::LoadCatalogWithMods(data::PrototypeCatalog catalog,
                                                                   const sdk::HostServiceTable* services) {
    if (m_policy.i18n) {
        if (const char* locale = sdk::ActiveLocale(services); locale && *locale)
            (void)m_i18n_catalog.SetActiveLocaleTag(locale);
    }
    // Character patches must land before the initial roster is seeded.
    if (m_policy.mod_hooks && sdk::SupportsVFS(services) && (services->capability_flags & sdk::kServiceCapPackVFS)) {
        if (auto result = ApplyScriptPacks(catalog, services, {}); !result) return result;
    }
    LoadCatalog(std::move(catalog));
    return {};
}

::core::Expected<void, Str> ModernGameSession::ApplyScriptPacks(data::PrototypeCatalog& catalog,
                                                                const sdk::HostServiceTable* services,
                                                                ::core::Span<const sdk::StrView> requested) {
    const auto entries = sim::ReadScriptPackOrder(services, requested);
    if (!entries) return std::unexpected(entries.error());
    const auto locale = m_policy.i18n ? m_i18n_catalog.ActiveLocaleTag() : Str{};
    auto strings = sim::ReadPackTranslations(services, *entries, locale);
    if (!strings) return std::unexpected(strings.error());
    SceneProjector staged;
    if (auto result = staged.AttachFieldPacks(services, *entries); !result) return result;
    // A data-only pack must leave the typed disc catalog and its digest untouched.
    // Once scripts have been activated an empty selection must still remove their hooks.
    const auto has_scripts = [&](const Str& prefix) {
        sdk::FileStat info{};
        const auto path = prefix + "/scripts";
        return !sdk::HostServices{services}.VFS().StatFile(path.c_str(), &info) || info.exists;
    };
    if (m_pack_base || std::ranges::any_of(*entries, has_scripts)) {
        const bool reload = m_pack_base != nullptr;
        const auto previous = m_luau.Prototypes();
        if (!m_pack_base) {
            bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
            sim_battle::RegisterBattleScriptRulePipelines(m_runtime.Rules());
            catalog.ExportToPrototypeDb(m_luau.Prototypes(), "disc_compiler");
        }
        if (auto result = sim::ActivateScriptPacks(services, *entries, m_luau, m_pack_base); !result) return result;
        catalog.SyncFromPrototypeDb(m_luau.Prototypes(), reload ? &previous : nullptr);
    }
    if (m_policy.i18n) m_i18n_catalog.SetModStrings(std::move(*strings));
    m_scene_projector.ReplaceFieldMaterials(std::move(staged));
    return {};
}

::core::Expected<void, Str> ModernGameSession::ReloadMods(const sdk::HostServiceTable* services,
                                                          ::core::Span<const sdk::StrView> requested) {
    if (!m_policy.mod_hooks) return std::unexpected(Str{"Script reload is disabled"});
    if (auto result = ApplyScriptPacks(m_catalog, services, requested); !result) return result;
    // Keep progress and the active field. Only derived catalog metadata needs refreshing.
    m_fishing.SyncCatalogMetadata();
    return {};
}

void ModernGameSession::RefreshActorSnapshot() noexcept {
    ActorCaptureContext ctx{};
    // The modern battle formation is centered at its own origin, independent of field scroll.
    ctx.field = m_policy.hd_lighting && m_phases.Current() == sim_world::GamePhase::Battle ? nullptr : &m_field;
    ctx.battle = &m_battle.State();
    ctx.fishing = &m_fishing.State();
    ctx.party = &m_party;
    ctx.world_nav = &m_world.State();
    ctx.fairy_village = &m_fairy_village.State();
    ctx.catalog = &m_catalog;
    ctx.phase = ScenePhase(m_phases, m_field.CurrentAreaId());
    ctx.tick = m_tick_count;
    ctx.cut_epoch = m_curr_actors.cut_epoch;
    SceneProjector::RefreshActors(ctx, m_curr_actors);
}

void ModernGameSession::NotifyCameraCut() noexcept {
    ++m_cut_epoch;
    ++m_curr_actors.cut_epoch;
    RefreshActorSnapshot();
    m_prev_actors = m_curr_actors;
}

bool ModernGameSession::TransitionPhase(const sim_world::PhaseTransitionRequest& req) {
    const auto delta = m_phases.Execute(req);
    if (!delta.executed) return false;
    if (delta.current_phase == sim_world::GamePhase::Battle && delta.op != sim_world::PhaseTransitionOp::Pop)
        m_battle_state = {};
    NotifyCameraCut();
    return true;
}

sim_party::ActionDelta ModernGameSession::ExecutePartyAction(sim_party::ActionPayload payload) {
    sim_party::PartyActionContext ctx{
        .state = &m_party,
        .catalog = &m_catalog,
        .rules = &m_rules,
    };
    sim_party::GameAction action{ctx, payload};
    return action.Execute();
}

sim_field::FieldDelta ModernGameSession::ExecuteFieldAction(sim_field::FieldActionPayload payload) {
    sim_field::FieldAction action{&m_field, payload};
    auto delta = action.Execute();
    for (const auto& cue : delta.events.audio_cues) {
        m_pending_field_audio.push_back(cue);
    }
    return delta;
}

void ModernGameSession::StepTitle(const SessionInput& input) {
    ++m_title_state.elapsed_ticks;
    const i8 delta = ResolveMenuDelta(input);
    if (delta != 0) {
        m_title_state.menu_cursor = WrapCursor(m_title_state.menu_cursor, delta, kTitleMenuOptionCount);
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    }
    if (input.confirm) {
        m_title_state.new_game_started = true;
        if (m_party.roster.empty() && !m_catalog.Empty()) {
            sim_party::SeedRosterFromCatalog(m_party, m_catalog);
        }
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlayBgm, .cue_id = kBgmFieldStart});
        const bool to_world =
            (m_title_state.menu_cursor == 1u) &&
            (sim_world::FindWorldMapRegion(m_world.State().current_area_id) < sim_world::kWorldMapRegionCount);
        const auto target_phase = to_world ? sim_world::GamePhase::WorldMap : sim_world::GamePhase::Field;
        const u32 target_area = m_field.CurrentAreaId() != 0u ? m_field.CurrentAreaId() : 1u;
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Replace, target_phase, target_area, 0u});
    }
}

void ModernGameSession::StepFieldWalk(const SessionInput& input) {
    using sim_field::MemberMotionMode;
    auto* leader = m_field.Leader();
    if (!leader) return;
    if (leader->motion_mode != MemberMotionMode::Walking || leader->timer == 0u) {
        const bool continuing = leader->motion_mode == MemberMotionMode::Walking && input.move_facing == leader->facing;
        for (auto& pm : m_field.PartyMembers()) {
            if (pm.motion_mode == MemberMotionMode::Walking) pm.motion_mode = MemberMotionMode::Idle;
        }
        const sim_field::WalkFieldPayload walk{
            .facing = input.move_facing,
            .dash = input.dash,
            .advance_full_step = false,
        };
        if (!input.move_active || !ExecuteFieldAction(walk).executed) {
            if (input.move_active) {
                leader->facing = input.move_facing % sim_field::kFacingCount;
                m_world.State().facing = leader->facing;
            }
            m_walk_ticks = 0u;
            return;
        }
        if (!continuing) m_walk_ticks = 0u;
        PreparePartyWalk(m_field, *leader);
    }

    // Dash advances the animation twice per retail frame. A direction change starts a fresh script.
    m_walk_ticks += leader->speed_index >= sim_field::kWalkSpeedDash ? 2u : 1u;
    AdvancePartyWalk(m_field);
    auto& world = m_world.State();
    world.current_area_id = m_field.CurrentAreaId();
    world.x_fixed = leader->x_fixed;
    world.y_fixed = leader->y_fixed;
    world.facing = leader->facing;
    if (leader->timer == 0u) {
        sim_field::FieldEventBatch events;
        m_field.EvaluateFloorAndStatusStep(0u, events);
        m_pending_field_audio.insert(m_pending_field_audio.end(), events.audio_cues.begin(), events.audio_cues.end());
    }
}

void ModernGameSession::StartFieldRoutes() {
    const auto* area = m_scene_projector.AttachedArea(m_field.CurrentAreaId());
    if (!area) return;
    const SceneProjectionInput input{.field = &m_field, .party = &m_party};
    for (auto actor : area->EntryRoutes(input)) (void)m_field.Actors().Spawn(actor);
    // Area_RunFrame dispatches actors before the first projected camera update.
    AdvanceFieldRoutes(m_field, *area, true);
}

void ModernGameSession::StepFieldControl(const SessionInput& input) {
    auto& camera = m_field.Camera();
    const auto& state = camera.State();
    if (!state.pan.active && !(m_field.GameFlags() & sim_field::kGameFlagScriptActive)) {
        const bool at_rest =
            state.angle.vz == sim_field::kCameraRestYaw && state.angle.vx == sim_field::kCameraRestPitch;
        if ((input.viewing || !at_rest) && camera.OrbitByInput(input.viewing, input.orbit_y < 0, input.orbit_y > 0,
                                                               input.orbit_x < 0, input.orbit_x > 0))
            (void)camera.EaseToRest();
    }
    if (input.switch_leader) {
        (void)ExecuteFieldAction(sim_field::SwitchLeaderFieldPayload{});
    } else if (input.field_skill && !m_party.field_order.empty()) {
        const auto id = m_party.field_order.front();
        const auto form = id == MineEntrance::kWhelp ? CharacterForm::Whelp : static_cast<CharacterForm>(id);
        (void)ExecuteFieldAction(sim_field::PersonalFieldPayload{.form = form});
    } else if (input.jump) {
        (void)ExecuteFieldAction(sim_field::JumpFieldPayload{.facing = input.move_facing});
    } else {
        StepFieldWalk(input);
    }
}

namespace {
sim_field::PortalConditionalChoice Destination(const Placement& segment) {
    sim_field::PortalConditionalChoice out{};
    if (!segment.guard.clauses.empty()) {
        const auto& clause = segment.guard.clauses.back();
        if (!clause.negate && !clause.keys.empty()) {
            const auto key = clause.keys.front();
            out.flag_row = static_cast<u8>((key & FieldStory::kLocalFlagBankMask) >> FieldStory::kLocalFlagBankShift);
            out.flag_bit = static_cast<u8>(key & FieldStory::kLocalFlagBitMask);
        }
    }
    out.area_id = static_cast<u16>(segment.value);
    constexpr f32 kUnitsPerCell = 256.0f;
    out.x_raw = static_cast<u16>(segment.destination.x * kUnitsPerCell);
    out.y_raw = static_cast<u16>(segment.destination.y * kUnitsPerCell);
    out.facing = segment.direction;
    return out;
}

void AttachSegments(sim_field::FieldMapGrid& grid, Span<const Placement> segments) {
    std::vector<sim_field::PortalExitSpec> exits;
    std::vector<sim_field::SearchPickupSpec> pickups;
    std::vector<std::vector<sim_field::PortalConditionalChoice>> choices;
    for (usize i = 0; i < segments.size(); ++i) {
        const auto& p = segments[i];
        const auto origin = p.position - p.half_extent;
        const auto x = static_cast<i32>(origin.x);
        const auto y = static_cast<i32>(origin.y);
        const auto w = static_cast<i32>(2 * p.half_extent.x);
        const auto h = static_cast<i32>(2 * p.half_extent.y);
        if (p.kind == PlacementKind::Chest) {
            constexpr u32 kUnflagged = 512u;
            const auto category = static_cast<u32>(p.item_proto_id >> 32u);
            pickups.push_back({.id = p.id,
                               .flag_bit = static_cast<u16>(p.id >= kUnflagged ? std::numeric_limits<u8>::max() : p.id),
                               .x_fixed = x * sim_field::kCoordOne,
                               .y_fixed = y * sim_field::kCoordOne,
                               .is_zenny = !category,
                               .category = category ? category - 1u : 0u,
                               .item_id = static_cast<u32>(p.item_proto_id),
                               .zenny_amount = p.value,
                               .width = w,
                               .height = h});
        }
        if (p.kind != PlacementKind::Warp) continue;
        const auto d = Destination(p);
        sim_field::PortalExitSpec exit{x,         y,       std::max(w, h), static_cast<u8>(h > 1),
                                       d.area_id, d.x_raw, d.y_raw,        d.facing};
        if (!p.guard.clauses.empty()) {
            exit.target_area_id = std::numeric_limits<u16>::max();
            exit.choice_list_index = static_cast<u16>(choices.size());
            auto& list = choices.emplace_back();
            list.push_back(d);
            while (i + 1 < segments.size() && segments[i + 1].id == p.id) list.push_back(Destination(segments[++i]));
        }
        exits.push_back(exit);
    }
    grid.ReplaceTravel(std::move(exits), std::move(choices), std::move(pickups));
}
} // namespace

void ModernGameSession::BindTravel(const CachedEmiAreaAsset& area) {
    AttachSegments(m_field.Map(), area.travel.segments);
    std::vector<sim_world::EncounterZoneSpec> zones;
    std::vector<sim_world::AreaExitTrigger> triggers;
    std::vector<sim_world::WorldMapLandmark> landmarks;
    for (const auto& z : area.Zones())
        zones.push_back({static_cast<i32>(z.start.x), static_cast<i32>(z.start.y), static_cast<i32>(z.end.x) - 1,
                         static_cast<i32>(z.end.y) - 1, static_cast<u8>(z.encounter_rate), static_cast<u8>(z.room)});
    for (const auto& p : area.travel.landmarks) {
        if (p.fishing_spot)
            landmarks.push_back({.x = static_cast<i32>(p.position.x),
                                 .y = static_cast<i32>(p.position.y),
                                 .target_area_id = p.area,
                                 .is_fishing_spot = true});
    }
    for (const auto& link : m_field.Map().Portals()) {
        const auto d = m_field.Map().ResolvePortalAtCell(link.cx, link.cy, m_field.Flags());
        if (!d) continue;
        triggers.push_back({link.cx, link.cy, link.cx + (link.vertical_mode ? 0 : link.span - 1),
                            link.cy + (link.vertical_mode ? link.span - 1 : 0), d->target_area_id,
                            d->dest_x_fixed / sim_field::kCoordOne, d->dest_y_fixed / sim_field::kCoordOne,
                            d->dest_facing});
        if (std::ranges::any_of(area.travel.landmarks, [&](const auto& point) {
                return point.area == d->target_area_id && !point.fishing_spot;
            }))
            landmarks.push_back({link.cx, link.cy, d->target_area_id});
    }
    m_world.SetEncounterZones(std::move(zones));
    m_world.SetExitTriggers(std::move(triggers));
    m_world.SetLandmarks(std::move(landmarks));
}

void ModernGameSession::StepField(const SessionInput& input) {
    AdvancePlayClock(m_party);
    if (input.open_menu) {
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
        (void)TransitionPhase(
            {sim_world::PhaseTransitionOp::Push, sim_world::GamePhase::Camp, m_field.CurrentAreaId(), 0u});
        return;
    }
    if (input.open_world_map) {
        const u32 wm_area = m_world.State().current_area_id != 0u ? m_world.State().current_area_id : 16u;
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::WorldMap, wm_area, 0u});
        return;
    }
    if (const auto* area = m_scene_projector.AttachedArea(m_field.CurrentAreaId()))
        AdvanceFieldRoutes(m_field, *area, false);
    if (StepMineEntrance(m_field, m_scene_projector)) return;
    StepFieldNavigation(input);
}

void ModernGameSession::StepFieldNavigation(const SessionInput& input) {
    const auto* before = m_field.Leader();
    const auto x = before ? before->CellX() : 0;
    const auto y = before ? before->CellY() : 0;
    StepFieldControl(input);
    if (input.interact) (void)ExecuteFieldAction(sim_field::InteractFieldPayload{.search_cell = true});
    const auto* leader = m_field.Leader();
    if (leader && (input.interact || leader->CellX() != x || leader->CellY() != y))
        m_transition = m_field.TryResolvePortal(leader->CellX(), leader->CellY());
    if (leader && leader->motion_mode == sim_field::MemberMotionMode::Walking && leader->timer % 2u != 0u) return;
    (void)m_field.Camera().Step();
}

void ModernGameSession::StepDialogue(const SessionInput& input) {
    m_dialogue.Tick(1u);
    const auto& st = m_dialogue.State();
    if (st.mode == sim_world::DialogueStepMode::WaitingChoice && !st.choices.empty()) {
        const i8 delta = ResolveMenuDelta(input);
        if (delta != 0) {
            const u32 cur = st.selected_choice >= 0 ? static_cast<u32>(st.selected_choice) : 0u;
            const u32 next = WrapCursor(cur, delta, static_cast<u32>(st.choices.size()));
            if (m_dialogue.SelectChoice(next)) {
                EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
            }
        }
    }
    if (input.confirm) {
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
        if (m_dialogue.State().mode == sim_world::DialogueStepMode::Finished && m_phases.Depth() > 1u) {
            (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        } else {
            m_dialogue.Confirm();
        }
    } else if (input.cancel && m_phases.Depth() > 1u) {
        m_dialogue.Reset();
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
    }
}

void ModernGameSession::LeaveCamp() {
    EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
    if (m_phases.Depth() > 1u) {
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
    } else if (m_world.State().return_point.pending) {
        (void)m_world.LeaveCamp(&m_phases);
        NotifyCameraCut();
    } else {
        (void)TransitionPhase(
            {sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::Field, m_field.CurrentAreaId(), 0u});
    }
}

void ModernGameSession::StepCampItem(const SessionInput& input) {
    if (m_party.field_order.empty()) return;
    auto& camp = m_camp_state;
    camp.member = WrapCursor(camp.member, input.target_delta, static_cast<u32>(m_party.field_order.size()));
    camp.item = SelectItem(m_party.inventory, camp.item, input.option_delta);
    if (!input.confirm || !camp.item) return;
    const auto* member = m_party.FindCharacterById(m_party.field_order[camp.member]);
    if (!member) return;
    if (ExecutePartyAction(sim_party::UseItemPayload{member->record_slot, camp.item}).executed) {
        camp.item = SelectItem(m_party.inventory, camp.item, 0);
        EmitFieldAudioCue({.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
    }
}

void ModernGameSession::UpdateCampMenu(const SessionInput& input) {
    ++m_camp_state.elapsed_ticks;
    const i8 delta = ResolveMenuDelta(input);
    if (delta != 0) {
        m_camp_state.menu_cursor = WrapCursor(m_camp_state.menu_cursor, delta, kCampCommands.size());
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    }
    const auto cursor = m_camp_state.menu_cursor;
    if (input.cancel || (input.confirm && cursor == kCampLeave.slot))
        LeaveCamp();
    else if (cursor == kCampItem.slot)
        StepCampItem(input);
    else if (input.confirm)
        ConfirmCampCommand();
}

void ModernGameSession::ConfirmCampCommand() {
    switch (m_camp_state.menu_cursor) {
    case kCampRest.slot: {
        const auto rest = ExecutePartyAction(sim_party::CampRestPayload{.is_inn = false});
        if (rest.executed) {
            ++m_camp_state.rest_count;
            EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCampRest});
        }
        break;
    }
    case kCampFormation.slot: {
        const u8 next_form = static_cast<u8>((m_party.formation + 1u) % 6u);
        (void)ExecutePartyAction(sim_party::SetFormationPayload{.formation = next_form});
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
        break;
    }
    default:
        break;
    }
}

void ModernGameSession::Trade(const data::ShopPrototype& shop, data::ShopStockEntry item, u32 stock_count) {
    const auto category = static_cast<sim_party::ItemCategory>(item.category);
    const auto qty = m_shop_state.quantity;
    const auto tx =
        m_shop_state.sell_mode
            ? ExecutePartyAction(
                  sim_party::ShopSellPayload{.category = category, .item_id = item.item_index, .count = qty})
            : ExecutePartyAction(sim_party::ShopBuyPayload{
                  .shop_id = shop.retail_index, .category = category, .item_id = item.item_index, .count = qty});
    if (!tx.executed) return;
    ++m_shop_state.transactions_completed;
    if (m_shop_state.sell_mode && !sim_party::CountInventoryItem(m_party.inventory, category, item.item_index) &&
        m_shop_state.selected_stock_index + 1 == stock_count && stock_count > 1)
        --m_shop_state.selected_stock_index;
    m_shop_state.last_zenny_delta = tx.zenny_delta;
    EmitFieldAudioCue({.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeShopCoin});
}

void ShopPhaseState::SelectQuantity(const SessionInput& input) {
    if (input.toggle_sale || (input.shop_sell_mode && !sell_mode)) {
        sell_mode = !sell_mode;
        quantity = 1;
        selected_stock_index = 0;
    }
    if (input.shop_quantity > 0) quantity = input.shop_quantity;
    quantity = std::clamp<i64>(quantity + input.option_delta, 1, std::numeric_limits<i32>::max());
}

void ModernGameSession::StepShop(const SessionInput& input) {
    ++m_shop_state.elapsed_ticks;
    if (input.cancel) {
        EmitFieldAudioCue({.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
        if (m_phases.Depth() > 1) (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        return;
    }
    const auto* shop = ResolveShopPrototype(&m_catalog, m_active_shop_id);
    if (!shop) return;
    m_shop_state.SelectQuantity(input);
    const auto delta = ResolveMenuDelta(input);
    if (!delta && !input.confirm) return;
    u32 count = 0;
    VisitShopStock(*shop, &m_party, m_shop_state.sell_mode, [&](const auto&) { ++count; });
    if (!count) return;
    m_shop_state.selected_stock_index = WrapCursor(m_shop_state.selected_stock_index, delta, count);
    if (delta) EmitFieldAudioCue({.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    if (!input.confirm) return;
    u32 row = 0;
    data::ShopStockEntry entry{};
    VisitShopStock(*shop, &m_party, m_shop_state.sell_mode, [&](const auto& item) {
        if (row++ == m_shop_state.selected_stock_index) entry = item;
    });
    Trade(*shop, entry, count);
}

std::vector<SpellImpact> ModernGameSession::StepBattle(const SessionInput& input) {
    ++m_battle_state.elapsed_ticks;
    const i8 delta = ResolveMenuDelta(input);
    if (delta != 0) {
        m_battle_state.option = 0;
        m_battle_state.target = -1;
        m_battle_state.command_cursor = WrapCursor(m_battle_state.command_cursor, delta, kBattleCommandCount);
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    }

    if (!AcceptBattleInput(input)) return {};
    std::vector<SpellImpact> impacts;
    if (!QueueOrder(m_battle, m_battle_state, input, m_party)) return {};
    auto& orders = m_battle_state.orders;
    for (const auto& turn : m_battle.RunFullRound(orders)) {
        AppendSpellImpacts(turn, impacts);
        if (turn.executed && turn.command == sim_battle::BattleCommandType::Item) {
            const auto used = std::ranges::find(orders, turn.actor_slot, &sim_battle::BattleAction::actor_slot);
            if (used != orders.end()) (void)ExecutePartyAction(sim_party::RemoveItemPayload{.item_id = used->item_id});
        }
    }
    orders.clear();
    ++m_battle_state.rounds_stepped;
    EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeBattleAction});
    if (m_battle.State().outcome != sim_battle::BattleOutcome::InProgress) FinishBattle();
    return impacts;
}

bool ModernGameSession::AcceptBattleInput(const SessionInput& input) {
    const auto& bs = m_battle.State();
    if (bs.phase == sim_battle::BattlePhase::Uninitialized) {
        if (input.cancel && m_phases.Depth() > 1u) {
            (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        }
        return false;
    }

    if (bs.outcome != sim_battle::BattleOutcome::InProgress) {
        ++m_battle_state.pending_finish_ticks;
        if (input.confirm || input.cancel) {
            if (bs.outcome == sim_battle::BattleOutcome::Defeat) {
                m_phases.Reset(sim_world::GamePhase::Title, 0u);
                NotifyCameraCut();
            } else if (m_phases.Depth() > 1u) {
                (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
            } else {
                (void)TransitionPhase(
                    {sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::Field, m_field.CurrentAreaId(), 0u});
            }
        }
        return false;
    }

    return true;
}

void ModernGameSession::FinishBattle() {
    const auto& state = m_battle.State();
    const bool victory = state.outcome == sim_battle::BattleOutcome::Victory;
    const auto share = state.living_party_count ? state.reward_exp / state.living_party_count : 0;
    for (const auto& actor : state.combatants) {
        if (!actor.IsPlayer()) continue;
        auto* member = m_party.FindCharacterById(actor.character_id);
        if (!member) continue;
        member->hp = std::clamp<i64>(actor.hp, 0, member->derived_stats.max_hp);
        member->ap = std::clamp<i64>(actor.ap, 0, member->derived_stats.max_ap);
        member->status = actor.status;
        for (auto ability : actor.learned_skills) {
            m_party.MarkLearnedAbility(ability);
            if (!std::ranges::contains(member->abilities.skill, ability)) member->abilities.skill.push_back(ability);
        }
        if (victory && actor.IsAlive() && share > 0)
            (void)ExecutePartyAction(sim_party::GrantExpPayload{member->record_slot, share});
    }
    if (!victory) return;
    ++m_party.battle_count;
    if (state.reward_zenny > 0) (void)ExecutePartyAction(sim_party::AddZennyPayload{state.reward_zenny});
    for (const auto& drop : state.drops)
        (void)ExecutePartyAction(
            sim_party::AddItemPayload{static_cast<sim_party::ItemCategory>(drop.category), drop.item_id, drop.count});
    EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlayBgm, .cue_id = kBgmVictoryFanfare});
}

void ModernGameSession::StepWorldMap(const SessionInput& input) {
    ++m_world_map_state.elapsed_ticks;
    m_world_map_state.last_encounter_triggered = false;
    m_world_map_state.last_boat_arrived = false;
    AdvancePlayClock(m_party);

    const bool holy_mantle = m_party.HasActivePartyAccessory(16u);
    const bool bell_collar = m_party.HasActivePartyAccessory(17u);
    const auto mode = m_world.State().travel_mode;

    if (mode == sim_world::TravelMode::Boat || mode == sim_world::TravelMode::BlackShip) {
        StepVoyage(input, holy_mantle, bell_collar);
        return;
    }

    if (mode == sim_world::TravelMode::DesertCrossing) {
        if (input.menu_delta != 0) m_world.TurnCompass(input.menu_delta);
        if (input.move_active || input.confirm) {
            const auto res = m_world.StepDesert(1u, m_rng, &m_phases);
            ++m_world_map_state.steps_taken;
            m_world_map_state.last_encounter_triggered = res.encounter_triggered;
            EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeWorldStep});
        }
        return;
    }

    if (input.menu_delta != 0) {
        m_world.TurnCompass(input.menu_delta);
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    }
    if (input.open_menu) {
        const auto camp_res = m_world.EnterCamp(m_party.TestEventFlag(sim_party::kCampRestEventFlag), m_rng, &m_phases);
        if (camp_res.allowed) {
            EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
            NotifyCameraCut();
        }
        return;
    }
    if (input.move_active || input.confirm) StepOverland(input, holy_mantle, bell_collar);
}

void ModernGameSession::StepVoyage(const SessionInput& input, bool holy_mantle, bool bell_collar) {
    if (input.cancel) {
        if (m_world.DisembarkBoat(&m_phases)) {
            EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
            NotifyCameraCut();
        }
        return;
    }
    if (input.move_active || input.confirm) {
        const auto res = m_world.StepBoatVoyage(holy_mantle, bell_collar, m_rng, &m_phases);
        if (res.moved) {
            ++m_world_map_state.steps_taken;
            EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeWorldStep});
        }
        m_world_map_state.last_encounter_triggered = res.encounter_triggered;
        m_world_map_state.last_boat_arrived = res.boat_arrived;
        if (res.boat_arrived || res.encounter_triggered) NotifyCameraCut();
    }
}

void ModernGameSession::StepOverland(const SessionInput& input, bool holy_mantle, bool bell_collar) {
    const auto step = input.move_active ? sim_field::kFacingCellSteps[input.move_facing % sim_field::kFacingCount]
                                        : sim_field::Step2I8{};
    ++m_world_map_state.field_counter;
    const auto res = m_world.StepWorld(step.x, step.y, m_world_map_state.field_counter, input.confirm, holy_mantle,
                                       bell_collar, m_rng, &m_phases, true);
    if (res.moved) {
        ++m_world_map_state.steps_taken;
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeWorldStep});
    }
    m_world_map_state.last_encounter_triggered = res.encounter_triggered;
    if (res.entered_trigger) {
        m_transition = m_field.TryResolvePortal(m_world.State().CellX(), m_world.State().CellY());
    } else if (res.standing_landmark && input.confirm && res.standing_landmark->is_fishing_spot) {
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Push, sim_world::GamePhase::Fishing,
                               res.standing_landmark->target_area_id, 0u});
    }
}

void ModernGameSession::StepFishing(const SessionInput& input) {
    const auto fphase = m_fishing.State().phase;
    if (input.cancel &&
        (fphase == sim_minigames::FishingPhase::Idle || fphase == sim_minigames::FishingPhase::Landed ||
         fphase == sim_minigames::FishingPhase::LineBroke || fphase == sim_minigames::FishingPhase::Escaped)) {
        ++m_party.fishing_sessions;
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
        if (m_phases.Depth() > 1u) {
            (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        } else {
            (void)TransitionPhase(
                {sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::Field, m_field.CurrentAreaId(), 0u});
        }
        return;
    }

    if (fphase == sim_minigames::FishingPhase::Idle && (input.confirm || input.fishing.lock_cast)) {
        auto start_res =
            m_fishing.Execute(sim_minigames::FishingAction{.kind = sim_minigames::FishingActionKind::StartCast}, m_rng);
        for (const auto& cue : start_res.audio_cues) m_pending_fishing_audio.push_back(cue);
    } else if (fphase == sim_minigames::FishingPhase::CastSweep && (input.confirm || input.fishing.lock_cast)) {
        auto lock_res = m_fishing.Execute(
            sim_minigames::FishingAction{.kind = sim_minigames::FishingActionKind::LockCastPower}, m_rng);
        for (const auto& cue : lock_res.audio_cues) m_pending_fishing_audio.push_back(cue);
    }

    sim_minigames::FishingAction fact{};
    fact.kind = sim_minigames::FishingActionKind::TickFrame;
    fact.input = input.fishing;
    auto fres = m_fishing.Execute(fact, m_rng);
    for (const auto& cue : fres.audio_cues) {
        m_pending_fishing_audio.push_back(cue);
    }
}

void ModernGameSession::StepFairyVillage(const SessionInput& input) {
    ++m_fairy_village_state.elapsed_ticks;
    if (!m_fairy_village.State().initialized) {
        m_fairy_village.InitVillage(m_party.battle_count, m_rng);
    }
    m_fairy_village_state.selected_room_index = input.fairy_room_index;

    const u32 fairy_count = static_cast<u32>(m_fairy_village.State().fairies.size());
    const i8 delta = ResolveMenuDelta(input);
    if (delta != 0 && fairy_count > 0u) {
        m_fairy_village_state.selected_fairy_slot =
            WrapCursor(m_fairy_village_state.selected_fairy_slot, delta, fairy_count);
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCursor});
    }
    if (input.cancel) {
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeCancel});
        if (m_phases.Depth() > 1u) {
            (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        } else {
            (void)TransitionPhase(
                {sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::Field, m_field.CurrentAreaId(), 0u});
        }
        return;
    }
    if (input.confirm) {
        if (input.fairy_job_type != 0u) {
            sim_minigames::VillageAction act{};
            act.kind = sim_minigames::VillageActionKind::AssignJob;
            act.fairy_slot = m_fairy_village_state.selected_fairy_slot;
            act.job_type = input.fairy_job_type;
            (void)m_fairy_village.Execute(act, m_rng);
        } else {
            ++m_fairy_village_state.village_ticks_run;
            m_fairy_village.TickVillage(m_party.battle_count + m_fairy_village_state.village_ticks_run, m_rng);
        }
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeVillageChime});
    }
}

void ModernGameSession::StepCutscene(const SessionInput& input) {
    ++m_cutscene_state.elapsed_ticks;
    (void)m_field.Camera().Step();
    if (m_field.Sequencer().CutsceneActive()) {
        sim_field::FieldEventBatch ev{};
        if (m_field.Sequencer().StepCutscene(m_field.Flags(), ev, &m_phases)) {
            ++m_cutscene_state.steps_executed;
        }
        for (const auto& cue : ev.audio_cues) m_pending_field_audio.push_back(cue);
        for (const auto& ccue : ev.camera_cues) {
            (void)ExecuteFieldAction(sim_field::CameraFieldPayload{.cue = ccue});
        }
        if (!m_field.Sequencer().CutsceneActive()) {
            m_cutscene_state.completed = true;
        }
    } else {
        m_cutscene_state.completed = true;
        if ((input.confirm || input.skip_or_fast_forward) && m_phases.Depth() > 1u) {
            (void)TransitionPhase({sim_world::PhaseTransitionOp::Pop});
        }
    }
}

void ModernGameSession::StepEnding(const SessionInput& input) {
    const u32 step = input.skip_or_fast_forward ? 10u : 1u;
    const u32 total = std::max(m_ending_state.total_credits_ticks, 1u);
    if (m_ending_state.credits_tick == 0u) {
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlayBgm, .cue_id = kBgmEndingTheme});
    }
    m_ending_state.credits_tick = std::min(total, m_ending_state.credits_tick + step);
    m_ending_state.scroll_progress = static_cast<f32>(m_ending_state.credits_tick) / static_cast<f32>(total);
    m_ending_state.credits_complete = (m_ending_state.credits_tick >= total);

    if (m_ending_state.credits_complete && (input.confirm || input.cancel)) {
        m_ending_state = EndingPhaseState{};
        EmitFieldAudioCue(sim_field::AudioCue{.kind = sim_field::AudioCueKind::PlaySe, .cue_id = kSeConfirm});
        (void)TransitionPhase({sim_world::PhaseTransitionOp::Replace, sim_world::GamePhase::Title, 0u, 0u});
    }
}

void ModernGameSession::Step(const SessionInput& input) {
    if (m_tick_count == 0u && m_curr_actors.actors.empty()) RefreshActorSnapshot();
    const auto round = m_battle_state.rounds_stepped;
    m_pending_field_audio.clear();
    m_pending_fishing_audio.clear();

    std::vector<SpellImpact> impacts;
    switch (m_phases.Current()) {
    case sim_world::GamePhase::Title:
        StepTitle(input);
        break;
    case sim_world::GamePhase::Field:
        StepField(input);
        break;
    case sim_world::GamePhase::Dialogue:
        StepDialogue(input);
        break;
    case sim_world::GamePhase::Camp:
        UpdateCampMenu(input);
        break;
    case sim_world::GamePhase::Shop:
        StepShop(input);
        break;
    case sim_world::GamePhase::Battle:
        impacts = StepBattle(input);
        break;
    case sim_world::GamePhase::WorldMap:
        StepWorldMap(input);
        break;
    case sim_world::GamePhase::Fishing:
        StepFishing(input);
        break;
    case sim_world::GamePhase::FairyVillage:
        StepFairyVillage(input);
        break;
    case sim_world::GamePhase::Cutscene:
        StepCutscene(input);
        break;
    case sim_world::GamePhase::Ending:
        StepEnding(input);
        break;
    }

    ++m_tick_count;
    m_runtime.Events().Flush();
    std::swap(m_prev_actors, m_curr_actors);
    RefreshActorSnapshot();
    if (m_policy.hd_lighting && m_phases.Current() == sim_world::GamePhase::Battle)
        AdvanceSpellPresentation(m_curr_actors, m_prev_actors, round == m_battle_state.rounds_stepped,
                                 std::move(impacts));

    if (m_attestation_hook) {
        SessionTickAttestation att{};
        att.tick = m_tick_count;
        att.phase = m_phases.Current();
        att.digest = ComputeStateDigest();
        att.field_audio_cue_count = m_pending_field_audio.size();
        att.fishing_audio_cue_count = m_pending_fishing_audio.size();
        m_attestation_hook(att, *this);
    }
}

f64 ModernGameSession::AdvanceTime(f64 frame_dt_sec, const SessionInput& input) {
    const f64 clamped = std::clamp(frame_dt_sec, 0.0, kMaxFrameAccumulatorSeconds);
    m_accumulator_sec += clamped;
    while (m_accumulator_sec >= kFixedTickSecondsF64) {
        Step(input);
        m_accumulator_sec -= kFixedTickSecondsF64;
    }
    return std::clamp(m_accumulator_sec / kFixedTickSecondsF64, 0.0, 1.0);
}

void ModernGameSession::RenderVisualsInto(f64 alpha, u32 viewport_width, u32 viewport_height, ModernRenderFrame& frame,
                                          PreviewCamera preview_camera) const {
    const auto active_phase = m_phases.Current();

    SceneProjectionInput sin{};
    sin.phase = ScenePhase(m_phases, m_field.CurrentAreaId());
    if (sin.phase != active_phase) sin.overlay_phase = active_phase;
    sin.catalog = &m_catalog;
    sin.field = &m_field;
    sin.battle = &m_battle.State();
    sin.fishing = &m_fishing.State();
    sin.sprite_extensions = &m_sprite_extensions;
    sin.prev_snapshot = &m_prev_actors;
    sin.curr_snapshot = &m_curr_actors;
    sin.chrysm_props = m_chrysm_props;
    sin.dragon_gene_props = m_dragon_gene_props;
    sin.alpha = alpha;
    sin.party_walk_ticks = m_walk_ticks;
    sin.anim_time_sec = static_cast<f64>(m_tick_count) * kFixedTickSecondsF64 + alpha * kFixedTickSecondsF64;
    sin.viewport_width = viewport_width;
    sin.viewport_height = viewport_height;
    sin.time_of_day = m_time_of_day;
    sin.interior = m_interior;
    sin.party = &m_party;
    sin.world_nav = &m_world.State();
    sin.fairy_village = &m_fairy_village.State();

    sin.preview_camera = preview_camera;
    m_scene_projector.ProjectInto(sin, m_policy, frame.scene);
    m_shadow_projector.ProjectInto(frame.scene, sin.phase, m_policy, frame.shadows);

    UiProjectionInput uin{};
    uin.tick = m_tick_count;
    uin.area_id = frame.scene.area_id;
    uin.viewport_width = viewport_width;
    uin.viewport_height = viewport_height;
    uin.catalog = &m_catalog;
    uin.i18n_catalog = &m_i18n_catalog;
    uin.phases = &m_phases;
    uin.party = &m_party;
    uin.battle = &m_battle.State();
    if (const auto* actor = NextActor(*uin.battle, m_battle_state.orders.size())) uin.active_actor = actor->slot;
    uin.dialogue = &m_dialogue;
    uin.world_nav = &m_world.State();
    uin.fishing = &m_fishing.State();
    uin.fairy_village = &m_fairy_village.State();
    uin.active_shop_id = m_active_shop_id;
    uin.camp_rest_blocked = m_party.TestEventFlag(sim_party::kCampRestEventFlag);
    FillPhaseUiTelemetry(uin,
                         PhaseUiStateRefs{m_title_state, m_camp_state, m_shop_state, m_battle_state, m_world_map_state,
                                          m_fairy_village_state, m_cutscene_state, m_ending_state, m_field});

    AudioUiProjector::ProjectUiInto(uin, m_policy, frame.ui);
}

ModernRenderFrame ModernGameSession::Render(f64 alpha, u32 viewport_width, u32 viewport_height) const {
    ModernRenderFrame frame{};
    RenderVisualsInto(alpha, viewport_width, viewport_height, frame);
    ProjectAudioInto(frame.audio);
    return frame;
}

sim::RenderFrameOutput ModernGameSession::BuildRenderFrameOutput(f64 alpha, u32 viewport_width,
                                                                 u32 viewport_height) const {
    auto frame = Render(alpha, viewport_width, viewport_height);
    sim::RenderFrameOutput out{};
    const u32 area_id = frame.scene.area_id;
    SceneProjector::PopulateRenderFrameOutput(std::move(frame.scene), out);
    out.shadow_casters = std::move(frame.shadows.capsule_casters);
    AppendAudioFrame(frame.audio, out);
    AppendUiFrame(std::move(frame.ui), out);
    out.position = out.camera.target;
    constexpr usize kCounterCount = 6u;
    out.counters.reserve(kCounterCount);
    out.counters.emplace_back("ticks", static_cast<usize>(m_tick_count));
    out.counters.emplace_back("area_id", static_cast<usize>(area_id));
    out.counters.emplace_back("meshes", out.world_meshes.size());
    out.counters.emplace_back("sprites", out.world_sprites.size());
    out.counters.emplace_back("palettes", out.palettes.size());
    out.counters.emplace_back("textures", out.textures.size());
    out.reload_safe = true;
    return out;
}

void ModernGameSession::ProjectAudioInto(AudioProjectionResult& out) const {
    AudioUiProjector::ProjectAudioInto(m_pending_field_audio, m_pending_fishing_audio, m_phases.Current(), m_policy,
                                       out);
}

bool ModernGameSession::SubmitVisuals(const sdk::HostServiceTable& services,
                                      const ModernRenderFrame& frame) const noexcept {
    bool ok = true;
    if (sdk::SupportsRender(&services)) {
        ok = SceneProjector::SubmitToRender(services, frame.scene) && ok;
        ok = ShadowProjector::SubmitToRender(services, frame.shadows) && ok;
    }
    if (sdk::SupportsUI(&services)) {
        ok = m_audio_ui_projector.SubmitToUi(services, frame.ui) && ok;
    }
    return ok;
}

bool ModernGameSession::SubmitFrame(const sdk::HostServiceTable& services,
                                    const ModernRenderFrame& frame) const noexcept {
    const bool submitted = SubmitVisuals(services, frame);
    return (!sdk::SupportsAudio(&services) || AudioUiProjector::SubmitToAudio(services, frame.audio)) && submitted;
}

bool ModernGameSession::SaveProfile(const sdk::HostServiceTable& host, u32 slot) const {
    sim_party::SaveBlockImage image;
    ExportSaveImage(image);
    return save::WriteProfile(host, slot, image);
}

void ModernGameSession::ExportSaveImage(sim_party::SaveBlockImage& out) const {
    sim_party::PartySimulationState snapshot = m_party;
    snapshot.area_id = m_world.State().current_area_id;
    snapshot.entry_x_fixed = static_cast<u32>(m_world.State().x_fixed);
    snapshot.entry_y_fixed = static_cast<u32>(m_world.State().y_fixed);
    snapshot.entry_facing = m_world.State().facing;
    if (const auto* leader = m_field.Leader();
        leader && !m_field.Map().Empty() && m_phases.Current() != sim_world::GamePhase::WorldMap) {
        snapshot.area_id = m_field.CurrentAreaId();
        snapshot.entry_x_fixed = static_cast<u32>(leader->x_fixed);
        snapshot.entry_y_fixed = static_cast<u32>(leader->y_fixed);
        snapshot.entry_facing = leader->facing;
    }
    snapshot.scene_event_flags = m_world.State().flags.event_flags;
    sim_party::ProjectToSaveImage(snapshot, out);
}

::core::Expected<void, Str> ModernGameSession::ImportSaveImage(const sim_party::SaveBlockImage& image) {
    sim_party::PartySimulationState party;
    auto res = sim_party::RestoreFromSaveImage(image, party, &m_catalog);
    if (!res) return res;
    RestoreParty(std::move(party));
    NotifyCameraCut();
    return {};
}
void ModernGameSession::RestoreParty(sim_party::PartySimulationState party) {
    m_party = std::move(party);
    m_world.State().current_area_id = m_party.area_id;
    m_world.State().x_fixed = static_cast<i32>(m_party.entry_x_fixed);
    m_world.State().y_fixed = static_cast<i32>(m_party.entry_y_fixed);
    m_world.State().facing = m_party.entry_facing;
    m_world.State().flags.event_flags = m_party.scene_event_flags;
}

void ModernGameSession::HashPhaseState(::core::SHA256Hasher& h) const {
    HashU64(h, static_cast<u64>(m_phases.Depth()));
    for (const auto& entry : m_phases.Entries()) {
        HashScalars(h, static_cast<u64>(entry.phase), entry.context_id, entry.flags);
    }

    HashScalars(h, m_title_state.menu_cursor, m_title_state.elapsed_ticks, m_title_state.new_game_started,
                m_camp_state.menu_cursor, m_camp_state.member, m_camp_state.item, m_camp_state.rest_count,
                m_camp_state.elapsed_ticks, m_shop_state.selected_stock_index, m_shop_state.sell_mode,
                m_shop_state.quantity, m_battle_state.option, m_battle_state.target,
                m_shop_state.transactions_completed, m_shop_state.last_zenny_delta, m_battle_state.command_cursor,
                m_battle_state.rounds_stepped, m_battle_state.elapsed_ticks, m_world_map_state.steps_taken,
                m_world_map_state.elapsed_ticks, m_world_map_state.field_counter,
                m_fairy_village_state.selected_fairy_slot, m_fairy_village_state.village_ticks_run,
                m_cutscene_state.elapsed_ticks, m_cutscene_state.steps_executed, m_ending_state.credits_tick,
                m_ending_state.credits_complete);

    for (const auto& order : m_battle_state.orders) {
        HashScalars(h, order.actor_slot, std::to_underlying(order.command), std::to_underlying(order.target.scope),
                    order.target.slot, order.ability_id, order.item_id, order.item_category, order.force_critical,
                    order.dragon_genes.size());
        for (auto gene : order.dragon_genes) HashU64(h, gene);
    }
}

SessionTickDigest ModernGameSession::ComputeStateDigest() const {
    ::core::SHA256Hasher h{};
    HashScalars(h, m_tick_count, m_rng.state, m_active_shop_id, m_interior, std::bit_cast<u32>(m_time_of_day));
    HashStr(h, m_catalog.DigestHex());

    HashPhaseState(h);
    HashPartyAndWorld(h, m_party, m_world.State(), m_field);
    HashScalars(h, m_walk_ticks);
    HashBattleAndSubsystems(h, m_battle.State(), m_fishing.State(), m_fairy_village.State(), m_dialogue);

    SessionTickDigest out{};
    out.tick = m_tick_count;
    out.phase = m_phases.Current();
    out.sha256 = h.Finalize();
    out.hex = ::core::FormatSha256Hex(out.sha256);
    return out;
}

} // namespace bof3::view
