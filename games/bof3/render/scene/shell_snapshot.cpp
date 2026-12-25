#include "scene_host_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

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
    snap.inventory.zenny = m_inventory.currency;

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
    } else if (const auto* battle = std::get_if<BattleScene>(&m_scene)) {
        CaptureBattleSnapshot(reg, *battle, snap);
    }

    return snap;
}

bool ShellHost::RestoreSnapshot(const save::WorldSnapshot& snap) {
    m_hero_name = snap.hero_name;
    m_tick_count = snap.tick_count;
    m_save_count = snap.save_count;
    m_chapter = snap.progression.chapter;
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

    auto& reg = m_world.Registry();
    reg.clear();
    m_roster = {};
    for (usize i = 0u; i < snap.party.size(); ++i) {
        RestorePartyMember(reg, m_roster, snap.party[i], i);
    }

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
        EnterField(snap.field.area_id, snap.field.area_slug, pos);
    } else if (kind == SceneKind::Camp) {
        EnterCamp(snap.field.area_id);
    } else if (kind == SceneKind::Menu) {
        EnterMenu();
    } else if (kind == SceneKind::Inn) {
        EnterInn(menu::InnOffer{});
    } else {
        EnterTitle(nullptr);
    }
    return true;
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
