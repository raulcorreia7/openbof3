#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rpg_formulas.hpp>

#include "battle_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace bof3::scene::battle_detail {
namespace {

constexpr u32 kPopupLifetimeTicks = 24u;
constexpr usize kMaxBattlePopups = 16u;
constexpr usize kPopupColumnMod = 4u;
constexpr f32 kBattleDefaultArenaCenter = 12.0f;
constexpr f32 kBattleEnemySpacingX = 1.8f;
constexpr f32 kBattleEnemyOffsetZ = 1.6f;
constexpr f32 kBattlePartySpacingX = 1.4f;
constexpr f32 kBattlePartyOffsetZ = 1.4f;
constexpr f32 kBattleFormationZScale = 0.4f;
constexpr f32 kBattleLungeOffset = 0.9f;
constexpr f32 kBattleHurtRecoilZ = 0.35f;
constexpr f32 kSpellActorTorsoY = 0.75f;
constexpr f32 kSpellBossTorsoY = 1.05f;
constexpr f32 kPopupBaseY = 96.0f;
constexpr f32 kPopupPartyY = 156.0f;
constexpr f32 kPopupBaseX = 148.0f;
constexpr f32 kPopupPartyBaseX = 72.0f;
constexpr f32 kPopupStepX = 28.0f;
constexpr f32 kPopupRisePerTick = 0.65f;
constexpr u8 kMaxEnemyDeathTicks = 240u;

struct PopupSpec {
    BattlerId target = kInvalidBattlerId;
    usize slot = 0u;
    i64 amount = 0;
    bool heal = false;
    bool crit = false;
    bool miss = false;
    bool is_party = false;
};

void PushPopup(std::vector<BattlePopupAnim>& popups, const PopupSpec& spec) {
    if (popups.size() >= kMaxBattlePopups) popups.erase(popups.begin());
    BattlePopupAnim anim{};
    anim.target = spec.target;
    anim.popup.logical_x =
        (spec.is_party ? kPopupPartyBaseX : kPopupBaseX) + static_cast<f32>(spec.slot % kPopupColumnMod) * kPopupStepX;
    anim.popup.logical_y = spec.is_party ? kPopupPartyY : kPopupBaseY;
    anim.popup.amount = spec.amount;
    anim.popup.heal = spec.heal;
    anim.popup.critical = spec.crit;
    anim.popup.miss = spec.miss;
    anim.remaining_ticks = kPopupLifetimeTicks;
    popups.push_back(anim);
}

[[nodiscard]] bool IsWalkableArenaCell(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (cx < 0 || cz < 0 || static_cast<u32>(cx) >= area.width || static_cast<u32>(cz) >= area.height) return false;
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx >= area.cell_flags.size()) return false;
    if (area.cell_flags[idx] != CellFlags::None) return false;
    if (!area.tiles.empty() && idx < area.tiles.size() && area.tiles[idx] == 0u) return false;
    return true;
}

[[nodiscard]] i32 CountOpenArenaNeighborhood(const FieldMap& area, i32 cx, i32 cz, i32 radius) noexcept {
    i32 open = 0;
    for (i32 dz = -radius; dz <= radius; ++dz) {
        for (i32 dx = -radius; dx <= radius; ++dx) {
            if (IsWalkableArenaCell(area, cx + dx, cz + dz)) ++open;
        }
    }
    return open;
}

