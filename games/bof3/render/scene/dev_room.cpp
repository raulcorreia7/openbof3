#include "dev_room.hpp"

#include <bof3/story/adult/scena_adult.hpp>
#include <bof3/systems/party/growth_table.hpp>

#include "scene_host_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace bof3::scene {

namespace {

constexpr u32 kSpriteW = 16u;
constexpr u32 kSpriteH = 24u;
constexpr u32 kGeneFlagBase = 1024u;
constexpr u32 kTotalDragonGenes = 18u;
constexpr i64 kDevRoomZennyGrant = 50000;
constexpr u32 kBlockingStepLimit = 4u;

constexpr std::array<i64, 5u> kDevRoomLevelTiers{1, 15, 35, 60, 99};
constexpr std::array<sim::scaling::ScaleCurve, 5u> kDevRoomCurves{
    sim::scaling::ScaleCurve::Balanced,  sim::scaling::ScaleCurve::Dynamic, sim::scaling::ScaleCurve::Challenge,
    sim::scaling::ScaleCurve::Overdrive, sim::scaling::ScaleCurve::Off,
};
constexpr std::array<i32, 5u> kDevRoomDragonTiers{0, 5, 10, 15, 20};

constexpr std::array<DevRoomEntitySpec, 27u> kDevRoomEntities{{
    // Central Hub: diegetic characters & shrine (walk up and talk; no custom modal menus).
    {9001u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::ReturnKeeper,
     0u,
     {24.0f, 24.0f},
     "Return Gatekeeper",
     "Ready to return to your adventure?",
     0xFFD9B84Cu,
     0xFF34495Eu},
    {9002u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::PartyKeeper,
     0u,
     {20.0f, 19.0f},
     "Nina",
     "I gathered the whole party and tended everyone's wounds!",
     0xFF70A8F0u,
     0xFFF4E49Au},
    {9003u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::LevelMentor,
     0u,
     {28.0f, 19.0f},
     "Bunyan",
     "Let's sharpen your training tier!",
     0xFF8C6239u,
     0xFF4F8A4Bu},
    {9004u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::GeneArchivist,
     0u,
     {20.0f, 22.0f},
     "Deis",
     "All Dragon Genes are now awakened in your pack.",
     0xFF9B59B6u,
     0xFFF1C40Fu},
    {9005u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::ScalingHerald,
     0u,
     {28.0f, 22.0f},
     "Garr",
     "Testing your mettle against a new trial.",
     0xFF9E3B33u,
     0xFFD8D8D8u},
    {9006u,
     DevRoomChamber::CentralHub,
     DevRoomEntityRole::HealShrine,
     0u,
     {24.0f, 16.0f},
     "Camp Brazier",
     "Warmth restores everyone's HP and AP.",
     0xFFF39C12u,
     0xFFE74C3Cu},

    // North Wing: Prologue & Act I Boss Hall (walk-in, fight in-place).
    {9101u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     1u,
     {19.0f, 5.0f},
     "Gary & Mogu",
     "Dauna Mine foreman duo.",
     0xFFC0392Bu,
     0xFFF39C12u},
    {9102u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     3u,
     {24.0f, 4.0f},
     "Nue",
     "Beast of Mt. Glaus.",
     0xFF8E44ADu,
     0xFFD2B4DEu},
    {9103u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     13u,
     {29.0f, 5.0f},
     "Balio & Sunder",
     "Horse-brother enforcers.",
     0xFF2980B9u,
     0xFFE67E22u},
    {9104u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     17u,
     {19.0f, 10.0f},
     "Stallion",
     "Fused colossus.",
     0xFFD35400u,
     0xFFF7DC6Fu},
    {9105u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     21u,
     {24.0f, 9.0f},
     "Dolphin",
     "Guardian of the tidal caves.",
     0xFF1ABC9Cu,
     0xFFA3E4D7u},
    {9106u,
     DevRoomChamber::NorthAct1Bosses,
     DevRoomEntityRole::BossFight,
     26u,
     {29.0f, 10.0f},
     "Garr (Arena)",
     "Contest of Champions bout.",
     0xFF922B21u,
     0xFFE5E7E9u},

    // East Wing: Adult Era & Mid-Game Boss Hall.
    {9201u,
     DevRoomChamber::EastMidGameBosses,
     DevRoomEntityRole::BossFight,
     34u,
     {36.0f, 16.0f},
     "Mikba",
     "Syndicate boss & Weretiger clash.",
     0xFFB03A2Eu,
     0xFF5DADE2u},
    {9202u,
     DevRoomChamber::EastMidGameBosses,
     DevRoomEntityRole::BossFight,
     38u,
     {42.0f, 16.0f},
     "Elder",
     "Guardian of Angel Tower.",
     0xFF7D6608u,
     0xFFF9E79Fu},
    {9203u,
     DevRoomChamber::EastMidGameBosses,
     DevRoomEntityRole::BossFight,
     41u,
     {39.0f, 20.0f},
     "Dragon Lord",
     "Ancient dragon trial.",
     0xFF1F618Du,
     0xFFF4D03Fu},
    {9204u,
     DevRoomChamber::EastMidGameBosses,
     DevRoomEntityRole::BossFight,
     46u,
     {36.0f, 24.0f},
     "Chimera",
     "Laboratory apex construct.",
     0xFF196F3Du,
     0xFF82E0AAu},
    {9205u,
     DevRoomChamber::EastMidGameBosses,
     DevRoomEntityRole::BossFight,
     49u,
     {42.0f, 24.0f},
     "Archmage",
     "Master of forbidden spells.",
     0xFF5B2C6Fu,
     0xFFBB8FCEu},

    // West Wing: Endgame & Secret Boss Sanctum.
    {9301u,
     DevRoomChamber::WestEndgameBosses,
     DevRoomEntityRole::BossFight,
     52u,
     {6.0f, 16.0f},
     "Teepo",
     "Dragon Lord of Eden.",
     0xFF2874A6u,
     0xFFAED6F1u},
    {9302u,
     DevRoomChamber::WestEndgameBosses,
     DevRoomEntityRole::BossFight,
     55u,
     {12.0f, 16.0f},
     "Myria",
     "Goddess of Destruction.",
     0xFFE5E8E8u,
     0xFFD4AC0Du},
    {9303u,
     DevRoomChamber::WestEndgameBosses,
     DevRoomEntityRole::BossFight,
     101u,
     {6.0f, 24.0f},
     "Berserkr",
     "Desert superboss.",
     0xFF943126u,
     0xFFF5B041u},
    {9304u,
     DevRoomChamber::WestEndgameBosses,
     DevRoomEntityRole::BossFight,
     102u,
     {12.0f, 24.0f},
     "Goo King",
     "Crowned monarch of oozes.",
     0xFF2ECC71u,
     0xFFF1C40Fu},

    // South Wing: Enemy & Combat Training Arena.
    {9401u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     201u,
     {19.0f, 30.0f},
     "Eye Goo",
     "Training slime.",
     0xFF3498DBu,
     0xFFEBF5FBu},
    {9402u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     202u,
     {24.0f, 30.0f},
     "Ripper",
     "Fast forest predator.",
     0xFFE67E22u,
     0xFFFDEBD0u},
    {9403u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     203u,
     {29.0f, 30.0f},
     "Gob Squad",
     "Three-foe pack drill.",
     0xFF27AE60u,
     0xFFD5F5E3u},
    {9404u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     204u,
     {19.0f, 35.0f},
     "Zombie",
     "Undead status drill.",
     0xFF7F8C8Du,
     0xFF58D68Du},
    {9405u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     205u,
     {24.0f, 35.0f},
     "Bolt Lord",
     "Elemental caster drill.",
     0xFFF1C40Fu,
     0xFF2C3E50u},
    {9406u,
     DevRoomChamber::SouthEnemyArena,
     DevRoomEntityRole::EnemyFight,
     206u,
     {29.0f, 35.0f},
     "Guard Platoon",
     "Armored defense drill.",
     0xFF566573u,
     0xFFEC7063u},
}};

struct RoomRect {
    u32 x0 = 0u;
    u32 z0 = 0u;
    u32 x1 = 0u;
    u32 z1 = 0u;
    u32 floor_color = 0xFF38404Cu;
};

constexpr std::array<RoomRect, 9u> kWalkableRooms{{
    {18u, 15u, 31u, 26u, 0xFF3A4458u}, // Central Hub Hall
    {23u, 13u, 26u, 16u, 0xFF6B5B3Eu}, // North Doorway
    {16u, 2u, 33u, 14u, 0xFF4A3636u},  // North Wing: Act I Bosses
    {30u, 19u, 33u, 22u, 0xFF6B5B3Eu}, // East Doorway
    {32u, 13u, 46u, 28u, 0xFF344848u}, // East Wing: Mid-Game Bosses
    {16u, 19u, 19u, 22u, 0xFF6B5B3Eu}, // West Doorway
    {2u, 13u, 17u, 28u, 0xFF3E3452u},  // West Wing: Endgame Sanctum
    {23u, 25u, 26u, 28u, 0xFF6B5B3Eu}, // South Doorway
    {16u, 27u, 33u, 38u, 0xFF364A3Cu}, // South Wing: Enemy Arena
}};

RenderImage MakeEntitySprite(u32 primary_rgba, u32 accent_rgba) {
    RenderImage img{};
    img.width = kSpriteW;
    img.height = kSpriteH;
    img.rgba.resize(usize{kSpriteW} * kSpriteH * 4u, byte{0});
    auto put = [&](u32 x, u32 y, u32 rgba) {
        const usize off = (usize{y} * kSpriteW + x) * 4u;
        img.rgba[off + 0u] = static_cast<byte>((rgba >> 16u) & 0xFFu);
        img.rgba[off + 1u] = static_cast<byte>((rgba >> 8u) & 0xFFu);
        img.rgba[off + 2u] = static_cast<byte>(rgba & 0xFFu);
        img.rgba[off + 3u] = static_cast<byte>((rgba >> 24u) & 0xFFu);
    };
    for (u32 y = 2u; y < kSpriteH - 2u; ++y) {
        for (u32 x = 3u; x < kSpriteW - 3u; ++x) {
            const bool head = (y < 9u && x >= 5u && x < kSpriteW - 5u);
            const bool trim = (y == 9u || y == 10u || x == 3u || x == kSpriteW - 4u);
            put(x, y, (head || trim) ? accent_rgba : primary_rgba);
        }
    }
    return img;
}

void CarveRoomRect(FieldMap& map, const RoomRect& r) {
    for (u32 z = r.z0; z < r.z1 && z < map.height; ++z) {
        for (u32 x = r.x0; x < r.x1 && x < map.width; ++x) {
            const usize idx = usize{z} * map.width + x;
            map.cell_flags[idx] = CellFlags::None;
            map.tiles[idx] = 1u;
            map.colors[idx] = r.floor_color;
            MapQuad q{};
            const auto fx = static_cast<f32>(x);
            const auto fz = static_cast<f32>(z);
            q.vertices = {Vec3{fx, 0.0f, fz}, Vec3{fx + 1.0f, 0.0f, fz}, Vec3{fx + 1.0f, 0.0f, fz + 1.0f},
                          Vec3{fx, 0.0f, fz + 1.0f}};
            map.geometry.push_back(q);
        }
    }
}

void OpenDevRoomDialogue(FieldScene& field, const Str& hero_name, StrView speaker, StrView text,
                         FieldDialogueAction action = FieldDialogueAction::None, Span<const StrView> choices = {}) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = speaker;
    req.portrait_id = -1;
    req.raw_text = text;
    req.choices.assign(choices.begin(), choices.end());
    field.dialogue_box.Open(req, {.hero_name = hero_name});
    field.pending_dialogue_action = action;
}

