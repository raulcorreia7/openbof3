#include "scene_host_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>

namespace bof3::scene {
namespace {

constexpr u32 kByteMask = 0xFFu;
constexpr f32 kCameraShakeOffset = 0.25f;
constexpr i32 kFallbackBossHp = 90;
constexpr i32 kFallbackBossPwr = 14;
constexpr i32 kFallbackBossDef = 6;
constexpr i32 kFallbackBossAgl = 11;

[[nodiscard]] const Enemy* MatchCatalogEnemyByBoss(const GameContent* content, u32 encounter_id,
                                                   StrView part_name) noexcept {
    if (content == nullptr) return nullptr;
    for (const auto& e : content->enemy_catalog) {
        if (!part_name.empty() && e.name == part_name) return &e;
    }
    for (const auto& e : content->enemy_catalog) {
        if (e.special_id == encounter_id && encounter_id != 0u) return &e;
    }
    return nullptr;
}

[[nodiscard]] Enemy MakeFallbackBossEnemy(u32 encounter_id, StrView name, bool with_special_id) {
    Enemy boss{};
    boss.id = std::max<u32>(1u, encounter_id);
    boss.name = name.empty() ? Str{"Boss"} : Str{name};
    boss.hp = kFallbackBossHp;
    boss.pwr = kFallbackBossPwr;
    boss.def = kFallbackBossDef;
    boss.agl = kFallbackBossAgl;
    boss.boss = true;
    if (with_special_id) boss.special_id = encounter_id;
    return boss;
}

[[nodiscard]] bool TryBuildAreaScriptedFoes(const FieldMap* area, u32 encounter_id, std::vector<Enemy>& foes) {
    if (area == nullptr || area->scripted_formations.empty()) return false;
    usize form_idx = 0u;
    for (usize i = 0u; i < area->scripted_slots.size() && i < area->scripted_formations.size(); ++i) {
        if (area->scripted_slots[i] == encounter_id) {
            form_idx = i;
            break;
        }
    }
    for (const u32 unit_idx : area->scripted_formations[form_idx]) {
        if (unit_idx < area->units.size()) foes.push_back(area->units[unit_idx]);
    }
    return !foes.empty();
}

[[nodiscard]] bool TryBuildBossProgramFoes(const story::ProgramRegistry<story::boss::BossOverlayProgram>& bosses,
                                           const GameContent* content, u32 encounter_id, std::vector<Enemy>& foes) {
    const auto* bprog = bosses.Find(encounter_id);
    if (bprog == nullptr || bprog->part_count == 0u) return false;
    const usize parts = std::min<usize>(bprog->part_count, story::boss::kMaxBossParts);
    for (usize i = 0u; i < parts; ++i) {
        const StrView pname = bprog->parts[i].name;
        if (const Enemy* cat = MatchCatalogEnemyByBoss(content, encounter_id, pname); cat != nullptr) {
            foes.push_back(*cat);
            continue;
        }
        foes.push_back(MakeFallbackBossEnemy(encounter_id, pname.empty() ? bprog->display_name : pname, true));
    }
    return !foes.empty();
}

[[nodiscard]] std::vector<Enemy>
BuildScenarioBattleFoes(const FieldMap* area, const story::ProgramRegistry<story::boss::BossOverlayProgram>& bosses,
                        const GameContent* content, u32 encounter_id) {
    std::vector<Enemy> foes{};
    if (TryBuildAreaScriptedFoes(area, encounter_id, foes)) return foes;
    if (TryBuildBossProgramFoes(bosses, content, encounter_id, foes)) return foes;
    if (area != nullptr && !area->units.empty()) {
        foes.push_back(area->units.front());
        return foes;
    }
    foes.push_back(MakeFallbackBossEnemy(encounter_id, "Boss", false));
    return foes;
}

void AppendPartyMemberEntity(sim::EntityStore& reg, party::PartyRoster& roster, const bof3::core::CatalogView& catalog,
                             u32 char_id, StrView name, StrView slug, i64 level = 1, usize max_active_party = 0u) {
    for (const sim::Entity e : roster.active_members) {
        if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == char_id) return;
    }
    for (const sim::Entity e : roster.reserve_members) {
        if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == char_id) return;
    }
    const sim::Entity e = reg.create();
    CharacterIdentity ident{};
    ident.character_id = char_id;
    ident.joined = true;
    ident.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(ident.name.data(), name.data(), n);
    reg.emplace<CharacterIdentity>(e, ident);
    reg.emplace<Combatant>(e, Combatant{.slot = static_cast<u32>(roster.ActiveCount()), .is_ally = true});
    constexpr i64 kDefaultMemberHp = 45;
    constexpr i64 kDefaultMemberAp = 12;
    constexpr i64 kDefaultMemberPwr = 12;
    constexpr i64 kDefaultMemberDef = 9;
    constexpr i64 kDefaultMemberAgl = 10;
    constexpr i64 kDefaultMemberInt = 9;
    constexpr f64 kDefaultMemberAccuracy = 100.0;

