#include <bof3/systems/field/personal_action_entity.hpp>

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
constexpr u32 kCoinRollMax = 15u;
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

PersonalActionEntity* PersonalActionManager::Spawn(sim::SimWorld& world, CharacterForm form, Vec3 leader_pos,
                                                   u8 facing) {
    const PersonalEntityKind kind = KindForForm(form);
    if (kind == PersonalEntityKind::None) {
        return nullptr;
    }
    const auto profile = PersonalActionRules::ActionProfile(form);
    const Vec2 dir = kFacingOffsets[facing & kFacingMask];

    PersonalActionEntity ent{};
    ent.entity = world.Registry().create();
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

    m_entities.push_back(ent);
    return &m_entities.back();
}

namespace {

PersonalActionHitResult ProbePersonalAction(const PersonalActionEntity& ent, sim::DeterministicRng& rng,
                                            const RockCollision& rock_rules, const FieldForage& forage_rules,
                                            const PersonalActionProbeContext& ctx) {
    PersonalActionHitResult hit{};
    hit.kind = ent.kind;
    hit.hit_cell = Vec2{ent.position.x, ent.position.z};

    if (ent.kind == PersonalEntityKind::ReiLockpick && ctx.has_locked_chest) {
        hit.hit_target = true;
        hit.unlocked_chest = true;
    } else if (ent.kind == PersonalEntityKind::RyuSlash || ent.kind == PersonalEntityKind::TeepoKick ||
               ent.kind == PersonalEntityKind::PecoHeadbutt) {
        FieldForage::Sweep(static_cast<f64>(ent.position.x), static_cast<f64>(ent.position.z),
                           [&](f64 cx, f64 cy) -> bool {
                               const auto cell_kind = PersonalActionRules::ClassifyKickCell(ctx.target_cell_code);
                               if (cell_kind == PersonalActionRules::KickCellKind::None) return false;
                               hit.hit_target = true;
                               hit.hit_cell = Vec2{static_cast<f32>(cx), static_cast<f32>(cy)};
                               if (cell_kind == PersonalActionRules::KickCellKind::BerryTree) {
                                   const u32 roll = static_cast<u32>(rng.Range(0u, kBerryRollMax));
                                   const auto berry = PersonalActionRules::KickBerryOutcome(roll);
                                   hit.forage_berries = berry == PersonalActionRules::BerryOutcome::Berries;
                                   hit.forage_caterpillar = berry == PersonalActionRules::BerryOutcome::Caterpillar;
                               }
                               const u32 coin_roll = static_cast<u32>(rng.Range(0u, kCoinRollMax));
                               hit.bonus_coins = forage_rules.coins(coin_roll);
                               return true;
                           });
        if (!hit.hit_target && ent.kind == PersonalEntityKind::RyuSlash && ctx.has_destructible_target) {
            hit.hit_target = true;
        }
    } else if (ent.kind == PersonalEntityKind::GarrPush) {
        hit.pushed_rock = ctx.has_pushable_rock && rock_rules.Valid();
        hit.hit_target = hit.pushed_rock;
    } else if (ent.kind == PersonalEntityKind::MomoCannon || ent.kind == PersonalEntityKind::NinaWing) {
        hit.hit_target = ctx.has_destructible_target && rock_rules.Valid();
    }
    return hit;
}

} // namespace

std::vector<PersonalActionHitResult> PersonalActionManager::Tick(sim::SimWorld& world, sim::DeterministicRng& rng,
                                                                 const RockCollision& rock_rules,
                                                                 const FieldForage& forage_rules,
                                                                 const PersonalActionProbeContext& ctx) {
    std::vector<PersonalActionHitResult> results{};
    auto& reg = world.Registry();

    for (auto& ent : m_entities) {
        if (!ent.active) continue;
        ent.position += ent.velocity;

        const auto forage_act = forage_rules.advance(ent.forage_state);
        if (forage_act == FieldForage::Action::Probe && !ent.hit_triggered) {
            ent.hit_triggered = true;
            const auto hit = ProbePersonalAction(ent, rng, rock_rules, forage_rules, ctx);
            if (hit.hit_target) results.push_back(hit);
            ent.forage_state.phase = FieldForage::Phase::Recover;
            ent.forage_state.result = hit.hit_target ? 1u : 0u;
        }

        if (ent.forage_state.remaining > 0u) --ent.forage_state.remaining;
        if (ent.remaining_ticks > 0u) --ent.remaining_ticks;
        if (ent.remaining_ticks == 0u) {
            ent.active = false;
            if (reg.valid(ent.entity)) reg.destroy(ent.entity);
        }
    }

    std::erase_if(m_entities, [](const PersonalActionEntity& e) noexcept { return !e.active; });
    return results;
}

std::vector<PersonalActionHitResult> PersonalActionManager::Tick(sim::SimWorld& world, sim::DeterministicRng& rng,
                                                                 const RockCollision& rock_rules,
                                                                 const FieldForage& forage_rules, bool target_locked,
                                                                 i32 target_cell_code) {
    return Tick(world, rng, rock_rules, forage_rules,
                PersonalActionProbeContext{
                    .has_locked_chest = target_locked,
                    .has_pushable_rock = false,
                    .has_destructible_target = false,
                    .target_cell_code = target_cell_code,
                });
}

void PersonalActionManager::Clear(sim::SimWorld& world) {
    auto& reg = world.Registry();
    for (const auto& ent : m_entities) {
        if (reg.valid(ent.entity)) {
            reg.destroy(ent.entity);
        }
    }
    m_entities.clear();
}

} // namespace bof3::field
