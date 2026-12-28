// [bof3:bmagic.registry] Battle magic spell program catalog (magic001..magic226).
// Source: bof3-decomp src/overlays/bmagic/magic001/ .. magic226/
#include <bof3/story/encounters/spells.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace bof3::story::spells {
namespace {

using Cat = SpellCategory;
using Pat = SpellPattern;
using Abr = PsxAbrMode;
using Flg = SpellFlag;

// Named spell timing presets.
constexpr SpellTiming kShort{24u, 12u};
constexpr SpellTiming kMed{30u, 15u};
constexpr SpellTiming kMedFastImpact{30u, 12u};
constexpr SpellTiming kLong{36u, 18u};
constexpr SpellTiming kBreath{48u, 24u};
constexpr SpellTiming kBoss{52u, 26u};
constexpr SpellTiming kDragon{56u, 28u};

// Named spell tint presets (RGB).
constexpr u8 kMax = 255u;
constexpr u8 kHigh = 224u;
constexpr u8 kMid = 160u;
constexpr u8 kLow = 80u;
constexpr u8 kDim = 32u;

constexpr SpellTint kFire{kMax, kLow, kDim};
constexpr SpellTint kEmber{kMax, kMid, kDim};
constexpr SpellTint kFlame{kMax, kMid, kLow};
constexpr SpellTint kIce{kLow, kHigh, kMax};
constexpr SpellTint kFrost{kMid, kHigh, kMax};
constexpr SpellTint kBolt{kMax, kMax, kMid};
constexpr SpellTint kGold{kMax, kHigh, kLow};
constexpr SpellTint kHeal{kLow, kMax, kMid};
constexpr SpellTint kVital{kLow, kMax, kHigh};
constexpr SpellTint kHoly{kMax, kMax, kHigh};
constexpr SpellTint kDark{kMid, kDim, kMax};
constexpr SpellTint kPoison{kMid, kMax, kLow};

struct SpellSpec {
    u16 magic_id = 0u;
    StrView name{};
    Cat category = Cat::Elemental;
    Pat pattern = Pat::RingBurst;
    Abr abr = Abr::Additive;
    SpellTiming timing{};
    SpellTint tint{};
    Flg flags = Flg::None;
    SpellStepResult (*on_tick)(const SpellProgram&, SpellState&) = StepDefaultSpell;
};

constexpr SpellSpec MakeSpell(u16 id, StrView name, Cat category, Pat pattern, Abr abr, SpellTiming timing,
                              SpellTint tint, Flg flags = Flg::None,
                              SpellStepResult (*on_tick)(const SpellProgram&,
                                                         SpellState&) = StepDefaultSpell) noexcept {
    return SpellSpec{
        .magic_id = id,
        .name = name,
        .category = category,
        .pattern = pattern,
        .abr = abr,
        .timing = timing,
        .tint = tint,
        .flags = flags,
        .on_tick = on_tick,
    };
}

// Complete 124-entry battle magic spell catalog.
constexpr std::array<SpellSpec, kSpellCount> kAllSpellSpecs{{
    // Act 1 core spells (magic001..magic021)
    MakeSpell(1u, "magic001", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kFire, Flg::PaletteFade),
    MakeSpell(2u, "magic002", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kIce),
    MakeSpell(3u, "magic003", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMedFastImpact, kBolt, Flg::PaletteFade),
    MakeSpell(4u, "magic004", Cat::Elemental, Pat::ScreenWave, Abr::Additive, kShort, kFrost, Flg::PaletteFade),
    MakeSpell(6u, "magic006", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kMed, kHeal, Flg::PaletteFade),
    MakeSpell(8u, "magic008", Cat::Healing, Pat::ScreenWave, Abr::HalfAlpha, kLong, kVital, Flg::PaletteFade),
    MakeSpell(9u, "magic009", Cat::BuffDebuff, Pat::TexturedAura, Abr::Subtractive, kMed, kPoison),
    MakeSpell(10u, "magic010", Cat::Healing, Pat::TexturedAura, Abr::HalfAlpha, kShort, {kMid, kMax, kMax},
              Flg::PaletteFade),
    MakeSpell(12u, "magic012", Cat::BuffDebuff, Pat::TexturedAura, Abr::Additive, kMed, kGold, Flg::PaletteFade),
    MakeSpell(13u, "magic013", Cat::Elemental, Pat::RingBurst, Abr::Additive, kShort, kEmber),
    MakeSpell(15u, "magic015", Cat::Healing, Pat::RingBurst, Abr::Additive, kLong, kHoly, Flg::PaletteFade),
    MakeSpell(17u, "magic017", Cat::Elemental, Pat::RingBurst, Abr::Subtractive, kLong, kDark, Flg::PaletteFade),
    MakeSpell(20u, "magic020", Cat::Breath, Pat::FlameColumn, Abr::Additive, kBreath, kEmber, Flg::PaletteFade,
              StepWhelpBreath),
    MakeSpell(21u, "magic021", Cat::BuffDebuff, Pat::ScreenWave, Abr::QuarterAdditive, kMed, kFrost, Flg::PaletteFade),

    // Elemental, Bolt, Trail, Flame, and Ring overlays (magic038..magic069)
    MakeSpell(38u, "magic038", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kShort, kFlame),
    MakeSpell(39u, "magic039", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kFire, Flg::PaletteFade),
    MakeSpell(40u, "magic040", Cat::Elemental, Pat::StarFan, Abr::Additive, kMed, kBolt),
    MakeSpell(41u, "magic041", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kIce, Flg::PaletteFade),
    MakeSpell(42u, "magic042", Cat::Elemental, Pat::StarFan, Abr::Additive, kMed, kFrost),
    MakeSpell(43u, "magic043", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kGold, Flg::PaletteFade),
    MakeSpell(44u, "magic044", Cat::Elemental, Pat::TrailArc, Abr::Additive, kMed, kFlame),
    MakeSpell(45u, "magic045", Cat::Elemental, Pat::TexturedAura, Abr::HalfAlpha, kShort, {kMid, kMid, kMax}),
    MakeSpell(46u, "magic046", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kMax, kLow, kLow}),
    MakeSpell(48u, "magic048", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kFrost),
    MakeSpell(50u, "magic050", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kEmber),
    MakeSpell(52u, "magic052", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kShort, {kHigh, kMid, kLow}),
    MakeSpell(53u, "magic053", Cat::BossSignature, Pat::DarkRingDisc, Abr::Additive, kBoss, kFire,
              Flg::PaletteFade | Flg::CameraShake, StepBossSignature),
    MakeSpell(54u, "magic054", Cat::Elemental, Pat::TexturedAura, Abr::HalfAlpha, kShort, {kLow, kMid, kMax}),
    MakeSpell(55u, "magic055", Cat::Elemental, Pat::DarkRingDisc, Abr::Additive, kLong, kFlame),
    MakeSpell(56u, "magic056", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kShort, {kHigh, kHigh, kMid}),
    MakeSpell(57u, "magic057", Cat::Elemental, Pat::TexturedAura, Abr::Subtractive, kShort, {kMid, kDim, kHigh}),
    MakeSpell(58u, "magic058", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kMax, kHigh, kMid}),
    MakeSpell(59u, "magic059", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, {kMax, kLow, kMid}),
    MakeSpell(60u, "magic060", Cat::Breath, Pat::FlameColumn, Abr::Additive, kBreath, kIce, Flg::PaletteFade,
              StepWhelpBreath),
    MakeSpell(62u, "magic062", Cat::BuffDebuff, Pat::BuffOrbit, Abr::Additive, kLong, kGold),
    MakeSpell(63u, "magic063", Cat::BuffDebuff, Pat::BuffOrbit, Abr::Additive, kLong, kIce),
    MakeSpell(64u, "magic064", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kMax, kMax, kLow}),
    MakeSpell(65u, "magic065", Cat::BuffDebuff, Pat::TexturedAura, Abr::HalfAlpha, kShort, {kMid, kMax, kMid}),
    MakeSpell(66u, "magic066", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kFlame),
    MakeSpell(67u, "magic067", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kHigh, kMid, kMax}),
    MakeSpell(68u, "magic068", Cat::Breath, Pat::TexturedAura, Abr::Additive, kBreath, kPoison, Flg::None,
              StepWhelpBreath),
    MakeSpell(69u, "magic069", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, {kMax, kHigh, kMax},
              Flg::PaletteFade),

    // Healing Sparkles, Buff Orbits, Flame Columns, and Rings (magic070..magic106)
    MakeSpell(70u, "magic070", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kMed, kHeal),
    MakeSpell(71u, "magic071", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kMed, kVital),
    MakeSpell(72u, "magic072", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kLong, {kMid, kMax, kMax}),
    MakeSpell(73u, "magic073", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kLong, {kHigh, kMax, kHigh},
              Flg::PaletteFade),
    MakeSpell(74u, "magic074", Cat::Healing, Pat::SparkleRise, Abr::Additive, kLong, kBolt, Flg::PaletteFade),
    MakeSpell(75u, "magic075", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kEmber, Flg::PaletteFade),
    MakeSpell(76u, "magic076", Cat::Elemental, Pat::DarkRingDisc, Abr::Additive, kLong, {kMax, kLow, kLow}),
    MakeSpell(78u, "magic078", Cat::BuffDebuff, Pat::ScreenWave, Abr::Subtractive, kMed, {kMid, kLow, kHigh}),
    MakeSpell(79u, "magic079", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kLow, kMid, kMax}),
    MakeSpell(80u, "magic080", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kGold),
    MakeSpell(81u, "magic081", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kFrost),
    MakeSpell(82u, "magic082", Cat::BuffDebuff, Pat::BuffOrbit, Abr::Additive, kLong, kFlame),
    MakeSpell(83u, "magic083", Cat::BuffDebuff, Pat::BuffOrbit, Abr::Additive, kLong, {kMax, kLow, kMid},
              Flg::PaletteFade),
    MakeSpell(86u, "magic086", Cat::Elemental, Pat::RingBurst, Abr::Additive, kLong, kGold, Flg::PaletteFade),
    MakeSpell(87u, "magic087", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kIce),
    MakeSpell(88u, "magic088", Cat::BuffDebuff, Pat::ScreenWave, Abr::Subtractive, kMed, kDark, Flg::PaletteFade),
    MakeSpell(91u, "magic091", Cat::Elemental, Pat::DarkRingDisc, Abr::Additive, kLong, kEmber),
    MakeSpell(92u, "magic092", Cat::Elemental, Pat::FlameColumn, Abr::Additive, kLong, kFire, Flg::PaletteFade),
    MakeSpell(93u, "magic093", Cat::Elemental, Pat::RingBurst, Abr::Additive, kLong, kFlame, Flg::PaletteFade),
    MakeSpell(94u, "magic094", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kIce, Flg::PaletteFade),
    MakeSpell(95u, "magic095", Cat::Elemental, Pat::RingBurst, Abr::Additive, kLong, {kLow, kMid, kMax},
              Flg::PaletteFade),
    MakeSpell(96u, "magic096", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kLong, kFrost),
    MakeSpell(97u, "magic097", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, kBolt, Flg::PaletteFade),
    MakeSpell(98u, "magic098", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, kHoly, Flg::PaletteFade),
    MakeSpell(99u, "magic099", Cat::BuffDebuff, Pat::BuffOrbit, Abr::Additive, kLong, {kHigh, kHigh, kMax},
              Flg::PaletteFade),
    MakeSpell(100u, "magic100", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kGold),
    MakeSpell(101u, "magic101", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kFlame),
    MakeSpell(102u, "magic102", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kHeal),
    MakeSpell(103u, "magic103", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kFrost),
    MakeSpell(104u, "magic104", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kMax, kLow, kMid}),
    MakeSpell(105u, "magic105", Cat::Summon, Pat::SparkleRise, Abr::Additive, kLong, {kMax, kHigh, kHigh}),
    MakeSpell(106u, "magic106", Cat::BuffDebuff, Pat::BuffOrbit, Abr::QuarterAdditive, kLong, kFrost),

    // High-tier Elemental, Summon, Dragon Transform (magic131/151), and Star spells (magic107..magic173)
    MakeSpell(107u, "magic107", Cat::Elemental, Pat::RingBurst, Abr::Additive, kLong, kEmber),
    MakeSpell(108u, "magic108", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kHigh, kMax, kHigh}),
    MakeSpell(109u, "magic109", Cat::Elemental, Pat::ScreenWave, Abr::Subtractive, kLong, kDark),
    MakeSpell(110u, "magic110", Cat::BossSignature, Pat::DarkRingDisc, Abr::Subtractive, kBoss, kDark, Flg::None,
              StepBossSignature),
    MakeSpell(111u, "magic111", Cat::Summon, Pat::ScreenWave, Abr::Additive, kLong, {kMax, kHigh, kMid}),
    MakeSpell(113u, "magic113", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kMax, kMax, kLow}),
    MakeSpell(114u, "magic114", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, kIce),
    MakeSpell(115u, "magic115", Cat::BuffDebuff, Pat::ScreenWave, Abr::HalfAlpha, kMed, {kMid, kMax, kMid},
              Flg::PaletteFade),
    MakeSpell(116u, "magic116", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kFire),
    MakeSpell(117u, "magic117", Cat::BuffDebuff, Pat::ScreenWave, Abr::Subtractive, kMed, {kMid, kLow, kHigh},
              Flg::PaletteFade),
    MakeSpell(118u, "magic118", Cat::Elemental, Pat::RingBurst, Abr::Additive, kLong, kFlame),
    MakeSpell(120u, "magic120", Cat::Summon, Pat::TexturedAura, Abr::Additive, kLong, {kMax, kHigh, kMax}),
    MakeSpell(121u, "magic121", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kHigh, kHigh, kMax}),
    MakeSpell(122u, "magic122", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kMax, kMid, kHigh}),
    MakeSpell(123u, "magic123", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kMax, kLow, kLow}),
    MakeSpell(124u, "magic124", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kLow, kMid, kMax}),
    MakeSpell(125u, "magic125", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kPoison),
    MakeSpell(126u, "magic126", Cat::Summon, Pat::TexturedAura, Abr::Additive, kLong, kHoly),
    MakeSpell(129u, "magic129", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kMax, kHigh, kDim}),
    MakeSpell(130u, "magic130", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, kIce),
    // magic131: Dragon Transform (Whelp / Kaiser / Tiamat via dragon archives)
    MakeSpell(131u, "magic131", Cat::DragonTransform, Pat::DragonShift, Abr::Additive, kDragon, {kMax, kHigh, kMid},
              Flg::PaletteFade | Flg::DragonArchive, StepDragonTransform),
    MakeSpell(132u, "magic132", Cat::Breath, Pat::TexturedAura, Abr::Additive, kBreath, kFlame, Flg::PaletteFade,
              StepWhelpBreath),
    MakeSpell(137u, "magic137", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, {kMax, kMid, kHigh}),
    MakeSpell(138u, "magic138", Cat::Elemental, Pat::TexturedAura, Abr::HalfAlpha, kShort, {kMid, kMid, kHigh}),
    MakeSpell(143u, "magic143", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, kBolt, Flg::PaletteFade),
    MakeSpell(144u, "magic144", Cat::Elemental, Pat::FlameColumn, Abr::Additive, kLong, kFire, Flg::PaletteFade),
    MakeSpell(145u, "magic145", Cat::BuffDebuff, Pat::TexturedAura, Abr::HalfAlpha, kMed, {kMid, kMax, kHigh}),
    MakeSpell(146u, "magic146", Cat::BuffDebuff, Pat::TexturedAura, Abr::QuarterAdditive, kMed, {kHigh, kMid, kMax}),
    MakeSpell(150u, "magic150", Cat::BossSignature, Pat::BoltBeam, Abr::Additive, kBoss, {kMax, kHigh, kMax}, Flg::None,
              StepBossSignature),
    // magic151: Dragon Revert / Kaiser-Tiamat Transition via dragon archives
    MakeSpell(151u, "magic151", Cat::DragonTransform, Pat::DragonShift, Abr::Additive, kDragon, {kHigh, kMax, kMax},
              Flg::PaletteFade | Flg::DragonArchive, StepDragonTransform),
    MakeSpell(154u, "magic154", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kShort, {kHigh, kLow, kMid}),
    MakeSpell(158u, "magic158", Cat::Summon, Pat::StarFan, Abr::Additive, kLong, kHoly),
    MakeSpell(159u, "magic159", Cat::Elemental, Pat::TexturedAura, Abr::Additive, kMed, kFrost),
    MakeSpell(161u, "magic161", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kMed, kFlame),
    MakeSpell(162u, "magic162", Cat::Healing, Pat::SparkleRise, Abr::HalfAlpha, kLong, kVital),
    MakeSpell(166u, "magic166", Cat::Summon, Pat::StarFan, Abr::Additive, kLong, {kHigh, kMax, kMax}),
    MakeSpell(167u, "magic167", Cat::Elemental, Pat::RingBurst, Abr::Additive, kMed, {kMax, kLow, kMid}),
    MakeSpell(168u, "magic168", Cat::Healing, Pat::SparkleRise, Abr::Additive, kLong, {kHigh, kMax, kMid}),
    MakeSpell(169u, "magic169", Cat::Elemental, Pat::DarkRingDisc, Abr::Additive, kLong, kFire, Flg::PaletteFade),
    MakeSpell(172u, "magic172", Cat::Elemental, Pat::BoltBeam, Abr::Additive, kLong, kHoly),
    MakeSpell(173u, "magic173", Cat::Elemental, Pat::TrailArc, Abr::Additive, kLong, kEmber),

    // Late-game & Boss Signature overlays (magic213..magic226)
    MakeSpell(213u, "magic213", Cat::BossSignature, Pat::ScreenWave, Abr::Subtractive, kBoss, kDark, Flg::PaletteFade,
              StepBossSignature),
    MakeSpell(216u, "magic216", Cat::BossSignature, Pat::TexturedAura, Abr::Additive, kBoss, {kMax, kLow, kHigh},
              Flg::None, StepBossSignature),
    MakeSpell(218u, "magic218", Cat::BossSignature, Pat::TexturedAura, Abr::Additive, kBoss, kFlame, Flg::None,
              StepBossSignature),
    MakeSpell(219u, "magic219", Cat::BossSignature, Pat::RingBurst, Abr::Additive, kBoss, {kMax, kHigh, kMid},
              Flg::None, StepBossSignature),
    MakeSpell(220u, "magic220", Cat::BossSignature, Pat::DarkRingDisc, Abr::Subtractive, kBoss, kDark, Flg::None,
              StepBossSignature),
    MakeSpell(222u, "magic222", Cat::BossSignature, Pat::DarkRingDisc, Abr::Additive, kBoss, kFire,
              Flg::PaletteFade | Flg::CameraShake, StepBossSignature),
    MakeSpell(223u, "magic223", Cat::BossSignature, Pat::TexturedAura, Abr::Additive, kBoss, {kHigh, kMid, kMax},
              Flg::None, StepBossSignature),
    MakeSpell(225u, "magic225", Cat::BossSignature, Pat::ScreenWave, Abr::Additive, kBoss, {kMax, kHigh, kHigh},
              Flg::None, StepBossSignature),
    MakeSpell(226u, "magic226", Cat::BossSignature, Pat::DarkRingDisc, Abr::Additive, kBoss, kHoly,
              Flg::PaletteFade | Flg::CameraShake, StepBossSignature),
}};

