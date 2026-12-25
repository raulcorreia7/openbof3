#include "scene_host_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace bof3::scene {
namespace {

constexpr f32 kFixedScale = 65536.0f;
constexpr f64 kDefaultAccuracyPct = 100.0;
constexpr u64 kMaxSnapshotHours = 99u;

[[nodiscard]] Str ReadMemberName(const entt::registry& reg, entt::entity e) {
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, std::strlen(id->name.data()));
        if (len > 0u) return {id->name.data(), len};
    }
    return "Ryu";
}

void WriteMemberName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(id.name.data(), name.data(), n);
}

[[nodiscard]] save::SnapshotPartyMember CapturePartyMember(const entt::registry& reg, entt::entity e, bool is_leader) {
    save::SnapshotPartyMember pm{};
    pm.name = ReadMemberName(reg, e);
    pm.joined = true;
    pm.active = true;
    pm.is_leader = is_leader;
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        pm.character_id = id->character_id;
        pm.age_stage = id->age_stage;
    }
    if (const auto* v = reg.try_get<party::Vitals>(e)) {
        pm.hp = v->hp;
        pm.ap = v->ap;
    }
    if (const auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
        pm.level = static_cast<u32>(std::max<i64>(1, r->level));
        pm.max_hp = r->max_hp;
        pm.max_ap = r->max_ap;
        pm.power = r->power;
        pm.defense = r->defense;
        pm.agility = r->agility;
        pm.intelligence = r->intelligence;
    }
    if (const auto* p = reg.try_get<bof3::party::CharacterProgression>(e)) {
        pm.exp = static_cast<u64>(std::max<i64>(0, p->total_exp));
    }
    return pm;
}

void CaptureBattleSnapshot(const entt::registry& reg, const BattleScene& battle, save::WorldSnapshot& snap) {
    snap.battle.in_battle = true;
    snap.battle.encounter_id = battle.encounter_id;
    snap.battle.turn_number = battle.scheduler.RoundNumber();
    snap.battle.phase = static_cast<u8>(battle.scheduler.Phase());
    snap.battle.command_cursor = static_cast<u8>(battle.ring.PrimarySlot());
    snap.battle.target_cursor = static_cast<u8>(battle.ring.TargetCursor());
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        const entt::entity ee = battle.enemies[i];
        if (ee == entt::null || !reg.valid(ee)) continue;
        save::SnapshotBattleEnemy se{};
        if (i < battle.enemy_defs.size()) {
            se.enemy_id = static_cast<u16>(battle.enemy_defs[i].id);
            se.name = battle.enemy_defs[i].name;
        }
        if (const auto* v = reg.try_get<party::Vitals>(ee)) {
            se.hp = v->hp;
            se.ap = v->ap;
            se.alive = v->Alive();
        }
        if (const auto* r = reg.try_get<party::ResolvedAttributes>(ee)) {
            se.max_hp = r->max_hp;
            se.max_ap = r->max_ap;
        }
        snap.battle.enemies.push_back(std::move(se));
    }
}

void RestorePartyMember(entt::registry& reg, party::PartyRoster& roster, const save::SnapshotPartyMember& pm,
                        usize slot) {
    const entt::entity e = reg.create();
    CharacterIdentity ident{};
    ident.character_id = pm.character_id;
    ident.age_stage = pm.age_stage;
    WriteMemberName(ident, pm.name);
    reg.emplace<CharacterIdentity>(e, ident);
    Combatant comb{};
    comb.is_ally = true;
    comb.slot = static_cast<u8>(slot);
    reg.emplace<Combatant>(e, comb);
    reg.emplace<party::Vitals>(e, party::Vitals{.hp = pm.hp, .ap = pm.ap});
    party::ResolvedAttributes attrs{};
    attrs.max_hp = pm.max_hp;
    attrs.max_ap = pm.max_ap;
    attrs.power = pm.power;
    attrs.defense = pm.defense;
    attrs.agility = pm.agility;
    attrs.intelligence = pm.intelligence;
    attrs.level = static_cast<i64>(pm.level);
    attrs.accuracy = kDefaultAccuracyPct;
    reg.emplace<party::ResolvedAttributes>(e, attrs);
    bof3::party::CharacterProgression prog{};
    prog.total_exp = static_cast<i64>(pm.exp);
    reg.emplace<bof3::party::CharacterProgression>(e, prog);
    (void)party::AddPartyMember(roster, e, pm.active);
    if (pm.is_leader) roster.leader = e;
}

} // namespace

