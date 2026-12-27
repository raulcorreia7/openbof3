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

constexpr std::array<i64, 7u> kDevRoomLevelTiers{1, 15, 35, 60, 99, 250, 1000};
constexpr std::array<sim::scaling::ScaleCurve, 5u> kDevRoomCurves{
    sim::scaling::ScaleCurve::Balanced,  sim::scaling::ScaleCurve::Dynamic, sim::scaling::ScaleCurve::Challenge,
    sim::scaling::ScaleCurve::Overdrive, sim::scaling::ScaleCurve::Off,
};
constexpr std::array<i32, 5u> kDevRoomDragonTiers{0, 5, 10, 15, 20};

constexpr u32 kDefaultFloorColor = 0xFF38404Cu;
constexpr u32 kVoidCellColor = 0xFF141820u;
constexpr Vec4 kDevRoomClearColor{0.06f, 0.08f, 0.12f, 1.0f};
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kShiftRed = 16u;
constexpr u32 kShiftGreen = 8u;
constexpr u32 kShiftAlpha = 24u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kSpritePadX = 3u;
constexpr u32 kSpritePadY = 2u;
constexpr u32 kSpriteHeadBottomY = 9u;
constexpr u32 kSpriteHeadMarginX = 5u;
constexpr u32 kSpriteBeltY = 10u;
constexpr u32 kSpriteTrimRightPad = 4u;
constexpr usize kFullHeroRosterCount = 7u;
constexpr usize kClassicActivePartyCount = 3u;
constexpr u32 kClassicActivePartyLimit = 3u;