    const auto step = party::GrowthService::QueryStep(catalog, slug, std::max<i64>(1, level));
    party::BaseAttributes base{};
    base.max_hp = step.hp > 0 ? step.hp : kDefaultMemberHp;
    base.max_ap = step.ap > 0 ? step.ap : kDefaultMemberAp;
    base.power = step.power > 0 ? step.power : kDefaultMemberPwr;
    base.defense = step.defense > 0 ? step.defense : kDefaultMemberDef;
    base.agility = step.agility > 0 ? step.agility : kDefaultMemberAgl;
    base.intelligence = step.intelligence > 0 ? step.intelligence : kDefaultMemberInt;
    base.level = std::max<i64>(1, level);
    reg.emplace<party::BaseAttributes>(e, base);

    party::ResolvedAttributes attrs{};
    attrs.max_hp = base.max_hp;
    attrs.max_ap = base.max_ap;
    attrs.power = base.power;
    attrs.defense = base.defense;
    attrs.agility = base.agility;
    attrs.intelligence = base.intelligence;
    attrs.level = base.level;
    attrs.accuracy = kDefaultMemberAccuracy;
    reg.emplace<party::ResolvedAttributes>(e, attrs);
    reg.emplace<party::Vitals>(e, party::Vitals{.hp = attrs.max_hp, .ap = attrs.max_ap});
    reg.emplace<bof3::party::CharacterProgression>(e);
    reg.emplace<bof3::party::EquipmentLoadout>(e);
    const bool join_active = (max_active_party == 0u) || (roster.ActiveCount() < max_active_party);
    (void)party::AddPartyMember(roster, e, join_active);
}

[[nodiscard]] StrView ResolveAreaMessage(const FieldMap* area, u32 msg_idx) noexcept {
    if (area != nullptr && msg_idx < area->messages.size() && !area->messages[msg_idx].empty()) {
        return area->messages[msg_idx];
    }
    return "The story unfolds...";
}

[[nodiscard]] u64 ResolveScoreTrackId(const GameContent* content, u32 score_idx) noexcept {
    if (content != nullptr && score_idx < content->score_media_ids.size()) {
        return content->score_media_ids[score_idx];
    }
    return score_idx;
}

void PlayAudioScoreTrack(const sdk::HostServiceTable* services, const GameContent* content, u32 score_idx, bool loop,
                         u64& active_track) noexcept {
    if (!sdk::SupportsAudio(services) || services->audio->play_music == nullptr) return;
    if (const u64 tid = ResolveScoreTrackId(content, score_idx); tid != 0u) {
        (void)services->audio->play_music(services->host, tid, 1.0f, loop);
        active_track = tid;
    }
}

} // namespace

void ShellHost::SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask) noexcept {
    auto& st = m_scenario_state;
    st.scenario_id = static_cast<u8>(m_active_scenario_id & kByteMask);
    st.step = static_cast<u8>(m_scene_step & kByteMask);
    st.area_id = field != nullptr ? field->area_id : m_current_area_index;
    st.party_size = static_cast<u32>(m_roster.ActiveCount());
    st.pressed_mask = pressed_mask;
    st.fade_busy = m_fade.active;
    st.message_busy = field != nullptr && field->dialogue_box.Active();
    st.battle_busy = ActiveSceneKind() == SceneKind::Battle;
    m_scenario_host.state = st;
    m_scenario_host.prim_emitter = &m_render.emitter;
    m_scenario_host.actions.clear();
}