save::WorldSnapshot ShellHost::CaptureSnapshot() const {
    save::WorldSnapshot snap{};
    snap.game_mode = static_cast<u8>(ActiveSceneKind());
    snap.return_mode = static_cast<u8>(SceneKind::Field);
    snap.hero_name = m_hero_name;
    snap.tick_count = m_tick_count;
    snap.save_count = m_save_count;

    snap.play_clock = save::SnapshotPlayClock{
        .hours = static_cast<u8>(std::min<u64>(m_play_clock.play_clock.hours, kMaxSnapshotHours)),
        .minutes = m_play_clock.play_clock.minutes,
        .seconds = m_play_clock.play_clock.seconds,
        .thirtieths = m_play_clock.play_clock.thirtieths,
    };
    snap.rng = save::SnapshotGameRand{
        .retail_seed = m_game_rand.RawSeed(),
        .sideband_seed = 0u,
        .rng_mode = static_cast<u8>(m_game_rand.Policy()),
    };
    snap.flags.extended_flags = m_flags.Bits();
    snap.progression.chapter = m_chapter;
    snap.config.message_speed = static_cast<::core::i8>(m_message_speed);
    snap.config.window_style = m_window_style;
    snap.config.window_clut = m_window_clut;
    snap.config.mono_sound = m_mono_sound;
    snap.config.autorun = m_autorun;
    snap.config.controller_preset = m_controller_preset;
    constexpr u32 kByteMask = 0xFFu;
    snap.vm.scenario_id = static_cast<u16>(m_scene_number);
    snap.vm.scene_step = static_cast<u8>(m_scene_step & kByteMask);
    snap.vm.scene_substep = m_scenario_state.sub_step;
    for (usize i = 0u; i < snap.vm.script_vars.size() && i < m_scenario_state.script_vars.size(); ++i) {
        snap.vm.script_vars[i] = m_scenario_state.script_vars[i];
    }
    snap.inventory.zenny = m_inventory.currency;
    if (m_content != nullptr) {
        for (const auto& st : m_inventory.stacks) {
            if (st.quantity <= 0) continue;
            for (const auto& it : m_content->items) {
                const ::core::StrID drop_id(std::format("item.{}.{}", it.category, it.id));
                if (st.item_id == drop_id || st.item_id == ::core::StrID(it.name)) {
                    snap.inventory.stacks.push_back(save::ItemStack{
                        .item_id = static_cast<u16>(it.id),
                        .category = static_cast<u8>(it.category),
                        .quantity = static_cast<::core::i32>(st.quantity),
                    });
                    break;
                }
            }
        }
    }

    const auto& reg = m_world.Registry();
    for (const entt::entity e : m_roster.active_members) {
        if (e == entt::null || !reg.valid(e)) continue;
        snap.party.push_back(CapturePartyMember(reg, e, e == m_roster.leader));
    }

    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        snap.field.area_id = field->area_id;
        snap.field.area_slug = field->area_slug;
        const Vec3 pos = field->controller.Leader().position;
        snap.field.player_x_fixed = static_cast<i32>(std::llround(pos.x * kFixedScale));
        snap.field.player_y_fixed = static_cast<i32>(std::llround(pos.y * kFixedScale));
        snap.field.player_z_fixed = static_cast<i32>(std::llround(pos.z * kFixedScale));
        snap.field.player_facing = field->controller.Leader().facing;
    } else if (const auto* battle = std::get_if<BattleScene>(&m_scene)) {
        CaptureBattleSnapshot(reg, *battle, snap);
    } else if (m_return_location.valid) {
        snap.field.area_id = m_return_location.area_id;
        snap.field.area_slug = m_return_location.area_slug;
        snap.field.player_x_fixed = static_cast<i32>(std::llround(m_return_location.position.x * kFixedScale));
        snap.field.player_y_fixed = static_cast<i32>(std::llround(m_return_location.position.y * kFixedScale));
        snap.field.player_z_fixed = static_cast<i32>(std::llround(m_return_location.position.z * kFixedScale));
        snap.field.player_facing = m_return_location.facing;
    }

    return snap;
}