[[nodiscard]] Vec3 ResolveLiveBattleArenaCenter(const FieldMap* area, const ReturnLocation& ret,
                                                bool is_boss) noexcept {
    Vec3 center = ret.valid ? ret.position : Vec3{kBattleDefaultArenaCenter, 0.0f, kBattleDefaultArenaCenter};
    if (area == nullptr || area->width == 0u || area->height == 0u ||
        area->cell_flags.size() < usize{area->width} * area->height) {
        return center;
    }
    const i32 cx = static_cast<i32>(std::floor(center.x));
    const i32 cz = static_cast<i32>(std::floor(center.z));
    const bool center_open =
        IsWalkableArenaCell(*area, cx, cz) && CountOpenArenaNeighborhood(*area, cx, cz, 1) >= 6 &&
        (!is_boss || (IsWalkableArenaCell(*area, cx, cz - 2) && IsWalkableArenaCell(*area, cx, cz + 2)));
    if (center_open) {
        if (!area->corner_heights.empty()) {
            center.y = SampleTerrainHeight(area->width, area->height, area->corner_heights, {center.x, center.z});
        }
        return center;
    }

    // Snap off-platform/void or blocked-crystal origins onto the best open walkable arena cell.
    f64 sum_x = 0.0;
    f64 sum_z = 0.0;
    usize walkable_count = 0u;
    for (u32 z = 0u; z < area->height; ++z) {
        for (u32 x = 0u; x < area->width; ++x) {
            if (!IsWalkableArenaCell(*area, static_cast<i32>(x), static_cast<i32>(z))) continue;
            sum_x += static_cast<f64>(x) + 0.5;
            sum_z += static_cast<f64>(z) + 0.5;
            ++walkable_count;
        }
    }
    if (walkable_count == 0u) return center;
    const f32 centroid_x = static_cast<f32>(sum_x / static_cast<f64>(walkable_count));
    const f32 centroid_z = static_cast<f32>(sum_z / static_cast<f64>(walkable_count));
    const bool prefer_centroid =
        is_boss || cx <= 0 || cz <= 0 || static_cast<u32>(cx) >= area->width || static_cast<u32>(cz) >= area->height;
    const f32 ref_x = prefer_centroid ? centroid_x : center.x;
    const f32 ref_z = prefer_centroid ? centroid_z : center.z;

    i32 best_score = -1;
    f32 best_dist2 = std::numeric_limits<f32>::max();
    i32 best_x = static_cast<i32>(centroid_x);
    i32 best_z = static_cast<i32>(centroid_z);
    for (u32 z = 0u; z < area->height; ++z) {
        for (u32 x = 0u; x < area->width; ++x) {
            const i32 ix = static_cast<i32>(x);
            const i32 iz = static_cast<i32>(z);
            if (!IsWalkableArenaCell(*area, ix, iz)) continue;
            i32 score = CountOpenArenaNeighborhood(*area, ix, iz, 2);
            if (IsWalkableArenaCell(*area, ix, iz - 2) && IsWalkableArenaCell(*area, ix, iz + 2)) score += 6;
            const f32 dx = (static_cast<f32>(x) + 0.5f) - ref_x;
            const f32 dz = (static_cast<f32>(z) + 0.5f) - ref_z;
            const f32 d2 = dx * dx + dz * dz;
            if (score > best_score || (score == best_score && d2 < best_dist2)) {
                best_score = score;
                best_dist2 = d2;
                best_x = ix;
                best_z = iz;
            }
        }
    }
    const f32 out_x = static_cast<f32>(best_x) + 0.5f;
    const f32 out_z = static_cast<f32>(best_z) + 0.5f;
    const f32 out_y = !area->corner_heights.empty()
                          ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {out_x, out_z})
                          : center.y;
    return {out_x, out_y, out_z};
}