void ShellHost::ApplyStoryPartySetup(u32 preset_id) {
    EnsureDefaultParty();
    struct CompanionPreset {
        u32 char_id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<CompanionPreset, kPartySpriteSlotCount> kCompanionPresets{{
        {0u, "Ryu", "ryu"},
        {2u, "Rei", "rei"},
        {3u, "Teepo", "teepo"},
        {1u, "Nina", "nina"},
        {4u, "Momo", "momo"},
        {6u, "Garr", "garr"},
        {5u, "Peco", "peco"},
    }};
    constexpr u32 kCharIdNina = 1u;
    constexpr u32 kCharIdGarr = 6u;
    const i64 era_level = (m_active_scenario_id >= story::kScenarioIdAdultTimeskip) ? 18 : 1;
    if (preset_id >= 1u && preset_id < kCompanionPresets.size()) {
        const auto& p = kCompanionPresets[preset_id];
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, p.char_id, p.name, p.slug, era_level,
                                m_enhanced.party_limit);
    } else if (preset_id >= kCompanionPresets.size()) {
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, kCharIdNina, "Nina", "nina", era_level,
                                m_enhanced.party_limit);
        AppendPartyMemberEntity(m_world.Registry(), m_roster, m_catalog_view, kCharIdGarr, "Garr", "garr", era_level,
                                m_enhanced.party_limit);
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
    }
}

