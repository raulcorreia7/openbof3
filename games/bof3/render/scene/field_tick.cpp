#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <bof3/systems/world/region_registry.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <vector>

namespace bof3::scene {

[[nodiscard]] bool IsChestOpened(const bof3::core::FlagBank& flags, u16 area_id, u32 placement_id) noexcept;
[[nodiscard]] bool GrantUnifiedDragonGene(SceneHost& host, FieldScene& field, u32 gene_index, Opt<u32> placement_id,
                                          bool show_dialogue);
void TriggerSaveBrowserOrFallback(SceneHost& host, FieldScene& field, u32 preferred_slot, u32 port_index);
void OpenAreaMessageByIndex(SceneHost& host, FieldScene& field, const FieldMap& area, usize message_index,
                            u32 save_slot_hint);
void PopulateSetupStreamState(const SceneHost& host, const FieldScene& field, const FieldMap& area,
                              script::SetupStreamState& out_state);
void SyncFieldStoryState(SceneHost& host, FieldStory& story, const FieldScene& field, const FieldMap& area);
[[nodiscard]] bool DrainAreaActions(SceneHost& host, FieldScene& field, const FieldMap& area,
                                    story::AreaScriptContext& actx, story::PsxPrimEmitter* emitter);

[[nodiscard]] bool& ActorInteractDialogueAllowed() noexcept {
    static thread_local bool allowed = false;
    return allowed;
}

[[nodiscard]] f32 ResolveMoveAxis(u32 held, u32 neg_mask, u32 pos_mask, f32 analog) noexcept {
    constexpr f32 kAxisThreshold = 0.25f;
    f32 digital = 0.0f;
    if ((held & neg_mask) != 0u) digital -= 1.0f;
    if ((held & pos_mask) != 0u) digital += 1.0f;
    if (digital != 0.0f) return digital;
    return std::abs(analog) > kAxisThreshold ? std::clamp(analog, -1.0f, 1.0f) : 0.0f;
}

namespace {

constexpr f32 kAxisThreshold = 0.25f;
constexpr u32 kByteMask = 0xFFu;
constexpr u8 kFacingLeftDirMin = 5u;
constexpr f32 kPatrolArrivalEpsilon = 1e-4f;
constexpr u16 kTalkCategory2Bit = 0x8000u;
constexpr u16 kTalkRefMask = 0x0FFFu;
constexpr f32 kDefaultDynamicBlockerRadius = 0.35f;
constexpr f32 kQuakeShakeOffset = 0.22f;
constexpr u32 kAreaGateFlagBase = 0x7800u;
constexpr u32 kAreaCraneFlagBase = 0x7A00u;
constexpr u32 kAreaSwitchFlagBase = 0x7C00u;
constexpr u32 kDesertThirstDamageInterval = 30u;
constexpr i32 kFallbackAreaBossHp = 120;
constexpr i32 kFallbackAreaBossPwr = 18;
constexpr i32 kFallbackAreaBossDef = 10;
constexpr i32 kFallbackAreaBossAgl = 14;

[[nodiscard]] i32 QuantizeAxis(f32 value) noexcept {
    if (value > kAxisThreshold) return 1;
    if (value < -kAxisThreshold) return -1;
    return 0;
}

[[nodiscard]] field::FieldInput BuildFieldInput(u32 held, u32 pressed, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                                                const field::FieldCamera& camera, bof3::core::PrecisionPolicy precision,
                                                bool autorun) noexcept {
    field::FieldInput fi{};
    fi.camera.view_held = (held & sdk::kInputAuxNorth) != 0u;
    if (fi.camera.view_held) {
        fi.camera.up = (held & sdk::kInputUp) != 0u;
        fi.camera.down = (held & sdk::kInputDown) != 0u;
        fi.camera.left = (held & sdk::kInputLeft) != 0u;
        fi.camera.right = (held & sdk::kInputRight) != 0u;
    } else {
        const f32 ax = ResolveMoveAxis(held, sdk::kInputLeft, sdk::kInputRight, move_x);
        const f32 ay = ResolveMoveAxis(held, sdk::kInputUp, sdk::kInputDown, move_y);
        if (ax != 0.0f || ay != 0.0f) {
            const f32 yaw = camera.YawRadians();
            const f32 c = std::cos(yaw);
            const f32 s = std::sin(yaw);
            const f32 rx = ax * c + ay * s;
            const f32 rz = -ax * s + ay * c;
            fi.move_x = QuantizeAxis(rx);
            fi.move_y = QuantizeAxis(rz);
            if (precision.IsModernContinuous()) {
                fi.analog_x = rx;
                fi.analog_y = rz;
            }
        }
    }
    const bool cancel_held = (held & sdk::kInputCancel) != 0u;
    fi.dash = autorun ? !cancel_held : cancel_held;
    fi.interact = (pressed & sdk::kInputConfirm) != 0u;
    fi.personal_action = (pressed & sdk::kInputAction) != 0u;
    fi.switch_leader = (pressed & sdk::kInputLeader) != 0u;
    fi.camera.snap_right_90 = (pressed & sdk::kInputNext) != 0u;
    fi.camera.snap_left_90 = (pressed & sdk::kInputPrevious) != 0u;
    fi.camera.analog_yaw = look_x;
    fi.camera.analog_pitch = look_y;
    return fi;
}

[[nodiscard]] usize PickWeightedFormation(const FieldMap& area, bof3::core::GameRand& rng) noexcept {
    if (area.formations.size() <= 1u) return 0u;
    u32 total_weight = 0u;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        total_weight +=
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
    }
    if (total_weight == 0u) return 0u;
    u32 roll = rng.NextU32() % total_weight;
    for (usize i = 0u; i < area.formations.size(); ++i) {
        const u32 w =
            (i < area.formation_weights.size() && area.formation_weights[i] > 0u) ? area.formation_weights[i] : 1u;
        if (roll < w) return i;
        roll -= w;
    }
    return 0u;
}

[[nodiscard]] const Placement* FindPlacement(const FieldMap& area, u32 placement_id) noexcept {
    for (const auto& cand : area.placements) {
        if (cand.id == placement_id) return &cand;
    }
    return nullptr;
}

void AdvanceWaypointIndex(NpcRuntimeState& st, const Placement& p) noexcept {
    if (p.route_loops) {
        st.waypoint_index = (st.waypoint_index + 1u) % p.waypoints.size();
        return;
    }
    if (!st.reverse) {
        if (st.waypoint_index + 1u >= p.waypoints.size()) {
            st.reverse = true;
            if (st.waypoint_index > 0u) --st.waypoint_index;
        } else {
            ++st.waypoint_index;
        }
        return;
    }
    if (st.waypoint_index == 0u) {
        st.reverse = false;
        ++st.waypoint_index;
    } else {
        --st.waypoint_index;
    }
}

void SyncPartyPosArray(FieldScene& field, bool update_prev, bool dashing = false) {
    constexpr f32 kMoveEpsSq = 1e-6f;
    const auto party = field.controller.Party();
    const usize count = party.size();
    if (field.prev_party_pos.size() != count) field.prev_party_pos.resize(count, Vec3{0.0f});
    if (field.curr_party_pos.size() != count) field.curr_party_pos.resize(count, Vec3{0.0f});
    if (field.party_move_mode.size() != count) field.party_move_mode.resize(count, 0u);
    for (usize i = 0u; i < count; ++i) {
        if (update_prev) {
            field.prev_party_pos[i] = field.curr_party_pos[i];
            field.party_move_mode[i] = 0u;
        }
        field.curr_party_pos[i] = party[i].position;
        if (!update_prev) {
            const f32 dx = field.curr_party_pos[i].x - field.prev_party_pos[i].x;
            const f32 dz = field.curr_party_pos[i].z - field.prev_party_pos[i].z;
            const u8 move_mode = dashing ? 2u : 1u;
            field.party_move_mode[i] = ((dx * dx + dz * dz) > kMoveEpsSq) ? move_mode : 0u;
        }
    }
}

void SnapshotNpcPrevPositions(FieldScene& field) noexcept {
    for (auto& st : field.npc_states) st.prev_position = st.position;
}

void SyncRosterOnLeaderSwitch(SceneHost& host) noexcept {
    auto& roster = host.Roster();
    auto& active = roster.active_members;
    if (active.size() < 2u) return;
    std::ranges::rotate(active, active.begin() + 1);
    roster.leader = active.front();
    for (usize i = 0u; i < active.size(); ++i) {
        if (auto* ch = roster.Find(active[i])) ch->combatant.slot = static_cast<u32>(i);
    }
    host.PlaySfxCue(sfx::kLeaderAction);
}

void SyncDynamicBlockersFromField(FieldScene& field, const FieldMap& area, const FieldStory& story) {
    constexpr f32 kLeaderOverlapMargin = 0.45f;
    static thread_local std::vector<field::DynamicBlocker> blockers{};
    blockers.clear();
    if (blockers.capacity() < field.npc_states.size()) blockers.reserve(field.npc_states.size());
    const Vec3 leader_pos = field.controller.Leader().position;
    for (const auto& st : field.npc_states) {
        const Placement* p = ResolvePlacement(area, st);
        const bool is_static_blocker = p != nullptr && p->blocks_walk;
        const bool is_solid_actor =
            p != nullptr && p->kind == PlacementKind::Actor && (p->image.width > 0u || p->model_index.has_value());
        if (!is_static_blocker && !is_solid_actor) continue;
        const f32 radius = std::max(kDefaultDynamicBlockerRadius, std::max(p->half_extent.x, p->half_extent.y));
        const f32 dx = st.position.x - leader_pos.x;
        const f32 dz = st.position.y - leader_pos.z;
        const f32 clear_r = radius + kLeaderOverlapMargin;
        const bool overlaps_leader = (dx * dx + dz * dz) <= (clear_r * clear_r);
        const bool active = !st.script_state.hidden && !overlaps_leader && p->Active(story, area);
        blockers.push_back(field::DynamicBlocker{
            .position = st.position,
            .radius = radius,
            .placement_id = st.placement_id,
            .active = active,
        });
    }
    field.controller.SetDynamicBlockers(blockers);
}

[[nodiscard]] NpcRuntimeState* FindNpcStateNearPos(FieldScene& field, const FieldMap& area, Vec2 target_pos,
                                                   u32 hint_id) noexcept {
    if (hint_id != 0u) {
        for (auto& st : field.npc_states) {
            if (st.placement_id == hint_id) return &st;
        }
    }
    constexpr f32 kMatchDistSq = 1.5f;
    for (auto& st : field.npc_states) {
        const f32 dx = st.position.x - target_pos.x;
        const f32 dz = st.position.y - target_pos.y;
        if ((dx * dx + dz * dz) <= kMatchDistSq) return &st;
    }
    for (usize i = 0u; i < area.placements.size() && i < field.placement_to_npc_state.size(); ++i) {
        const auto& p = area.placements[i];
        const f32 dx = p.position.x - target_pos.x;
        const f32 dz = p.position.y - target_pos.y;
        if ((dx * dx + dz * dz) <= kMatchDistSq) {
            const u32 idx = field.placement_to_npc_state[i];
            if (idx < field.npc_states.size()) return &field.npc_states[idx];
        }
    }
    return nullptr;
}

[[nodiscard]] bool ApplyDecodedSetupRecord(SceneHost& host, FieldScene& field, const FieldMap& area,
                                           story::AreaScriptContext& area_ctx, story::PsxPrimEmitter* emitter,
                                           const script::DecodedSetupRecord& rec) {
    if (!rec.valid) return false;
    switch (rec.kind) {
    case script::SetupRecordKind::Entity:
    case script::SetupRecordKind::EntityNoRoute:
    case script::SetupRecordKind::EntityAttached:
    case script::SetupRecordKind::EntityVoiced:
    case script::SetupRecordKind::EntityWithAction:
    case script::SetupRecordKind::EntityAttachedFixedFlags:
    case script::SetupRecordKind::EntityNoSceneRecord:
    case script::SetupRecordKind::EntityBattleEntry:
    case script::SetupRecordKind::EntityBlocker:
    case script::SetupRecordKind::EntityDefRow:
    case script::SetupRecordKind::PartyDefRow:
    case script::SetupRecordKind::StagedActor: {
        if (auto* st = FindNpcStateNearPos(field, area, rec.position, rec.scene_record_id); st != nullptr) {
            if (rec.has_position) {
                st->position = rec.position;
                st->prev_position = rec.position;
                st->script_state.position.x = rec.position.x;
                st->script_state.position.z = rec.position.y;
            }
            st->script_state.hidden = false;
            st->script_state.direction = static_cast<u8>(rec.direction & 7u);
            st->facing_left = st->script_state.direction >= kFacingLeftDirMin;
            if (rec.kind == script::SetupRecordKind::StagedActor ||
                rec.kind == script::SetupRecordKind::EntityBattleEntry) {
                st->script_state.script_active = true;
            }
        }
        return false;
    }
    case script::SetupRecordKind::EntitySearchSpot: {
        const u32 spot_flag_id =
            rec.search_flag_bit != 0xFFu ? static_cast<u32>(rec.search_flag_bit) : u32{rec.scene_record_id};
        if (IsChestOpened(host.Flags(), field.area_id, spot_flag_id)) {
            if (auto* st = FindNpcStateNearPos(field, area, rec.position, spot_flag_id); st != nullptr) {
                const Placement* p = ResolvePlacement(area, *st);
                if (p == nullptr || p->opened.width == 0u) st->script_state.hidden = true;
            }
        }
        return false;
    }
    case script::SetupRecordKind::ScrollRoute:
        if (rec.route_id > 0u) area_ctx.puzzle.mode = rec.route_id;
        return false;
    case script::SetupRecordKind::EntityCallback:
        // EntityCallback (0xD0) setup records are NPC talk-dispatch entries executed only on explicit
        // player interaction (TryFieldInteract), never auto-fired on area entry.
        (void)area_ctx;
        (void)emitter;
        return false;
    case script::SetupRecordKind::Unknown:
        return false;
    }
    return false;
}

void ExecuteAreaSetupListsLive(SceneHost& host, FieldScene& field, const FieldMap& area,
                               story::AreaScriptContext& area_ctx, story::PsxPrimEmitter* emitter) {
    if (area.setup_lists.empty()) return;

    std::vector<bool> is_talk_dispatch(area.setup_lists.size(), false);
    for (const auto& p : area.placements) {
        if (p.talk_ref != Placement::kNoTalkRef && (p.talk_ref & kTalkCategory2Bit) != 0u) {
            const usize slot = static_cast<usize>(p.talk_ref & kTalkRefMask);
            if (slot < is_talk_dispatch.size()) is_talk_dispatch[slot] = true;
        }
    }

    script::SetupStreamState setup_state{};
    PopulateSetupStreamState(host, field, area, setup_state);
    usize executed = 0u;

    for (usize slot = 0u; slot < area.setup_lists.size(); ++slot) {
        if (area.setup_lists[slot].empty()) continue;
        if (slot > 0u && is_talk_dispatch[slot]) continue;
        const auto res = field.setup_vm.Execute(area.setup_lists[slot], setup_state);
        executed += res.records_executed;
        for (const auto& rec : res.decoded) {
            if (ApplyDecodedSetupRecord(host, field, area, area_ctx, emitter, rec)) {
                host.ScenarioState().script_vars = setup_state.script_vars;
                field.setup_records_executed = executed;
                return;
            }
        }
    }

    host.ScenarioState().script_vars = setup_state.script_vars;
    field.setup_records_executed = executed;
}

[[nodiscard]] std::vector<Enemy> BuildAreaBattleFoes(const SceneHost& host, const FieldMap& area, u32 encounter_id) {
    std::vector<Enemy> foes{};
    if (const auto* bprog = host.Bosses().Find(encounter_id); bprog != nullptr && bprog->part_count > 0u) {
        const usize parts = std::min<usize>(bprog->part_count, story::boss::kMaxBossParts);
        for (usize i = 0u; i < parts; ++i) {
            const StrView pname = bprog->parts[i].name;
            const Enemy* matched = nullptr;
            if (host.Content() != nullptr) {
                for (const auto& e : host.Content()->enemy_catalog) {
                    if ((!pname.empty() && e.name == pname) || (encounter_id != 0u && e.special_id == encounter_id)) {
                        matched = &e;
                        break;
                    }
                }
            }
            if (matched != nullptr) {
                foes.push_back(*matched);
            } else {
                Enemy boss{};
                boss.id = std::max<u32>(1u, encounter_id);
                boss.special_id = encounter_id;
                boss.name = !pname.empty() ? Str{pname} : Str{bprog->display_name};
                boss.hp = kFallbackAreaBossHp;
                boss.pwr = kFallbackAreaBossPwr;
                boss.def = kFallbackAreaBossDef;
                boss.agl = kFallbackAreaBossAgl;
                boss.boss = true;
                foes.push_back(std::move(boss));
            }
        }
    }
    if (foes.empty() && !area.units.empty()) foes.push_back(area.units.front());
    if (foes.empty()) {
        Enemy fallback{};
        fallback.id = std::max<u32>(1u, encounter_id);
        fallback.name = "Boss";
        fallback.hp = kFallbackAreaBossHp;
        fallback.pwr = kFallbackAreaBossPwr;
        fallback.def = kFallbackAreaBossDef;
        fallback.agl = kFallbackAreaBossAgl;
        fallback.boss = true;
        foes.push_back(std::move(fallback));
    }
    return foes;
}

void ApplyOasisRefill(SceneHost& host) noexcept {
    auto& roster = host.Roster();
    const auto heal_list = [&](Span<const CharacterId> ids) noexcept {
        for (const CharacterId cid : ids) {
            auto* ch = roster.Find(cid);
            if (ch == nullptr) continue;
            ch->vitals.hp = std::max<i64>(1, ch->stats.max_hp);
            ch->vitals.ap = std::max<i64>(0, ch->stats.max_ap);
            ch->ailments = {};
            ch->condition.status_mask = party::kStatusNone;
        }
    };
    heal_list(roster.active_members);
    heal_list(roster.reserve_members);
}

void ApplyDesertDehydrationTick(SceneHost& host, u32 water_level) noexcept {
    if (water_level > 0u || (host.TickCount() % kDesertThirstDamageInterval) != 0u) return;
    auto& roster = host.Roster();
    for (const CharacterId cid : roster.active_members) {
        auto* ch = roster.Find(cid);
        if (ch != nullptr && ch->vitals.hp > 1) --ch->vitals.hp;
    }
}

} // namespace