StrView CurveDisplayName(sim::scaling::ScaleCurve curve) noexcept {
    switch (curve) {
    case sim::scaling::ScaleCurve::Off:
        return "Classic";
    case sim::scaling::ScaleCurve::Balanced:
        return "Balanced";
    case sim::scaling::ScaleCurve::Dynamic:
        return "Dynamic";
    case sim::scaling::ScaleCurve::Challenge:
        return "Challenge";
    case sim::scaling::ScaleCurve::Overdrive:
        return "Overdrive";
    }
    return "Balanced";
}

void RecruitAllDevRoomHeroes(ShellHost& host) {
    struct HeroSeed {
        u32 id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<HeroSeed, 7u> kHeroes{{
        {0u, "Ryu", "ryu"},
        {1u, "Nina", "nina"},
        {2u, "Rei", "rei"},
        {3u, "Teepo", "teepo"},
        {4u, "Momo", "momo"},
        {5u, "Peco", "peco"},
        {6u, "Garr", "garr"},
    }};
    auto& reg = host.Registry();
    auto& roster = host.Roster();
    for (const auto& h : kHeroes) {
        bool exists = false;
        for (const sim::Entity e : roster.active_members) {
            if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == h.id) {
                exists = true;
            }
        }
        for (const sim::Entity e : roster.reserve_members) {
            if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == h.id) {
                exists = true;
            }
        }
        if (exists) continue;
        const sim::Entity e = reg.create();
        CharacterIdentity ident{};
        ident.character_id = h.id;
        ident.joined = true;
        ident.name.fill('\0');
        const usize n = std::min<usize>(h.name.size(), CharacterIdentity::kNameCapacity - 1u);
        std::memcpy(ident.name.data(), h.name.data(), n);
        reg.emplace<CharacterIdentity>(e, ident);
        reg.emplace<Combatant>(e, Combatant{.slot = static_cast<u32>(roster.ActiveCount()), .is_ally = true});
        const auto step = party::GrowthService::QueryStep(host.Catalog(), h.slug, 15);
        party::BaseAttributes base{};
        base.max_hp = std::max<i64>(120, step.hp);
        base.max_ap = std::max<i64>(30, step.ap);
        base.power = std::max<i64>(24, step.power);
        base.defense = std::max<i64>(18, step.defense);
        base.agility = std::max<i64>(20, step.agility);
        base.intelligence = std::max<i64>(18, step.intelligence);
        base.level = 15;
        reg.emplace<party::BaseAttributes>(e, base);
        party::ResolvedAttributes res{};
        res.max_hp = base.max_hp;
        res.max_ap = base.max_ap;
        res.power = base.power;
        res.defense = base.defense;
        res.agility = base.agility;
        res.intelligence = base.intelligence;
        res.level = base.level;
        res.accuracy = 100.0;
        reg.emplace<party::ResolvedAttributes>(e, res);
        reg.emplace<party::Vitals>(e, party::Vitals{.hp = res.max_hp, .ap = res.max_ap});
        reg.emplace<party::CharacterProgression>(e);
        reg.emplace<party::EquipmentLoadout>(e);
        (void)party::AddPartyMember(roster, e, roster.ActiveCount() < 3u);
    }
}