[[nodiscard]] Vec3 ResolveCombatantWorldPos(const SceneHost& host, const BattleScene& battle, BattlerId id) noexcept {
    const FieldMap* area = host.CurrentArea();
    const bool is_boss =
        host.Bosses().Find(battle.encounter_id) != nullptr ||
        std::ranges::any_of(battle.enemy_defs, [](const Enemy& e) noexcept { return e.boss || e.special_id != 0u; });
    const Vec3 arena_center = ResolveLiveBattleArenaCenter(area, host.SavedReturnLocation(), is_boss);
    const auto sample_y = [&](f32 wx, f32 wz) noexcept -> f32 {
        return (area != nullptr && !area->corner_heights.empty())
                   ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {wx, wz})
                   : arena_center.y;
    };
    const auto& layout = battle::CombatResolver::FormationSpec(battle.formation);
    const bool is_acting =
        (battle.phase == BattlePhase::Execute && battle.exec_actor == id && battle.exec_turn_ticks > 0u);
    const bool is_hurt = (battle.hurt_flash_entity == id && battle.hurt_flash_ticks > 0u);
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == id) {
            const f32 half_span = 0.5f * static_cast<f32>(battle.allies.size() > 0u ? battle.allies.size() - 1u : 0u);
            const f32 px = arena_center.x + (static_cast<f32>(i) - half_span) * kBattlePartySpacingX +
                           layout.MemberOffsetX(i) * 0.5f;
            const f32 pz = arena_center.z + kBattlePartyOffsetZ + layout.MemberOffsetZ(i) * kBattleFormationZScale -
                           (is_acting ? kBattleLungeOffset : 0.0f) + (is_hurt ? kBattleHurtRecoilZ : 0.0f);
            return {px, sample_y(px, pz) + kSpellActorTorsoY, pz};
        }
    }
    const usize total_enemies = std::max(battle.enemies.size(), battle.enemy_defs.size());
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == id) {
            const f32 half_span = 0.5f * static_cast<f32>(total_enemies > 0u ? total_enemies - 1u : 0u);
            const f32 ex = arena_center.x + (static_cast<f32>(i) - half_span) * kBattleEnemySpacingX;
            const f32 ez = arena_center.z - kBattleEnemyOffsetZ + (is_acting ? kBattleLungeOffset : 0.0f);
            const f32 torso_y = is_boss ? kSpellBossTorsoY : kSpellActorTorsoY;
            return {ex, sample_y(ex, ez) + torso_y, ez};
        }
    }
    return {arena_center.x, sample_y(arena_center.x, arena_center.z - kBattleEnemyOffsetZ) + kSpellActorTorsoY,
            arena_center.z - kBattleEnemyOffsetZ};
}

[[nodiscard]] u8 ResolveBattlerSlot(const BattleScene& battle, BattlerId actor) noexcept {
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == actor) return ::core::SaturateCast<u8>(i);
    }
    const usize enemy_offset = std::max(battle::kClassicPartySlots, battle.allies.size());
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == actor) return ::core::SaturateCast<u8>(enemy_offset + i);
    }
    return 0u;
}

// Only targetable parts own battle actors. Overlays and captive sprites remain
// under script control, even when the encounter has fewer enemies than parts.
template <class Visit> void VisitBossParts(const story::boss::BossEncounter& prog, BattleScene& battle, Visit visit) {
    usize index = 0;
    for (usize i = 0; i < prog.part_count && i < prog.parts.size() && index < battle.enemies.size(); ++i) {
        if (!prog.parts[i].targetable || prog.parts[i].overlay_layer) continue;
        const auto id = battle.enemies[index++];
        if (auto* actor = battle.roster.Find(id)) visit(i, *actor, battle.boss_ctx.parts[i]);
    }
}

void SyncBossPartsFromEnemies(const story::boss::BossEncounter& prog, BattleScene& battle) {
    VisitBossParts(prog, battle, [](usize, const battle::BattleActor& actor, story::boss::BossPartState& part) {
        part.max_hp = ::core::SaturateCast<i32>(std::max<i64>(1, actor.stats.max_hp));
        part.hp = ::core::SaturateCast<i32>(std::max<i64>(0, actor.vitals.hp));
        part.alive = actor.vitals.Alive() && !actor.combatant.escaped;
    });
    auto& ctx = battle.boss_ctx;
    ctx.prim_emitter = &battle.vfx_emitter;
    if (!prog.has_weretiger_hook) return;
    ctx.rei_low_hp = true;
    for (usize i = 0; i < battle.allies.size(); ++i) {
        const auto* actor = battle.roster.Find(battle.allies[i]);
        if (!actor || actor->identity.character_id != static_cast<u32>(CharacterForm::Rei)) continue;
        ctx.rei_party_slot = ::core::SaturateCast<u8>(i);
        ctx.rei_low_hp = actor->vitals.hp <= actor->stats.max_hp / 4;
        break;
    }
}

