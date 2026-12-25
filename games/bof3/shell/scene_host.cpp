#include "scene_host.hpp"

#include <bof3/core/precision.hpp>

#include <algorithm>
#include <cmath>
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
constexpr f32 kFixedScale = 65536.0f;
constexpr f64 kDefaultAccuracyPct = 100.0;
constexpr f64 kDefaultEnemyAccuracyPct = 95.0;
constexpr f64 kDefaultCritPct = 6.0;
constexpr u64 kMaxSnapshotHours = 99u;
constexpr u32 kOpeningDaunaScene = 5u;
constexpr f64 kDefaultFixedDt = 1.0 / 60.0;
constexpr f32 kAxisThreshold = 0.25f;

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

[[nodiscard]] field::FieldInput BuildFieldInput(u32 held, u32 pressed, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                                                const field::FieldCamera& camera,
                                                bof3::core::PrecisionPolicy precision) noexcept {
    field::FieldInput fi{};
    i32 dx = 0;
    i32 dy = 0;
    if ((held & openbof::kInputLeft) != 0u || move_x < -kAxisThreshold) dx -= 1;
    if ((held & openbof::kInputRight) != 0u || move_x > kAxisThreshold) dx += 1;
    if ((held & openbof::kInputUp) != 0u || move_y < -kAxisThreshold) dy -= 1;
    if ((held & openbof::kInputDown) != 0u || move_y > kAxisThreshold) dy += 1;

    if (dx != 0 || dy != 0) {
        const f32 yaw = camera.YawRadians();
        const f32 c = std::cos(yaw);
        const f32 s = std::sin(yaw);
        const f32 rx = static_cast<f32>(dx) * c + static_cast<f32>(dy) * s;
        const f32 rz = -static_cast<f32>(dx) * s + static_cast<f32>(dy) * c;
        if (rx > kAxisThreshold) {
            fi.move_x = 1;
        } else if (rx < -kAxisThreshold) {
            fi.move_x = -1;
        }
        if (rz > kAxisThreshold) {
            fi.move_y = 1;
        } else if (rz < -kAxisThreshold) {
            fi.move_y = -1;
        }
        if (precision.IsModernContinuous()) {
            fi.analog_x = rx;
            fi.analog_y = rz;
        }
    }

    fi.dash = (held & openbof::kInputCancel) != 0u;
    fi.interact = (pressed & openbof::kInputConfirm) != 0u;
    fi.personal_action = (pressed & openbof::kInputAction) != 0u;
    fi.switch_leader = (pressed & openbof::kInputLeader) != 0u;
    fi.camera.snap_right_90 = (pressed & openbof::kInputNext) != 0u;
    fi.camera.snap_left_90 = (pressed & openbof::kInputPrevious) != 0u;
    fi.camera.view_held = (held & openbof::kInputAuxNorth) != 0u;
    fi.camera.analog_yaw = look_x;
    fi.camera.analog_pitch = look_y;
    return fi;
}

} // namespace

ShellHost::ShellHost() {
    RegisterAllOverlays();
    EnsureDefaultParty();
    EnterTitle(nullptr);
}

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

ShellHost::~ShellHost() = default;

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

bool ShellHost::Load(const openbof::HostServiceTable* services, bool is_reload) {
    m_services = services;
    EnsureDefaultParty();
    AttachContentFromServices(services);
    InitializeModdingAndAudio(services);
    m_render.uploaded_stamps.clear();
    m_ui_presenter.Unload(services);
    if (m_content != nullptr && openbof::SupportsRender(services)) {
        (void)m_ui_presenter.Upload(services, *m_content);
    }
    if (is_reload) {
        ++m_reload_count;
    } else {
        EnterTitle(nullptr);
    }
    EmitFrameHud(services);
    return true;
}

void ShellHost::Quiesce(const openbof::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
}

void ShellHost::Unload(const openbof::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
    m_ui_presenter.Unload(services);
    m_spu_attached = false;
    m_services = nullptr;
    m_render.uploaded_stamps.clear();
}

SceneKind ShellHost::ActiveSceneKind() const noexcept {
    const usize idx = m_scene.index();
    return idx <= static_cast<usize>(SceneKind::FairyVillage) ? static_cast<SceneKind>(idx) : SceneKind::Title;
}