bool ShellHost::RestoreSnapshot(const save::WorldSnapshot& snap) {
    m_hero_name = snap.hero_name;
    m_tick_count = snap.tick_count;
    m_save_count = snap.save_count;
    m_chapter = snap.progression.chapter;
    m_message_speed = static_cast<u8>(std::clamp<i32>(snap.config.message_speed, 0, 2));
    m_window_style = snap.config.window_style;
    m_window_clut = snap.config.window_clut;
    m_mono_sound = snap.config.mono_sound;
    m_autorun = snap.config.autorun;
    m_controller_preset = snap.config.controller_preset;
    m_scene_number = snap.vm.scenario_id;
    m_scene_step = snap.vm.scene_step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    constexpr u32 kByteMask = 0xFFu;
    m_scenario_state.scenario_id = static_cast<u8>(m_scene_number & kByteMask);
    m_scenario_state.step = static_cast<u8>(m_scene_step & kByteMask);
    m_scenario_state.sub_step = snap.vm.scene_substep;
    for (usize i = 0u; i < m_scenario_state.script_vars.size() && i < snap.vm.script_vars.size(); ++i) {
        m_scenario_state.script_vars[i] = static_cast<u8>(static_cast<u32>(snap.vm.script_vars[i]) & kByteMask);
    }
    m_play_clock.play_clock = bof3::core::PlayClock::Time{
        .hours = snap.play_clock.hours,
        .minutes = snap.play_clock.minutes,
        .seconds = snap.play_clock.seconds,
        .thirtieths = snap.play_clock.thirtieths,
    };
    m_game_rand.SetPolicy(static_cast<bof3::core::RngPolicy>(snap.rng.rng_mode));
    m_game_rand.Reseed(snap.rng.retail_seed);
    m_flags.ClearAll();
    for (const usize bit : snap.flags.extended_flags) {
        m_flags.Set(static_cast<u32>(bit));
    }
    m_inventory.currency = snap.inventory.zenny;
    m_inventory.stacks.clear();
    for (const auto& st : snap.inventory.stacks) {
        if (st.quantity <= 0) continue;
        const ::core::StrID key(std::format("item.{}.{}", st.category, st.item_id));
        (void)party::AddStack(m_inventory, key, st.quantity);
    }

    auto& reg = m_world.Registry();
    reg.clear();
    m_roster = {};
    for (usize i = 0u; i < snap.party.size(); ++i) {
        RestorePartyMember(reg, m_roster, snap.party[i], i);
    }
    EnsureDefaultParty();
    RestoreSnapshotScene(snap);
    return true;
}

void ShellHost::RestoreSnapshotScene(const save::WorldSnapshot& snap) {
    auto& reg = m_world.Registry();
    const auto kind = static_cast<SceneKind>(snap.game_mode);
    if (kind == SceneKind::Battle && snap.battle.in_battle) {
        std::vector<Enemy> defs{};
        defs.reserve(snap.battle.enemies.size());
        for (const auto& se : snap.battle.enemies) {
            Enemy e{};
            e.id = se.enemy_id;
            e.name = se.name;
            e.hp = static_cast<i32>(se.max_hp);
            e.ap = static_cast<u32>(std::max<i64>(0, se.max_ap));
            defs.push_back(std::move(e));
        }
        EnterBattle(snap.battle.encounter_id, defs, false);
        if (auto* b = std::get_if<BattleScene>(&m_scene)) {
            b->scheduler.SetPhase(static_cast<battle::RoundPhase>(snap.battle.phase));
            for (usize i = 0u; i < b->enemies.size() && i < snap.battle.enemies.size(); ++i) {
                if (auto* v = reg.try_get<party::Vitals>(b->enemies[i])) {
                    v->hp = snap.battle.enemies[i].hp;
                    v->ap = snap.battle.enemies[i].ap;
                }
            }
        }
    } else if (kind == SceneKind::Field) {
        const Vec3 pos{static_cast<f32>(snap.field.player_x_fixed) / kFixedScale,
                       static_cast<f32>(snap.field.player_y_fixed) / kFixedScale,
                       static_cast<f32>(snap.field.player_z_fixed) / kFixedScale};
        const Str slug =
            snap.field.area_slug.empty() ? std::format("area{:03d}", snap.field.area_id) : snap.field.area_slug;
        EnterField(snap.field.area_id, slug, pos);
        if (auto* f = std::get_if<FieldScene>(&m_scene)) {
            f->controller.SetLeaderFacing(snap.field.player_facing);
        }
    } else if (kind == SceneKind::Camp) {
        EnterCamp(snap.field.area_id);
    } else if (kind == SceneKind::Menu) {
        EnterMenu();
    } else if (kind == SceneKind::Inn) {
        EnterInn(menu::InnOffer{});
    } else {
        EnterTitle(nullptr);
    }
}