void ApplyBossDirectives(const story::boss::BossEncounter& prog, BattleScene& battle) {
    auto& ctx = battle.boss_ctx;
    VisitBossParts(prog, battle, [&](usize i, battle::BattleActor& actor, story::boss::BossPartState& part) {
        // Compare in script units so an unmodified wide HP value stays intact.
        if (part.max_hp > 0 && part.max_hp != ::core::SaturateCast<i32>(actor.stats.max_hp)) {
            actor.base.max_hp = actor.stats.max_hp = part.max_hp;
            actor.vitals.hp = std::min(actor.vitals.hp, actor.stats.max_hp);
        }
        if (part.hp != ::core::SaturateCast<i32>(actor.vitals.hp)) {
            actor.vitals.hp = std::clamp<i64>(part.hp, 0, actor.stats.max_hp);
            part.alive = actor.vitals.Alive();
        } else if (!part.alive)
            actor.vitals.hp = 0;
        if (actor.vitals.Alive()) actor.ailments.mask &= ~u32{kBattleStatusKo};
        actor.flags.boss_immune = ctx.operator_damage_nulled && i == 1u && ctx.ryu_dragon_form;
        actor.flags.signature = ctx.allow_signature;
        actor.flags.escalate_aoe = ctx.escalate_aoe;
    });
    if (ctx.silence_mask) {
        constexpr u16 kAllSlots = 0x1FFu;
        for (auto& actor : battle.roster.actors.Values()) {
            const auto slot =
                actor.combatant.slot +
                (actor.combatant.is_ally ? 0u : std::max(battle::kClassicPartySlots, battle.allies.size()));
            if (ctx.silence_mask == kAllSlots ||
                (slot < std::numeric_limits<u16>::digits && ((static_cast<u32>(ctx.silence_mask) >> slot) & 1u) != 0u))
                actor.ailments.mask |= kBattleStatusSilenced;
        }
    }
}

void ApplyForcedCommand(SceneHost& host, BattleScene& battle, CommandChoice& choice) {
    auto& ctx = battle.boss_ctx;
    const auto slot = ResolveBattlerSlot(battle, battle.exec_actor);
    const auto desired = ctx.forced_ability_id == battle::kAbilityWeretiger ? ctx.rei_party_slot : 0u;
    if (!ctx.forced_ability || slot != desired) return;
    const auto ability = host.Catalog().ResolveAbility(ctx.forced_ability_id);
    const bool own = ability && battle::CombatResolver::TargetsOwnSide(*ability);
    const bool breath = ctx.forced_ability_id == story::boss::kGaryMogu.whelp_breath_ability;
    choice = {.kind = ActionKind::Ability,
              .action_id = ctx.forced_ability_id,
              .target = own || ctx.forced_ability_id == battle::kAbilityWeretiger
                            ? battle.exec_actor
                            : FirstLiving(battle.roster, battle.enemies),
              .target_all = breath};
    ctx.forced_ability = false;
    if (breath) {
        ctx.reprisal_pending = false;
        ctx.ClearFlag(story::boss::BossFlag::ReprisalArmed);
    }
}

void ForwardLegacySpellPrims(const story::spells::PsxPrimEmitter& src, story::PsxPrimEmitter& dst, Vec3 target_world,
                             u16 magic_id) {
    constexpr f32 kSpellScreenScale = 0.025f;
    constexpr u32 kSpellLayer = 5u;
    constexpr u8 kOpaqueAlpha = 0xFFu;
    constexpr usize kQuadLastCorner = 3u;
    constexpr u64 kLegacyAuraTexBase = 0xB000u;
    constexpr u16 kLegacyTexMask = 0x3FFu;
    const auto to_vert = [target_world](const story::spells::PsxVertex2D& v,
                                        Vec2 uv = {0.0f, 0.0f}) noexcept -> story::PsxVertex {
        return story::PsxVertex{
            .position = Vec3{target_world.x + static_cast<f32>(v.x) * kSpellScreenScale,
                             target_world.y + static_cast<f32>(v.y) * kSpellScreenScale, target_world.z},
            .uv = uv,
            .r = v.r,
            .g = v.g,
            .b = v.b,
            .a = kOpaqueAlpha,
        };
    };
    const u64 tex_id = kLegacyAuraTexBase + static_cast<u64>(magic_id & kLegacyTexMask);
    for (const auto& cmd : src.Commands()) {
        const auto abr = static_cast<story::PsxAbrMode>(static_cast<u8>(cmd.abr));
        if (cmd.kind == story::spells::PsxPrimKind::PolyG3) {
            dst.EmitPolyG3({to_vert(cmd.verts[0]), to_vert(cmd.verts[1]), to_vert(cmd.verts[2])}, 0, kSpellLayer, true,
                           abr, cmd.stp);
        } else if (cmd.kind == story::spells::PsxPrimKind::PolyFt4) {
            dst.EmitPolyFt4({to_vert(cmd.verts[0], {0.0f, 0.0f}), to_vert(cmd.verts[1], {1.0f, 0.0f}),
                             to_vert(cmd.verts[2], {0.0f, 1.0f}), to_vert(cmd.verts[kQuadLastCorner], {1.0f, 1.0f})},
                            tex_id, 0, kSpellLayer, true, story::PsxAbrMode::Additive, true);
        } else if (cmd.kind == story::spells::PsxPrimKind::PolyG4) {
            dst.EmitPolyG4({to_vert(cmd.verts[0]), to_vert(cmd.verts[1]), to_vert(cmd.verts[2]),
                            to_vert(cmd.verts[kQuadLastCorner])},
                           0, kSpellLayer, true, abr, cmd.stp);
        }
    }
}