bool ShellHost::ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field) {
    switch (act.kind) {
    case story::ScenarioAction::Kind::WarpArea: {
        const u16 dst = static_cast<u16>(act.area_id);
        const Opt<Vec3> pos = (act.param_a != 0u || act.param_b != 0u)
                                  ? Opt<Vec3>{Vec3{static_cast<f32>(act.param_a), 0.0f, static_cast<f32>(act.param_b)}}
                                  : Opt<Vec3>{};
        BeginFieldWarpFade(dst, std::format("area{:03d}", dst), pos, false);
        return true;
    }
    case story::ScenarioAction::Kind::StartBattle: {
        const auto foes = BuildScenarioBattleFoes(m_current_area, m_bosses, m_content, act.param_a);
        EnterBattle(static_cast<u16>(act.param_a), foes, true);
        return true;
    }
    case story::ScenarioAction::Kind::RequestMessage:
        if (field != nullptr) OpenSimpleDialogue(*field, m_hero_name, ResolveAreaMessage(m_current_area, act.param_a));
        return false;
    case story::ScenarioAction::Kind::FadeOut:
    case story::ScenarioAction::Kind::FadeIn: {
        const bool out = act.kind == story::ScenarioAction::Kind::FadeOut;
        m_fade.active = true;
        m_fade.fading_out = out;
        m_fade.fade_only = true;
        m_fade.alpha = out ? 0.0f : 1.0f;
        m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
        return false;
    }
    case story::ScenarioAction::Kind::PlayBgm:
        PlayAudioScoreTrack(m_services, m_content, act.param_a, true, m_active_music_track);
        return false;
    case story::ScenarioAction::Kind::PlaySe:
        PlaySfxCue(static_cast<u8>(act.param_a & kByteMask));
        return false;
    case story::ScenarioAction::Kind::StartXa:
        PlayAudioScoreTrack(m_services, m_content, act.param_a, false, m_active_music_track);
        PlaySfxCue(static_cast<u8>(act.param_a & kByteMask));
        return false;
    case story::ScenarioAction::Kind::SetFlag:
        if (act.param_b != 0u)
            m_flags.Set(act.param_a);
        else
            m_flags.Clear(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetupParty:
        ApplyStoryPartySetup(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetCellPalette:
        m_render.emitter.CellSetPalette(static_cast<u16>(act.param_a), static_cast<u16>(act.param_b),
                                        static_cast<u16>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::ShakeCamera:
        if (field != nullptr) {
            const f32 amp = std::max<f32>(1.0f, static_cast<f32>(act.param_a)) * kCameraShakeOffset;
            const f32 sign = (m_tick_count & 1u) == 0u ? 1.0f : -1.0f;
            const Vec3 cur = field->controller.Camera().Target();
            field->controller.Camera().SnapCut(Vec3{cur.x + sign * amp, cur.y, cur.z - sign * amp});
        }
        return false;
    case story::ScenarioAction::Kind::AdvanceScenario:
        RunScenarioInit(act.param_a > 0u ? act.param_a : (m_active_scenario_id + 1u));
        return true;
    default:
        return false;
    }
}

void ShellHost::ExecuteScenarioActions(FieldScene* field) {
    m_scenario_state = m_scenario_host.state;
    m_scene_step = m_scenario_state.step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    if (m_scenario_host.actions.empty()) return;

    const auto actions = m_scenario_host.actions;
    for (const auto& act : actions) {
        if (ExecuteSingleScenarioAction(act, field)) return;
    }
}

void ShellHost::RunScenarioInit(u32 scenario_id) {
    m_active_scenario_id = scenario_id;
    m_scene_number = scenario_id;
    m_scene_step = 0u;
    m_story.scene = m_scene_number;
    m_story.step = 0u;
    m_scenario_state.scenario_id = static_cast<u8>(scenario_id & kByteMask);
    m_scenario_state.step = 0u;
    m_scenario_state.sub_step = 0u;
    if (scenario_id == story::kScenarioIdEndingCredits) {
        m_ending_credits_active = true;
        m_ending_credits_ticks = 0u;
    } else if (scenario_id == story::kScenarioIdNewGamePlus) {
        m_ending_credits_active = false;
        m_flags.Set(story::kScenarioIdNewGamePlus);
    }
    auto* field = std::get_if<FieldScene>(&m_scene);
    if (field != nullptr) {
        SyncFieldPartyForms(*field);
    }
    SyncScenarioHostFromShell(field, 0u);
    if (const auto* scen = m_scenarios.Find(scenario_id); scen != nullptr && scen->on_init != nullptr) {
        scen->on_init(m_scenario_host);
        ExecuteScenarioActions(field);
    }
}

void ShellHost::StepFieldScenarioAndArea(FieldScene& field, u32 pressed) {
    if (const auto* scen = m_scenarios.Find(m_active_scenario_id); scen != nullptr) {
        SyncScenarioHostFromShell(&field, pressed);
        const Vec3 lp = field.controller.Leader().position;
        const auto tx = static_cast<u16>(std::max(0.0f, std::floor(lp.x)));
        const auto tz = static_cast<u16>(std::max(0.0f, std::floor(lp.z)));
        if (scen->probe_position != nullptr && (tx != field.last_probe_tile_x || tz != field.last_probe_tile_z)) {
            field.last_probe_tile_x = tx;
            field.last_probe_tile_z = tz;
            (void)scen->probe_position(m_scenario_host, tx, tz);
        }
        if (scen->on_frame != nullptr) scen->on_frame(m_scenario_host);
        ExecuteScenarioActions(&field);
        if (!std::holds_alternative<FieldScene>(m_scene)) return;
    }
    if (const auto* area_prog = m_areas.Find(field.area_id); area_prog != nullptr && area_prog->on_tick != nullptr) {
        const Vec3 lp = field.controller.Leader().position;
        story::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.frame_count = static_cast<u32>(m_tick_count);
        actx.player_cell_x = static_cast<i32>(std::floor(lp.x));
        actx.player_cell_y = static_cast<i32>(std::floor(lp.z));
        actx.prim_emitter = &m_render.emitter;
        area_prog->on_tick(actx);
        if (actx.camera_locked) {
            field.controller.Camera().Reset(lp, actx.camera_yaw, actx.camera_pitch);
        }
    }
}

} // namespace bof3::scene
