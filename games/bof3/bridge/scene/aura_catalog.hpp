#pragma once

// Pure-data BOF3 tailored aura catalog: character, Dragon Gene/form, boss, status,
// and 8 animation-phase photometric budgets producing the exact 288-byte EngineAuraSample POD.
// Strictly game-owned data: zero engine/client headers or renderer dependencies.

#include <bof3/view/spell_visuals.hpp>
#include <engine/core/color.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <contract/game_module.hpp>
#include <cstddef>
#include <numbers>
#include <utility>

namespace bof3::bridge {

using AuraSample = ::EngineAuraSample;
using AuraLayerSample = ::EngineAuraLayerSample;
using ::core::f32;
using ::core::i8;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kTailoredAuraAbiVersion = contract::kContractABIVersion;
static_assert(sizeof(AuraSample) == 288u);
static_assert(offsetof(AuraSample, pose) == 32u);
static_assert(offsetof(AuraSample, guard) == 48u);
static_assert(offsetof(AuraSample, limits) == 80u);
static_assert(offsetof(AuraSample, layer) == 96u);
static_assert(sizeof(AuraSample::layer) == 192u);
inline constexpr f32 kSecondaryBudgetShareMax = 0.25f;
enum class Bof3AuraMotif : u8 {
    None = 0u,
    Strand = 1u,
    BrokenFacet = 2u,
    Fork = 3u,
    Bead = 4u,
    Feather = 5u,
    ForgedBevel = 6u,
    Fold = 7u,
    Ripple = 8u,
};

enum class Bof3AuraAnimPhase : u8 {
    Idle = 0u,
    Anticipation = 1u,
    Channel = 2u,
    ReleaseTransform = 3u,
    AttackAbility = 4u,
    GuardParryBlock = 5u,
    HitReaction = 6u,
    SettleDissipation = 7u,
    Count = 8u,
};

enum class Bof3AuraArchetype : u8 {
    Generic = 0u,
    RyuYoung = 1u,
    RyuAdult = 2u,
    NinaYoung = 3u,
    NinaAdult = 4u,
    Garr = 5u,
    Teepo = 6u,
    Rei = 7u,
    Weretiger = 8u,
    Momo = 9u,
    Peco = 10u,
    DragonWhelp = 11u,
    DragonBase = 12u,
    DragonWarrior = 13u,
    DragonTrueKaiser = 14u,
    DragonBerserkKaiser = 15u,
    DragonFailureKaiser = 16u,
    DragonBehemoth = 17u,
    DragonPygmy = 18u,
    DragonTiamat = 19u,
    DragonMyrmidon = 20u,
    DragonTrygon = 21u,
    DragonWildfire = 22u,
    DragonMammoth = 23u,
    DragonHybrid = 24u,
    DragonZombie = 25u,
    BossMyria = 26u,
    BossGazer = 27u,
    BossAngler = 28u,
    BossNue = 29u,
    BossElder = 30u,
    BossGaist = 31u,
    Count = 32u,
};

enum class Bof3GeneModifier : u8 {
    None = 0u,
    Shadow = 1u,
    Force = 2u,
    Radiance = 3u,
};

enum class Bof3AuraState : u8 {
    None = 0u,
    Transform = 1u,
    Barrier = 2u,
    Shield = 3u,
    Focus = 4u,
    Examine = 5u,
    Learn = 6u,
    OffenseUp = 7u,
    DefenseUp = 8u,
    SpeedUp = 9u,
    MindUp = 10u,
    Regen = 11u,
    Paralysis = 12u,
    Poison = 13u,
    Curse = 14u,
    StatDown = 15u,
    HolyVuln = 16u,
    FireVuln = 17u,
    Sleep = 18u,
    Confusion = 19u,
    Berserk = 20u,
    Blind = 21u,
    Silence = 22u,
    Petrified = 23u,
    Egg = 24u,
    Count = 25u,
};

struct AuraPhaseBudget {
    f32 dy_p95 = 0.0f;
    f32 dy_max = 0.0f;
    f32 alpha_max = 0.0f;
    f32 dc_max = 0.0f;
    f32 travel_px_per_sec = 0.0f;
    f32 occupied_band_max = 0.0f;
    f32 bounce_max = 0.0f;
    u16 nominal_ms = 0u;
};

using SocketPoint = std::array<f32, 2u>;
using SocketGuard = std::array<f32, 4u>;

struct ArchetypeSocketProfile {
    SocketPoint seg_start{};  // logical px relative to projected support
    SocketPoint seg_end{};    // logical px relative to projected support
    SocketPoint normal{};     // outward unit normal
    SocketGuard guard_face{}; // min_x, min_y, max_x, max_y (protected face/head)
    SocketGuard guard_gap{};  // min_x, min_y, max_x, max_y (protected joint/wing gap)
    f32 centre_h = 0.50f;
    f32 half_h = 0.22f;
    f32 reach_px = 5.0f;
    f32 half_width = 0.72f;
    f32 bend_px = 0.35f;
    f32 bounce_share = 0.04f;
    f32 signature_peak = 0.035f;
    u32 signature_rgb24 = 0xF0D88Cu;
    u32 trim_rgb24 = 0u;
    f32 trim_mix = 0.0f;
    Bof3AuraMotif gesture_motif = Bof3AuraMotif::Fold;
    i8 side_rule = 1; // -1 rear, 0 unrestrained, +1 forward
};

struct StateGestureProfile {
    Bof3AuraMotif motif = Bof3AuraMotif::None;
    u32 rgb24 = 0u;
    u32 trim_rgb24 = 0u;
    f32 peak = 0.0f;
    f32 reach_px = 4.5f;
    f32 centre_h = 0.50f;
    f32 half_h = 0.20f;
    f32 bend_px = 0.30f;       // Reverse bend splits the facet and ripple into two arms.
    f32 cycles_per_16s = 4.0f; // negative reverses travel direction
    f32 trim_mix = 0.0f;
    i8 side_rule = 0;
};

// Normative 8 animation-phase ceilings (Rec.709 dY p95/max, alpha max, OKLab dC max).
inline constexpr std::array<AuraPhaseBudget, static_cast<usize>(Bof3AuraAnimPhase::Count)> kAuraPhaseBudgets{{
    {0.011f, 0.020f, 0.10f, 0.035f, 2.0f, 0.15f, 0.004f, 4000u}, // Idle
    {0.016f, 0.030f, 0.15f, 0.045f, 22.0f, 0.22f, 0.006f, 180u}, // Anticipation
    {0.020f, 0.040f, 0.18f, 0.055f, 16.0f, 0.25f, 0.008f, 360u}, // Channel
    {0.038f, 0.075f, 0.26f, 0.080f, 52.0f, 0.40f, 0.012f, 150u}, // ReleaseTransform
    {0.030f, 0.060f, 0.22f, 0.065f, 48.0f, 0.32f, 0.010f, 120u}, // AttackAbility
    {0.025f, 0.050f, 0.20f, 0.060f, 28.0f, 0.28f, 0.008f, 120u}, // GuardParryBlock
    {0.021f, 0.044f, 0.16f, 0.050f, 30.0f, 0.24f, 0.006f, 67u},  // HitReaction
    {0.010f, 0.018f, 0.08f, 0.030f, 8.0f, 0.15f, 0.004f, 280u},  // SettleDissipation
}};

inline constexpr std::array<ArchetypeSocketProfile, static_cast<usize>(Bof3AuraArchetype::Count)>
    kArchetypeSocketProfiles{{
        // Generic fallback
        ArchetypeSocketProfile(SocketPoint{3.0f, -18.0f}, SocketPoint{5.0f, -8.0f}, SocketPoint{0.98f, -0.20f},
                               SocketGuard{-5.0f, -26.0f, 5.0f, -18.0f}, SocketGuard{0, 0, 0, 0}, 0.50f, 0.22f, 4.5f,
                               0.70f, 0.30f, 0.03f, 0.028f, 0xDCEEFFu, 0u, 0.0f, Bof3AuraMotif::Strand, 0),
        // RyuYoung: broken stroke over outside wrist, Focus into sword lift
        ArchetypeSocketProfile(SocketPoint{4.0f, -14.0f}, SocketPoint{8.0f, -20.0f}, SocketPoint{0.83f, -0.55f},
                               SocketGuard{-5.0f, -26.0f, 5.0f, -17.0f}, SocketGuard{-3.0f, -16.0f, 2.0f, -12.0f},
                               0.54f, 0.20f, 5.0f, 0.68f, 0.28f, 0.04f, 0.036f, 0xE9B768u, 0xFFF2C8u, 0.35f,
                               Bof3AuraMotif::Fold, 1),
        // RyuAdult: low diagonal at sword guard, Accession / Restore Form
        ArchetypeSocketProfile(SocketPoint{4.0f, -16.0f}, SocketPoint{10.0f, -25.0f}, SocketPoint{0.83f, -0.55f},
                               SocketGuard{-5.0f, -31.0f, 5.0f, -22.0f}, SocketGuard{-2.0f, -20.0f, 3.0f, -15.0f},
                               0.62f, 0.24f, 6.5f, 0.72f, 0.34f, 0.05f, 0.052f, 0xF0D88Cu, 0xFFF8DCu, 0.45f,
                               Bof3AuraMotif::Fold, 1),
        // NinaYoung: soft down-feather at outer wing hinge
        ArchetypeSocketProfile(SocketPoint{-5.0f, -17.0f}, SocketPoint{-9.0f, -22.0f}, SocketPoint{-0.78f, -0.62f},
                               SocketGuard{-4.0f, -26.0f, 4.0f, -18.0f}, SocketGuard{-4.0f, -20.0f, 1.0f, -14.0f},
                               0.58f, 0.22f, 5.0f, 0.64f, 0.38f, 0.03f, 0.030f, 0x86C9EBu, 0x95D6BCu, 0.30f,
                               Bof3AuraMotif::Feather, -1),
        // NinaAdult: narrow tapered segments on separated outer primaries
        ArchetypeSocketProfile(SocketPoint{-6.0f, -20.0f}, SocketPoint{-12.0f, -29.0f}, SocketPoint{-0.83f, -0.55f},
                               SocketGuard{-5.0f, -31.0f, 5.0f, -22.0f}, SocketGuard{-5.0f, -24.0f, 2.0f, -15.0f},
                               0.66f, 0.24f, 6.0f, 0.66f, 0.42f, 0.04f, 0.033f, 0x86C9EBu, 0x95D6BCu, 0.35f,
                               Bof3AuraMotif::Feather, -1),
        // Garr: forward bracer bevel & weapon-side apex (Kyrie 105)
        ArchetypeSocketProfile(SocketPoint{6.0f, -22.0f}, SocketPoint{11.0f, -32.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-6.0f, -38.0f, 6.0f, -28.0f}, SocketGuard{-2.0f, -26.0f, 4.0f, -20.0f},
                               0.68f, 0.26f, 7.5f, 0.78f, 0.56f, 0.05f, 0.041f, 0xDEA46Au, 0xF0DCB4u, 0.50f,
                               Bof3AuraMotif::ForgedBevel, 1),
        // Teepo: inward curl at free hand
        ArchetypeSocketProfile(SocketPoint{3.0f, -13.0f}, SocketPoint{7.0f, -19.0f}, SocketPoint{0.83f, -0.55f},
                               SocketGuard{-4.0f, -25.0f, 4.0f, -17.0f}, SocketGuard{0, 0, 0, 0}, 0.52f, 0.20f, 5.0f,
                               0.66f, 0.44f, 0.03f, 0.031f, 0xB190D0u, 0xE2C4FFu, 0.30f, Bof3AuraMotif::Fold, 1),
        // Rei: trailing forearm and tail tip
        ArchetypeSocketProfile(SocketPoint{-4.0f, -14.0f}, SocketPoint{-9.0f, -21.0f}, SocketPoint{-0.81f, -0.58f},
                               SocketGuard{-5.0f, -29.0f, 5.0f, -21.0f}, SocketGuard{-3.0f, -14.0f, 3.0f, -8.0f}, 0.56f,
                               0.22f, 5.5f, 0.65f, 0.32f, 0.04f, 0.036f, 0xD3AD74u, 0xFFF0C4u, 0.35f,
                               Bof3AuraMotif::Ripple, -1),
        // Weretiger: discontinuous fur tips on hunched spine, spring reversal
        ArchetypeSocketProfile(SocketPoint{-5.0f, -18.0f}, SocketPoint{-10.0f, -27.0f}, SocketPoint{-0.87f, -0.49f},
                               SocketGuard{-5.0f, -29.0f, 6.0f, -20.0f}, SocketGuard{-2.0f, -17.0f, 4.0f, -11.0f},
                               0.62f, 0.25f, 6.5f, 0.72f, 0.48f, 0.05f, 0.042f, 0xD3AD74u, 0xFFE4A0u, 0.40f,
                               Bof3AuraMotif::Fork, -1),
        // Momo: squared reflection on cannon breech
        ArchetypeSocketProfile(SocketPoint{5.0f, -16.0f}, SocketPoint{11.0f, -18.0f}, SocketPoint{0.32f, -0.95f},
                               SocketGuard{-5.0f, -30.0f, 4.0f, -22.0f}, SocketGuard{-1.0f, -19.0f, 4.0f, -14.0f},
                               0.58f, 0.18f, 5.5f, 0.74f, 0.22f, 0.04f, 0.034f, 0x70B7DAu, 0xCBEFFFu, 0.40f,
                               Bof3AuraMotif::BrokenFacet, 1),
        // Peco: narrow reflection under one leaf (Regen bead)
        ArchetypeSocketProfile(SocketPoint{2.0f, -11.0f}, SocketPoint{6.0f, -16.0f}, SocketPoint{0.78f, -0.62f},
                               SocketGuard{-4.0f, -13.0f, 4.0f, -6.0f}, SocketGuard{0, 0, 0, 0}, 0.64f, 0.20f, 4.0f,
                               0.64f, 0.26f, 0.03f, 0.026f, 0x71BE98u, 0xB8FFE0u, 0.35f, Bof3AuraMotif::Bead, 1),
        // DragonWhelp: dorsal comb rocking toward jaw, breath ripples
        ArchetypeSocketProfile(SocketPoint{4.0f, -12.0f}, SocketPoint{9.0f, -21.0f}, SocketPoint{0.87f, -0.49f},
                               SocketGuard{-5.0f, -23.0f, 5.0f, -16.0f}, SocketGuard{-3.0f, -9.0f, 3.0f, -2.0f}, 0.58f,
                               0.24f, 6.0f, 0.70f, 0.40f, 0.05f, 0.044f, 0xEDAC66u, 0xFFE6A8u, 0.45f,
                               Bof3AuraMotif::Ripple, 1),
        // DragonBase: spine plates gathering tail to neck
        ArchetypeSocketProfile(SocketPoint{6.0f, -24.0f}, SocketPoint{13.0f, -38.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-7.0f, -40.0f, 7.0f, -30.0f}, SocketGuard{-4.0f, -24.0f, 4.0f, -16.0f},
                               0.64f, 0.28f, 8.0f, 0.76f, 0.44f, 0.05f, 0.048f, 0xE8C884u, 0xFFF2C8u, 0.40f,
                               Bof3AuraMotif::Feather, 1),
        // DragonWarrior: angular forearm dashes breaking along swing
        ArchetypeSocketProfile(SocketPoint{6.0f, -22.0f}, SocketPoint{12.0f, -34.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-6.0f, -38.0f, 6.0f, -28.0f}, SocketGuard{-3.0f, -22.0f, 3.0f, -14.0f},
                               0.64f, 0.24f, 7.5f, 0.78f, 0.36f, 0.05f, 0.050f, 0xFFD474u, 0xFFF6D0u, 0.45f,
                               Bof3AuraMotif::ForgedBevel, 1),
        // DragonTrueKaiser: ivory-gold facets on horn & leading wing
        ArchetypeSocketProfile(SocketPoint{7.0f, -26.0f}, SocketPoint{15.0f, -42.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-7.0f, -44.0f, 7.0f, -34.0f}, SocketGuard{-4.0f, -28.0f, 4.0f, -18.0f},
                               0.72f, 0.28f, 8.5f, 0.76f, 0.46f, 0.06f, 0.055f, 0xF0D982u, 0xFFFCE0u, 0.55f,
                               Bof3AuraMotif::BrokenFacet, 1),
        // DragonBerserkKaiser: broken cadence at shoulders
        ArchetypeSocketProfile(SocketPoint{7.0f, -24.0f}, SocketPoint{14.0f, -39.0f}, SocketPoint{0.91f, -0.41f},
                               SocketGuard{-7.0f, -44.0f, 7.0f, -34.0f}, SocketGuard{-4.0f, -26.0f, 4.0f, -16.0f},
                               0.68f, 0.26f, 8.5f, 0.80f, 0.52f, 0.06f, 0.054f, 0xFF9A58u, 0xFFE2A4u, 0.45f,
                               Bof3AuraMotif::Fork, 1),
        // DragonFailureKaiser: single restrained horn crest
        ArchetypeSocketProfile(SocketPoint{6.0f, -24.0f}, SocketPoint{11.0f, -35.0f}, SocketPoint{0.91f, -0.41f},
                               SocketGuard{-7.0f, -42.0f, 7.0f, -32.0f}, SocketGuard{0, 0, 0, 0}, 0.66f, 0.22f, 6.5f,
                               0.68f, 0.34f, 0.04f, 0.038f, 0xE6D298u, 0u, 0.0f, Bof3AuraMotif::BrokenFacet, 1),
        // DragonBehemoth: slow pressure wave under shoulder armor
        ArchetypeSocketProfile(SocketPoint{8.0f, -18.0f}, SocketPoint{14.0f, -28.0f}, SocketPoint{0.86f, -0.51f},
                               SocketGuard{-8.0f, -34.0f, 8.0f, -24.0f}, SocketGuard{-4.0f, -14.0f, 4.0f, -6.0f}, 0.52f,
                               0.26f, 8.0f, 0.84f, 0.28f, 0.06f, 0.046f, 0xEAD294u, 0xFFF0C4u, 0.35f,
                               Bof3AuraMotif::Ripple, 1),
        // DragonPygmy: 2-pixel ear/tip tick, strictly reduced reach 2.5px
        ArchetypeSocketProfile(SocketPoint{2.0f, -10.0f}, SocketPoint{4.0f, -13.0f}, SocketPoint{0.83f, -0.55f},
                               SocketGuard{-3.0f, -14.0f, 3.0f, -9.0f}, SocketGuard{0, 0, 0, 0}, 0.65f, 0.18f, 2.5f,
                               0.55f, 0.18f, 0.02f, 0.024f, 0xD8FFBAu, 0u, 0.0f, Bof3AuraMotif::Bead, 1),
        // DragonTiamat: staggered segmented currents along active neck
        ArchetypeSocketProfile(SocketPoint{7.0f, -24.0f}, SocketPoint{14.0f, -40.0f}, SocketPoint{0.92f, -0.39f},
                               SocketGuard{-7.0f, -42.0f, 7.0f, -32.0f}, SocketGuard{-5.0f, -26.0f, 5.0f, -18.0f},
                               0.68f, 0.26f, 8.0f, 0.74f, 0.50f, 0.05f, 0.048f, 0xA68CE8u, 0xE2C4FFu, 0.45f,
                               Bof3AuraMotif::Strand, 1),
        // DragonMyrmidon: angular cut across plate joint
        ArchetypeSocketProfile(SocketPoint{6.0f, -22.0f}, SocketPoint{13.0f, -35.0f}, SocketPoint{0.88f, -0.47f},
                               SocketGuard{-6.0f, -38.0f, 6.0f, -28.0f}, SocketGuard{-3.0f, -22.0f, 3.0f, -14.0f},
                               0.64f, 0.24f, 7.5f, 0.76f, 0.34f, 0.05f, 0.050f, 0xFFAE70u, 0xFFE6B0u, 0.45f,
                               Bof3AuraMotif::ForgedBevel, 1),
        // DragonTrygon: tri-element accent across sockets
        ArchetypeSocketProfile(SocketPoint{7.0f, -24.0f}, SocketPoint{14.0f, -38.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-7.0f, -42.0f, 7.0f, -32.0f}, SocketGuard{-4.0f, -25.0f, 4.0f, -16.0f},
                               0.66f, 0.26f, 8.0f, 0.74f, 0.44f, 0.05f, 0.048f, 0xBEE8FFu, 0xFFD488u, 0.45f,
                               Bof3AuraMotif::Fork, 1),
        // DragonWildfire: curling ember backward against travel
        ArchetypeSocketProfile(SocketPoint{-6.0f, -22.0f}, SocketPoint{-13.0f, -36.0f}, SocketPoint{-0.89f, -0.45f},
                               SocketGuard{-7.0f, -40.0f, 7.0f, -30.0f}, SocketGuard{0, 0, 0, 0}, 0.62f, 0.26f, 7.5f,
                               0.74f, 0.52f, 0.05f, 0.046f, 0xFF8450u, 0xFFE07Au, 0.45f, Bof3AuraMotif::Strand, -1),
        // DragonMammoth: long downstroke along load-bearing flank
        ArchetypeSocketProfile(SocketPoint{8.0f, -28.0f}, SocketPoint{12.0f, -14.0f}, SocketPoint{0.96f, 0.27f},
                               SocketGuard{-8.0f, -38.0f, 8.0f, -28.0f}, SocketGuard{-4.0f, -16.0f, 4.0f, -6.0f}, 0.50f,
                               0.28f, 8.0f, 0.82f, 0.30f, 0.06f, 0.046f, 0xEAD294u, 0u, 0.0f,
                               Bof3AuraMotif::ForgedBevel, 1),
        // DragonHybrid: Fusion contributor cadence retargeted
        ArchetypeSocketProfile(SocketPoint{6.0f, -22.0f}, SocketPoint{12.0f, -34.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-6.0f, -38.0f, 6.0f, -28.0f}, SocketGuard{-3.0f, -22.0f, 3.0f, -14.0f},
                               0.62f, 0.24f, 7.0f, 0.72f, 0.40f, 0.05f, 0.045f, 0x9EF2E0u, 0xE2C4FFu, 0.40f,
                               Bof3AuraMotif::Feather, 1),
        // DragonZombie: interrupted ash threads descending along ribs (no living gold)
        ArchetypeSocketProfile(SocketPoint{6.0f, -30.0f}, SocketPoint{9.0f, -16.0f}, SocketPoint{0.98f, 0.21f},
                               SocketGuard{-7.0f, -38.0f, 7.0f, -28.0f}, SocketGuard{0, 0, 0, 0}, 0.54f, 0.26f, 6.0f,
                               0.66f, 0.42f, 0.02f, 0.025f, 0xB5A3C6u, 0u, 0.0f, Bof3AuraMotif::Strand, 1),
        // BossMyria (55/198): two opposing feather strokes along upper wings
        ArchetypeSocketProfile(SocketPoint{-12.0f, -36.0f}, SocketPoint{-20.0f, -48.0f}, SocketPoint{-0.83f, -0.55f},
                               SocketGuard{-8.0f, -52.0f, 8.0f, -38.0f}, SocketGuard{-7.0f, -36.0f, 7.0f, -24.0f},
                               0.74f, 0.24f, 7.5f, 0.68f, 0.40f, 0.03f, 0.033f, 0xC6ABDFu, 0xEFE0FFu, 0.35f,
                               Bof3AuraMotif::Feather, -1),
        // BossGazer (28/77): inward fold outside eye casing before Eye Beam 150
        ArchetypeSocketProfile(SocketPoint{8.0f, -24.0f}, SocketPoint{12.0f, -32.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-7.0f, -34.0f, 7.0f, -20.0f}, SocketGuard{0, 0, 0, 0}, 0.64f, 0.18f, 6.0f,
                               0.72f, 0.32f, 0.04f, 0.043f, 0xDA915Bu, 0xFFE0B4u, 0.40f, Bof3AuraMotif::Fold, 1),
        // BossAngler (36/75): pearl facet on raised lure bending toward jaw
        ArchetypeSocketProfile(SocketPoint{7.0f, -28.0f}, SocketPoint{13.0f, -36.0f}, SocketPoint{0.80f, -0.60f},
                               SocketGuard{-7.0f, -26.0f, 7.0f, -14.0f}, SocketGuard{0, 0, 0, 0}, 0.74f, 0.20f, 6.0f,
                               0.68f, 0.36f, 0.02f, 0.032f, 0x8FCED1u, 0xD8F8FAu, 0.35f, Bof3AuraMotif::BrokenFacet, 1),
        // BossNue (2/23): supporting shoulder weight shift before Stomp 001
        ArchetypeSocketProfile(SocketPoint{7.0f, -16.0f}, SocketPoint{12.0f, -26.0f}, SocketPoint{0.89f, -0.45f},
                               SocketGuard{-7.0f, -30.0f, 7.0f, -20.0f}, SocketGuard{0, 0, 0, 0}, 0.52f, 0.24f, 6.5f,
                               0.76f, 0.32f, 0.05f, 0.036f, 0xD8A86Cu, 0u, 0.0f, Bof3AuraMotif::Ripple, 1),
        // BossElder (37/144): crest facet rolling outward on inhalation
        ArchetypeSocketProfile(SocketPoint{8.0f, -32.0f}, SocketPoint{15.0f, -44.0f}, SocketPoint{0.86f, -0.51f},
                               SocketGuard{-8.0f, -44.0f, 8.0f, -30.0f}, SocketGuard{-5.0f, -28.0f, 5.0f, -16.0f},
                               0.74f, 0.22f, 6.5f, 0.68f, 0.36f, 0.03f, 0.035f, 0xE6D8B8u, 0u, 0.0f,
                               Bof3AuraMotif::BrokenFacet, 1),
        // BossGaist: forged ember seams along opened wing upper edge
        ArchetypeSocketProfile(SocketPoint{-8.0f, -26.0f}, SocketPoint{-16.0f, -38.0f}, SocketPoint{-0.83f, -0.55f},
                               SocketGuard{-6.0f, -38.0f, 6.0f, -28.0f}, SocketGuard{-5.0f, -26.0f, 5.0f, -16.0f},
                               0.70f, 0.24f, 7.0f, 0.74f, 0.42f, 0.04f, 0.038f, 0xD28755u, 0xFFCE94u, 0.40f,
                               Bof3AuraMotif::ForgedBevel, -1),
    }};

// Semantic state table: distinct motion verbs and palettes (StatDown != HolyVuln, Poison != Regen).
inline constexpr std::array<StateGestureProfile, static_cast<usize>(Bof3AuraState::Count)> kStateGestureProfiles{{
    // None (silent)
    {Bof3AuraMotif::None, 0x000000u, 0u, 0.0f, 4.0f, 0.50f, 0.20f, 0.0f, 0.0f, 0.0f, 0},
    // Transform
    {Bof3AuraMotif::BrokenFacet, 0xF0D982u, 0xFFFCE0u, 0.048f, 7.5f, 0.66f, 0.26f, 0.42f, 5.0f, 0.40f, 1},
    // Barrier: ice #8CE4FF, travelling facet doubling back over guarding side
    {Bof3AuraMotif::BrokenFacet, 0x8CE4FFu, 0xD8F8FFu, 0.022f, 5.0f, 0.64f, 0.22f, 0.36f, 4.0f, 0.25f, 1},
    // Shield: cool steel #87B6CF, overlapping defending shingle facets
    {Bof3AuraMotif::BrokenFacet, 0x87B6CFu, 0xC8E2F0u, 0.020f, 4.5f, 0.56f, 0.20f, 0.26f, 3.0f, 0.20f, 1},
    // Focus: gold #E8CE72, inward draw and rising harmonic wisp
    {Bof3AuraMotif::Strand, 0xE8CE72u, 0xFFF4C8u, 0.022f, 5.0f, 0.58f, 0.22f, 0.32f, 4.0f, 0.25f, 1},
    // Examine: short blue glint up forward edge
    {Bof3AuraMotif::BrokenFacet, 0x7CEBFFu, 0u, 0.018f, 4.0f, 0.62f, 0.16f, 0.22f, 3.0f, 0.0f, 1},
    // Learn: reversing glint into paired shoulder notch
    {Bof3AuraMotif::Fold, 0x7CEBFFu, 0xE8CE72u, 0.020f, 4.5f, 0.64f, 0.18f, 0.24f, -3.0f, 0.30f, 1},
    // OffenseUp (Might/Power): vermilion #D55E00 with straw tip
    {Bof3AuraMotif::ForgedBevel, 0xD55E00u, 0xF0D88Cu, 0.022f, 5.5f, 0.60f, 0.22f, 0.36f, 5.0f, 0.35f, 1},
    // DefenseUp (Protect): ochre #D5A553, planted gold bevel under guard
    {Bof3AuraMotif::ForgedBevel, 0xD5A553u, 0xF0DCB4u, 0.020f, 4.5f, 0.44f, 0.20f, 0.22f, 2.0f, 0.20f, 1},
    // SpeedUp: sky #56B4E9, rearward feather pair with staggered tips
    {Bof3AuraMotif::Feather, 0x56B4E9u, 0xC8EEFFu, 0.020f, 5.5f, 0.56f, 0.22f, 0.38f, 6.0f, 0.30f, -1},
    // MindUp: periwinkle #ADA7EB, two fine rising threads
    {Bof3AuraMotif::Strand, 0xADA7EBu, 0xE4E0FFu, 0.019f, 5.0f, 0.66f, 0.22f, 0.30f, 4.0f, 0.20f, -1},
    // Regen: green #009E73, rising leaf/bead pair (distinct from Poison rose)
    {Bof3AuraMotif::Bead, 0x009E73u, 0x95D6BCu, 0.019f, 4.5f, 0.56f, 0.22f, 0.28f, 4.0f, 0.25f, 0},
    // Paralysis: amber #E9B644, angular fork locking at nearest joint
    {Bof3AuraMotif::Fork, 0xE9B644u, 0xFFF0A8u, 0.020f, 5.0f, 0.54f, 0.20f, 0.34f, 3.0f, 0.20f, 1},
    // Poison: rose #CC79A7, sinking hanging bead (distinct from Regen green)
    {Bof3AuraMotif::Bead, 0xCC79A7u, 0xA778BBu, 0.018f, 4.5f, 0.44f, 0.22f, 0.32f, -4.0f, 0.20f, -1},
    // Curse: plum #A778BB, hooked barb caught below elbow
    {Bof3AuraMotif::Fork, 0xA778BBu, 0u, 0.019f, 4.5f, 0.42f, 0.20f, 0.36f, -3.0f, 0.0f, -1},
    // StatDown: muted violet #9876B3, descending pair collapsing into hip (distinct from HolyVuln!)
    {Bof3AuraMotif::Ripple, 0x9876B3u, 0u, 0.017f, 4.0f, 0.34f, 0.18f, -0.24f, -4.0f, 0.0f, -1},
    // HolyVuln: pale lilac #C6B3DE, broken clasp opening outward and dimming (distinct from StatDown!)
    {Bof3AuraMotif::BrokenFacet, 0xC6B3DEu, 0xEFE8FFu, 0.018f, 5.0f, 0.64f, 0.20f, -0.30f, 3.0f, 0.20f, 1},
    // FireVuln: umber #BE754D, broken downward ember
    {Bof3AuraMotif::Strand, 0xBE754Du, 0xE6A074u, 0.018f, 4.5f, 0.46f, 0.20f, 0.34f, -4.0f, 0.20f, 1},
    // Sleep: lavender #B9B2DA, two slow soft arcs lifting off back
    {Bof3AuraMotif::Feather, 0xB9B2DAu, 0u, 0.014f, 5.0f, 0.60f, 0.24f, 0.36f, 2.0f, 0.0f, -1},
    // Confusion: mauve #D68FBB, off-beat opposed hooks
    {Bof3AuraMotif::Fork, 0xD68FBBu, 0u, 0.017f, 4.5f, 0.66f, 0.20f, 0.40f, -5.0f, 0.0f, 0},
    // Berserk: copper #C86940, irregular serrations on load-bearing shoulder
    {Bof3AuraMotif::Fork, 0xC86940u, 0xF0A068u, 0.021f, 5.5f, 0.62f, 0.22f, 0.46f, 6.0f, 0.30f, 1},
    // Blind: slate #8783A2, incomplete band retreating from shoulder (away from eyes)
    {Bof3AuraMotif::Fold, 0x8783A2u, 0u, 0.013f, 3.8f, 0.56f, 0.16f, 0.22f, -2.0f, 0.0f, -1},
    // Silence: steel #8FA6BC, converging parallel slivers with central gap
    {Bof3AuraMotif::BrokenFacet, 0x8FA6BCu, 0u, 0.015f, 4.2f, 0.54f, 0.16f, 0.24f, 2.0f, 0.0f, 0},
    // Petrified: stone #ADA99C, immobile angular edges from below
    {Bof3AuraMotif::ForgedBevel, 0xADA99Cu, 0u, 0.015f, 3.5f, 0.36f, 0.20f, 0.14f, 0.0f, 0.0f, 0},
    // Egg: straw #DAC789, curved pearl notch on top-left shell
    {Bof3AuraMotif::BrokenFacet, 0xDAC789u, 0xFFF4D0u, 0.015f, 3.8f, 0.68f, 0.16f, 0.20f, 1.0f, 0.20f, -1},
}};

[[nodiscard]] inline constexpr const AuraPhaseBudget& PhaseBudgetFor(Bof3AuraAnimPhase phase) noexcept {
    const usize idx = static_cast<usize>(phase);
    return kAuraPhaseBudgets[idx < kAuraPhaseBudgets.size() ? idx : 0u];
}

[[nodiscard]] inline constexpr const ArchetypeSocketProfile& ArchetypeProfileFor(Bof3AuraArchetype arch) noexcept {
    const usize idx = static_cast<usize>(arch);
    return kArchetypeSocketProfiles[idx < kArchetypeSocketProfiles.size() ? idx : 0u];
}

[[nodiscard]] inline constexpr const StateGestureProfile& StateProfileFor(Bof3AuraState state) noexcept {
    const usize idx = static_cast<usize>(state);
    return kStateGestureProfiles[idx < kStateGestureProfiles.size() ? idx : 0u];
}

// Resolves DragonForm (decomp/include/game/gene.h) + base form index to tailored archetype.
[[nodiscard]] inline constexpr Bof3AuraArchetype ArchetypeFromDragonForm(u8 form_id) noexcept {
    using A = Bof3AuraArchetype;
    constexpr std::array forms{A::DragonWhelp,         A::DragonBase,    A::DragonWarrior,  A::DragonBehemoth,
                               A::DragonTrueKaiser,    A::DragonTrygon,  A::DragonWildfire, A::DragonFailureKaiser,
                               A::DragonBerserkKaiser, A::DragonWhelp,   A::DragonHybrid,   A::DragonTiamat,
                               A::DragonMyrmidon,      A::DragonMammoth, A::DragonPygmy};
    return form_id < forms.size() ? forms[form_id] : A::Generic;
}

[[nodiscard]] inline constexpr Bof3AuraArchetype ArchetypeFromPartyChar(u8 character_id) noexcept {
    using A = Bof3AuraArchetype;
    constexpr std::array roster{A::RyuYoung, A::NinaYoung, A::Garr,      A::Teepo,    A::Rei,        A::Momo,
                                A::Peco,     A::RyuAdult,  A::NinaAdult, A::RyuYoung, A::DragonWhelp};
    return character_id < roster.size() ? roster[character_id] : A::Generic;
}

[[nodiscard]] inline f32 EvaluatePhaseGain(Bof3AuraAnimPhase phase, f32 progress) noexcept {
    const f32 t = std::clamp(std::isfinite(progress) ? progress : 0.0f, 0.0f, 1.0f);
    const f32 r = 1.0f - t;
    switch (phase) {
    case Bof3AuraAnimPhase::Idle: {
        // 60% smooth duty breath (+/-6% strength), silent >= 40% of cycle.
        if (t >= 0.60f) return 0.0f;
        const f32 u = t / 0.60f;
        const f32 bell = std::sin(u * std::numbers::pi_v<f32>);
        return bell * (0.94f + 0.06f * std::sin(u * 2.0f * std::numbers::pi_v<f32>));
    }
    case Bof3AuraAnimPhase::Anticipation:
        return t * t * (3.0f - 2.0f * t) * 0.65f;
    case Bof3AuraAnimPhase::Channel:
        return 0.60f + 0.25f * std::sin(t * std::numbers::pi_v<f32>);
    case Bof3AuraAnimPhase::ReleaseTransform:
    case Bof3AuraAnimPhase::AttackAbility:
        return (t < 0.35f) ? (1.0f - (1.0f - t / 0.35f) * (1.0f - t / 0.35f) * (1.0f - t / 0.35f))
                           : 0.15f + 0.85f * (r / 0.65f) * (r / 0.65f);
    case Bof3AuraAnimPhase::GuardParryBlock:
        return 0.45f + 0.55f * (1.0f - r * r * r);
    case Bof3AuraAnimPhase::HitReaction:
        return 0.15f + 0.85f * r * r;
    case Bof3AuraAnimPhase::SettleDissipation:
        return 0.15f * r * r * r;
    default:
        return 0.0f;
    }
}

inline void DecodeRgb24ToLinear(u32 rgb24, f32 (&out_rgb)[4]) noexcept {
    constexpr f32 kInv255 = 1.0f / 255.0f;
    out_rgb[0] = ::core::SrgbToLinear(static_cast<f32>((rgb24 >> 16u) & 0xFFu) * kInv255);
    out_rgb[1] = ::core::SrgbToLinear(static_cast<f32>((rgb24 >> 8u) & 0xFFu) * kInv255);
    out_rgb[2] = ::core::SrgbToLinear(static_cast<f32>(rgb24 & 0xFFu) * kInv255);
}

using ::bof3::visuals::AuraAction;

[[nodiscard]] AuraAction ResolveAuraAction(u16 ability_id) noexcept;

struct TailoredAuraBuildInput {
    u64 instance = 0u;
    u32 owner = 0u;
    u32 scene_generation = 0u;
    u32 action_serial = 0u;
    Bof3AuraArchetype archetype = Bof3AuraArchetype::Generic;
    Bof3GeneModifier gene_mod = Bof3GeneModifier::None;
    Bof3AuraState state = Bof3AuraState::None;
    Bof3AuraAnimPhase phase = Bof3AuraAnimPhase::Idle;
    f32 phase_progress = 0.0f;
    f32 time_sec = 0.0f;
    f32 facing = 1.0f;
    AuraAction action = AuraAction::None;