save::SaveGame ShellHost::BuildSaveGame() const {
    save::SaveGame game = CaptureSnapshot();
    game.game_mode = static_cast<u8>(SceneKind::Field);
    return game;
}

bool ShellHost::ApplySaveGame(const save::SaveGame& game) {
    save::SaveGame restored = game;
    restored.game_mode = static_cast<u8>(SceneKind::Field);
    return RestoreSnapshot(restored);
}

bool ShellHost::SaveToSlot(u32 slot_1_based, save::MemoryCardPort port) {
    if (slot_1_based < 1u || slot_1_based > save::kPs1MemCardSlotCount) return false;
    ++m_save_count;
    const save::SaveGame game = BuildSaveGame();
    const auto idx = static_cast<usize>(slot_1_based - 1u);
    if (port == save::MemoryCardPort::Port1) {
        m_save_slots[idx] = game;
    }
    const usize port_idx = port == save::MemoryCardPort::Port2 ? 1u : 0u;
    if (m_memcards[port_idx].size() != save::kPs1MemCardSize) {
        m_memcards[port_idx] = save::MakeBlankMemoryCard();
    }
    if (const auto raw = save::MemoryCardFormat::ExportRawPs1Block(game);
        raw.has_value() && raw->size() == save::kRetailSaveBlockSize) {
        save::RetailSaveData sd{};
        std::memcpy(&sd, raw->data(), save::kRetailSaveBlockSize);
        save::Obs2Extension obs2{};
        obs2.version = save::kObs2Version;
        obs2.area_slug = game.field.area_slug;
        obs2.hero_full_name = game.hero_name;
        const auto written =
            save::WriteRetailSaveToCard(m_memcards[port_idx], slot_1_based, sd, "BREATH OF FIRE III", &obs2);
        (void)written;
    }
    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        title->overlay.MemoryCards().LoadCard(port, m_memcards[port_idx]);
    }
    return true;
}

bool ShellHost::LoadFromSlot(u32 slot_1_based, save::MemoryCardPort port) {
    if (slot_1_based < 1u || slot_1_based > save::kPs1MemCardSlotCount) return false;
    const auto idx = static_cast<usize>(slot_1_based - 1u);
    if (port == save::MemoryCardPort::Port1 && m_save_slots[idx].has_value()) {
        return ApplySaveGame(*m_save_slots[idx]);
    }
    const usize port_idx = port == save::MemoryCardPort::Port2 ? 1u : 0u;
    if (m_memcards[port_idx].size() == save::kPs1MemCardSize) {
        if (const auto imported = save::MemoryCardFormat::ImportMemoryCard(m_memcards[port_idx], slot_1_based);
            imported.has_value()) {
            return ApplySaveGame(*imported);
        }
    }
    return false;
}

usize ShellHost::Serialize(std::vector<byte>& out_bytes) const {
    const save::WorldSnapshot snap = CaptureSnapshot();
    out_bytes = save::SerializeWorldSnapshot(snap);
    return out_bytes.size();
}

bool ShellHost::Deserialize(ByteSpan bytes) {
    const auto parsed = save::DeserializeWorldSnapshot(bytes);
    if (!parsed.has_value()) return false;
    return RestoreSnapshot(*parsed);
}

} // namespace bof3::scene