[[nodiscard]] u32 ResolveFallbackSpellId(const SceneHost& host, u32 action_id) noexcept {
    constexpr u32 kFlameStrikeActionId = 5u;
    constexpr u32 kRaiseFallbackActionId = 77u;
    constexpr u32 kFireblastMagicId = 92u;
    constexpr u32 kFrostRingMagicId = 2u;
    constexpr u32 kThunderBoltMagicId = 3u;
    constexpr u32 kHealingSparkleMagicId = 6u;
    constexpr u32 kReviveSparkleMagicId = 74u;
    constexpr u32 kWindEarthBoltMagicId = 100u;
    constexpr u32 kKyrieHolyMagicId = 105u;
    constexpr u32 kFlareDefaultMagicId = 1u;
    if (action_id == kFlameStrikeActionId) return kFireblastMagicId;
    if (action_id == kRaiseFallbackActionId) return kReviveSparkleMagicId;
    if (const auto ab = host.Catalog().ResolveAbility(action_id)) {
        if ((ab->elements & kElementFire) != 0u) return kFireblastMagicId;
        if ((ab->elements & kElementFrost) != 0u) return kFrostRingMagicId;
        if ((ab->elements & kElementElectric) != 0u) return kThunderBoltMagicId;
        if ((ab->elements & kElementHoly) != 0u) return kKyrieHolyMagicId;
        if ((ab->elements & (kElementWind | kElementEarth)) != 0u) return kWindEarthBoltMagicId;
        if (battle::CombatResolver::TargetsOwnSide(*ab)) return kHealingSparkleMagicId;
    }
    return kFlareDefaultMagicId;
}

} // namespace

StrView AbilityDisplayName(const GameContent* content, u32 ability_id) noexcept {
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id && !ab.name.empty()) return ab.name;
        }
    }
    return {};
}

StrView ItemDisplayName(const GameContent* content, u32 item_id) noexcept {
    if (content != nullptr) {
        for (const auto& it : content->items) {
            if (it.id == item_id && !it.name.empty()) return it.name;
        }
    }
    return {};
}

void TickPopups(std::vector<BattlePopupAnim>& popups) noexcept {
    usize write = 0u;
    for (usize i = 0u; i < popups.size(); ++i) {
        auto& p = popups[i];
        if (p.remaining_ticks <= 1u) continue;
        --p.remaining_ticks;
        ++p.age_ticks;
        p.popup.logical_y -= kPopupRisePerTick;
        if (write != i) popups[write] = p;
        ++write;
    }
    popups.resize(write);
}