bool DrainAreaActions(SceneHost& host, FieldScene& field, const FieldMap& area, story::AreaScriptContext& actx,
                      story::PsxPrimEmitter* emitter) {
    if (actx.actions.empty()) return false;
    static thread_local std::vector<story::AreaAction> actions{};
    actions.assign(actx.actions.begin(), actx.actions.end());
    actx.actions.clear();

    for (const auto& act : actions) {
        switch (act.kind) {
        case story::AreaAction::Kind::None:
        case story::AreaAction::Kind::AreaEntered:
        case story::AreaAction::Kind::FishingTick:
        case story::AreaAction::Kind::AreaScriptDispatched:
            break;
        case story::AreaAction::Kind::WorldReload:
            field.active_music_zone_track = 0u;
            break;
        case story::AreaAction::Kind::CameraRailUpdate:
            if (actx.camera_locked) {
                field.controller.Camera().Reset(field.controller.Leader().position, static_cast<i16>(act.signed_b),
                                                static_cast<i16>(act.signed_a));
            }
            break;
        case story::AreaAction::Kind::SetCellPalette:
            if (emitter != nullptr) {
                emitter->CellSetPalette(act.cell.x, act.cell.y, static_cast<u16>(act.param_a & 0xFFFFu));
            }
            break;
        case story::AreaAction::Kind::EmitWallTrail:
            if (emitter != nullptr) {
                constexpr f32 kTrailSpriteSize = 0.35f;
                constexpr u32 kTrailLayer = 3u;
                constexpr i32 kTrailOtZ = 96;
                emitter->EmitSprt(Vec3{static_cast<f32>(act.cell.x) + 0.5f, 0.5f, static_cast<f32>(act.cell.y) + 0.5f},
                                  Vec2{kTrailSpriteSize, kTrailSpriteSize}, Vec2{0.0f, 0.0f}, Vec2{1.0f, 1.0f}, 0u,
                                  kTrailOtZ, kTrailLayer, story::kPsxGouraudNeutral, story::kPsxGouraudNeutral,
                                  story::kPsxGouraudNeutral, true, story::PsxAbrMode::Additive, true);
            }
            break;
        case story::AreaAction::Kind::WarpArea: {
            const auto dst = static_cast<u16>(act.area_id);
            const bool to_world = world::IsWorldMapArea(dst);
            const Str slug = to_world ? Str{"world"} : std::format("area{:03d}", dst);
            const Opt<Vec3> pos =
                (act.cell.x != 0u || act.cell.y != 0u)
                    ? Opt<Vec3>{Vec3{static_cast<f32>(act.cell.x), 0.0f, static_cast<f32>(act.cell.y)}}
                    : Opt<Vec3>{};
            host.BeginFieldWarpFade(dst, slug, pos, to_world);
            return true;
        }
        case story::AreaAction::Kind::TriggerAlarm:
            if ((host.TickCount() % 15u) == 0u) host.PlaySfxCue(sfx::kCancel);
            break;
        case story::AreaAction::Kind::ToggleGate: {
            const u32 bit = kAreaGateFlagBase + ((u32{field.area_id} & 0xFFu) << 4u);
            const bool open = act.param_a != 0u;
            if (host.Flags().Test(bit) != open) {
                host.Flags().SetValue(bit, open);
                host.PlaySfxCue(sfx::kConfirm);
            }
            break;
        }
        case story::AreaAction::Kind::ToggleCrane: {
            const u32 bit = kAreaCraneFlagBase + ((u32{field.area_id} & 0xFFu) << 4u);
            host.Flags().SetValue(bit, act.param_a != 0u);
            host.PlaySfxCue(sfx::kLeaderAction);
            break;
        }
        case story::AreaAction::Kind::TriggerQuake:
            if (!host.EnhancedSettings().reduced_motion) {
                const f32 amp = (act.param_a != 0u ? 1.5f : 1.0f) * kQuakeShakeOffset;
                const f32 sign = (host.TickCount() & 1u) == 0u ? 1.0f : -1.0f;
                const Vec3 cur = field.controller.Camera().Target();
                field.controller.Camera().SnapCut(Vec3{cur.x + sign * amp, cur.y, cur.z - sign * amp});
            }
            if ((host.TickCount() % 8u) == 0u) {
                host.PlaySfxCue(static_cast<u16>(story::Id(story::Sfx::CollapseShake)));
            }
            break;
        case story::AreaAction::Kind::SwitchToggle: {
            const u32 bit = kAreaSwitchFlagBase + ((u32{field.area_id} & 0xFFu) << 4u) + (act.param_a & 0xFu);
            host.Flags().SetValue(bit, true);
            host.PlaySfxCue(sfx::kConfirm);
            break;
        }
        case story::AreaAction::Kind::EmitFx: {
            const auto fx = static_cast<story::AreaFxKind>(act.param_a & kByteMask);
            if (fx == story::AreaFxKind::MyriaBeam || fx == story::AreaFxKind::MyriaPulse) {
                if ((host.TickCount() % 30u) == 0u) host.PlaySfxCue(sfx::kSpell);
            }
            break;
        }
        case story::AreaAction::Kind::SetFlag: {
            const auto bank = static_cast<story::AreaFlagBank>(act.signed_a);
            const u32 bit = bank == story::AreaFlagBank::Scene
                                ? ((host.ActiveScenarioId() << 8u) | (act.param_a & kByteMask))
                                : act.param_a;
            host.Flags().SetValue(bit, act.param_b != 0u);
            break;
        }
        case story::AreaAction::Kind::DesertTick:
            ApplyDesertDehydrationTick(host, act.param_b);
            break;
        case story::AreaAction::Kind::OasisRefill:
            ApplyOasisRefill(host);
            host.PlaySfxCue(sfx::kSpell);
            host.ShowToast("Water refilled at the oasis.");
            break;
        case story::AreaAction::Kind::StartBattle: {
            const auto foes = BuildAreaBattleFoes(host, area, act.param_a);
            host.EnterBattle(static_cast<u16>(act.param_a), foes, true);
            return true;
        }
        case story::AreaAction::Kind::PlaySfx:
            host.PlaySfxCue(static_cast<u16>(act.param_a & 0xFFFFu));
            break;
        }
    }
    return false;
}

