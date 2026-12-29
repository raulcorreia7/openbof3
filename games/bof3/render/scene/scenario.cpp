#include <bof3/systems/party/growth_table.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>

namespace bof3::scene {
namespace {

constexpr u32 kByteMask = 0xFFu;
constexpr u32 kBitsPerWord = 64u;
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

[[nodiscard]] bool TryBuildBossProgramFoes(const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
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
BuildScenarioBattleFoes(const FieldMap* area, const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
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

struct CompanionJoinSpec {
    u32 char_id = 0u;
    StrView name{};
    StrView slug{};
    i64 level = 1;
    usize max_active_party = 0u;
};

[[nodiscard]] bool TryPromoteReserveMember(party::PartyRoster& roster, u32 char_id, usize max_active_party) {
    for (usize i = 0u; i < roster.reserve_members.size(); ++i) {
        const CharacterId cid = roster.reserve_members[i];
        const auto* ch = roster.Find(cid);
        if (ch == nullptr || ch->identity.character_id != char_id) continue;
        if (max_active_party == 0u || roster.ActiveCount() < max_active_party) {
            roster.reserve_members.erase(roster.reserve_members.begin() + static_cast<::core::isize>(i));
            roster.active_members.push_back(cid);
        }
        return true;
    }
    return false;
}

void SidelineFollowersToReserve(party::PartyRoster& roster) {
    if (roster.active_members.size() <= 1u) return;
    while (roster.active_members.size() > 1u) {
        const CharacterId moved = roster.active_members.back();
        roster.active_members.pop_back();
        roster.reserve_members.push_back(moved);
    }
    roster.leader = roster.active_members.front();
}

void AppendPartyMemberCharacter(party::PartyRoster& roster, const bof3::core::CatalogView& catalog,
                                const CompanionJoinSpec& spec) {
    for (const CharacterId cid : roster.active_members) {
        if (const auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == spec.char_id) return;
    }
    if (TryPromoteReserveMember(roster, spec.char_id, spec.max_active_party)) return;
    party::Character ch{};
    ch.identity.character_id = spec.char_id;
    ch.identity.joined = true;
    ch.identity.name.fill('\0');
    const usize n = std::min<usize>(spec.name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(ch.identity.name.data(), spec.name.data(), n);
    ch.combatant.slot = static_cast<u32>(roster.ActiveCount());
    ch.combatant.is_ally = true;
    constexpr i64 kDefaultMemberHp = 45;
    constexpr i64 kDefaultMemberAp = 12;
    constexpr i64 kDefaultMemberPwr = 12;
    constexpr i64 kDefaultMemberDef = 9;
    constexpr i64 kDefaultMemberAgl = 10;
    constexpr i64 kDefaultMemberInt = 9;
    constexpr f64 kDefaultMemberAccuracy = 100.0;

    const auto step = party::GrowthService::QueryStep(catalog, spec.slug, std::max<i64>(1, spec.level));
    ch.base.max_hp = step.hp > 0 ? step.hp : kDefaultMemberHp;
    ch.base.max_ap = step.ap > 0 ? step.ap : kDefaultMemberAp;
    ch.base.power = step.power > 0 ? step.power : kDefaultMemberPwr;
    ch.base.defense = step.defense > 0 ? step.defense : kDefaultMemberDef;
    ch.base.agility = step.agility > 0 ? step.agility : kDefaultMemberAgl;
    ch.base.intelligence = step.intelligence > 0 ? step.intelligence : kDefaultMemberInt;
    ch.base.level = std::max<i64>(1, spec.level);
    ch.base.accuracy = kDefaultMemberAccuracy;

    ch.stats.max_hp = ch.base.max_hp;
    ch.stats.max_ap = ch.base.max_ap;
    ch.stats.power = ch.base.power;
    ch.stats.defense = ch.base.defense;
    ch.stats.agility = ch.base.agility;
    ch.stats.intelligence = ch.base.intelligence;
    ch.stats.level = ch.base.level;
    ch.stats.accuracy = kDefaultMemberAccuracy;
    ch.vitals = party::Vitals{.hp = ch.stats.max_hp, .ap = ch.stats.max_ap};
    ch.progression.level = ch.base.level;
    ch.condition.joined = true;
    ch.dirty_stats = false;

    const CharacterId cid = roster.CreateCharacter(std::move(ch));
    const bool join_active = (spec.max_active_party == 0u) || (roster.ActiveCount() < spec.max_active_party);
    (void)roster.AddMember(cid, join_active);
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

void SceneHost::SyncScenarioFlagsFromBank() {
    auto& dst = m_story_audio->scenario_host.flags;
    dst.clear();
    const Span<const u64> words = m_flags.Words();
    for (usize word_idx = 0u; word_idx < words.size(); ++word_idx) {
        u64 bits = words[word_idx];
        while (bits != 0u) {
            const u32 bit = static_cast<u32>(std::countr_zero(bits));
            const u32 flag_id = static_cast<u32>(word_idx * kBitsPerWord + bit);
            dst.emplace_back(flag_id, true);
            bits &= (bits - 1u);
        }
    }
}

void SceneHost::SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask) {
    auto& st = m_scenario_state;
    st.scenario_id = static_cast<u8>(m_active_scenario_id & kByteMask);
    st.step = static_cast<u8>(m_scene_step & kByteMask);
    st.area_id = field != nullptr ? field->area_id : m_current_area_index;
    st.party_size = static_cast<u32>(m_roster.ActiveCount());
    st.pressed_mask = pressed_mask;
    st.fade_busy = m_fade.active;
    st.message_busy = field != nullptr && field->dialogue_box.Active();
    st.battle_busy = ActiveSceneKind() == SceneKind::Battle;

    auto& host = m_story_audio->scenario_host;
    host.state = st;
    host.prim_emitter = &m_render_subhost->scratch.emitter;
    host.actions.clear();
    host.leader_facing = field != nullptr ? static_cast<u8>(field->controller.Leader().facing & 7u) : 0u;
    host.interact_pressed = (pressed_mask & sdk::kInputConfirm) != 0u;
    host.party_setup_failed = false;
    host.party_char_ids.clear();
    host.leader_char_id = 0u;
    for (usize i = 0u; i < m_roster.active_members.size(); ++i) {
        if (const auto* ch = m_roster.Find(m_roster.active_members[i]); ch != nullptr) {
            if (i == 0u) host.leader_char_id = ch->identity.character_id;
            host.party_char_ids.push_back(ch->identity.character_id);
        }
    }
    struct TrackedStoryItem {
        u16 cat;
        u16 item_id;
        ::core::StrID key;
    };
    static const auto kStoryTrackedItems = []() {
        constexpr std::array<std::pair<u16, u16>, 15u> kPairs{{
            {story::kStoryItem.cat_item, story::kStoryItem.plate},
            {story::kStoryItem.cat_item, story::kStoryItem.shaly_seed},
            {story::kStoryItem.cat_item, story::kStoryItem.vinegar},
            {story::kStoryItem.cat_item, story::kStoryItem.mackerel},
            {story::kStoryItem.cat_item, story::kStoryItem.horseradish},
            {story::kStoryItem.cat_item, story::kStoryItem.part_a},
            {story::kStoryItem.cat_item, story::kStoryItem.part_b},
            {story::kStoryItem.cat_item, story::kStoryItem.part_c},
            {story::kStoryItem.cat_item, story::kStoryItem.part_d},
            {story::kStoryItem.cat_item, story::kStoryItem.part_e},
            {story::kStoryItem.cat_item, story::kStoryItem.part_f},
            {story::kStoryItem.cat_item, story::kStoryItem.part_g},
            {story::kStoryItem.cat_item, story::kStoryItem.part_h},
            {story::kStoryItem.cat_vital, story::kStoryItem.vital_memo},
            {story::kStoryItem.cat_vital, story::kStoryItem.vital_card_key_a},
        }};
        std::array<TrackedStoryItem, kPairs.size()> out{};
        for (usize i = 0u; i < kPairs.size(); ++i) {
            out[i] = {kPairs[i].first, kPairs[i].second,
                      ::core::StrID(std::format("item.{}.{}", kPairs[i].first, kPairs[i].second))};
        }
        return out;
    }();
    host.items.clear();
    for (const auto& entry : kStoryTrackedItems) {
        const i64 qty = party::StackCount(m_inventory, entry.key);
        if (qty > 0) host.SetItemCount(entry.cat, entry.item_id, static_cast<u32>(qty));
    }
    SyncScenarioFlagsFromBank();
}

void SceneHost::ApplyStoryPartySetup(u32 preset_id) {
    EnsureDefaultParty();
    struct CompanionPreset {
        u32 char_id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<CompanionPreset, kPartySpriteSlotCount> kCompanionPresets{{
        {0u, "Ryu", "ryu"},
        {2u, "Rei", "rei"},
        {1u, "Nina", "nina"},
        {4u, "Momo", "momo"},
        {5u, "Peco", "peco"},
        {6u, "Garr", "garr"},
        {3u, "Teepo", "teepo"},
    }};
    constexpr u32 kCharIdNina = 1u;
    constexpr u32 kCharIdGarr = 6u;
    const bool wyndia_unreleased_solo = (m_active_scenario_id == story::Id(story::Chapter::Wyndia) &&
                                         !m_flags.Test(story::Id(story::StoryFlag::CastleEscaped)) &&
                                         preset_id == story::Id(story::PartyPreset::RyuSolo));
    const bool solo_split = (preset_id == 0u) || (preset_id == story::Id(story::PartyPreset::WhelpSolo)) ||
                            wyndia_unreleased_solo ||
                            (preset_id == story::Id(story::PartyPreset::RyuSolo) &&
                             (m_active_scenario_id == story::Id(story::Chapter::McNeilManor) ||
                              m_active_scenario_id == story::Id(story::Chapter::AngelTower)));
    const i64 era_level = (m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip)) ? 18 : 1;
    if (solo_split) {
        SidelineFollowersToReserve(m_roster);
    } else if (preset_id == story::Id(story::PartyPreset::YoungRyuTeepoRei)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{2u, "Rei", "rei", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{3u, "Teepo", "teepo", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::RyuNinaMomo)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdNina, "Nina", "nina", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{4u, "Momo", "momo", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::WithPeco)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{5u, "Peco", "peco", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::WithGarr) ||
               preset_id == story::Id(story::PartyPreset::GarrFlashback)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdGarr, "Garr", "garr", era_level, m_enhanced.party_limit});
    } else if (preset_id >= 1u && preset_id < kCompanionPresets.size()) {
        const auto& p = kCompanionPresets[preset_id];
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{p.char_id, p.name, p.slug, era_level, m_enhanced.party_limit});
    } else if (preset_id >= kCompanionPresets.size()) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdNina, "Nina", "nina", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdGarr, "Garr", "garr", era_level, m_enhanced.party_limit});
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
    }
    m_story_audio->scenario_host.party_setup_failed = (m_roster.ActiveCount() == 0u);
}

