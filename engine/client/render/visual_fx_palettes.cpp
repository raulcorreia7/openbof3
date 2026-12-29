#include <engine/core/math/color.hpp>

#include "visual_fx_internal.hpp"

#include <algorithm>
#include <array>

namespace client {

namespace {

struct ElementSignatureSpec {
    ElementKind element = ElementKind::Neutral;
    f32 hint = 0.0f;
    ParticleKind primary = ParticleKind::HolyMote;
    ParticleKind accent = ParticleKind::StarGlimmer;
    LightImpulsePreset preset = LightImpulsePreset::Holy;
    PigmentPair pigment{};
    f32 gravity = kDefaultElementGravity;
    f32 emissive = kDefaultElementEmissive;
};

constexpr ElementalVisualSignature MakeSignature(const ElementSignatureSpec& spec) noexcept {
    return ElementalVisualSignature{
        .element = spec.element,
        .shader_element_hint = spec.hint,
        .primary_kind = spec.primary,
        .accent_kind = spec.accent,
        .impulse_preset = spec.preset,
        .pigment = spec.pigment,
        .gravity = spec.gravity,
        .drag = kDefaultElementDrag,
        .speed = kDefaultElementSpeed,
        .emissive = spec.emissive,
    };
}

constexpr ElementalVisualSignature kNeutralSignature = MakeSignature({
    ElementKind::Neutral,
    0.0f,
    ParticleKind::HolyMote,
    ParticleKind::LightBeam,
    LightImpulsePreset::Holy,
    {0xFFF4C8u, 0x8CE8FFu},
});

struct ElementMaskRule {
    u16 mask;
    ElementKind kind;
};

constexpr std::array<ElementMaskRule, 7u> kElementMaskRules = {{
    {kElementBitFire, ElementKind::Fire},
    {kElementBitIce, ElementKind::Ice},
    {kElementBitThunder, ElementKind::Thunder},
    {kElementBitWind, ElementKind::Wind},
    {kElementBitHoly, ElementKind::Holy},
    {kElementBitEarth, ElementKind::Earth},
    {kElementBitArcane, ElementKind::Arcane},
}};

constexpr std::array<ElementalVisualSignature, 8u> kElementSignatures = {{
    kNeutralSignature,
    MakeSignature({ElementKind::Fire,
                   1.0f,
                   ParticleKind::FlameCinder,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Fire,
                   {0xFFE07Au, 0xE83C18u},
                   -0.28f}),
    MakeSignature({ElementKind::Ice,
                   2.0f,
                   ParticleKind::IceShard,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Ice,
                   {0xDCF8FFu, 0x389CF0u},
                   0.42f}),
    MakeSignature({ElementKind::Thunder,
                   3.0f,
                   ParticleKind::ArcaneSpark,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Thunder,
                   {0xFFF2A8u, 0x4C8AFFu},
                   0.04f}),
    MakeSignature({ElementKind::Wind,
                   4.0f,
                   ParticleKind::LeafPetal,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Wind,
                   {0xCEFFB8u, 0x58C088u},
                   -0.12f,
                   0.80f}),
    MakeSignature({ElementKind::Holy,
                   6.0f,
                   ParticleKind::HolyMote,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Holy,
                   {0xFFF8D0u, 0x7CF4B8u},
                   -0.22f}),
    MakeSignature({ElementKind::Earth,
                   5.0f,
                   ParticleKind::DesertSand,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Earth,
                   {0xECC47Cu, 0x9C6834u},
                   0.46f,
                   0.78f}),
    MakeSignature({ElementKind::Arcane,
                   3.0f,
                   ParticleKind::CrystalSparkle,
                   ParticleKind::StarGlimmer,
                   LightImpulsePreset::Arcane,
                   {0xDCB8FFu, 0x6268E8u},
                   -0.14f}),
}};

constexpr PigmentPair kWardPigment{0x8CE4FFu, 0x5C98E8u};
constexpr PigmentPair kStanceFocusPigment{0x7CEBFFu, 0x6280E8u};
constexpr PigmentPair kStanceDefaultPigment{0xFFE694u, 0xF08C34u};
constexpr PigmentPair kPoisonPigment{kOkabePoisonRgb, kOkabePoisonEndRgb};
constexpr PigmentPair kCursePigment{0x9480B8u, 0x463864u};

[[nodiscard]] ActorAuraSignature MakeAura(AuraTier tier, f32 shader_kind, f32 beam_strength,
                                          PigmentPair pigment) noexcept {
    return ActorAuraSignature{
        .tier = tier,
        .priority = static_cast<i32>(tier),
        .shader_kind = shader_kind,
        .beam_strength = beam_strength,
        .pigment = pigment,
        .active = true,
    };
}

constexpr std::array<u32, 10u> kImpulsePresetRgbTable = {
    0u,        // Custom (uses custom_rgb)
    0xFF8C3Au, // Fire
    0x7AD8FFu, // Ice
    0xFFE878u, // Thunder
    0x98F0B4u, // Wind
    0xFFF4C8u, // Holy
    0xD8A85Cu, // Earth
    0xC498FFu, // Arcane
    0xFFD888u, // Transform
    0x8CF4C8u, // Heal
};

constexpr i32 kAuraActiveScoreBonus = 10000;
constexpr i32 kAuraTargetScoreBonus = 5000;
constexpr i32 kAuraPriorityScoreWeight = 10;

struct RankedAuraCandidate {
    CombatAuraCandidate candidate{};
    i32 score = 0;
};

[[nodiscard]] i32 ScoreCombatAura(const CombatAuraCandidate& cand) noexcept {
    const i32 active_bonus = cand.is_active ? kAuraActiveScoreBonus : 0;
    const i32 target_bonus = cand.is_target ? kAuraTargetScoreBonus : 0;
    return active_bonus + target_bonus + (cand.sig.priority * kAuraPriorityScoreWeight);
}

[[nodiscard]] bool IsBetterAura(const RankedAuraCandidate& a, const RankedAuraCandidate& b) noexcept {
    if (a.score != b.score) return a.score > b.score;
    return a.candidate.actor_index < b.candidate.actor_index;
}

void PartitionAndRankAuras(Span<const CombatAuraCandidate> candidates, std::vector<RankedAuraCandidate>& party,
                           std::vector<RankedAuraCandidate>& enemy) {
    party.clear();
    enemy.clear();
    party.reserve(candidates.size());
    enemy.reserve(candidates.size());
    for (const CombatAuraCandidate& cand : candidates) {
        if (!cand.alive || !cand.visible || cand.map_view || !cand.sig.active) continue;
        const RankedAuraCandidate ranked{cand, ScoreCombatAura(cand)};
        if (cand.team == 0u) {
            party.push_back(ranked);
        } else {
            enemy.push_back(ranked);
        }
    }
    std::ranges::sort(party, IsBetterAura);
    std::ranges::sort(enemy, IsBetterAura);
}

} // namespace

namespace vfx {

u32 ImpulsePresetRgb(LightImpulsePreset preset, u32 custom_rgb) noexcept {
    const usize idx = core::ToIndex(preset);
    if (idx == 0u || idx >= kImpulsePresetRgbTable.size()) {
        return custom_rgb & kRgbMask;
    }
    return kImpulsePresetRgbTable[idx];
}

Vec3 Rgb24ToLinearVec3(u32 rgb) noexcept {
    const Vec3 srgb = UnpackRgb24(rgb);
    return Vec3{core::SrgbToLinear(srgb.x), core::SrgbToLinear(srgb.y), core::SrgbToLinear(srgb.z)};
}

} // namespace vfx

PigmentPair ResolveTransformPigment(u8 form_index) noexcept {
    constexpr std::array<PigmentPair, kTransformPaletteCount> kPalette = {{
        {0xDCEEFFu, 0x7AA6E8u}, {0xFFD488u, 0xD8682Cu}, {0xE0F2FFu, 0x6C9CE8u}, {0xE8C884u, 0x9E6E38u},
        {0xFFF4C8u, 0x7AE4FFu}, {0xFFD474u, 0x58B8FFu}, {0xFFE07Au, 0xE83818u}, {0xFFAE70u, 0x984830u},
        {0xFF8450u, 0xC82028u}, {0xFFDCA0u, 0xE07834u}, {0x9EF2E0u, 0x6C98FFu}, {0xA68CE8u, 0x42306Cu},
        {0xBEE8FFu, 0x5C8CE0u}, {0xEAD294u, 0x9A723Cu}, {0xB8F6B4u, 0x5AC890u}, {0xB8F0FFu, 0x7098F0u},
        {0xC4E8FFu, 0x7C88F0u}, {0xFFD088u, 0xD06034u}, {0xFFE098u, 0xC84E28u}, {0xB8ECFFu, 0x5E7EE8u},
        {0xE2C4FFu, 0x6280E8u}, {0xC8FFE0u, 0x5AC89Au}, {0xD8FFBAu, 0x64C87Au}, {0xD8F4FFu, 0x5098E0u},
        {0xE0EEFFu, 0x86A4D8u}, {0xFF9A40u, 0xC83A20u},
    }};
    return form_index < kPalette.size() ? kPalette[form_index] : kPalette[0];
}

PigmentPair ResolveStatBuffPigment(u8 stat_index) noexcept {
    constexpr std::array<PigmentPair, kStatBuffPaletteCount> kPalette = {{
        {0xFFB068u, 0xDC4C28u},
        {0xEAD288u, 0xA48844u},
        {0x9EF6C8u, 0x4CC89Eu},
        {0x96DCFFu, 0x6280E8u},
    }};
    return stat_index < kPalette.size() ? kPalette[stat_index] : kPalette[0];
}

ElementalVisualSignature ResolveElementalSignature(ElementKind element) noexcept {
    const usize idx = core::ToIndex(element);
    return idx < kElementSignatures.size() ? kElementSignatures[idx] : kNeutralSignature;
}

ElementalVisualSignature ResolveElementalSignature(u16 element_mask) noexcept {
    for (const ElementMaskRule& rule : kElementMaskRules) {
        if ((element_mask & rule.mask) != 0u) return ResolveElementalSignature(rule.kind);
    }
    return kNeutralSignature;
}

ActorAuraSignature ResolveActorAuraSignature(const ActorAuraInput& actor) noexcept {
    constexpr f32 kTransformAuraIntensity = 3.0f;
    constexpr f32 kStanceAuraIntensity = 1.5f;
    constexpr f32 kStanceUnfocusedBeamStrength = 0.72f;
    if ((actor.aura_flags & kAuraFlagActive) == 0u) return {};
    if ((actor.aura_flags & kAuraFlagTransform) != 0u) {
        return MakeAura(AuraTier::Transform, kTransformAuraIntensity, 1.0f,
                        ResolveTransformPigment(actor.form_or_stat_hint));
    }
    if ((actor.aura_flags & kAuraFlagWard) != 0u) {
        return MakeAura(AuraTier::Ward, 2.0f, 1.0f, kWardPigment);
    }
    if ((actor.aura_flags & kAuraFlagStance) != 0u) {
        const bool focus_palette = actor.stance_focused || actor.form_or_stat_hint >= 10u;
        return MakeAura(AuraTier::Stance, kStanceAuraIntensity,
                        actor.stance_focused ? 1.0f : kStanceUnfocusedBeamStrength,
                        focus_palette ? kStanceFocusPigment : kStanceDefaultPigment);
    }
    if ((actor.aura_flags & kAuraFlagStatBuff) != 0u) {
        return MakeAura(AuraTier::StatBuff, 1.0f, kDefaultAuraBeamStrength,
                        ResolveStatBuffPigment(actor.form_or_stat_hint));
    }
    if ((actor.aura_flags & kAuraFlagPoisoned) != 0u) {
        return MakeAura(AuraTier::Ailment, 1.0f, 0.0f, kPoisonPigment);
    }
    if ((actor.aura_flags & kAuraFlagCurse) != 0u) {
        return MakeAura(AuraTier::Ailment, 1.0f, 0.0f, kCursePigment);
    }
    return {};
}

usize SelectTopCombatAuras(Span<const CombatAuraCandidate> candidates,
                           MutSpan<CombatAuraCandidate> out_slots) noexcept {
    const usize limit = out_slots.size();
    if (limit == 0u || candidates.empty()) return 0u;

    try {
        std::vector<RankedAuraCandidate> party;
        std::vector<RankedAuraCandidate> enemy;
        PartitionAndRankAuras(candidates, party, enemy);

        const usize per_side_primary = (limit + 1u) / 2u;
        usize written = 0u;
        const usize party_primary = std::min({party.size(), per_side_primary, limit - written});
        for (usize i = 0u; i < party_primary; ++i) {
            out_slots[written++] = party[i].candidate;
        }
        const usize enemy_primary = std::min({enemy.size(), limit - per_side_primary, limit - written});
        for (usize i = 0u; i < enemy_primary; ++i) {
            out_slots[written++] = enemy[i].candidate;
        }
        for (usize i = party_primary; i < party.size() && written < limit; ++i) {
            out_slots[written++] = party[i].candidate;
        }
        for (usize i = enemy_primary; i < enemy.size() && written < limit; ++i) {
            out_slots[written++] = enemy[i].candidate;
        }
        return written;
    } catch (...) {
        return 0u;
    }
}

std::vector<CombatAuraCandidate> SelectRankedCombatAuras(Span<const CombatAuraCandidate> candidates) {
    std::vector<CombatAuraCandidate> out(candidates.size());
    const usize written = SelectTopCombatAuras(candidates, MutSpan<CombatAuraCandidate>{out});
    out.resize(written);
    return out;
}

} // namespace client
