#include <bof3/systems/field/personal_action_entity.hpp>
#include <engine/core/memory/small_vector.hpp>

#include <array>

namespace bof3::field {
namespace {

constexpr f32 kRyuSlashRadius = 0.75f;
constexpr f32 kReiLockpickRadius = 0.6f;
constexpr f32 kTeepoKickRadius = 0.7f;
constexpr f32 kNinaWingRadius = 0.8f;
constexpr f32 kMomoCannonRadius = 0.45f;
constexpr f32 kPecoHeadbuttRadius = 0.75f;
constexpr f32 kGarrPushRadius = 0.85f;
constexpr f32 kMomoProjectileSpeed = 0.35f;
constexpr u32 kDefaultActionTicks = 6u;
constexpr u32 kMomoProjectileTicks = 14u;
constexpr u32 kBerryRollMax = 15u;
constexpr u32 kFindMask = 0x0Fu;
constexpr u32 kBonusCoinsRollMin = 4u;
constexpr u32 kBonusCoinsRollMax = 7u;
constexpr u32 kBonusCoinsHigh = 5u;
constexpr u32 kBonusCoinsLow = 2u;
constexpr u8 kFacingMask = 7u;

constexpr std::array<Vec2, 8> kFacingOffsets{{
    {-0.707f, -0.707f},
    {0.0f, -1.0f},
    {0.707f, -0.707f},
    {1.0f, 0.0f},
    {0.707f, 0.707f},
    {0.0f, 1.0f},
    {-0.707f, 0.707f},
    {-1.0f, 0.0f},
}};

} // namespace

PersonalEntityKind PersonalActionManager::KindForForm(CharacterForm form) noexcept {
    switch (form) {
    case CharacterForm::RyuChild:
    case CharacterForm::RyuAdult:
        return PersonalEntityKind::RyuSlash;
    case CharacterForm::Rei:
        return PersonalEntityKind::ReiLockpick;
    case CharacterForm::Teepo:
        return PersonalEntityKind::TeepoKick;
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return PersonalEntityKind::NinaWing;
    case CharacterForm::Momo:
        return PersonalEntityKind::MomoCannon;
    case CharacterForm::Peco:
        return PersonalEntityKind::PecoHeadbutt;
    case CharacterForm::Garr:
        return PersonalEntityKind::GarrPush;
    case CharacterForm::Whelp:
    case CharacterForm::None:
        return PersonalEntityKind::None;
    }
    return PersonalEntityKind::None;
}

PersonalActionEntity* PersonalActionManager::Spawn(CharacterForm form, Vec3 leader_pos, u8 facing) {
    const PersonalEntityKind kind = KindForForm(form);
    if (kind == PersonalEntityKind::None) {
        return nullptr;
    }
    const auto profile = PersonalActionRules::ActionProfile(form);
    const Vec2 dir = kFacingOffsets[facing & kFacingMask];

    PersonalActionEntity ent{};
    ent.kind = kind;
    ent.form = form;
    ent.facing = facing & kFacingMask;
    ent.position = Vec3{leader_pos.x + dir.x, leader_pos.y, leader_pos.z + dir.y};
    ent.active = true;
    ent.remaining_ticks = profile.windup_ticks > 0u ? static_cast<u32>(profile.windup_ticks) : kDefaultActionTicks;
    ent.forage_state = FieldForage::State{.phase = FieldForage::Phase::Swing, .remaining = ent.remaining_ticks};

    switch (kind) {
    case PersonalEntityKind::RyuSlash:
        ent.radius = kRyuSlashRadius;
        break;
    case PersonalEntityKind::ReiLockpick:
        ent.radius = kReiLockpickRadius;
        break;
    case PersonalEntityKind::TeepoKick:
        ent.radius = kTeepoKickRadius;
        break;
    case PersonalEntityKind::NinaWing:
        ent.radius = kNinaWingRadius;
        break;
    case PersonalEntityKind::MomoCannon:
        ent.radius = kMomoCannonRadius;
        ent.velocity = Vec3{dir.x * kMomoProjectileSpeed, 0.0f, dir.y * kMomoProjectileSpeed};
        ent.remaining_ticks = kMomoProjectileTicks;
        break;
    case PersonalEntityKind::PecoHeadbutt:
        ent.radius = kPecoHeadbuttRadius;
        break;
    case PersonalEntityKind::GarrPush:
        ent.radius = kGarrPushRadius;
        break;
    case PersonalEntityKind::None:
        break;
    }

    const FieldActorId handle = m_entities.Insert(ent);
    PersonalActionEntity* stored = m_entities.Find(handle);
    if (stored != nullptr) stored->id = handle;
    return stored;
}

namespace {

PersonalActionHitResult ProbePersonalAction(const PersonalActionEntity& ent, sim::DeterministicRng& rng,
                                            const RockCollision& rock_rules, const PersonalActionProbeContext& ctx) {
    PersonalActionHitResult hit{};
    hit.kind = ent.kind;
    hit.hit_cell = Vec2{ent.position.x, ent.position.z};
    hit.hit_placement_id = ctx.target_placement_id;

    const auto probe_forage_cell = [&]() {
        const auto cell_kind = PersonalActionRules::ClassifyKickCell(ctx.target_cell_code);
        if (cell_kind == PersonalActionRules::KickCellKind::None) return;
        hit.hit_target = true;
        if (cell_kind == PersonalActionRules::KickCellKind::BerryTree) {
            const auto roll = static_cast<u32>(rng.Range(0u, kBerryRollMax));
            const auto berry = PersonalActionRules::KickBerryOutcome(roll);
            hit.forage_berries = berry == PersonalActionRules::BerryOutcome::Berries;
            hit.forage_caterpillar = berry == PersonalActionRules::BerryOutcome::Caterpillar;
        } else {
            // Only debris can award Zenny. A berry roll never consumes a second draw.
            const u32 roll = rng.NextU32() & kFindMask;
            if (roll >= kBonusCoinsRollMin && roll <= kBonusCoinsRollMax) {
                hit.bonus_coins = roll == kBonusCoinsRollMax ? kBonusCoinsHigh : kBonusCoinsLow;
            }
        }
    };

    switch (ent.kind) {
    case PersonalEntityKind::RyuSlash:
        probe_forage_cell();
        if (ctx.has_destructible_target) {
            hit.hit_target = true;
            hit.slashed_target = true;
        }
        if (ctx.has_switch_target) {
            hit.hit_target = true;
            hit.slashed_target = true;
            hit.triggered_switch = true;
        }
        if (hit.hit_target) hit.slashed_target = true;
        break;
    case PersonalEntityKind::ReiLockpick:
        if (ctx.has_locked_chest) {
            hit.hit_target = true;
            hit.unlocked_chest = true;
        } else if (ctx.has_locked_door) {
            hit.hit_target = true;
            hit.unlocked_door = true;
        } else if (ctx.has_switch_target) {
            hit.hit_target = true;
            hit.triggered_switch = true;
        }
        break;
    case PersonalEntityKind::TeepoKick:
        probe_forage_cell();
        if (ctx.has_destructible_target) {
            hit.hit_target = true;
            hit.kicked_target = true;
        }
        if (ctx.has_switch_target) {
            hit.hit_target = true;
            hit.kicked_target = true;
            hit.triggered_switch = true;
        }
        if (hit.hit_target) hit.kicked_target = true;
        break;
    case PersonalEntityKind::NinaWing:
        if (ctx.has_bird_spot) {
            hit.hit_target = true;
            hit.called_birds = true;
        }
        if (ctx.has_switch_target) {
            hit.hit_target = true;
            hit.triggered_switch = true;
        }
        if (!hit.hit_target && ctx.has_destructible_target && rock_rules.Valid()) {
            hit.hit_target = true;
            hit.called_birds = true;
        }
        break;
    case PersonalEntityKind::MomoCannon:
        if (ctx.has_destructible_target && rock_rules.Valid()) {
            hit.hit_target = true;
            hit.blasted_target = true;
        }
        if (ctx.has_switch_target && rock_rules.Valid()) {
            hit.hit_target = true;
            hit.blasted_target = true;
            hit.triggered_switch = true;
        }
        break;
    case PersonalEntityKind::PecoHeadbutt:
        probe_forage_cell();
        if (ctx.has_pushable_rock && rock_rules.Valid()) {
            hit.hit_target = true;
            hit.pushed_rock = true;
            hit.headbutted_target = true;
        }
        if (ctx.has_destructible_target) {
            hit.hit_target = true;
            hit.headbutted_target = true;
        }
        if (ctx.has_switch_target) {
            hit.hit_target = true;
            hit.headbutted_target = true;
            hit.triggered_switch = true;
        }
        if (hit.hit_target) hit.headbutted_target = true;
        break;
    case PersonalEntityKind::GarrPush:
        if (ctx.has_pushable_rock && rock_rules.Valid()) {
            hit.pushed_rock = true;
            hit.hit_target = true;
        }
        if (ctx.has_switch_target) {
            hit.triggered_switch = true;
            hit.hit_target = true;
        }
        break;
    case PersonalEntityKind::None:
        break;
    }
    return hit;
}

} // namespace

std::vector<PersonalActionHitResult> PersonalActionManager::Tick(sim::DeterministicRng& rng,
                                                                 const RockCollision& rock_rules,
                                                                 const FieldForage& forage_rules,
                                                                 const PersonalActionProbeContext& ctx) {
    std::vector<PersonalActionHitResult> results{};
    constexpr usize kExpiredInlineCapacity = 8u;
    ::core::SmallVector<FieldActorId, kExpiredInlineCapacity> expired{};

    for (auto& ent : m_entities.Values()) {
        if (!ent.active) {
            expired.push_back(ent.id);
            continue;
        }
        ent.position += ent.velocity;

        const auto forage_act = forage_rules.advance(ent.forage_state);
        const bool projectile = ent.kind == PersonalEntityKind::MomoCannon;
        if ((projectile || forage_act == FieldForage::Action::Probe) && !ent.hit_triggered) {
            const auto hit = ProbePersonalAction(ent, rng, rock_rules, ctx);
            ent.hit_triggered = !projectile || hit.hit_target;
            if (projectile && hit.hit_target) ent.remaining_ticks = 1u;
            if (hit.hit_target) results.push_back(hit);
            ent.forage_state.phase = FieldForage::Phase::Recover;
            ent.forage_state.result = hit.hit_target ? 1u : 0u;
        }

        if (ent.forage_state.remaining > 0u) --ent.forage_state.remaining;
        if (ent.remaining_ticks > 0u) --ent.remaining_ticks;
        if (ent.remaining_ticks == 0u) {
            ent.active = false;
            expired.push_back(ent.id);
        }
    }

    for (const FieldActorId id : expired) {
        (void)m_entities.Erase(id);
    }
    return results;
}

std::vector<PersonalActionHitResult> PersonalActionManager::Tick(sim::DeterministicRng& rng,
                                                                 const RockCollision& rock_rules,
                                                                 const FieldForage& forage_rules, bool target_locked,
                                                                 i32 target_cell_code) {
    return Tick(rng, rock_rules, forage_rules,
                PersonalActionProbeContext{
                    .has_locked_chest = target_locked,
                    .has_pushable_rock = false,
                    .has_destructible_target = false,
                    .target_cell_code = target_cell_code,
                });
}

void PersonalActionManager::Clear() noexcept {
    m_entities.Clear();
}

} // namespace bof3::field