void EmitDamageEventPopups(const sdk::HostServiceTable* services, Span<const DamageDealt> events,
                           Span<const BattlerId> party, Span<const BattlerId> enemies, BattleScene& battle) {
    ::core::SmallVector<BattlerId, battle::kInlineBattleTeamCapacity> voiced{};
    for (const auto& ev : events) {
        usize slot = 0u;
        bool is_party = false;
        bool matched = false;
        for (usize i = 0u; i < party.size(); ++i) {
            if (party[i] == ev.defender) {
                slot = i;
                is_party = true;
                matched = true;
                break;
            }
        }
        if (!matched) {
            for (usize i = 0u; i < enemies.size(); ++i) {
                if (enemies[i] == ev.defender) {
                    slot = i;
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) continue;
        const bool show_crit = ev.critical && !std::ranges::contains(voiced, ev.attacker);
        if (show_crit) {
            voiced.push_back(ev.attacker);
            const auto* caster = battle.roster.Find(ev.attacker);
            if (caster && caster->combatant.is_ally && sdk::SupportsAudio(services) && services->audio->play_sound) {
                constexpr u64 kPartyVoiceBank = 3u;
                constexpr u64 kCriticalVoice = 3u;
                constexpr u32 kBankShift = 8u;
                const auto bank = kPartyVoiceBank + caster->combatant.slot;
                const sdk::SoundCue cue{.sound_id = (bank << kBankShift) | kCriticalVoice,
                                        .gain = 1.0f,
                                        .pitch = 1.0f,
                                        .pan = 0.0f,
                                        .position = {},
                                        .spatial = false};
                (void)services->audio->play_sound(services->host, &cue);
            }
        }
        PushPopup(battle.popups, PopupSpec{ev.defender, slot, ev.amount, ev.healed, show_crit, ev.missed, is_party});
        if (!ev.missed && !ev.healed && ev.amount > 0) {
            battle.hurt_flash_entity = ev.defender;
            battle.hurt_flash_ticks = kHurtFlashDurationTicks;
        }
    }
}

void SyncRoundPrevHp(const battle::BattleRoster& roster, Span<const BattlerId> actors,
                     std::vector<i64>& prev_hp) noexcept {
    if (prev_hp.size() < actors.size()) prev_hp.resize(actors.size(), 0);
    for (usize i = 0u; i < actors.size(); ++i) {
        if (const auto* actor = roster.Find(actors[i])) prev_hp[i] = actor->vitals.hp;
    }
}

void EmitHpDeltaPopups(const battle::BattleRoster& roster, Span<const BattlerId> actors, std::vector<i64>& prev_hp,
                       bool is_party, BattleScene& battle) {
    if (prev_hp.size() < actors.size()) prev_hp.resize(actors.size(), 0);
    for (usize i = 0u; i < actors.size(); ++i) {
        if (const auto* actor = roster.Find(actors[i])) {
            const i64 delta = prev_hp[i] - actor->vitals.hp;
            if (delta > 0) {
                PushPopup(battle.popups, PopupSpec{actors[i], i, delta, false, false, false, is_party});
                battle.hurt_flash_entity = actors[i];
                battle.hurt_flash_ticks = kHurtFlashDurationTicks;
            } else if (delta < 0) {
                PushPopup(battle.popups, PopupSpec{actors[i], i, -delta, true, false, false, is_party});
            }
            prev_hp[i] = actor->vitals.hp;
        }
    }
}

void DispatchBossEvent(SceneHost& host, BattleScene& battle, story::boss::BossEvent event, CommandChoice* choice) {
    const auto* prog = host.Bosses().Find(battle.encounter_id);
    if (!prog || !prog->on_event) return;
    auto& ctx = battle.boss_ctx;
    SyncBossPartsFromEnemies(*prog, battle);
    const bool action = event == story::boss::BossEvent::ActionStart;
    const auto slot = action || event == story::boss::BossEvent::TurnEnd ? ResolveBattlerSlot(battle, battle.exec_actor)
                                                                         : ctx.active_battler;
    if (choice) {
        ApplyForcedCommand(host, battle, *choice);
        ctx.target_selector = ResolveBattlerSlot(battle, choice->target);
    }
    if (event == story::boss::BossEvent::RestartBegin && ctx.reprisal_pending) ctx.target_selector = 0u;
    const auto original_target = ctx.target_selector;
    const auto ability =
        choice && (choice->kind == ActionKind::Ability || choice->kind == ActionKind::Dragon) ? choice->action_id : 0u;
    prog->on_event(*prog, ctx, event, slot, ::core::SaturateCast<u16>(ability));
    ApplyBossDirectives(*prog, battle);
    if (choice) {
        ApplyForcedCommand(host, battle, *choice);
        if (ctx.target_selector != original_target) {
            for (auto id : battle.enemies)
                if (ResolveBattlerSlot(battle, id) == ctx.target_selector) choice->target = id;
            for (auto id : battle.allies)
                if (ResolveBattlerSlot(battle, id) == ctx.target_selector) choice->target = id;
        }
        if (auto* actor = battle.roster.Find(battle.exec_actor)) actor->command = *choice;
    }
    GrantBossSkills(host, battle);
}

void GrantBossSkills(SceneHost& host, BattleScene& battle) {
    auto& ctx = battle.boss_ctx;
    if (ctx.weretiger_granted && ctx.rei_party_slot < battle.allies.size()) {
        const auto* rei = battle.roster.Find(battle.allies[ctx.rei_party_slot]);
        if (rei && rei->identity.character_id == static_cast<u32>(CharacterForm::Rei) && rei->source_character) {
            if (auto* ch = host.Roster().Find(*rei->source_character))
                (void)ch->progression.AddAbility(battle::kAbilityWeretiger);
        }
        ctx.weretiger_granted = false;
    }
}

void StepBossProgram(SceneHost& host, BattleScene& battle) {
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEvent::Tick, 0u,
                                                 static_cast<u16>(battle.scheduler.RoundNumber()), false, 0u);
    }
    if (const auto* prog = host.Bosses().Find(battle.encounter_id); prog != nullptr && prog->on_tick != nullptr) {
        battle.boss_ctx.boss_id = battle.encounter_id;
        battle.boss_ctx.tick = battle.anim_tick;
        battle.boss_ctx.prim_emitter = &battle.vfx_emitter;
        SyncBossPartsFromEnemies(*prog, battle);
        prog->on_tick(*prog, battle.boss_ctx);
        ApplyBossDirectives(*prog, battle);
    }
}