void HealPartyFull(ShellHost& host) noexcept {
    auto& reg = host.Registry();
    auto heal_list = [&](Span<const sim::Entity> list) {
        for (const sim::Entity e : list) {
            if (!reg.valid(e)) continue;
            if (auto* v = reg.try_get<party::Vitals>(e)) {
                if (const auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
                    v->hp = std::max<i64>(1, r->max_hp);
                    v->ap = std::max<i64>(0, r->max_ap);
                }
            }
            if (auto* st = reg.try_get<StatusAilments>(e)) *st = {};
        }
    };
    heal_list(host.Roster().active_members);
    heal_list(host.Roster().reserve_members);
}

void ApplyDevRoomPartyLevel(ShellHost& host, i64 target_level) {
    auto& reg = host.Registry();
    auto scale_member = [&](sim::Entity e) {
        if (!reg.valid(e)) return;
        const i64 hp = 40 + target_level * 22;
        const i64 ap = 12 + target_level * 6;
        const i64 stat = 10 + target_level * 4;
        if (auto* b = reg.try_get<party::BaseAttributes>(e)) {
            b->level = target_level;
            b->max_hp = hp;
            b->max_ap = ap;
            b->power = stat;
            b->defense = stat;
            b->agility = stat;
            b->intelligence = stat;
        }
        if (auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
            r->level = target_level;
            r->max_hp = hp;
            r->max_ap = ap;
            r->power = stat;
            r->defense = stat;
            r->agility = stat;
            r->intelligence = stat;
        }
        if (auto* v = reg.try_get<party::Vitals>(e)) {
            v->hp = hp;
            v->ap = ap;
        }
    };
    for (const sim::Entity e : host.Roster().active_members) scale_member(e);
    for (const sim::Entity e : host.Roster().reserve_members) scale_member(e);
}

