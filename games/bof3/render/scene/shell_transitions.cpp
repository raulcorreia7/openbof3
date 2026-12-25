#include "scene_host.hpp"

#include <algorithm>
#include <cstring>

namespace bof3::shell {
namespace {

constexpr i64 kDefaultRyuHp = 40;
constexpr i64 kDefaultRyuAp = 10;
constexpr i64 kDefaultRyuPower = 12;
constexpr i64 kDefaultRyuDefense = 8;
constexpr i64 kDefaultRyuAgility = 10;
constexpr i64 kDefaultRyuIntel = 8;
constexpr u32 kInitialZenny = 100u;
constexpr f64 kDefaultAccuracyPct = 100.0;
constexpr f64 kDefaultEnemyAccuracyPct = 95.0;
constexpr f64 kDefaultCritPct = 6.0;

void WriteMemberName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(id.name.data(), name.data(), n);
}

} // namespace

void ShellHost::RegisterAllOverlays() {
    overlays::RegisterAct1ScenarioPrograms(m_scenarios);
    overlays::RegisterChildhoodScenarios(m_scenarios);
    overlays::RegisterAdultScenarios(m_scenarios);

    overlays::RegisterAct1AreaPrograms(m_areas);
    overlays::RegisterChildhoodAreas(m_areas);
    overlays::RegisterAdultAreas(m_areas);

    overlays::bmagic::RegisterAllBMagicPrograms(m_bmagic);
    overlays::boss::RegisterAllBossPrograms(m_bosses);
    overlays::RegisterAllPlCharPrograms(m_plchars);
}

void ShellHost::EnsureDefaultParty() {
    if (m_roster.ActiveCount() > 0u) return;
    auto& reg = m_world.Registry();
    const entt::entity ryu = reg.create();
    CharacterIdentity ident{};
    ident.character_id = 0u;
    WriteMemberName(ident, m_hero_name);
    reg.emplace<CharacterIdentity>(ryu, ident);
    Combatant comb{};
    comb.is_ally = true;
    comb.slot = 0u;
    reg.emplace<Combatant>(ryu, comb);
    systems::BaseAttributes base{};
    base.max_hp = kDefaultRyuHp;
    base.max_ap = kDefaultRyuAp;
    base.power = kDefaultRyuPower;
    base.defense = kDefaultRyuDefense;
    base.agility = kDefaultRyuAgility;
    base.intelligence = kDefaultRyuIntel;
    base.level = 1;
    reg.emplace<systems::BaseAttributes>(ryu, base);
    systems::ResolvedAttributes resolved{};
    resolved.max_hp = kDefaultRyuHp;
    resolved.max_ap = kDefaultRyuAp;
    resolved.power = kDefaultRyuPower;
    resolved.defense = kDefaultRyuDefense;
    resolved.agility = kDefaultRyuAgility;
    resolved.intelligence = kDefaultRyuIntel;
    resolved.level = 1;
    resolved.accuracy = kDefaultAccuracyPct;
    resolved.evasion = 0.0;
    resolved.crit_rate = kDefaultCritPct;
    reg.emplace<systems::ResolvedAttributes>(ryu, resolved);
    reg.emplace<systems::Vitals>(ryu, systems::Vitals{.hp = kDefaultRyuHp, .ap = kDefaultRyuAp});
    reg.emplace<bof3::party::CharacterProgression>(ryu);
    reg.emplace<bof3::party::EquipmentLoadout>(ryu);
    (void)systems::AddPartyMember(m_roster, ryu, true);
    m_inventory.currency = kInitialZenny;
}

void ShellHost::EnterTitle(const io::Vfs* vfs) {
    auto& title = m_scene.emplace<TitleScene>();
    title.overlay.Reset(m_hero_name, vfs, m_spu_synth.get());
    m_cadence.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
}