const char* ShellHost::ActiveModeName() const noexcept {
    if (const auto* title = std::get_if<TitleScene>(&m_scene)) {
        switch (title->overlay.Stage()) {
        case overlays::title::TitleStage::LogoFmv:
            return "Logo";
        case overlays::title::TitleStage::OpeningFmv:
            return "OpeningMovie";
        case overlays::title::TitleStage::TitleScreen:
            return "Title";
        case overlays::title::TitleStage::StartMenu:
        case overlays::title::TitleStage::LoadBrowser:
            return "StartMenu";
        case overlays::title::TitleStage::NameEntry:
            return "NameEntry";
        case overlays::title::TitleStage::Config:
            return "Config";
        }
    }
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        return field->dialogue_box.Active() ? "Dialogue" : "Field";
    }
    switch (ActiveSceneKind()) {
    case SceneKind::Title:
        return "Title";
    case SceneKind::Field:
        return "Field";
    case SceneKind::Battle:
        return "Battle";
    case SceneKind::Camp:
        return "Camp";
    case SceneKind::Menu:
        return "Menu";
    case SceneKind::Inn:
        return "Inn";
    case SceneKind::Shop:
        return "Shop";
    case SceneKind::WorldMap:
        return "WorldMap";
    case SceneKind::Fishing:
        return "Fishing";
    case SceneKind::FairyVillage:
        return "FairyVillage";
    }
    return "Title";
}

void ShellHost::EnterTitle(const io::Vfs* vfs) {
    auto& title = m_scene.emplace<TitleScene>();
    title.overlay.Reset(m_hero_name, vfs, m_spu_synth.get());
    m_cadence.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
}

void ShellHost::SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept {
    m_precision = policy;
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        field->controller.SetPrecisionPolicy(policy);
    }
}

bool ShellHost::SetPrecisionFromName(StrView name) noexcept {
    const auto parsed = bof3::core::ParseQuantizationMode(name);
    if (!parsed.has_value()) return false;
    SetPrecisionMode(*parsed);
    return true;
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

void ShellHost::StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y,
                              f32 look_x, f32 look_y, f64 fixed_dt) {
    if (field.dialogue_box.Active()) {
        (void)field.dialogue_box.Tick(fixed_dt, repeated, pressed);
        return;
    }
    if ((pressed & openbof::kInputMenu) != 0u) {
        EnterMenu(menu::CampMenuTab::Item, true);
        return;
    }
    const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
    if ((pressed & openbof::kInputConfirm) != 0u && !area.messages.empty()) {
        const Vec3 lp = field.controller.Leader().position;
        constexpr f32 kMaxInteractDistSq = 1e9f;
        usize best_msg = 0u;
        f32 best_dist_sq = kMaxInteractDistSq;
        for (const auto& p : area.placements) {
            if (!p.message_index.has_value() || *p.message_index >= area.messages.size()) continue;
            const f32 dx = p.position.x - lp.x;
            const f32 dz = p.position.y - lp.z;
            const f32 d2 = dx * dx + dz * dz;
            if (d2 < best_dist_sq) {
                best_dist_sq = d2;
                best_msg = *p.message_index;
            }
        }
        if (best_msg < area.messages.size() && !area.messages[best_msg].empty()) {
            dialogue::RetailMessageRequest req{};
            req.area_index = field.area_id;
            req.message_index = best_msg;
            req.speaker = m_hero_name;
            req.portrait_id = 0;
            req.raw_text = area.messages[best_msg];
            if (best_msg < area.message_choices.size()) req.choices = area.message_choices[best_msg];
            field.dialogue_box.Open(req, {.hero_name = m_hero_name});
            return;
        }
    }
    const field::FieldInput fi =
        BuildFieldInput(held, pressed, move_x, move_y, look_x, look_y, field.controller.Camera(), m_precision);
    const field::FieldTickReport report = field.controller.Tick(m_world, area, fi);
    if (const auto* area_prog = m_areas.Find(field.area_id); area_prog != nullptr && area_prog->on_tick != nullptr) {
        overlays::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.prim_emitter = &m_render.emitter;
        area_prog->on_tick(actx);
    }
    if (report.swirl_completed && !area.units.empty()) {
        std::vector<Enemy> foes{};
        if (!area.formations.empty()) {
            for (const u32 idx : area.formations.front()) {
                if (idx < area.units.size()) foes.push_back(area.units[idx]);
            }
        }
        if (foes.empty()) foes.push_back(area.units.front());
        EnterBattle(0u, foes, false);
    }
}

void ShellHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    ++m_tick_count;
    m_play_seconds += fixed_dt;
    if ((m_tick_count & 1u) == 0u) {
        m_play_clock.play_clock = bof3::core::PlayClock::Advance(m_play_clock.play_clock);
    }

    if (auto* title = std::get_if<TitleScene>(&m_scene)) {
        const overlays::title::TitleOutcome out = title->overlay.Tick(repeated, pressed, m_hero_name, title->config);
        m_window_style = title->config.window_style;
        m_window_clut = title->config.window_clut;
        if (out.result == overlays::title::TitleFlowResult::EnterNewGame) {
            m_scene_number = kOpeningDaunaScene;
            m_scene_step = 0u;
            m_story.scene = m_scene_number;
            m_story.step = m_scene_step;
            EnterField(kDaunaMineAreaId, "area024");
        }
        return;
    }

    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        StepFieldTick(*field, held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt);
        return;
    }

    if (auto* camp = std::get_if<CampSceneState>(&m_scene)) {
        const menu::CampOutcome out = camp->scene.Tick(fixed_dt, move_x, move_y, pressed, m_world.Registry(), m_roster);
        if (out.action == menu::CampAction::ExitCamp) {
            EnterField(camp->return_area_id, "area024");
        }
        return;
    }

    if (auto* menu_scene = std::get_if<MenuScene>(&m_scene)) {
        menu::CampMenuBindings bindings{
            .registry = &m_world.Registry(),
            .roster = &m_roster,
            .inventory = &m_inventory,
            .content = m_content,
            .config = &menu_scene->config,
            .in_dungeon = menu_scene->in_dungeon,
        };
        const menu::CampMenuResult res = menu_scene->camp_menu.Tick(repeated, pressed, bindings);
        if (res != menu::CampMenuResult::Active) {
            EnterField(kDaunaMineAreaId, "area024");
        }
        return;
    }

    if (auto* inn = std::get_if<InnScene>(&m_scene)) {
        (void)inn->controller.Tick(pressed, m_world.Registry(), m_roster, m_inventory);
        if (!inn->controller.IsOpen()) {
            EnterField(kDaunaMineAreaId, "area024");
        }
        return;
    }

    if (auto* shop = std::get_if<ShopScene>(&m_scene)) {
        if (m_content != nullptr) {
            shop->controller.Tick(repeated, pressed, *m_content, m_inventory);
        }
        if (!shop->controller.IsOpen()) {
            EnterField(kDaunaMineAreaId, "area024");
        }
        return;
    }

    if (auto* battle = std::get_if<BattleScene>(&m_scene)) {
        battle->ring.Step(static_cast<f32>(fixed_dt));
        return;
    }

    if (auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
        const auto res = wm->controller.Step({.move_x = move_x, .move_z = move_y, .pressed_mask = pressed}, fixed_dt,
                                             &m_game_rand, &m_bus);
        if (res.action == worldmap::WorldMapAction::EnterLocation) {
            EnterField(res.target_area, "area_world_entry");
        } else if (res.action == worldmap::WorldMapAction::EnterCamp ||
                   res.action == worldmap::WorldMapAction::EnterDesertCamp) {
            EnterCamp(wm->world_area_id);
        } else if (res.action == worldmap::WorldMapAction::EnterFishingSpot) {
            (void)EnterFishing(res.fishing_spot > 0u ? res.fishing_spot - 1u : 0u);
        } else if (res.action == worldmap::WorldMapAction::EnterFairyVillage) {
            EnterFairyVillage();
        }
        return;
    }

    if (auto* fishing = std::get_if<FishingScene>(&m_scene)) {
        fishing->controller.Step({.axis_x = move_x, .axis_y = move_y, .pressed_mask = pressed, .held_mask = held},
                                 static_cast<f32>(fixed_dt), &m_bus);
        return;
    }

    if (auto* village = std::get_if<FairyVillageScene>(&m_scene)) {
        village->controller.StepTicks(1u, &m_inventory);
    }
}