[[nodiscard]] SpellProgram ToSpellProgram(const SpellSpec& spec) {
    return SpellProgram{
        .magic_id = spec.magic_id,
        .name = Str{spec.name},
        .category = spec.category,
        .pattern = spec.pattern,
        .abr = spec.abr,
        .total_ticks = spec.timing.total_ticks,
        .impact_tick = spec.timing.impact_tick,
        .tint_r = spec.tint.r,
        .tint_g = spec.tint.g,
        .tint_b = spec.tint.b,
        .has_palette_fade = HasSpellFlag(spec.flags, Flg::PaletteFade),
        .has_camera_shake = HasSpellFlag(spec.flags, Flg::CameraShake),
        .uses_dragon_archive = HasSpellFlag(spec.flags, Flg::DragonArchive),
        .on_tick = spec.on_tick,
    };
}

} // namespace

void RegisterAllSpells(ProgramRegistry<SpellProgram>& registry) {
    for (const SpellSpec& spec : kAllSpellSpecs) {
        registry.Register(spec.magic_id, spec.name, ToSpellProgram(spec));
    }
}

namespace {

using bof3::core::CatalogView;
using bof3::core::StableIdRegistry;

[[nodiscard]] u32 ResolveSpellNumericId(const ProgramRegistry<SpellProgram>& registry, const sim::PrototypeRecord& rec,
                                        const StableIdRegistry* ids) noexcept {
    if (const u32 mid = CatalogView::ReadU32(rec, "magic_id", 0u); mid != 0u) return mid;
    if (const u32 idx = CatalogView::ReadU32(rec, "index", 0u); idx != 0u) return idx;
    if (const SpellProgram* by_name = registry.FindByName(rec.id); by_name != nullptr && by_name->magic_id != 0u) {
        return by_name->magic_id;
    }
    if (ids != nullptr) {
        if (const auto mapped = ids->FindNumericId(rec.category, rec.id); mapped.has_value()) return *mapped;
    }
    return StableIdRegistry::DeterministicCustomId(rec.category, rec.id);
}

void ApplySpellPrototypeRecord(const sim::PrototypeRecord& rec, SpellProgram& target) {
    constexpr u32 kMaxTintChannel = 255u;
    const StrView name = CatalogView::ReadStr(rec, "name");
    if (!name.empty()) target.name = Str{name};
    if (rec.numbers.contains("total_ticks")) {
        target.total_ticks =
            static_cast<u16>(std::max<u32>(1u, CatalogView::ReadU32(rec, "total_ticks", target.total_ticks)));
    }
    if (rec.numbers.contains("impact_tick")) {
        const u32 imp = CatalogView::ReadU32(rec, "impact_tick", target.impact_tick);
        target.impact_tick = static_cast<u16>(std::clamp<u32>(imp, 1u, target.total_ticks));
    }
    if (rec.numbers.contains("tint_r")) {
        target.tint_r =
            static_cast<u8>(std::min<u32>(CatalogView::ReadU32(rec, "tint_r", target.tint_r), kMaxTintChannel));
    }
    if (rec.numbers.contains("tint_g")) {
        target.tint_g =
            static_cast<u8>(std::min<u32>(CatalogView::ReadU32(rec, "tint_g", target.tint_g), kMaxTintChannel));
    }
    if (rec.numbers.contains("tint_b")) {
        target.tint_b =
            static_cast<u8>(std::min<u32>(CatalogView::ReadU32(rec, "tint_b", target.tint_b), kMaxTintChannel));
    }
    if (rec.flags.contains("has_palette_fade")) {
        target.has_palette_fade = CatalogView::ReadBool(rec, "has_palette_fade", target.has_palette_fade);
    }
    if (rec.flags.contains("has_camera_shake")) {
        target.has_camera_shake = CatalogView::ReadBool(rec, "has_camera_shake", target.has_camera_shake);
    }
    if (rec.flags.contains("uses_dragon_archive")) {
        target.uses_dragon_archive = CatalogView::ReadBool(rec, "uses_dragon_archive", target.uses_dragon_archive);
    }
    if (rec.numbers.contains("spell_category")) {
        const u32 cat = CatalogView::ReadU32(rec, "spell_category", std::to_underlying(target.category));
        if (cat <= std::to_underlying(SpellCategory::BossSignature)) {
            target.category = static_cast<SpellCategory>(cat);
        }
    }
    if (rec.numbers.contains("pattern")) {
        const u32 pat = CatalogView::ReadU32(rec, "pattern", std::to_underlying(target.pattern));
        if (pat <= std::to_underlying(SpellPattern::ScreenWave)) {
            target.pattern = static_cast<SpellPattern>(pat);
        }
    }
    const StrView hook = CatalogView::ReadStr(rec, "script_hook");
    if (!hook.empty()) target.script_hook_id = ::core::StrID{hook};
}

void HydrateSpellCategory(ProgramRegistry<SpellProgram>& registry, const sim::PrototypeDb& db, StrView category,
                          const StableIdRegistry* ids) {
    for (const Str& id : db.Ids(category)) {
        const auto* rec = db.find(category, id);
        if (rec == nullptr) continue;
        const u32 spell_id = ResolveSpellNumericId(registry, *rec, ids);
        if (SpellProgram* existing = registry.FindMutable(spell_id)) {
            ApplySpellPrototypeRecord(*rec, *existing);
            continue;
        }
        // Register custom mod spells (either in "spell" or custom "ability" records).
        const bool is_custom =
            category == "spell" || spell_id >= StableIdRegistry::kCustomIdBase || rec->numbers.contains("total_ticks");
        if (!is_custom) continue;
        constexpr u32 kSpellIdMask = 0xFFFFu;
        SpellProgram custom{};
        custom.magic_id = static_cast<u16>(spell_id & kSpellIdMask);
        custom.name = rec->id;
        ApplySpellPrototypeRecord(*rec, custom);
        (void)registry.Upsert(spell_id, rec->id, std::move(custom));
    }
}

} // namespace