std::vector<Enemy> BuildDevRoomEncounterFoes(const ShellHost& host, const DevRoomEntitySpec& spec) {
    std::vector<Enemy> foes{};
    const bool is_boss = (spec.role == DevRoomEntityRole::BossFight);
    const i32 enc_i32 = static_cast<i32>(spec.encounter_id);
    if (is_boss) {
        if (const auto* prog = host.Bosses().Find(spec.encounter_id); prog != nullptr && prog->part_count > 0u) {
            for (u8 i = 0u; i < prog->part_count; ++i) {
                Enemy foe{};
                foe.id = std::max<u32>(1u, spec.encounter_id);
                foe.special_id = spec.encounter_id;
                foe.name = prog->parts[i].name.empty() ? Str{spec.name} : Str{prog->parts[i].name};
                foe.hp = 600 + enc_i32 * 180;
                foe.ap = 120u + u32{spec.encounter_id} * 8u;
                foe.pwr = 28 + enc_i32 * 2;
                foe.def = 18 + enc_i32;
                foe.agl = 16 + enc_i32;
                foe.intellect = 20u + u32{spec.encounter_id};
                foe.level = std::max<u32>(5u, spec.encounter_id);
                foe.xp = 100 + enc_i32 * 25;
                foe.money = 80 + enc_i32 * 20;
                foes.push_back(std::move(foe));
            }
            return foes;
        }
    }
    const usize count = (spec.encounter_id == 203u) ? 3u : 1u;
    for (usize i = 0u; i < count; ++i) {
        Enemy foe{};
        foe.id = std::max<u32>(1u, spec.encounter_id);
        foe.special_id = is_boss ? spec.encounter_id : 0u;
        foe.name = Str{spec.name};
        foe.hp = is_boss ? 2500 : 120;
        foe.ap = is_boss ? 240 : 24;
        foe.pwr = is_boss ? 65 : 18;
        foe.def = is_boss ? 42 : 12;
        foe.agl = is_boss ? 34 : 14;
        foe.intellect = is_boss ? 48 : 12;
        foe.level = is_boss ? 40u : 10u;
        foe.xp = is_boss ? 1200 : 45;
        foe.money = is_boss ? 800 : 30;
        foes.push_back(std::move(foe));
    }
    return foes;
}

} // namespace