void TriggerTurnActionEffects(SceneHost& host, BattleScene& battle, const TurnActionEffectDesc& desc) {
    const u8 battler_slot = ResolveBattlerSlot(battle, desc.actor);
    if (battle.encounter_id == 1u) {
        story::boss::GaryMoguBoss::OnBattleEvent(battle.gary_mogu, story::boss::BossEvent::ActionStart, battler_slot,
                                                 static_cast<u16>(desc.action_id), false, 0u);
    }
    const Vec3 origin = ResolveCombatantWorldPos(host, battle, desc.actor);
    const Vec3 dst = ResolveCombatantWorldPos(host, battle, desc.target);
    if (desc.kind == ActionKind::Ability || desc.kind == ActionKind::Dragon) {
        const u32 mapped_spell_id = battle::AbilityActionFor(desc.action_id).bmagic_id;
        u32 spell_id = mapped_spell_id;
        const auto* prog = mapped_spell_id != 0u ? host.Spells().Find(mapped_spell_id) : nullptr;
        if ((prog == nullptr || prog->on_tick == nullptr) && desc.action_id != 0u) {
            if (const auto* direct = host.Spells().Find(desc.action_id);
                direct != nullptr && direct->on_tick != nullptr) {
                prog = direct;
                spell_id = desc.action_id;
            }
        }
        if ((prog == nullptr || prog->on_tick == nullptr) && (spell_id != 0u || desc.action_id != 0u)) {
            const u32 fallback_id = ResolveFallbackSpellId(host, desc.action_id);
            if (const auto* fallback = host.Spells().Find(fallback_id);
                fallback != nullptr && fallback->on_tick != nullptr) {
                prog = fallback;
                spell_id = fallback_id;
            }
        }
        battle.active_bmagic_prog = nullptr;
        if (prog != nullptr && prog->on_tick != nullptr) {
            story::spells::BeginSpell(battle.bmagic_ctx, *prog, origin, dst, &battle.vfx_emitter);
            battle.bmagic_ctx.magic_id = static_cast<u16>(spell_id);
            battle.active_magic.finished = true;
        } else if (spell_id != 0u || desc.action_id != 0u) {
            battle.bmagic_ctx.magic_id = 0u;
            battle.bmagic_ctx.finished = true;
            battle.bmagic_ctx.origin = origin;
            battle.bmagic_ctx.target = dst;
            const u16 legacy_id = static_cast<u16>(spell_id != 0u ? spell_id : desc.action_id);
            story::spells::ChildhoodSpells::Begin(battle.active_magic, legacy_id, 0, 0, 0, 0);
        } else {
            battle.active_magic.finished = true;
            battle.bmagic_ctx.finished = true;
            battle.bmagic_ctx.magic_id = 0u;
            return;
        }
        host.PlaySfxCue(sfx::kSpell);
        return;
    }
    battle.active_bmagic_prog = nullptr;
    battle.bmagic_ctx.magic_id = 0u;
    battle.bmagic_ctx.finished = true;
    battle.active_magic.finished = true;
    host.PlaySfxCue(sfx::kHit);
}

