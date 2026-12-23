#include "spell_timeline.hpp"

#include <bof3/battle_damage.hpp>

#include <algorithm>

namespace bof3 {
namespace {

constexpr u16 kElemNone = 0u;
constexpr u16 kElemFire = kBattleElementFire;
constexpr u16 kElemFrost = kBattleElementFrost;
constexpr u16 kElemElec = kBattleElementElectric;
constexpr u16 kElemEarth = kBattleElementEarth;
constexpr u16 kElemWind = kBattleElementWind;
constexpr u16 kElemHoly = kBattleElementHoly;
constexpr u16 kSpellBillboardFxBaseId = 0x1000u;
constexpr u16 kSpellSoundCueBaseId = 0x0300u;
constexpr u8 kDefaultWindup = 6u;
constexpr u8 kDefaultCast = 10u;
constexpr u8 kDefaultImpact = 8u;
constexpr u8 kDefaultRecovery = 6u;
constexpr f32 kDefaultFlashAlpha = 0.4f;
constexpr Vec4 kDefaultFlashColor{1.0f, 1.0f, 1.0f, kDefaultFlashAlpha};

constexpr Vec4 kColorRed{1.0f, 0.35f, 0.2f, 0.55f};
constexpr Vec4 kColorIce{0.4f, 0.85f, 1.0f, 0.5f};
constexpr Vec4 kColorGold{1.0f, 0.92f, 0.45f, 0.55f};
constexpr Vec4 kColorViolet{0.65f, 0.35f, 0.95f, 0.5f};
constexpr Vec4 kColorGreen{0.35f, 1.0f, 0.5f, 0.45f};
constexpr Vec4 kColorWhite{1.0f, 1.0f, 1.0f, 0.6f};
constexpr Vec4 kColorEarth{0.85f, 0.65f, 0.35f, 0.5f};

constexpr u8 kSpikeSpinInitialTimer = 16u;

constexpr SpellTimelineDef MakeSpell(u16 id, SpellCategory cat, SpellDispatchKind dispatch, u16 elem = kElemNone,
                                     u8 windup = kDefaultWindup, u8 cast = kDefaultCast, u8 impact = kDefaultImpact,
                                     u8 recovery = kDefaultRecovery, u8 hits = 1u,
                                     SpellCameraCue cam = SpellCameraCue::PanTargets, f32 shake = 0.0f,
                                     bool flash = false, Vec4 flash_col = kDefaultFlashColor,
                                     SpellBridgeKind bridge = SpellBridgeKind::None, bool target_all = false,
                                     u8 status_bit = 0u) noexcept {
    return SpellTimelineDef{
        .effect_id = id,
        .category = cat,
        .dispatch = dispatch,
        .element_mask = elem,
        .windup_frames = windup,
        .cast_frames = cast,
        .impact_frames = impact,
        .recovery_frames = recovery,
        .hit_count = hits,
        .camera_cut = cam,
        .camera_shake = shake,
        .palette_flash = flash,
        .flash_color = flash_col,
        .projectile_fx_id = id,
        .billboard_fx_id = static_cast<u16>(kSpellBillboardFxBaseId + id),
        .sound_cue_id = static_cast<u16>(kSpellSoundCueBaseId + id),
        .bmagic_bridge = bridge,
        .target_all_default = target_all,
        .default_status_bit = status_bit,
    };
}

using C = SpellCategory;
using D = SpellDispatchKind;
using K = SpellCameraCue;
using B = SpellBridgeKind;

// All 124 bmagic overlay effect IDs verified against bof3-decomp origin/enhanced:src/overlays/bmagic/magicNNN/.
// Display names are resolved from GameContent::abilities by effect/ability ID.
constexpr std::array<SpellTimelineDef, kSpellTimelineCount> kSpellTimelineEntries{{
    MakeSpell(1, C::PhysicalSkill, D::Damage, kElemNone, 6, 8, 8, 6, 1, K::PanTargets, 0.3f),
    MakeSpell(2, C::PhysicalSkill, D::Damage),
    MakeSpell(3, C::PhysicalSkill, D::Damage, kElemNone, 5, 8, 12, 6, 5, K::ZoomCaster, 0.25f),
    MakeSpell(4, C::PhysicalSkill, D::Damage, kElemFire | kElemFrost | kElemElec),
    MakeSpell(6, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f),
    MakeSpell(8, C::PhysicalSkill, D::Damage),
    MakeSpell(9, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorGreen, B::None,
              false, 7u),
    MakeSpell(10, C::Debuff, D::Debuff),
    MakeSpell(12, C::PhysicalSkill, D::Damage, kElemNone, 4, 8, 12, 6, 3, K::ZoomCaster, 0.2f),
    MakeSpell(13, C::PhysicalSkill, D::Damage, kElemNone, 5, 8, 8, 6, 1, K::PanTargets, 0.1f),
    MakeSpell(15, C::PhysicalSkill, D::Damage, kElemNone, 5, 9, 8, 6, 1, K::ZoomCaster, 0.2f),
    MakeSpell(17, C::AttackSpell, D::Damage, kElemHoly, 8, 12, 10, 6, 1, K::OrbitSweep, 0.3f, true, kColorViolet),
    MakeSpell(20, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.35f),
    MakeSpell(21, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.3f),
    MakeSpell(38, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.15f, true, kColorRed, B::None, true),
    MakeSpell(39, C::Buff, D::Buff, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
    MakeSpell(40, C::Buff, D::Buff, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
    MakeSpell(41, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f, true, kColorRed, B::None, false,
              10u),
    MakeSpell(42, C::Buff, D::Buff, kElemNone, 6, 8, 6, 6, 1, K::ZoomCaster),
    MakeSpell(43, C::Buff, D::Buff, kElemHoly, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kColorWhite, B::None, true),
    MakeSpell(44, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorViolet, B::None,
              false, 8u),
    MakeSpell(45, C::PhysicalSkill, D::Damage, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
    MakeSpell(46, C::Breath, D::Damage, kElemFire, 6, 12, 10, 6, 1, K::WideDramatic, 0.25f, true, kColorRed, B::None,
              true),
    MakeSpell(48, C::Breath, D::Status, kElemNone, 6, 12, 10, 6, 1, K::WideDramatic, 0.0f, false, kColorViolet, B::None,
              true, 6u),
    MakeSpell(50, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorGreen, B::None,
              true, 6u),
    MakeSpell(52, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorGold, B::None,
              false, 11u),
    MakeSpell(53, C::AttackSpell, D::Damage, kElemFire, 8, 12, 10, 6, 1, K::WideDramatic, 0.35f, true, kColorRed,
              B::None, true),
    MakeSpell(54, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.2f, false, kColorWhite, B::None,
              true),
    MakeSpell(55, C::AttackSpell, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::OrbitSweep, 0.4f, true, kColorViolet,
              B::RingEbonfire, true),
    MakeSpell(56, C::Utility, D::Damage, kElemNone, 8, 12, 12, 8, 1, K::WideDramatic, 0.45f, true, kColorRed, B::None,
              true),
    MakeSpell(57, C::PhysicalSkill, D::Damage, kElemNone, 5, 10, 12, 6, 4, K::PanTargets, 0.2f),
    MakeSpell(58, C::Utility, D::Debuff, kElemHoly, 6, 12, 10, 6, 1, K::OrbitSweep, 0.0f, true, kColorWhite, B::None,
              true),
    MakeSpell(59, C::AttackSpell, D::Damage, kElemWind, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, false, kColorGreen,
              B::None, true),
    MakeSpell(60, C::Utility, D::Identify, kElemNone, 4, 8, 6, 4, 1, K::PanTargets),
    MakeSpell(62, C::Buff, D::Buff, kElemNone, 6, 12, 8, 6, 1, K::ZoomCaster, 0.0f, true, kColorGold, B::BuffCelerity,
              true),
    MakeSpell(63, C::Status, D::Status, kElemNone, 8, 12, 10, 6, 1, K::PanTargets, 0.25f, true, kColorViolet, B::None,
              false, 14u),
    MakeSpell(64, C::Transform, D::Transform, kElemNone, 10, 18, 12, 8, 1, K::ZoomCaster, 0.35f, true, kColorRed),
    MakeSpell(65, C::Utility, D::Steal, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
    MakeSpell(66, C::AttackSpell, D::Damage, kElemFrost, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorIce,
              B::None, true),
    MakeSpell(67, C::Debuff, D::Debuff, kElemFrost, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorIce),
    MakeSpell(68, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster),
    MakeSpell(69, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet),
    MakeSpell(70, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorGreen),
    MakeSpell(71, C::Heal, D::Heal, kElemHoly, 6, 12, 10, 6, 1, K::PanTargets, 0.0f, true, kColorGreen),
    MakeSpell(72, C::Heal, D::Heal, kElemHoly, 8, 12, 10, 6, 1, K::PanTargets, 0.0f, true, kColorWhite),
    MakeSpell(73, C::Heal, D::Heal, kElemHoly, 8, 12, 12, 6, 1, K::OrbitSweep, 0.0f, true, kColorGreen,
              B::GroupHealVitalize, true),
    MakeSpell(74, C::Heal, D::Heal, kElemHoly, 8, 14, 12, 6, 1, K::OrbitSweep, 0.0f, true, kColorWhite,
              B::GroupHealVigor, true),
    MakeSpell(75, C::Heal, D::Utility, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorGreen),
    MakeSpell(76, C::Revive, D::Revive, kElemHoly, 8, 14, 12, 8, 1, K::OrbitSweep, 0.0f, true, kColorGold,
              B::BuffRevive),
    MakeSpell(78, C::AttackSpell, D::DrainHp, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
    MakeSpell(79, C::AttackSpell, D::DrainAp, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
    MakeSpell(80, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::OrbitSweep),
    MakeSpell(81, C::Breath, D::Status, kElemNone, 6, 12, 10, 6, 1, K::WideDramatic, 0.1f, false, kColorGreen, B::None,
              true, 7u),
    MakeSpell(82, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kColorRed, B::BuffSteroids),
    MakeSpell(83, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kColorIce),
    MakeSpell(86, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kColorGold),
    MakeSpell(87, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet, B::None,
              false, 4u),
    MakeSpell(88, C::Debuff, D::Debuff, kElemEarth, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorEarth),
    MakeSpell(91, C::AttackSpell, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::PanTargets, 0.2f, true, kColorRed,
              B::RingFlare),
    MakeSpell(92, C::AttackSpell, D::Damage, kElemFire, 8, 12, 10, 6, 1, K::WideDramatic, 0.3f, true, kColorRed,
              B::None, true),
    MakeSpell(93, C::AttackSpell, D::Damage, kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kColorRed,
              B::None, true),
    MakeSpell(94, C::AttackSpell, D::Damage, kElemFrost, 6, 10, 8, 6, 1, K::PanTargets, 0.1f, true, kColorIce),
    MakeSpell(95, C::AttackSpell, D::Damage, kElemFrost, 8, 12, 10, 6, 1, K::WideDramatic, 0.25f, true, kColorIce,
              B::None, true),
    MakeSpell(96, C::AttackSpell, D::Damage, kElemFrost, 10, 16, 14, 8, 1, K::OrbitSweep, 0.4f, true, kColorIce,
              B::None, true),
    MakeSpell(97, C::AttackSpell, D::Damage, kElemElec, 6, 10, 8, 6, 1, K::PanTargets, 0.15f, true, kColorGold,
              B::BoltChain),
    MakeSpell(98, C::AttackSpell, D::Damage, kElemElec, 8, 12, 10, 6, 1, K::WideDramatic, 0.3f, true, kColorGold,
              B::BoltChain, true),
    MakeSpell(99, C::AttackSpell, D::Damage, kElemElec, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kColorGold,
              B::BoltChain, true),
    MakeSpell(100, C::AttackSpell, D::Damage, kElemWind, 6, 10, 10, 6, 1, K::PanTargets, 0.2f, false, kColorGreen),
    MakeSpell(101, C::AttackSpell, D::Damage, kElemWind, 8, 14, 12, 6, 1, K::WideDramatic, 0.35f, false, kColorGreen,
              B::None, true),
    MakeSpell(102, C::AttackSpell, D::Damage, kElemEarth, 8, 12, 12, 6, 1, K::WideDramatic, 0.45f, true, kColorEarth,
              B::None, true),
    MakeSpell(103, C::AttackSpell, D::Damage, kElemWind | kElemFire, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, true,
              kColorRed, B::None, true),
    MakeSpell(104, C::AttackSpell, D::Damage, kElemWind | kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true,
              kColorRed, B::None, true),
    MakeSpell(105, C::AttackSpell, D::Damage, kElemHoly, 8, 14, 12, 8, 1, K::OrbitSweep, 0.35f, true, kColorWhite,
              B::None, true),
    MakeSpell(106, C::Status, D::Status, kElemNone, 8, 12, 10, 6, 1, K::PanTargets, 0.1f, true, kColorViolet, B::None,
              false, 14u),
    MakeSpell(107, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet, B::None,
              false, 6u),
    MakeSpell(108, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet, B::None,
              false, 5u),
    MakeSpell(109, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet),
    MakeSpell(110, C::AttackSpell, D::Damage, kElemHoly, 10, 18, 16, 8, 1, K::OrbitSweep, 0.55f, true, kColorWhite,
              B::SpikeOrbit, true),
    MakeSpell(111, C::Utility, D::Utility),
    MakeSpell(113, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
    MakeSpell(114, C::AttackSpell, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::PanTargets, 0.25f, true, kColorRed),
    MakeSpell(115, C::Heal, D::Utility, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorGreen),
    MakeSpell(116, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.3f),
    MakeSpell(117, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, false, kColorGreen),
    MakeSpell(118, C::AttackSpell, D::Damage, kElemFire, 6, 10, 8, 6, 1, K::PanTargets, 0.2f, true, kColorRed),
    MakeSpell(120, C::Breath, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::WideDramatic, 0.2f, true, kColorRed, B::None,
              true),
    MakeSpell(121, C::Breath, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorRed, B::None,
              true),
    MakeSpell(122, C::Breath, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorRed, B::None,
              true),
    MakeSpell(123, C::Breath, D::Damage, kElemFrost, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorIce, B::None,
              true),
    MakeSpell(124, C::Breath, D::Damage, kElemElec, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorGold,
              B::BoltChain, true),
    MakeSpell(125, C::Breath, D::Damage, kElemHoly, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kColorWhite, B::None,
              true),
    MakeSpell(126, C::Breath, D::Damage, kElemNone, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kColorViolet,
              B::None, true),
    MakeSpell(129, C::AttackSpell, D::Damage, kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.5f, true, kColorRed,
              B::None, true),
    MakeSpell(130, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorGreen, B::None,
              false, 7u),
    MakeSpell(131, C::DragonSpecial, D::Damage, kElemHoly, 12, 20, 16, 10, 1, K::OrbitSweep, 0.6f, true, kColorGold,
              B::None, true),
    MakeSpell(132, C::DragonSpecial, D::Damage, kElemNone, 10, 18, 14, 8, 1, K::OrbitSweep, 0.5f, true, kColorViolet,
              B::None, true),
    MakeSpell(137, C::DragonSpecial, D::Damage, kElemFire | kElemHoly, 10, 18, 14, 8, 1, K::OrbitSweep, 0.5f, true,
              kColorGold, B::None, true),
    MakeSpell(138, C::DragonSpecial, D::Damage, kElemNone, 10, 16, 16, 8, 1, K::WideDramatic, 0.55f, true, kColorWhite,
              B::None, true),
    MakeSpell(143, C::AttackSpell, D::Damage, kElemElec, 8, 12, 10, 6, 1, K::PanTargets, 0.3f, true, kColorGold,
              B::BoltChain),
    MakeSpell(144, C::AttackSpell, D::Damage, kElemFire, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, true, kColorRed,
              B::None, true),
    MakeSpell(145, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
    MakeSpell(146, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
    MakeSpell(150, C::AttackSpell, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.25f, true, kColorRed),
    MakeSpell(151, C::DragonSpecial, D::Transform, kElemHoly, 12, 20, 14, 10, 1, K::OrbitSweep, 0.5f, true, kColorGold),
    MakeSpell(154, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.35f),
    MakeSpell(158, C::Utility, D::Utility, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster, 0.0f, true, kColorGold),
    MakeSpell(159, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kColorViolet),
    MakeSpell(161, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.2f),
    MakeSpell(162, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
    MakeSpell(166, C::Utility, D::Utility, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
    MakeSpell(167, C::Buff, D::Buff, kElemNone, 8, 12, 10, 6, 1, K::ZoomCaster, 0.3f, true, kColorRed,
              B::BuffLastResort),
    MakeSpell(168, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorGreen),
    MakeSpell(169, C::Heal, D::Heal, kElemHoly, 10, 16, 14, 8, 1, K::OrbitSweep, 0.0f, true, kColorWhite, B::None,
              true),
    MakeSpell(172, C::AttackSpell, D::Damage, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.15f, true, kColorIce),
    MakeSpell(173, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f, false, kColorRed, B::None,
              true),
    MakeSpell(213, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
    MakeSpell(216, C::Utility, D::Steal, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
    MakeSpell(218, C::DragonSpecial, D::Damage, kElemHoly, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kColorWhite,
              B::None, true),
    MakeSpell(219, C::Breath, D::Damage, kElemFire | kElemEarth, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true,
              kColorRed, B::None, true),
    MakeSpell(220, C::Breath, D::Damage, kElemEarth, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kColorEarth, B::None,
              true),
    MakeSpell(222, C::AttackSpell, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kColorRed,
              B::None, true),
    MakeSpell(223, C::AttackSpell, D::Damage, kElemWind, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kColorGreen,
              B::None, true),
    MakeSpell(225, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kColorViolet, B::None,
              false, 5u),
    MakeSpell(226, C::DragonSpecial, D::Damage, kElemFire | kElemEarth, 12, 20, 16, 10, 3, K::OrbitSweep, 0.6f, true,
              kColorRed, B::None, true),
}};

} // namespace

SpellTimelineTable::SpellTimelineTable() : m_entries(kSpellTimelineEntries) {}

const SpellTimelineDef* SpellTimelineTable::Find(u16 effect_id) const noexcept {
    const auto* const it = std::ranges::lower_bound(m_entries, effect_id, {}, &SpellTimelineDef::effect_id);
    if (it != m_entries.end() && it->effect_id == effect_id) return it;
    return nullptr;
}

SpellBridgeSpecs SpellTimelineTable::QueryBridge(const SpellTimelineDef& def) noexcept {
    SpellBridgeSpecs out{};
    switch (def.bmagic_bridge) {
    case SpellBridgeKind::RingEbonfire:
        out.ring = BMagicRules::RingSpec(BMagicRingSpell::Ebonfire);
        break;
    case SpellBridgeKind::RingFlare:
        out.ring = BMagicRules::RingSpec(BMagicRingSpell::Flare);
        break;
    case SpellBridgeKind::BuffCelerity:
        out.buff = BMagicRules::BuffSpec(BMagicBuffSpell::Celerity);
        break;
    case SpellBridgeKind::BuffSteroids:
        out.buff = BMagicRules::BuffSpec(BMagicBuffSpell::Steroids);
        break;
    case SpellBridgeKind::BuffLastResort:
        out.buff = BMagicRules::BuffSpec(BMagicBuffSpell::LastResort);
        break;
    case SpellBridgeKind::BuffRevive:
        out.buff = BMagicRules::BuffSpec(BMagicBuffSpell::Revive);
        break;
    case SpellBridgeKind::GroupHealVitalize:
        out.group_heal = BMagicRules::GroupHealSpec(BMagicGroupHealSpell::Vitalize);
        break;
    case SpellBridgeKind::GroupHealVigor:
        out.group_heal = BMagicRules::GroupHealSpec(BMagicGroupHealSpell::Vigor);
        break;
    case SpellBridgeKind::BoltChain:
    case SpellBridgeKind::SpikeOrbit:
    case SpellBridgeKind::None:
        break;
    }
    return out;
}

BMagicRingSpec SpellTimelineTable::RingSpec(BMagicRingSpell spell) noexcept {
    return BMagicRules::RingSpec(spell);
}

BMagicBuffSpec SpellTimelineTable::BuffSpec(BMagicBuffSpell spell) noexcept {
    return BMagicRules::BuffSpec(spell);
}

BMagicGroupHealSpec SpellTimelineTable::GroupHealSpec(BMagicGroupHealSpell spell) noexcept {
    return BMagicRules::GroupHealSpec(spell);
}

BMagicPaletteFadeStep SpellTimelineTable::StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count,
                                                          u8& mode) noexcept {
    return BMagicRules::StepPaletteFade(direction, count, mode);
}

bool SpellTimelineTable::StepRingExpand(u8& radius_step, u8& shade_level, u8& mode, u8 expand_limit) noexcept {
    return BMagicRules::StepRingExpand(radius_step, shade_level, mode, expand_limit);
}

BMagicBuffSpikeSpinStep SpellTimelineTable::StepBuffSpikeSpin(i32& var0, i32& var1, i32& var2, i32& var5, u8& arg_count,
                                                              u8& timer, u8 param_timer, u8& step) noexcept {
    return BMagicRules::StepBuffSpikeSpin(var0, var1, var2, var5, arg_count, timer, param_timer, step);
}

BMagicBuffSpikeOrbitStep SpellTimelineTable::StepBuffSpikeOrbit(i32 var0, i32& var1, u8& arg_count, u8& param_timer,
                                                                u8& timer) noexcept {
    return BMagicRules::StepBuffSpikeOrbit(var0, var1, arg_count, param_timer, timer);
}

SpellVfxState SpellTimelineTable::InitBridgeVfx(const SpellTimelineDef& def) noexcept {
    SpellVfxState state{};
    state.bridge = def.bmagic_bridge;
    state.specs = QueryBridge(def);
    state.active = def.bmagic_bridge != SpellBridgeKind::None || def.palette_flash;
    state.fade_direction = def.category == SpellCategory::Debuff ? BMagicPaletteFadeDirection::Darken
                                                                 : BMagicPaletteFadeDirection::Brighten;
    state.fade_count = BMagicRules::kPaletteFadeFrames;
    if (def.bmagic_bridge == SpellBridgeKind::SpikeOrbit) {
        state.spike_timer = kSpikeSpinInitialTimer;
    }
    return state;
}

SpellVfxStepResult SpellTimelineTable::StepBridgeVfx(SpellVfxState& state) noexcept {
    SpellVfxStepResult out{};
    if (!state.active || state.finished) return out;

    if (state.fade_count > 0u) {
        const auto fade = BMagicRules::StepPaletteFade(state.fade_direction, state.fade_count, state.fade_mode);
        state.palette_delta = fade.delta;
        out.palette_delta = fade.delta;
    }
    if (state.specs.ring.has_value()) {
        if (state.ring_radius_step < state.specs.ring->expand_limit) {
            (void)BMagicRules::StepRingExpand(state.ring_radius_step, state.ring_shade_level, state.ring_mode,
                                              state.specs.ring->expand_limit);
        }
        out.ring_radius_step = state.ring_radius_step;
        out.ring_shade_level = state.ring_shade_level;
    }
    if (state.bridge == SpellBridgeKind::SpikeOrbit) {
        if (!state.orbiting) {
            const auto spin = BMagicRules::StepBuffSpikeSpin(state.spike_var0, state.spike_var1, state.spike_var2,
                                                             state.spike_var5, state.spike_arg_count, state.spike_timer,
                                                             state.spike_param_timer, state.spike_step);
            state.spike_glow_mask = spin.glow_mask;
            state.spike_play_sound = spin.play_sound;
            if (spin.advanced) state.orbiting = true;
            out.spike_glow_mask = spin.glow_mask;
            out.spike_play_sound = spin.play_sound;
        } else {
            const auto orbit = BMagicRules::StepBuffSpikeOrbit(
                state.spike_var0, state.spike_var1, state.spike_arg_count, state.spike_param_timer, state.spike_timer);
            state.orbit_angle = orbit.angle;
            state.orbit_radius = orbit.radius;
            out.orbit_angle = orbit.angle;
            out.orbit_radius = orbit.radius;
            if (orbit.finished) state.finished = true;
        }
    }
    out.finished = state.finished;
    return out;
}

void SpellPlayback::Start(const SpellTimelineDef& def) noexcept {
    m_def = &def;
    m_phase = SpellPhase::Windup;
    m_frame = 0u;
    m_hits_emitted = 0u;
    m_active = true;
    m_vfx = SpellTimelineTable::InitBridgeVfx(def);
}

void SpellPlayback::Reset() noexcept {
    m_def = nullptr;
    m_phase = SpellPhase::Idle;
    m_frame = 0u;
    m_hits_emitted = 0u;
    m_active = false;
    m_vfx = {};
}

void SpellPlayback::AdvancePhase(SpellFrameCue& cue) noexcept {
    const auto duration = [this]() -> u32 {
        switch (m_phase) {
        case SpellPhase::Windup:
            return m_def->windup_frames;
        case SpellPhase::Cast:
            return m_def->cast_frames;
        case SpellPhase::Impact:
            return m_def->impact_frames;
        case SpellPhase::Recovery:
            return m_def->recovery_frames;
        case SpellPhase::Idle:
        case SpellPhase::Done:
            return 0u;
        }
        return 0u;
    };

    if (m_frame + 1u < duration()) {
        ++m_frame;
        return;
    }

    m_frame = 0u;
    switch (m_phase) {
    case SpellPhase::Windup:
        m_phase = SpellPhase::Cast;
        break;
    case SpellPhase::Cast:
        m_phase = SpellPhase::Impact;
        break;
    case SpellPhase::Impact:
        m_phase = SpellPhase::Recovery;
        break;
    case SpellPhase::Recovery:
        m_phase = SpellPhase::Done;
        m_active = false;
        m_vfx.finished = true;
        cue.completed = true;
        break;
    case SpellPhase::Idle:
    case SpellPhase::Done:
        break;
    }
}

SpellFrameCue SpellPlayback::StepFrame() noexcept {
    SpellFrameCue cue{};
    if (!m_active || m_def == nullptr || m_phase == SpellPhase::Done) return cue;

    cue.phase = m_phase;
    cue.sound_cue_id = m_def->sound_cue_id;
    cue.vfx = SpellTimelineTable::StepBridgeVfx(m_vfx);
    if (m_phase == SpellPhase::Windup && m_frame == 0u) {
        cue.camera_cut = m_def->camera_cut;
        cue.trigger_sound = true;
    }
    if (m_phase == SpellPhase::Impact) {
        cue.shake_magnitude = m_def->camera_shake;
        cue.flash_active = m_def->palette_flash;
        cue.flash_color = m_def->flash_color;
        const u32 total_hits = std::max<u32>(1u, m_def->hit_count);
        const u32 interval = std::max<u32>(1u, m_def->impact_frames / total_hits);
        if (m_hits_emitted < total_hits && (m_frame % interval) == 0u) {
            cue.trigger_impact = true;
            cue.hit_index = m_hits_emitted++;
        }
    }

    AdvancePhase(cue);
    return cue;
}

} // namespace bof3