StrView DevRoomVerdictReason(DevRoomEntryVerdict verdict) noexcept {
    switch (verdict) {
    case DevRoomEntryVerdict::Allowed:
        return "allowed";
    case DevRoomEntryVerdict::BlockedNotInGameplay:
        return "not in field gameplay";
    case DevRoomEntryVerdict::BlockedActiveCutscene:
        return "active cutscene or dialogue";
    case DevRoomEntryVerdict::BlockedStoryLockArea:
        return "blocking story area";
    case DevRoomEntryVerdict::BlockedAlreadyInside:
        return "already inside dev room";
    }
    return "blocked";
}

Span<const DevRoomEntitySpec> DevRoomEntities() noexcept {
    return kDevRoomEntities;
}

const DevRoomEntitySpec* FindDevRoomEntity(u32 placement_id) noexcept {
    for (const auto& spec : kDevRoomEntities) {
        if (spec.placement_id == placement_id) return &spec;
    }
    return nullptr;
}

void BuildDevRoomFieldMap(FieldMap& out_map) {
    out_map = {};
    out_map.area_id = Str{kDevRoomAreaSlug};
    out_map.display_name = "Dev Hall";
    out_map.width = kDevRoomMapWidth;
    out_map.height = kDevRoomMapHeight;
    const usize total_cells = usize{kDevRoomMapWidth} * kDevRoomMapHeight;
    out_map.tiles.assign(total_cells, 0u);
    out_map.cell_flags.assign(total_cells, CellFlags::Blocked);
    out_map.corner_heights.assign(total_cells, {0.0f, 0.0f, 0.0f, 0.0f});
    out_map.colors.assign(total_cells, 0xFF141820u);
    out_map.clear_color = Vec4{0.06f, 0.08f, 0.12f, 1.0f};
    // Zero random encounters inside the Dev Room.
    out_map.units.clear();
    out_map.formations.clear();
    out_map.formation_weights.clear();

    for (const auto& room : kWalkableRooms) {
        CarveRoomRect(out_map, room);
    }

    out_map.placements.reserve(kDevRoomEntities.size());
    out_map.messages.reserve(kDevRoomEntities.size());
    for (const auto& spec : kDevRoomEntities) {
        const usize msg_idx = out_map.messages.size();
        out_map.messages.emplace_back(spec.dialogue);
        Placement p{};
        p.id = spec.placement_id;
        p.kind = PlacementKind::Actor;
        p.position = spec.tile_pos;
        p.blocks_walk = true;
        p.message_index = msg_idx;
        p.image = MakeEntitySprite(spec.primary_rgba, spec.accent_rgba);
        out_map.placements.push_back(std::move(p));
    }
}