void TriggerAreaEncounter(SceneHost& host, const FieldMap& area, Opt<u32> formation = {}) {
    std::vector<Enemy> foes{};
    if (!area.formations.empty()) {
        const usize pick =
            formation && *formation < area.formations.size() ? *formation : PickWeightedFormation(area, host.Rng());
        for (const u32 idx : area.formations[pick]) {
            if (idx < area.units.size()) foes.push_back(area.units[idx]);
        }
    }
    if (foes.empty() && !area.units.empty()) foes.push_back(area.units.front());
    if (!foes.empty()) {
        const i32 avg_lvl = extras::ComputePartyAverageLevel(host.Roster());
        const u64 seed = static_cast<u64>(host.Rng().RawSeed()) ^ (host.TickCount() << 16u);
        foes = extras::RollDynamicEncounterPack(host.ScalingState(), area, foes, avg_lvl, seed);
        host.EnterBattle(0u, foes, false);
    }
}

const Placement* ResolvePlacement(const FieldMap& area, const NpcRuntimeState& st) noexcept {
    if (st.placement_index < area.placements.size()) {
        const auto& cand = area.placements[st.placement_index];
        if (cand.id == st.placement_id) return &cand;
    }
    return FindPlacement(area, st.placement_id);
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void SceneHost::StepNpcPatrols(FieldScene& field, const FieldMap& area, f64 fixed_dt) {
    if (field.patrol_npc_indices.empty()) return;
    const f32 dt_f = static_cast<f32>(fixed_dt);
    for (const u32 npc_idx : field.patrol_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        if (st.script_state.hidden) continue;
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || (!p->script_program.empty() && !st.script_state.ended) || p->waypoints.size() < 2u ||
            p->speed <= 0.0f)
            continue;
        if (st.pause_timer > 0.0f) {
            st.pause_timer = std::max(0.0f, st.pause_timer - dt_f);
            continue;
        }
        const Vec2 target = p->waypoints[st.waypoint_index % p->waypoints.size()];
        const f32 dx = target.x - st.position.x;
        const f32 dz = target.y - st.position.y;
        const f32 dist = std::sqrt(dx * dx + dz * dz);
        const f32 step = p->speed * dt_f;
        if (dist <= step || dist < kPatrolArrivalEpsilon) {
            st.position = target;
            st.pause_timer = p->pause_seconds;
            AdvanceWaypointIndex(st, *p);
        } else {
            st.position.x += (dx / dist) * step;
            st.position.y += (dz / dist) * step;
            st.facing_left = (dx < 0.0f);
        }
    }
}