bool SceneHost::ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field) {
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
        const auto foes = BuildScenarioBattleFoes(m_current_area, m_story_audio->bosses, m_content, act.param_a);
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
        PlaySfxCue(static_cast<u16>(act.param_a & 0xFFFFu));
        return false;
    case story::ScenarioAction::Kind::StartXa:
        if (m_content != nullptr && act.param_a < m_content->xa_media_ids.size() &&
            m_content->xa_media_ids[act.param_a] != 0u && sdk::SupportsAudio(m_services) &&
            m_services->audio->play_music != nullptr) {
            const u64 xa_id = m_content->xa_media_ids[act.param_a];
            (void)m_services->audio->play_music(m_services->host, xa_id, 1.0f, false);
            m_active_music_track = xa_id;
        } else {
            PlayAudioScoreTrack(m_services, m_content, act.param_a, false, m_active_music_track);
        }
        PlaySfxCue(static_cast<u16>(act.param_a & 0xFFFFu));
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
        m_render_subhost->scratch.emitter.CellSetPalette(static_cast<u16>(act.param_a), static_cast<u16>(act.param_b),
                                                         static_cast<u16>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::ShakeCamera:
        if (field != nullptr && !m_enhanced.reduced_motion) {
            const f32 amp = std::max<f32>(1.0f, static_cast<f32>(act.param_a)) * kCameraShakeOffset;
            const f32 sign = (m_tick_count & 1u) == 0u ? 1.0f : -1.0f;
            const Vec3 cur = field->controller.Camera().Target();
            field->controller.Camera().SnapCut(Vec3{cur.x + sign * amp, cur.y, cur.z - sign * amp});
        }
        return false;
    case story::ScenarioAction::Kind::AdvanceScenario:
        RunScenarioInit(act.param_a > 0u ? act.param_a : (m_active_scenario_id + 1u));
        return true;
    case story::ScenarioAction::Kind::GiveItem: {
        const auto cat = static_cast<u16>(act.param_c & 0xFFFFu);
        const auto item_id = static_cast<u16>(act.param_a & 0xFFFFu);
        const i64 count = static_cast<i64>(std::max<u32>(1u, act.param_b));
        (void)party::AddStack(m_inventory, ::core::StrID(std::format("item.{}.{}", cat, item_id)), count);
        return false;
    }
    case story::ScenarioAction::Kind::StartEffect:
        story::StartPersistentSceneEffect(m_story_audio->scenario_host.effects,
                                          static_cast<story::SceneEffectKind>(act.param_a & kByteMask),
                                          static_cast<f32>(act.param_b), static_cast<f32>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::StopEffects:
        m_story_audio->scenario_host.effects.Clear();
        return false;
    default:
        return false;
    }
}

void SceneHost::ExecuteScenarioActions(FieldScene* field) {
    m_scenario_state = m_story_audio->scenario_host.state;
    m_scene_step = m_scenario_state.step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    // #4100 guard: if Wyndia Castle case 22 entry state is stuck with no active dialogue or fade, release cleanly.
    constexpr u8 kWyndiaStuckEntrySubStep = 22u;
    constexpr u8 kWyndiaReleasedSubStep = 23u;
    constexpr u8 kWyndiaReleaseScriptVar = 0x51u;
    const bool dialogue_busy = field != nullptr && field->dialogue_box.Active();
    if (m_active_scenario_id == story::Id(story::Chapter::Wyndia) &&
        m_scenario_state.sub_step == kWyndiaStuckEntrySubStep && !dialogue_busy && !m_fade.active) {
        m_scenario_state.script_vars[0] = kWyndiaReleaseScriptVar;
        m_scenario_state.sub_step = kWyndiaReleasedSubStep;
        m_scenario_state.script_active = false;
        m_story_audio->scenario_host.state = m_scenario_state;
        m_fade.active = true;
        m_fade.fading_out = false;
        m_fade.fade_only = true;
        m_fade.alpha = 1.0f;
        m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
    }
    if (m_story_audio->scenario_host.actions.empty()) return;

    static thread_local std::vector<story::ScenarioAction> actions{};
    actions.assign(m_story_audio->scenario_host.actions.begin(), m_story_audio->scenario_host.actions.end());
    m_story_audio->scenario_host.actions.clear();
    for (const auto& act : actions) {
        if (ExecuteSingleScenarioAction(act, field)) return;
    }
}

void SceneHost::RunScenarioInit(u32 scenario_id) {
    m_active_scenario_id = scenario_id;
    m_scene_number = scenario_id;
    m_scene_step = 0u;
    m_story.scene = m_scene_number;
    m_story.step = 0u;
    m_scenario_state.scenario_id = static_cast<u8>(scenario_id & kByteMask);
    m_scenario_state.step = 0u;
    m_scenario_state.sub_step = 0u;
    if (scenario_id == story::Id(story::Chapter::EndingCredits)) {
        EnterEndingCredits(*this, m_services);
        return;
    } else if (scenario_id == story::Id(story::Chapter::NewGamePlus)) {
        m_ending_credits_active = false;
        m_flags.Set(story::Id(story::Chapter::NewGamePlus));
    }
    auto* field = std::get_if<FieldScene>(&m_scene);
    if (field != nullptr) {
        field->last_probe_tile_x = field->last_probe_tile_z = std::numeric_limits<u16>::max();
        SyncFieldPartyForms(*field);
    }
    SyncScenarioHostFromShell(field, 0u);
    if (const auto* scen = m_story_audio->scenarios.Find(scenario_id); scen != nullptr) {
        scen->Init(m_story_audio->scenario_host);
        ExecuteScenarioActions(field);
    }
}

void SceneHost::StepFieldScenarioAndArea(FieldScene& field, u32 pressed) {
    const Vec3 lp = field.controller.Leader().position;
    const auto tx = static_cast<u16>(std::max(0.0f, std::floor(lp.x)));
    const auto tz = static_cast<u16>(std::max(0.0f, std::floor(lp.z)));
    const bool first_probe = field.last_probe_tile_x == std::numeric_limits<u16>::max();
    const bool moved = tx != field.last_probe_tile_x || tz != field.last_probe_tile_z;
    field.last_probe_tile_x = tx;
    field.last_probe_tile_z = tz;
    if (const auto* scen = m_story_audio->scenarios.Find(m_active_scenario_id); scen != nullptr) {
        SyncScenarioHostFromShell(&field, pressed);
        if (moved) (void)scen->Probe(m_story_audio->scenario_host, tx, tz);
        scen->Tick(m_story_audio->scenario_host);
        ExecuteScenarioActions(&field);
        // Step persistent scene effect state machines and emit 2D orthographic FX layer data
        // (passing nullptr avoids pushing screen-space coordinates into the 3D world mesh emitter).
        auto& fx = m_story_audio->scenario_host.effects;
        if (fx.AnyActive()) {
            story::StepPersistentSceneEffects(fx, m_scenario_state.script_vars[0], nullptr);
            for (const u32 sfx_id : fx.pending_sfx) {
                PlaySfxCue(static_cast<u8>(sfx_id & kByteMask));
            }
        }
        if (!std::holds_alternative<FieldScene>(m_scene) || field.dialogue_box.Active() || m_fade.active) return;
    }
    if (const auto* area_prog = m_story_audio->areas.Find(field.area_id); area_prog != nullptr) {
        auto& camera = field.controller.Camera();
        if (first_probe && story::HasAreaFeature(area_prog->features, story::AreaFeatureFlags::HasCameraRails)) {
            const auto& rail = area_prog->default_rail;
            const bool global = rail.max_x == 0 && rail.max_y == 0;
            const f32 edge = std::numeric_limits<f32>::max();
            camera.SetZones({{.min_xz = global ? Vec2{-edge} : Vec2{rail.min_x, rail.min_y},
                              .max_xz = global ? Vec2{edge} : Vec2{rail.max_x, rail.max_y},
                              .target_pitch = rail.target_pitch,
                              .target_yaw = rail.target_yaw}});
        }
        auto& actx = m_story_audio->area_ctx;
        if (actx.area_id != field.area_id || actx.triggered_events.capacity() == 0u) {
            constexpr usize kInitialTriggeredEventsReserve = 16u;
            actx.puzzle = {};
            actx.area_id = field.area_id;
            actx.triggered_events.reserve(kInitialTriggeredEventsReserve);
        }
        actx.triggered_events.clear();
        actx.actions.clear();
        actx.frame_count = static_cast<u32>(m_tick_count);
        actx.player_cell_x = static_cast<i32>(std::floor(lp.x));
        actx.player_cell_y = static_cast<i32>(std::floor(lp.z));
        actx.prim_emitter = &m_render_subhost->scratch.emitter;
        actx.puzzle.input_held = m_prev_buttons != 0u;
        actx.camera_yaw = camera.YawPsx();
        actx.camera_pitch = camera.PitchPsx();
        area_prog->Tick(actx);
        if (actx.camera_locked && (camera.YawPsx() != actx.camera_yaw || camera.PitchPsx() != actx.camera_pitch)) {
            camera.Reset(lp, actx.camera_yaw, actx.camera_pitch);
        }
    }
}

} // namespace bof3::scene