    [[nodiscard]] bool Valid() const noexcept {
        return std::isfinite(phase_progress) && std::isfinite(time_sec) && std::abs(facing) == 1.0f &&
               phase < Bof3AuraAnimPhase::Count && archetype < Bof3AuraArchetype::Count &&
               state < Bof3AuraState::Count && action <= AuraAction::Recoil && gene_mod <= Bof3GeneModifier::Radiance;
    }
};

struct AuraEventClock {
    u64 instance = 0u;
    u32 serial = 0u;
    u32 start = 0u;
    u32 release = 0u;
    Bof3AuraAnimPhase release_phase = Bof3AuraAnimPhase::Idle;

    // A held cel and repeated submissions share a single release and finite tail.
    void Sample(TailoredAuraBuildInput& pose, u32 tick) noexcept {
        constexpr f32 kTickMs = 1000.0f / 30.0f;
        using Phase = Bof3AuraAnimPhase;
        if (pose.instance != instance || pose.action_serial != serial || tick < start) {
            *this = {.instance = pose.instance, .serial = pose.action_serial, .start = tick};
        }
        pose.time_sec = static_cast<f32>(tick % 480u) / 30.0f;
        if (pose.action == AuraAction::None) {
            pose.phase = Phase::Idle;
            const u32 offset = (static_cast<u32>(instance) * 37u) % 120u;
            pose.phase_progress = static_cast<f32>((tick + offset) % 120u) / 120.0f;
            return;
        }
        if (release_phase == Phase::Idle && pose.phase != Phase::Anticipation && pose.phase != Phase::Channel) {
            release = tick;
            release_phase = pose.phase;
        }
        const bool released = release_phase != Phase::Idle;
        pose.phase = released ? release_phase : Phase::Anticipation;
        f32 elapsed = static_cast<f32>(tick - (released ? release : start)) * kTickMs;
        const f32 duration = PhaseBudgetFor(pose.phase).nominal_ms;
        if (elapsed >= duration) {
            elapsed -= duration;
            pose.phase = released ? Phase::SettleDissipation : Phase::Channel;
        }
        pose.phase_progress = std::min(elapsed / PhaseBudgetFor(pose.phase).nominal_ms, 1.0f);
    }
};

[[nodiscard]] inline StateGestureProfile SelectGesture(const TailoredAuraBuildInput& in,
                                                       const ArchetypeSocketProfile& arch) noexcept {
    using Action = AuraAction;
    using Motif = Bof3AuraMotif;
    const bool winding = in.phase == Bof3AuraAnimPhase::Anticipation || in.phase == Bof3AuraAnimPhase::Channel;
    StateGestureProfile g{arch.gesture_motif,  arch.signature_rgb24, arch.trim_rgb24,
                          arch.signature_peak, arch.reach_px,        arch.centre_h,
                          arch.half_h,         arch.bend_px,         5.0f,
                          arch.trim_mix,       arch.side_rule};
    switch (in.action) {
    case Action::Strike:
        g.motif = Motif::Ripple;
        g.side_rule = 1;
        break;
    case Action::Heal:
        g.motif = Motif::Feather;
        g.rgb24 = 0x95D6BCu;
        break;
    case Action::Guard:
        g = StateProfileFor(Bof3AuraState::Barrier);
        break;
    case Action::Focus:
        g.motif = Motif::Fold;
        break;
    case Action::Breath:
        g.motif = winding ? Motif::BrokenFacet : Motif::Ripple;
        g.centre_h = winding ? 0.42f : 0.78f;
        break;
    case Action::Transform:
        g.motif = winding ? Motif::Fold : Motif::Ripple;
        break;
    case Action::Restore:
        g.motif = Motif::Strand;
        g.cycles_per_16s = -4.0f;
        break;
    case Action::Beam:
        g.motif = winding ? Motif::Fold : Motif::None;
        break;
    case Action::Kyrie:
        g.motif = winding ? Motif::ForgedBevel : Motif::Feather;
        g.rgb24 = winding ? 0xDEA46Au : 0xF0DCB4u;
        break;
    case Action::Recoil:
        g.motif = Motif::BrokenFacet;
        g.side_rule = -1;
        break;
    default:
        break;
    }
    switch (in.gene_mod) {
    case Bof3GeneModifier::Shadow:
        g.cycles_per_16s = -4.0f;
        g.rgb24 = 0xA68CE8u;
        g.side_rule = -1;
        break;
    case Bof3GeneModifier::Force:
        g.cycles_per_16s = 7.0f;
        break;
    case Bof3GeneModifier::Radiance:
        g.rgb24 = 0xFFF2C8u;
        break;
    default:
        break;
    }
    return g;
}

inline void FillAuraLayer(AuraLayerSample& dst, const ArchetypeSocketProfile& arch, const StateGestureProfile& g,
                          const TailoredAuraBuildInput& in, f32 gain, f32 travel, i8 side) noexcept {
    if (g.motif == Bof3AuraMotif::None || gain <= 0.0f) return;
    const f32 facing = in.facing < 0.0f ? -1.0f : 1.0f;
    const f32 sx = side != 0 && arch.normal[0] * side < 0.0f ? -facing : facing;
    const f32 turns = g.cycles_per_16s * (in.time_sec / 16.0f);
    DecodeRgb24ToLinear(g.rgb24, dst.radiance);
    dst.radiance[3] = gain;
    dst.motion[0] = static_cast<f32>(g.motif);
    dst.motion[1] = (turns - std::floor(turns)) * (2.0f * std::numbers::pi_v<f32>);
    dst.motion[2] = travel;
    dst.motion[3] = std::clamp(std::min(g.reach_px, arch.reach_px), 2.5f, 12.0f);
    dst.band[0] = g.centre_h;
    dst.band[1] = g.half_h;
    dst.band[2] = g.bend_px;
    dst.band[3] = static_cast<f32>(side);
    dst.segment[0] = arch.seg_start[0] * sx;
    dst.segment[1] = arch.seg_start[1];
    dst.segment[2] = arch.seg_end[0] * sx;
    dst.segment[3] = arch.seg_end[1];
    dst.shape[0] = arch.normal[0] * sx;
    dst.shape[1] = arch.normal[1];
    dst.shape[2] = 3.0f;
    dst.shape[3] = arch.half_width;
    if (g.trim_mix > 0.0f) {
        DecodeRgb24ToLinear(g.trim_rgb24, dst.trim);
        dst.trim[3] = g.trim_mix;
    }
}

[[nodiscard]] inline AuraSample BuildTailoredAuraSample(const TailoredAuraBuildInput& in) noexcept {
    AuraSample out{};
    out.abi_version = kTailoredAuraAbiVersion;
    out.struct_size = sizeof(AuraSample);
    out.instance = in.instance;
    out.owner = in.owner;
    out.scene_generation = in.scene_generation;
    out.action_serial = in.action_serial;
    if (!in.Valid()) return out;
    const auto& arch = ArchetypeProfileFor(in.archetype);
    const auto& budget = PhaseBudgetFor(in.phase);
    out.pose[0] = in.facing < 0.0f ? -1.0f : 1.0f;
    out.pose[2] = arch.bounce_share;
    out.pose[3] = 1.0f;
    std::ranges::copy(arch.guard_face, out.guard[0]);
    std::ranges::copy(arch.guard_gap, out.guard[1]);
    if (in.facing < 0.0f) {
        for (auto& guard : out.guard) {
            std::swap(guard[0], guard[2]);
            guard[0] = -guard[0];
            guard[2] = -guard[2];
        }
    }
    out.limits[0] = budget.dy_max;
    out.limits[1] = budget.alpha_max;
    out.limits[2] = budget.bounce_max;
    out.limits[3] = budget.dc_max;
    const f32 gain = EvaluatePhaseGain(in.phase, in.phase_progress);
    const f32 t = std::clamp(in.phase_progress, 0.0f, 1.0f);
    auto state = StateProfileFor(in.state);
    if (in.action == AuraAction::None) {
        if (in.state == Bof3AuraState::Barrier || in.state == Bof3AuraState::Transform) {
            state.motif = arch.gesture_motif;
            state.centre_h = arch.centre_h;
            state.side_rule = arch.side_rule;
            if (in.state == Bof3AuraState::Transform) state.rgb24 = arch.signature_rgb24;
        }
        const f32 progress = std::min(1.0f, t / 0.60f);
        FillAuraLayer(out.layer[0], arch, state, in, std::min(budget.dy_max, state.peak * gain), progress,
                      state.side_rule);
        return out;
    }
    const auto gesture = SelectGesture(in, arch);
    const f32 secondary = std::min(state.peak, budget.dy_max * kSecondaryBudgetShareMax);
    const f32 primary = std::min(gesture.peak * gain, budget.dy_max - secondary);
    FillAuraLayer(out.layer[0], arch, gesture, in, primary, t, gesture.side_rule);
    FillAuraLayer(out.layer[1], arch, state, in, secondary, t, gesture.side_rule > 0 ? -1 : 1);
    return out;
}

} // namespace bof3::bridge