void SceneHost::StepFieldActorScripts(FieldScene& field, const FieldMap& area) {
    if (field.script_npc_indices.empty()) return;
    auto& actor_host = m_story_audio->actor_script_host;
    actor_host.party_position = field.controller.Leader().position;
    actor_host.leader_facing = field.controller.Leader().facing;
    actor_host.vars = m_scenario_state.script_vars;
    actor_host.message_busy = field.dialogue_box.Active();
    actor_host.window_busy = m_fade.active;
    actor_host.battle_busy = ActiveSceneKind() == SceneKind::Battle;
    actor_host.scroll_locked = m_story_audio->area_ctx.camera_locked;
    actor_host.xa_idle = m_scenario_state.xa_idle;
    actor_host.party_slot_moving = std::ranges::any_of(field.party_move_mode, [](u8 mode) { return mode != 0u; });
    actor_host.prim_emitter = &m_render_subhost->scratch.emitter;

    const bool allow_interactive_events = ActorInteractDialogueAllowed() || m_scenario_state.script_active;
    for (const u32 npc_idx : field.script_npc_indices) {
        if (npc_idx >= field.npc_states.size()) continue;
        auto& st = field.npc_states[npc_idx];
        if (st.script_state.ended) continue;
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || p->script_program.empty() || !p->Active(m_story, area)) continue;
        actor_host.events.clear();
        auto& actor = st.script_state;
        actor.position.x = st.position.x;
        actor.position.z = st.position.y;
        actor.scenario_state = m_scenario_state.step;
        (void)script::ActorScriptVM::Step(p->script_program, actor, actor_host);
        m_scenario_state.script_vars = actor_host.vars;
        if (actor.scenario_state != m_scenario_state.step) {
            m_scenario_state.step = actor.scenario_state;
            m_scene_step = actor.scenario_state;
            SyncFieldStoryState(*this, m_story, field, area);
        }
        st.position = Vec2{actor.position.x, actor.position.z};

        for (const auto& ev : actor_host.events) {
            using Event = script::ActorScriptEvent::Kind;
            using Action = story::ScenarioAction::Kind;
            switch (ev.kind) {
            case Event::CallAreaScript: {
                m_story_audio->area_ctx.actions.clear();
                const u8 facing = DispatchAreaScript(static_cast<u8>(ev.param_a));
                if (DrainAreaActions(*this, field, area, m_story_audio->area_ctx, &m_render_subhost->scratch.emitter)) {
                    return;
                }
                actor_host.vars = m_scenario_state.script_vars;
                if (facing < kFacingCount) actor.direction = facing;
                break;
            }
            case Event::RunTalkScript: {
                if (!allow_interactive_events || field.dialogue_box.Active()) break;
                if ((ev.param_a & kTalkCategory2Bit) != 0u) {
                    const usize slot = static_cast<usize>(ev.param_a & kTalkRefMask);
                    if (slot < area.setup_lists.size() && !area.setup_lists[slot].empty()) {
                        script::SetupStreamState setup_state{};
                        PopulateSetupStreamState(*this, field, area, setup_state);
                        const auto res = field.setup_vm.Execute(area.setup_lists[slot], setup_state);
                        m_scenario_state.script_vars = setup_state.script_vars;
                        actor_host.vars = m_scenario_state.script_vars;
                        for (const auto& rec : res.decoded) {
                            if (rec.kind == script::SetupRecordKind::EntityCallback && rec.sets_message_id &&
                                rec.message_id < area.messages.size()) {
                                OpenAreaMessageByIndex(*this, field, area, rec.message_id, 1u);
                                break;
                            }
                        }
                    }
                } else if (ev.param_a < area.messages.size()) {
                    OpenAreaMessageByIndex(*this, field, area, ev.param_a, 1u);
                }
                break;
            }
            case Event::PlaySe:
                PlaySfxCue(static_cast<u16>(ev.param_a & 0xFFFFu));
                break;
            case Event::PlayBgm:
            case Event::StartXa:
                (void)ExecuteSingleScenarioAction(
                    {.kind = ev.kind == Event::PlayBgm ? Action::PlayBgm : Action::StartXa, .param_a = ev.param_a},
                    &field);
                break;
            case Event::FadeOutBgm:
                if (sdk::SupportsAudio(m_services) && m_services->audio->stop_music != nullptr &&
                    m_services->audio->stop_music(m_services->host, ev.param_a)) {
                    m_active_music_track = 0u;
                }
                break;
            case Event::FadeWhite:
            case Event::FadeBlack: {
                const bool fade_out = (ev.param_a == 0u || ev.param_b != 0u);
                m_fade.active = true;
                m_fade.fading_out = fade_out;
                m_fade.fade_only = true;
                m_fade.alpha = fade_out ? 0.0f : 1.0f;
                m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
                break;
            }
            case Event::CameraScroll:
                field.controller.Camera().SnapCut(ev.target_pos);
                break;
            case Event::SpawnHelper: {
                for (auto& helper : field.npc_states) {
                    if (helper.placement_id == ev.param_a || helper.script_state.hidden) {
                        helper.position = Vec2{ev.target_pos.x, ev.target_pos.z};
                        helper.prev_position = helper.position;
                        helper.script_state.position = ev.target_pos;
                        helper.script_state.hidden = false;
                        helper.script_state.ended = false;
                        helper.script_state.script_active = true;
                        break;
                    }
                }
                break;
            }
            case Event::SetCellPalette: {
                constexpr u16 kDefaultCellPaletteId = 1u;
                m_render_subhost->scratch.emitter.CellSetPalette(static_cast<u16>(ev.param_a & 0xFFFFu),
                                                                 static_cast<u16>(ev.param_b & 0xFFFFu),
                                                                 kDefaultCellPaletteId);
                break;
            }
            case Event::ClearCellPalette:
                m_render_subhost->scratch.emitter.CellClearPalette(static_cast<u16>(ev.param_a & 0xFFFFu),
                                                                   static_cast<u16>(ev.param_b & 0xFFFFu));
                break;
            case Event::WarpArea: {
                if (!allow_interactive_events) break;
                const auto dst = static_cast<u16>(ev.param_a);
                const bool to_world = world::IsWorldMapArea(dst);
                const Str slug = to_world ? Str{"world"} : std::format("area{:03d}", dst);
                BeginFieldWarpFade(dst, slug, ev.target_pos, to_world);
                return;
            }
            case Event::SnapParty:
            case Event::MoveParty:
                field.controller.TeleportLeader(area, ev.target_pos);
                SyncPartyPosArray(field, true);
                break;
            case Event::ShowBattlers:
                SyncFieldPartyForms(field);
                for (auto& other : field.npc_states) {
                    if (other.placement_id == ev.param_a) other.script_state.hidden = false;
                }
                break;
            case Event::OpenSaveBrowser:
                if (!allow_interactive_events) break;
                TriggerSaveBrowserOrFallback(*this, field, ev.param_a, ev.param_b);
                return;
            case Event::StartBattle:
                if (!allow_interactive_events) break;
                (void)ExecuteSingleScenarioAction({.kind = Action::StartBattle, .param_a = ev.param_a}, &field);
                return;
            case Event::GrantGene:
                (void)GrantUnifiedDragonGene(*this, field, ev.param_a, {}, true);
                SyncFieldStoryState(*this, m_story, field, area);
                break;
            case Event::SetFlag:
                m_flags.SetValue(ev.param_a, ev.param_b != 0u);
                SyncFieldStoryState(*this, m_story, field, area);
                break;
            case Event::None:
                break;
            }
        }
        st.facing_left = actor.direction >= kFacingLeftDirMin;
        if (field.dialogue_box.Active() || m_fade.active || !std::holds_alternative<FieldScene>(m_scene)) return;
    }
}

void SceneHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    SyncPartyPosArray(field, true);
    SnapshotNpcPrevPositions(field);
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    SyncFieldStoryState(*this, m_story, field, area);

    const bool fresh_entry = field.last_probe_tile_z == std::numeric_limits<u16>::max();
    if (fresh_entry && !IsDevRoomArea(field.area_id)) {
        field.last_probe_tile_z = static_cast<u16>(std::numeric_limits<u16>::max() - 1u);
        ExecuteAreaSetupListsLive(*this, field, area, m_story_audio->area_ctx, &m_render_subhost->scratch.emitter);
        if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active) return;
        if (const auto* area_prog = m_story_audio->areas.Find(field.area_id); area_prog != nullptr) {
            auto& actx = m_story_audio->area_ctx;
            actx.area_id = field.area_id;
            actx.actions.clear();
            actx.prim_emitter = &m_render_subhost->scratch.emitter;
            area_prog->Enter(actx);
            if (DrainAreaActions(*this, field, area, actx, &m_render_subhost->scratch.emitter)) return;
        }
        SyncFieldStoryState(*this, m_story, field, area);
    }

    if (field.dialogue_box.Active()) {
        StepFieldDialogue(field, repeated, pressed, fixed_dt);
        return;
    }
    if ((pressed & sdk::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    if ((pressed & sdk::kInputConfirm) != 0u && TryFieldInteract(field, area)) return;

    SyncDynamicBlockersFromField(field, area, m_story);
    const field::FieldInput fi = BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y,
                                                 field.controller.Camera(), m_precision, m_autorun);
    if (fi.personal_action) PlaySfxCue(sfx::kLeaderAction);
    const field::FieldTickReport report = field.controller.Tick(area, fi, m_runtime.Physics());
    if (report.leader_switched) {
        SyncRosterOnLeaderSwitch(*this);
        SyncFieldStoryState(*this, m_story, field, area);
    }
    if (!report.personal_hits.empty()) {
        ApplyPersonalActionHits(*this, field, area, report.personal_hits);
        SyncFieldStoryState(*this, m_story, field, area);
    }
    if (field.dialogue_box.Active()) return;
    SyncPartyPosArray(field, false, fi.dash);
    StepNpcPatrols(field, area, fixed_dt);

    m_render_subhost->scratch.emitter.BeginFrame();
    StepFieldActorScripts(field, area);
    if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active || field.dialogue_box.Active()) return;
    if (!IsDevRoomArea(field.area_id)) {
        m_story_audio->area_ctx.actions.clear();
        StepFieldScenarioAndArea(field, pressed);
        if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active || field.dialogue_box.Active()) return;
        if (DrainAreaActions(*this, field, area, m_story_audio->area_ctx, &m_render_subhost->scratch.emitter)) return;
        SyncFieldStoryState(*this, m_story, field, area);
    }

    CheckFieldPortalsAndMusic(field, area);
    if (m_fade.active || !std::holds_alternative<FieldScene>(m_scene)) return;
    if (!IsDevRoomArea(field.area_id) && report.swirl_completed && !area.units.empty() &&
        m_enhanced.encounter_rate_pct > 0) {
        constexpr u32 kFullEncounterRate = 100u;
        const auto rate_u32 = static_cast<u32>(m_enhanced.encounter_rate_pct);
        const bool trigger =
            rate_u32 >= kFullEncounterRate || m_game_rand.Range(0u, kFullEncounterRate - 1u) < rate_u32;
        if (trigger) TriggerAreaEncounter(*this, area);
    }
}

} // namespace bof3::scene