struct RoomRect {
    u32 x0 = 0u;
    u32 z0 = 0u;
    u32 x1 = 0u;
    u32 z1 = 0u;
    u32 floor_color = kDefaultFloorColor;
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
    img.rgba.resize(usize{kSpriteW} * kSpriteH * kRgbaBytesPerPixel, byte{0});
    auto put = [&](u32 x, u32 y, u32 rgba) {
        const usize off = (usize{y} * kSpriteW + x) * kRgbaBytesPerPixel;
        img.rgba[off + 0u] = static_cast<byte>((rgba >> kShiftRed) & kByteMask);
        img.rgba[off + 1u] = static_cast<byte>((rgba >> kShiftGreen) & kByteMask);
        img.rgba[off + 2u] = static_cast<byte>(rgba & kByteMask);
        img.rgba[off + kSpritePadX] = static_cast<byte>((rgba >> kShiftAlpha) & kByteMask);
    };
    for (u32 y = kSpritePadY; y < kSpriteH - kSpritePadY; ++y) {
        for (u32 x = kSpritePadX; x < kSpriteW - kSpritePadX; ++x) {
            const bool head = (y < kSpriteHeadBottomY && x >= kSpriteHeadMarginX && x < kSpriteW - kSpriteHeadMarginX);
            const bool trim = (y == kSpriteHeadBottomY || y == kSpriteBeltY || x == kSpritePadX ||
                               x == kSpriteW - kSpriteTrimRightPad);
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
        constexpr i64 kSeedLevel = 15;
        constexpr i64 kSeedMinHp = 120;
        constexpr i64 kSeedMinAp = 30;
        constexpr i64 kSeedMinPwr = 24;
        constexpr i64 kSeedMinDef = 18;
        constexpr i64 kSeedMinAgl = 20;
        constexpr i64 kSeedMinInt = 18;
        constexpr f64 kFullAccuracy = 100.0;
        const auto step = party::GrowthService::QueryStep(host.Catalog(), h.slug, kSeedLevel);
        party::BaseAttributes base{};
        base.max_hp = std::max<i64>(kSeedMinHp, step.hp);
        base.max_ap = std::max<i64>(kSeedMinAp, step.ap);
        base.power = std::max<i64>(kSeedMinPwr, step.power);
        base.defense = std::max<i64>(kSeedMinDef, step.defense);
        base.agility = std::max<i64>(kSeedMinAgl, step.agility);
        base.intelligence = std::max<i64>(kSeedMinInt, step.intelligence);
        base.level = kSeedLevel;
        reg.emplace<party::BaseAttributes>(e, base);
        party::ResolvedAttributes res{};
        res.max_hp = base.max_hp;
        res.max_ap = base.max_ap;
        res.power = base.power;
        res.defense = base.defense;
        res.agility = base.agility;
        res.intelligence = base.intelligence;
        res.level = base.level;
        res.accuracy = kFullAccuracy;
        reg.emplace<party::ResolvedAttributes>(e, res);
        reg.emplace<party::Vitals>(e, party::Vitals{.hp = res.max_hp, .ap = res.max_ap});
        reg.emplace<party::CharacterProgression>(e);
        reg.emplace<party::EquipmentLoadout>(e);
        (void)party::AddPartyMember(roster, e, true);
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
        constexpr i64 kBaseHp = 40;
        constexpr i64 kHpPerLvl = 22;
        constexpr i64 kBaseAp = 12;
        constexpr i64 kApPerLvl = 6;
        constexpr i64 kBaseStat = 10;
        constexpr i64 kStatPerLvl = 4;
        const i64 hp = kBaseHp + target_level * kHpPerLvl;
        const i64 ap = kBaseAp + target_level * kApPerLvl;
        const i64 stat = kBaseStat + target_level * kStatPerLvl;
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

constexpr i32 kBossPartBaseHp = 600;
constexpr i32 kBossPartHpStep = 180;
constexpr u32 kBossPartBaseAp = 120u;
constexpr u32 kBossPartApStep = 8u;
constexpr i32 kBossPartBasePwr = 28;
constexpr i32 kBossPartBaseDef = 18;
constexpr i32 kBossPartBaseAgl = 16;
constexpr u32 kBossPartBaseInt = 20u;
constexpr u32 kBossPartMinLvl = 5u;
constexpr i32 kBossPartBaseXp = 100;
constexpr i32 kBossPartXpStep = 25;
constexpr i32 kBossPartBaseMoney = 80;
constexpr i32 kBossPartMoneyStep = 20;
constexpr u16 kRipperPackEncounterId = 203u;
constexpr usize kRipperPackCount = 3u;
constexpr i32 kSuperBossHp = 2500;
constexpr i32 kDrillHp = 120;
constexpr u32 kSuperBossAp = 240u;
constexpr u32 kDrillAp = 24u;
constexpr i32 kSuperBossPwr = 65;
constexpr i32 kDrillPwr = 18;
constexpr i32 kSuperBossDef = 42;
constexpr i32 kDrillDef = 12;
constexpr i32 kSuperBossAgl = 34;
constexpr i32 kDrillAgl = 14;
constexpr u32 kSuperBossInt = 48u;
constexpr u32 kDrillInt = 12u;
constexpr u32 kSuperBossLvl = 40u;
constexpr u32 kDrillLvl = 10u;
constexpr i32 kSuperBossXp = 1200;
constexpr i32 kDrillXp = 45;
constexpr i32 kSuperBossMoney = 800;
constexpr i32 kDrillMoney = 30;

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
                foe.hp = kBossPartBaseHp + enc_i32 * kBossPartHpStep;
                foe.ap = kBossPartBaseAp + u32{spec.encounter_id} * kBossPartApStep;
                foe.pwr = kBossPartBasePwr + enc_i32 * 2;
                foe.def = kBossPartBaseDef + enc_i32;
                foe.agl = kBossPartBaseAgl + enc_i32;
                foe.intellect = kBossPartBaseInt + u32{spec.encounter_id};
                foe.level = std::max<u32>(kBossPartMinLvl, spec.encounter_id);
                foe.xp = kBossPartBaseXp + enc_i32 * kBossPartXpStep;
                foe.money = kBossPartBaseMoney + enc_i32 * kBossPartMoneyStep;
                foes.push_back(std::move(foe));
            }
            return foes;
        }
    }
    const usize count = (spec.encounter_id == kRipperPackEncounterId) ? kRipperPackCount : 1u;
    for (usize i = 0u; i < count; ++i) {
        Enemy foe{};
        foe.id = std::max<u32>(1u, spec.encounter_id);
        foe.special_id = is_boss ? spec.encounter_id : 0u;
        foe.name = Str{spec.name};
        foe.hp = is_boss ? kSuperBossHp : kDrillHp;
        foe.ap = is_boss ? kSuperBossAp : kDrillAp;
        foe.pwr = is_boss ? kSuperBossPwr : kDrillPwr;
        foe.def = is_boss ? kSuperBossDef : kDrillDef;
        foe.agl = is_boss ? kSuperBossAgl : kDrillAgl;
        foe.intellect = is_boss ? kSuperBossInt : kDrillInt;
        foe.level = is_boss ? kSuperBossLvl : kDrillLvl;
        foe.xp = is_boss ? kSuperBossXp : kDrillXp;
        foe.money = is_boss ? kSuperBossMoney : kDrillMoney;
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
    out_map.colors.assign(total_cells, kVoidCellColor);
    out_map.clear_color = kDevRoomClearColor;
    // Zero random encounters inside the Dev Room.
    out_map.units.clear();
    out_map.formations.clear();
    out_map.formation_weights.clear();

    for (const auto& room : kWalkableRooms) {
        CarveRoomRect(out_map, room);
    }

    const auto entities = DevRoomEntities();
    out_map.placements.reserve(entities.size());
    out_map.messages.reserve(entities.size());
    for (const auto& spec : entities) {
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
    case DevRoomEntityRole::PartyKeeper: {
        const usize before_total = m_roster.active_members.size() + m_roster.reserve_members.size();
        const usize before_active = m_roster.active_members.size();
        RecruitAllDevRoomHeroes(*this);
        if (before_total >= kFullHeroRosterCount && before_active > kClassicActivePartyCount) {
            SetPartyLimit(kClassicActivePartyLimit);
        } else {
            m_enhanced.party_limit = 0u;
            while (!m_roster.reserve_members.empty()) {
                m_roster.active_members.push_back(m_roster.reserve_members.front());
                m_roster.reserve_members.erase(m_roster.reserve_members.begin());
            }
            bof3::core::OnPartyStateAchievements(m_achievements, m_roster.active_members.size(), 1, m_tick_count);
        }
        HealPartyFull(*this);
        SyncFieldPartyForms(field);
        PlaySfxCue(sfx::kSpell);
        const StrView msg = m_roster.active_members.size() > kClassicActivePartyCount
                                ? StrView{"All 7 heroes active and healed!"}
                                : StrView{"Classic 3-hero party active and healed!"};
        OpenDevRoomDialogue(field, m_hero_name, spec->name, msg);
        return true;
    }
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