void ShellHost::EnterField(u16 area_id, StrView area_slug, Vec3 spawn_pos) {
    FieldScene field{};
    field.area_id = area_id;
    field.area_slug = Str(area_slug);
    const Opt<Vec3> explicit_spawn = (m_content == nullptr) ? Opt<Vec3>{spawn_pos} : Opt<Vec3>{};
    LoadFieldAreaData(field, explicit_spawn);
    m_scene = std::move(field);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void ShellHost::EnterBattle(u16 encounter_id, Span<const Enemy> enemies, bool scripted) {
    EnsureDefaultParty();
    BattleScene battle{};
    battle.encounter_id = encounter_id;
    battle.scripted = scripted;
    battle.enemy_defs.assign(enemies.begin(), enemies.end());

    auto& reg = m_world.Registry();
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const Enemy& def = battle.enemy_defs[i];
        const entt::entity e = reg.create();
        Combatant comb{};
        comb.is_ally = false;
        comb.slot = static_cast<u8>(i);
        comb.enemy_id = def.id;
        reg.emplace<Combatant>(e, comb);
        reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = std::max<i64>(1, def.hp), .ap = def.ap});
        systems::ResolvedAttributes attrs{};
        attrs.max_hp = std::max<i64>(1, def.hp);
        attrs.max_ap = static_cast<i64>(def.ap);
        attrs.power = def.pwr;
        attrs.defense = def.def;
        attrs.agility = def.agl;
        attrs.intelligence = static_cast<i64>(def.intellect);
        attrs.level = static_cast<i64>(std::max<u32>(1u, def.level));
        attrs.accuracy = kDefaultEnemyAccuracyPct;
        reg.emplace<systems::ResolvedAttributes>(e, attrs);
        battle.enemies.push_back(e);
    }

    overlays::battle::BatlIniRequest ini_req{};
    ini_req.scripted = scripted;
    ini_req.formation = battle.formation;
    ini_req.rng_seed = m_game_rand.RawSeed();
    (void)overlays::battle::BatlIniOverlay::Initialize(reg, m_roster.active_members, ini_req, battle.scheduler,
                                                       m_battle_rng);
    battle.ring.Reset();
    battle.ring.SetTargetPool(battle.enemies);
    if (encounter_id == 1u) {
        overlays::boss::Boss001Overlay::Reset(battle.boss001);
        overlays::boss::Boss001Overlay::OnBattleEvent(battle.boss001, overlays::boss::BossEventMode::BattleReset, 0u,
                                                      0u, false, 0u);
    }

    m_scene = std::move(battle);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void ShellHost::EnterCamp(u16 return_area_id, const FieldMap* camp_map,
                          Span<const menu::MasterDollEntry> unlocked_masters) {
    CampSceneState camp{};
    camp.return_area_id = return_area_id;
    camp.scene.Enter(return_area_id, camp_map, m_world.Registry(), m_roster, unlocked_masters);
    m_scene = std::move(camp);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void ShellHost::EnterMenu(menu::CampMenuTab tab, bool in_dungeon) {
    MenuScene menu_scene{};
    menu_scene.in_dungeon = in_dungeon;
    menu_scene.camp_menu.Open(tab);
    m_scene = std::move(menu_scene);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void ShellHost::EnterInn(const menu::InnOffer& offer) {
    InnScene inn{};
    inn.controller.Open(offer);
    m_scene = std::move(inn);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

void ShellHost::EnterShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg) {
    ShopScene shop{};
    shop.controller.Open(store_index, content, cfg);
    m_scene = std::move(shop);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

bool ShellHost::EnterWorldMap(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                              u16 return_from_area) {
    WorldMapScene wm{};
    wm.world_area_id = world_area_id;
    const WorldMapContent* resolved_content = content;
    if (resolved_content == nullptr && m_content != nullptr) {
        resolved_content = &m_content->world_map;
    }
    const FieldMap* resolved_map = field_map;
    if (resolved_map == nullptr && m_content != nullptr) {
        resolved_map = m_area_cache.GetOrLoad(*m_content, world_area_id);
    }
    if (!wm.controller.EnterRegion(world_area_id, resolved_map, resolved_content, return_from_area, &m_bus)) {
        return false;
    }
    m_scene = std::move(wm);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
    return true;
}

bool ShellHost::EnterFishing(u32 spot_index, const bof3::core::CatalogView* catalog) {
    FishingScene fishing{};
    fishing.spot_index = spot_index;
    const bof3::core::CatalogView* resolved = catalog;
    if (resolved == nullptr && m_catalog_view.HasCatalog()) {
        resolved = &m_catalog_view;
    }
    if (resolved != nullptr) {
        fishing.controller.HydrateFromCatalog(*resolved);
    }
    if (!fishing.controller.EnterSpot(spot_index)) {
        return false;
    }
    m_scene = std::move(fishing);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
    return true;
}

void ShellHost::EnterFairyVillage(minigames::CommuZone zone, const bof3::core::CatalogView* catalog) {
    FairyVillageScene village{};
    village.zone = zone;
    const bof3::core::CatalogView* resolved = catalog;
    if (resolved == nullptr && m_catalog_view.HasCatalog()) {
        resolved = &m_catalog_view;
    }
    if (resolved != nullptr) {
        village.controller.HydrateFromCatalog(*resolved);
    }
    village.controller.SetActiveZone(zone);
    m_scene = std::move(village);
    m_cadence.SetMode(bof3::core::TickMode::Gameplay30Hz);
}

} // namespace bof3::shell