void ShellHost::Tick(const openbof::HostServiceTable* services, f64 dt) {
    m_services = services;
    u32 held = 0u;
    u32 pressed = 0u;
    u32 repeated = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    if (services != nullptr && services->read_input != nullptr) {
        openbof::GameInput in{};
        if (services->read_input(services->host, &in)) {
            held = in.held_mask;
            pressed = in.pressed_mask;
            repeated = in.repeated_mask;
            move_x = in.move_x;
            move_y = in.move_y;
            look_x = in.look_x;
            look_y = in.look_y;
            if (in.width > 0u) m_viewport_w = in.width;
            if (in.height > 0u) m_viewport_h = in.height;
        }
    }
    if (pressed == 0u) pressed = held & ~m_prev_buttons;
    if (repeated == 0u) repeated = pressed;
    m_prev_buttons = held;

    const f64 step_dt = (dt > 0.0 && std::isfinite(dt)) ? dt : kDefaultFixedDt;
    StepSingleTick(held, pressed, repeated, move_x, move_y, look_x, look_y, step_dt);
}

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
    snap.flags.extended_flags.assign(m_flags.Words().begin(), m_flags.Words().end());
    snap.progression.chapter = m_chapter;
    snap.inventory.zenny = m_inventory.currency;

    const auto& reg = m_world.Registry();
    for (const entt::entity e : m_roster.active_members) {
        if (e == entt::null || !reg.valid(e)) continue;
        save::SnapshotPartyMember pm{};
        pm.name = ReadMemberName(reg, e);
        pm.joined = true;
        pm.active = true;
        pm.is_leader = (e == m_roster.leader);
        if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
            pm.character_id = id->character_id;
            pm.age_stage = id->age_stage;
        }
        if (const auto* v = reg.try_get<systems::Vitals>(e)) {
            pm.hp = v->hp;
            pm.ap = v->ap;
        }
        if (const auto* r = reg.try_get<systems::ResolvedAttributes>(e)) {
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
        snap.party.push_back(std::move(pm));
    }

    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        snap.field.area_id = field->area_id;
        snap.field.area_slug = field->area_slug;
        const Vec3 pos = field->controller.Leader().position;
        snap.field.player_x_fixed = static_cast<i32>(std::llround(pos.x * kFixedScale));
        snap.field.player_y_fixed = static_cast<i32>(std::llround(pos.y * kFixedScale));
        snap.field.player_z_fixed = static_cast<i32>(std::llround(pos.z * kFixedScale));
    } else if (const auto* battle = std::get_if<BattleScene>(&m_scene)) {
        snap.battle.in_battle = true;
        snap.battle.encounter_id = battle->encounter_id;
        snap.battle.turn_number = battle->scheduler.RoundNumber();
        snap.battle.phase = static_cast<u8>(battle->scheduler.Phase());
        snap.battle.command_cursor = static_cast<u8>(battle->ring.PrimarySlot());
        snap.battle.target_cursor = static_cast<u8>(battle->ring.TargetCursor());
        for (usize i = 0u; i < battle->enemies.size(); ++i) {
            const entt::entity ee = battle->enemies[i];
            if (ee == entt::null || !reg.valid(ee)) continue;
            save::SnapshotBattleEnemy se{};
            if (i < battle->enemy_defs.size()) {
                se.enemy_id = static_cast<u16>(battle->enemy_defs[i].id);
                se.name = battle->enemy_defs[i].name;
            }
            if (const auto* v = reg.try_get<systems::Vitals>(ee)) {
                se.hp = v->hp;
                se.ap = v->ap;
                se.alive = v->Alive();
            }
            if (const auto* r = reg.try_get<systems::ResolvedAttributes>(ee)) {
                se.max_hp = r->max_hp;
                se.max_ap = r->max_ap;
            }
            snap.battle.enemies.push_back(std::move(se));
        }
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
    m_flags.LoadWords(snap.flags.extended_flags);
    m_inventory.currency = snap.inventory.zenny;

    auto& reg = m_world.Registry();
    reg.clear();
    m_roster = {};
    for (usize i = 0u; i < snap.party.size(); ++i) {
        const auto& pm = snap.party[i];
        const entt::entity e = reg.create();
        CharacterIdentity ident{};
        ident.character_id = pm.character_id;
        ident.age_stage = pm.age_stage;
        WriteMemberName(ident, pm.name);
        reg.emplace<CharacterIdentity>(e, ident);
        Combatant comb{};
        comb.is_ally = true;
        comb.slot = static_cast<u8>(i);
        reg.emplace<Combatant>(e, comb);
        reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = pm.hp, .ap = pm.ap});
        systems::ResolvedAttributes attrs{};
        attrs.max_hp = pm.max_hp;
        attrs.max_ap = pm.max_ap;
        attrs.power = pm.power;
        attrs.defense = pm.defense;
        attrs.agility = pm.agility;
        attrs.intelligence = pm.intelligence;
        attrs.level = static_cast<i64>(pm.level);
        attrs.accuracy = kDefaultAccuracyPct;
        reg.emplace<systems::ResolvedAttributes>(e, attrs);
        bof3::party::CharacterProgression prog{};
        prog.total_exp = static_cast<i64>(pm.exp);
        reg.emplace<bof3::party::CharacterProgression>(e, prog);
        (void)systems::AddPartyMember(m_roster, e, pm.active);
        if (pm.is_leader) m_roster.leader = e;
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
                if (auto* v = reg.try_get<systems::Vitals>(b->enemies[i])) {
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

} // namespace bof3::shell