void SeedSpellPrototypes(const ProgramRegistry<SpellProgram>& registry, sim::PrototypeDb& out_db,
                         StableIdRegistry* ids) {
    for (const auto& entry : registry.Entries()) {
        const Str& key = entry.name.empty() ? std::format("magic{:03d}", entry.id) : entry.name;
        if (out_db.find("spell", key) == nullptr) {
            const SpellProgram& prog = entry.program;
            sim::PrototypeRecord rec{};
            rec.category = "spell";
            rec.id = key;
            rec.numbers["magic_id"] = prog.magic_id;
            rec.numbers["index"] = prog.magic_id;
            rec.strings["name"] = prog.name;
            rec.numbers["total_ticks"] = prog.total_ticks;
            rec.numbers["impact_tick"] = prog.impact_tick;
            rec.numbers["tint_r"] = prog.tint_r;
            rec.numbers["tint_g"] = prog.tint_g;
            rec.numbers["tint_b"] = prog.tint_b;
            rec.numbers["spell_category"] = std::to_underlying(prog.category);
            rec.numbers["pattern"] = std::to_underlying(prog.pattern);
            rec.flags["has_palette_fade"] = prog.has_palette_fade;
            rec.flags["has_camera_shake"] = prog.has_camera_shake;
            rec.flags["uses_dragon_archive"] = prog.uses_dragon_archive;
            out_db.Upsert(std::move(rec), "bof3.retail_baseline");
        }
        if (ids != nullptr) {
            (void)ids->Register("spell", key, entry.id);
        }
    }
}

void HydrateFromCatalog(ProgramRegistry<SpellProgram>& registry, const sim::PrototypeDb& db,
                        const StableIdRegistry* ids) {
    if (registry.Count() == 0u) RegisterAllSpells(registry);
    HydrateSpellCategory(registry, db, "ability", ids);
    HydrateSpellCategory(registry, db, "spell", ids);
}

} // namespace bof3::story::spells