bool ShellHost::IsBlockingStoryArea(u16 area_id) const noexcept {
    if (area_id == kDaunaMineAreaId && m_active_scenario_id == story::kScenarioIdDaunaMine &&
        m_scene_step < kBlockingStepLimit) {
        return true;
    }
    if (m_active_scenario_id == story::kScenarioIdMyriaStation && m_scene_step < kBlockingStepLimit) {
        return true;
    }
    return false;
}

DevRoomEntryVerdict ShellHost::CanEnterDevRoom() const noexcept {
    if (m_ending_credits_active || m_fade.active || m_video_stream != 0u) {
        return DevRoomEntryVerdict::BlockedActiveCutscene;
    }
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        if (IsDevRoomArea(field->area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        if (field->dialogue_box.Active()) return DevRoomEntryVerdict::BlockedActiveCutscene;
        for (const auto& st : field->npc_states) {
            if (st.script_state.script_active && !st.script_state.ended) {
                return DevRoomEntryVerdict::BlockedActiveCutscene;
            }
        }
        return IsBlockingStoryArea(field->area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                   : DevRoomEntryVerdict::Allowed;
    }
    if (std::holds_alternative<MenuScene>(m_scene)) {
        if (!m_return_location.valid) return DevRoomEntryVerdict::BlockedNotInGameplay;
        if (IsDevRoomArea(m_return_location.area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        return IsBlockingStoryArea(m_return_location.area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                              : DevRoomEntryVerdict::Allowed;
    }
    return DevRoomEntryVerdict::BlockedNotInGameplay;
}

DevRoomEntryVerdict ShellHost::TryEnterDevRoom() {
    const DevRoomEntryVerdict verdict = CanEnterDevRoom();
    if (verdict != DevRoomEntryVerdict::Allowed) return verdict;
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = field->area_id,
            .area_slug = field->area_slug,
            .position = field->controller.Leader().position,
            .facing = field->controller.Leader().facing,
        };
    } else if (m_return_location.valid) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = m_return_location.area_id,
            .area_slug = m_return_location.area_slug,
            .position = m_return_location.position,
            .facing = m_return_location.facing,
        };
    }
    if (m_dev_room_map.width == 0u) BuildDevRoomFieldMap(m_dev_room_map);
    PlaySfxCue(sfx::kConfirm);
    EnterField(kDevRoomAreaId, kDevRoomAreaSlug, kDevRoomHubSpawn);
    return DevRoomEntryVerdict::Allowed;
}

void ShellHost::ExitDevRoom() {
    const DevRoomReturnSnapshot ret = m_dev_room_return;
    m_dev_room_return.valid = false;
    PlaySfxCue(sfx::kCancel);
    if (ret.valid) {
        EnterField(ret.area_id, ret.area_slug, ret.position);
        if (auto* field = std::get_if<FieldScene>(&m_scene)) {
            field->controller.SetLeaderFacing(ret.facing);
        }
    } else {
        EnterField(kDaunaMineAreaId, "area024");
    }
}

bool ShellHost::HandleDevRoomInteract(FieldScene& field, const Placement& target) {
    const DevRoomEntitySpec* spec = FindDevRoomEntity(target.id);
    if (spec == nullptr) return false;
    switch (spec->role) {
    case DevRoomEntityRole::ReturnKeeper: {
        constexpr std::array<StrView, 2u> kExitChoices{"Yes, return", "Stay in Dev Hall"};
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue, FieldDialogueAction::DevRoomExitConfirm,
                            kExitChoices);
        return true;
    }
    case DevRoomEntityRole::PartyKeeper:
        RecruitAllDevRoomHeroes(*this);
        HealPartyFull(*this);
        SyncFieldPartyForms(field);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::LevelMentor: {
        m_dev_room_level_tier = static_cast<u8>((m_dev_room_level_tier + 1u) % kDevRoomLevelTiers.size());
        const i64 lvl = kDevRoomLevelTiers[m_dev_room_level_tier];
        ApplyDevRoomPartyLevel(*this, lvl);
        m_inventory.currency = std::max<i64>(m_inventory.currency, kDevRoomZennyGrant);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Party set to Lv {} (+{} Zenny)!", lvl, kDevRoomZennyGrant));
        return true;
    }
    case DevRoomEntityRole::GeneArchivist:
        for (u32 g = 0u; g < kTotalDragonGenes; ++g) m_flags.Set(kGeneFlagBase + g);
        PlaySfxCue(sfx::kChest);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::ScalingHerald: {
        m_dev_room_scaling_tier = static_cast<u8>((m_dev_room_scaling_tier + 1u) % kDevRoomCurves.size());
        m_scaling_state.active_curve = kDevRoomCurves[m_dev_room_scaling_tier];
        m_scaling_state.dragon_tier = kDevRoomDragonTiers[m_dev_room_scaling_tier];
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Trial updated: {} / Dragon Tier {}.",
                                        CurveDisplayName(m_scaling_state.active_curve), m_scaling_state.dragon_tier));
        return true;
    }
    case DevRoomEntityRole::HealShrine:
        HealPartyFull(*this);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::BossFight:
    case DevRoomEntityRole::EnemyFight: {
        const auto foes = BuildDevRoomEncounterFoes(*this, *spec);
        PlaySfxCue(sfx::kConfirm);
        EnterBattle(spec->encounter_id, foes, spec->role == DevRoomEntityRole::BossFight);
        return true;
    }
    }
    return false;
}

} // namespace bof3::scene