void UpdateTurnActionBanner(SceneHost& host, BattleScene& battle, const battle::ScheduledTurn& next, u32 action_id) {
    if (next.extra_turn) {
        battle.banner = std::format("{} - EX Turn!", MemberDisplayName(battle.roster, next.actor));
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (battle.exec_kind == ActionKind::Ability || battle.exec_kind == ActionKind::Dragon) {
        const StrView name = AbilityDisplayName(host.Content(), action_id);
        battle.banner = name.empty() ? Str{"Skill"} : Str{name};
    } else if (battle.exec_kind == ActionKind::Item) {
        const StrView name = ItemDisplayName(host.Content(), action_id);
        battle.banner = name.empty() ? Str{"Item"} : Str{name};
    } else if (battle.exec_kind == ActionKind::Defend) {
        battle.banner = "Defend";
    } else if (battle.exec_kind == ActionKind::Charge) {
        battle.banner = "Charge";
    } else {
        battle.banner.clear();
    }
}

void StepActiveBattleVfx(const SceneHost& host, BattleScene& battle) {
    battle.active_bmagic_prog = nullptr;
    if (battle.bmagic_ctx.magic_id != 0u && !battle.bmagic_ctx.finished) {
        const auto* prog = host.Spells().Find(battle.bmagic_ctx.magic_id);
        if (prog != nullptr && prog->on_tick != nullptr) {
            if (battle.exec_actor.Valid()) {
                battle.bmagic_ctx.origin = ResolveCombatantWorldPos(host, battle, battle.exec_actor);
            }
            if (battle.exec_target.Valid()) {
                battle.bmagic_ctx.target = ResolveCombatantWorldPos(host, battle, battle.exec_target);
            }
            battle.bmagic_ctx.prim_emitter = &battle.vfx_emitter;
            const auto mres = prog->on_tick(*prog, battle.bmagic_ctx);
            if (mres.finished) {
                battle.bmagic_ctx.finished = true;
                battle.bmagic_ctx.magic_id = 0u;
            }
        } else {
            battle.bmagic_ctx.finished = true;
            battle.bmagic_ctx.magic_id = 0u;
        }
    } else if (!battle.active_magic.finished && battle.active_magic.magic_id != 0u) {
        story::spells::PsxPrimEmitter legacy_prims{};
        (void)story::spells::ChildhoodSpells::StepTick(battle.active_magic, legacy_prims);
        const Vec3 live_target = battle.exec_target.Valid() ? ResolveCombatantWorldPos(host, battle, battle.exec_target)
                                                            : battle.bmagic_ctx.target;
        ForwardLegacySpellPrims(legacy_prims, battle.vfx_emitter, live_target, battle.active_magic.magic_id);
    }
}

void AdvanceEnemyDeathTimers(BattleScene& battle) noexcept {
    if (battle.enemy_death_ticks.size() < battle.enemies.size()) {
        battle.enemy_death_ticks.resize(battle.enemies.size(), 0u);
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (!IsAlive(battle.roster, battle.enemies[i]) && battle.enemy_death_ticks[i] < kMaxEnemyDeathTicks) {
            ++battle.enemy_death_ticks[i];
        }
    }
}

} // namespace bof3::scene::battle_detail
