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

constexpr SpellTimelineDef MakeSpell(u16 id, SpellCategory cat, SpellDispatchKind dispatch, u16 elem = kElemNone,
                                     u8 windup = 6u, u8 cast = 10u, u8 impact = 8u, u8 recovery = 6u, u8 hits = 1u,
                                     SpellCameraCue cam = SpellCameraCue::PanTargets, f32 shake = 0.0f,
                                     bool flash = false, Vec4 flash_col = {1.0f, 1.0f, 1.0f, 0.4f},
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
        .billboard_fx_id = static_cast<u16>(0x1000u + id),
        .sound_cue_id = static_cast<u16>(0x0300u + id),
        .bmagic_bridge = bridge,
        .target_all_default = target_all,
        .default_status_bit = status_bit,
    };
}

// All 124 bmagic overlay effect IDs verified against bof3-decomp origin/enhanced:src/overlays/bmagic/magicNNN/.
// Display names are resolved from GameContent::abilities by effect/ability ID.
constexpr std::array<SpellTimelineDef, kSpellTimelineCount> BuildSpellTable() noexcept {
    using C = SpellCategory;
    using D = SpellDispatchKind;
    using K = SpellCameraCue;
    using B = SpellBridgeKind;
    constexpr Vec4 kRed{1.0f, 0.35f, 0.2f, 0.55f};
    constexpr Vec4 kIce{0.4f, 0.85f, 1.0f, 0.5f};
    constexpr Vec4 kGold{1.0f, 0.92f, 0.45f, 0.55f};
    constexpr Vec4 kViolet{0.65f, 0.35f, 0.95f, 0.5f};
    constexpr Vec4 kGreen{0.35f, 1.0f, 0.5f, 0.45f};
    constexpr Vec4 kWhite{1.0f, 1.0f, 1.0f, 0.6f};
    constexpr Vec4 kEarth{0.85f, 0.65f, 0.35f, 0.5f};

    return {{
        MakeSpell(1, C::PhysicalSkill, D::Damage, kElemNone, 6, 8, 8, 6, 1, K::PanTargets, 0.3f),
        MakeSpell(2, C::PhysicalSkill, D::Damage),
        MakeSpell(3, C::PhysicalSkill, D::Damage, kElemNone, 5, 8, 12, 6, 5, K::ZoomCaster, 0.25f),
        MakeSpell(4, C::PhysicalSkill, D::Damage, kElemFire | kElemFrost | kElemElec),
        MakeSpell(6, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f),
        MakeSpell(8, C::PhysicalSkill, D::Damage),
        MakeSpell(9, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kGreen, B::None,
                  false, 7u),
        MakeSpell(10, C::Debuff, D::Debuff),
        MakeSpell(12, C::PhysicalSkill, D::Damage, kElemNone, 4, 8, 12, 6, 3, K::ZoomCaster, 0.2f),
        MakeSpell(13, C::PhysicalSkill, D::Damage, kElemNone, 5, 8, 8, 6, 1, K::PanTargets, 0.1f),
        MakeSpell(15, C::PhysicalSkill, D::Damage, kElemNone, 5, 9, 8, 6, 1, K::ZoomCaster, 0.2f),
        MakeSpell(17, C::AttackSpell, D::Damage, kElemHoly, 8, 12, 10, 6, 1, K::OrbitSweep, 0.3f, true, kViolet),
        MakeSpell(20, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.35f),
        MakeSpell(21, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.3f),
        MakeSpell(38, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.15f, true, kRed, B::None, true),
        MakeSpell(39, C::Buff, D::Buff, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
        MakeSpell(40, C::Buff, D::Buff, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
        MakeSpell(41, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f, true, kRed, B::None, false,
                  10u),
        MakeSpell(42, C::Buff, D::Buff, kElemNone, 6, 8, 6, 6, 1, K::ZoomCaster),
        MakeSpell(43, C::Buff, D::Buff, kElemHoly, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kWhite, B::None, true),
        MakeSpell(44, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kViolet, B::None,
                  false, 8u),
        MakeSpell(45, C::PhysicalSkill, D::Damage, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
        MakeSpell(46, C::Breath, D::Damage, kElemFire, 6, 12, 10, 6, 1, K::WideDramatic, 0.25f, true, kRed, B::None,
                  true),
        MakeSpell(48, C::Breath, D::Status, kElemNone, 6, 12, 10, 6, 1, K::WideDramatic, 0.0f, false, kViolet, B::None,
                  true, 6u),
        MakeSpell(50, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kGreen, B::None,
                  true, 6u),
        MakeSpell(52, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kGold, B::None,
                  false, 11u),
        MakeSpell(53, C::AttackSpell, D::Damage, kElemFire, 8, 12, 10, 6, 1, K::WideDramatic, 0.35f, true, kRed,
                  B::None, true),
        MakeSpell(54, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.2f, false, kWhite, B::None,
                  true),
        MakeSpell(55, C::AttackSpell, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::OrbitSweep, 0.4f, true, kViolet,
                  B::RingEbonfire, true),
        MakeSpell(56, C::Utility, D::Damage, kElemNone, 8, 12, 12, 8, 1, K::WideDramatic, 0.45f, true, kRed, B::None,
                  true),
        MakeSpell(57, C::PhysicalSkill, D::Damage, kElemNone, 5, 10, 12, 6, 4, K::PanTargets, 0.2f),
        MakeSpell(58, C::Utility, D::Debuff, kElemHoly, 6, 12, 10, 6, 1, K::OrbitSweep, 0.0f, true, kWhite, B::None,
                  true),
        MakeSpell(59, C::AttackSpell, D::Damage, kElemWind, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, false, kGreen,
                  B::None, true),
        MakeSpell(60, C::Utility, D::Identify, kElemNone, 4, 8, 6, 4, 1, K::PanTargets),
        MakeSpell(62, C::Buff, D::Buff, kElemNone, 6, 12, 8, 6, 1, K::ZoomCaster, 0.0f, true, kGold, B::BuffCelerity,
                  true),
        MakeSpell(63, C::Status, D::Status, kElemNone, 8, 12, 10, 6, 1, K::PanTargets, 0.25f, true, kViolet, B::None,
                  false, 14u),
        MakeSpell(64, C::Transform, D::Transform, kElemNone, 10, 18, 12, 8, 1, K::ZoomCaster, 0.35f, true, kRed),
        MakeSpell(65, C::Utility, D::Steal, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
        MakeSpell(66, C::AttackSpell, D::Damage, kElemFrost, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kIce,
                  B::None, true),
        MakeSpell(67, C::Debuff, D::Debuff, kElemFrost, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kIce),
        MakeSpell(68, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster),
        MakeSpell(69, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet),
        MakeSpell(70, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kGreen),
        MakeSpell(71, C::Heal, D::Heal, kElemHoly, 6, 12, 10, 6, 1, K::PanTargets, 0.0f, true, kGreen),
        MakeSpell(72, C::Heal, D::Heal, kElemHoly, 8, 12, 10, 6, 1, K::PanTargets, 0.0f, true, kWhite),
        MakeSpell(73, C::Heal, D::Heal, kElemHoly, 8, 12, 12, 6, 1, K::OrbitSweep, 0.0f, true, kGreen,
                  B::GroupHealVitalize, true),
        MakeSpell(74, C::Heal, D::Heal, kElemHoly, 8, 14, 12, 6, 1, K::OrbitSweep, 0.0f, true, kWhite,
                  B::GroupHealVigor, true),
        MakeSpell(75, C::Heal, D::Utility, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kGreen),
        MakeSpell(76, C::Revive, D::Revive, kElemHoly, 8, 14, 12, 8, 1, K::OrbitSweep, 0.0f, true, kGold,
                  B::BuffRevive),
        MakeSpell(78, C::AttackSpell, D::DrainHp, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
        MakeSpell(79, C::AttackSpell, D::DrainAp, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
        MakeSpell(80, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::OrbitSweep),
        MakeSpell(81, C::Breath, D::Status, kElemNone, 6, 12, 10, 6, 1, K::WideDramatic, 0.1f, false, kGreen, B::None,
                  true, 7u),
        MakeSpell(82, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kRed, B::BuffSteroids),
        MakeSpell(83, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kIce),
        MakeSpell(86, C::Buff, D::Buff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, true, kGold),
        MakeSpell(87, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet, B::None,
                  false, 4u),
        MakeSpell(88, C::Debuff, D::Debuff, kElemEarth, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kEarth),
        MakeSpell(91, C::AttackSpell, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::PanTargets, 0.2f, true, kRed,
                  B::RingFlare),
        MakeSpell(92, C::AttackSpell, D::Damage, kElemFire, 8, 12, 10, 6, 1, K::WideDramatic, 0.3f, true, kRed, B::None,
                  true),
        MakeSpell(93, C::AttackSpell, D::Damage, kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kRed, B::None,
                  true),
        MakeSpell(94, C::AttackSpell, D::Damage, kElemFrost, 6, 10, 8, 6, 1, K::PanTargets, 0.1f, true, kIce),
        MakeSpell(95, C::AttackSpell, D::Damage, kElemFrost, 8, 12, 10, 6, 1, K::WideDramatic, 0.25f, true, kIce,
                  B::None, true),
        MakeSpell(96, C::AttackSpell, D::Damage, kElemFrost, 10, 16, 14, 8, 1, K::OrbitSweep, 0.4f, true, kIce, B::None,
                  true),
        MakeSpell(97, C::AttackSpell, D::Damage, kElemElec, 6, 10, 8, 6, 1, K::PanTargets, 0.15f, true, kGold,
                  B::BoltChain),
        MakeSpell(98, C::AttackSpell, D::Damage, kElemElec, 8, 12, 10, 6, 1, K::WideDramatic, 0.3f, true, kGold,
                  B::BoltChain, true),
        MakeSpell(99, C::AttackSpell, D::Damage, kElemElec, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kGold,
                  B::BoltChain, true),
        MakeSpell(100, C::AttackSpell, D::Damage, kElemWind, 6, 10, 10, 6, 1, K::PanTargets, 0.2f, false, kGreen),
        MakeSpell(101, C::AttackSpell, D::Damage, kElemWind, 8, 14, 12, 6, 1, K::WideDramatic, 0.35f, false, kGreen,
                  B::None, true),
        MakeSpell(102, C::AttackSpell, D::Damage, kElemEarth, 8, 12, 12, 6, 1, K::WideDramatic, 0.45f, true, kEarth,
                  B::None, true),
        MakeSpell(103, C::AttackSpell, D::Damage, kElemWind | kElemFire, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, true,
                  kRed, B::None, true),
        MakeSpell(104, C::AttackSpell, D::Damage, kElemWind | kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true,
                  kRed, B::None, true),
        MakeSpell(105, C::AttackSpell, D::Damage, kElemHoly, 8, 14, 12, 8, 1, K::OrbitSweep, 0.35f, true, kWhite,
                  B::None, true),
        MakeSpell(106, C::Status, D::Status, kElemNone, 8, 12, 10, 6, 1, K::PanTargets, 0.1f, true, kViolet, B::None,
                  false, 14u),
        MakeSpell(107, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet, B::None,
                  false, 6u),
        MakeSpell(108, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet, B::None,
                  false, 5u),
        MakeSpell(109, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet),
        MakeSpell(110, C::AttackSpell, D::Damage, kElemHoly, 10, 18, 16, 8, 1, K::OrbitSweep, 0.55f, true, kWhite,
                  B::SpikeOrbit, true),
        MakeSpell(111, C::Utility, D::Utility),
        MakeSpell(113, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
        MakeSpell(114, C::AttackSpell, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::PanTargets, 0.25f, true, kRed),
        MakeSpell(115, C::Heal, D::Utility, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kGreen),
        MakeSpell(116, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.3f),
        MakeSpell(117, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::ZoomCaster, 0.0f, false, kGreen),
        MakeSpell(118, C::AttackSpell, D::Damage, kElemFire, 6, 10, 8, 6, 1, K::PanTargets, 0.2f, true, kRed),
        MakeSpell(120, C::Breath, D::Damage, kElemFire, 6, 10, 10, 6, 1, K::WideDramatic, 0.2f, true, kRed, B::None,
                  true),
        MakeSpell(121, C::Breath, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kRed, B::None,
                  true),
        MakeSpell(122, C::Breath, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kRed, B::None,
                  true),
        MakeSpell(123, C::Breath, D::Damage, kElemFrost, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kIce, B::None,
                  true),
        MakeSpell(124, C::Breath, D::Damage, kElemElec, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kGold,
                  B::BoltChain, true),
        MakeSpell(125, C::Breath, D::Damage, kElemHoly, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kWhite, B::None,
                  true),
        MakeSpell(126, C::Breath, D::Damage, kElemNone, 8, 14, 12, 8, 1, K::WideDramatic, 0.35f, true, kViolet, B::None,
                  true),
        MakeSpell(129, C::AttackSpell, D::Damage, kElemFire, 10, 16, 14, 8, 1, K::OrbitSweep, 0.5f, true, kRed, B::None,
                  true),
        MakeSpell(130, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kGreen, B::None,
                  false, 7u),
        MakeSpell(131, C::DragonSpecial, D::Damage, kElemHoly, 12, 20, 16, 10, 1, K::OrbitSweep, 0.6f, true, kGold,
                  B::None, true),
        MakeSpell(132, C::DragonSpecial, D::Damage, kElemNone, 10, 18, 14, 8, 1, K::OrbitSweep, 0.5f, true, kViolet,
                  B::None, true),
        MakeSpell(137, C::DragonSpecial, D::Damage, kElemFire | kElemHoly, 10, 18, 14, 8, 1, K::OrbitSweep, 0.5f, true,
                  kGold, B::None, true),
        MakeSpell(138, C::DragonSpecial, D::Damage, kElemNone, 10, 16, 16, 8, 1, K::WideDramatic, 0.55f, true, kWhite,
                  B::None, true),
        MakeSpell(143, C::AttackSpell, D::Damage, kElemElec, 8, 12, 10, 6, 1, K::PanTargets, 0.3f, true, kGold,
                  B::BoltChain),
        MakeSpell(144, C::AttackSpell, D::Damage, kElemFire, 8, 12, 12, 6, 1, K::WideDramatic, 0.3f, true, kRed,
                  B::None, true),
        MakeSpell(145, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
        MakeSpell(146, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
        MakeSpell(150, C::AttackSpell, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.25f, true, kRed),
        MakeSpell(151, C::DragonSpecial, D::Transform, kElemHoly, 12, 20, 14, 10, 1, K::OrbitSweep, 0.5f, true, kGold),
        MakeSpell(154, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::ZoomCaster, 0.35f),
        MakeSpell(158, C::Utility, D::Utility, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster, 0.0f, true, kGold),
        MakeSpell(159, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, false, kViolet),
        MakeSpell(161, C::PhysicalSkill, D::Damage, kElemNone, 6, 10, 10, 6, 1, K::PanTargets, 0.2f),
        MakeSpell(162, C::Utility, D::Utility, kElemNone, 6, 10, 8, 6, 1, K::PanTargets),
        MakeSpell(166, C::Utility, D::Utility, kElemNone, 6, 10, 6, 6, 1, K::ZoomCaster),
        MakeSpell(167, C::Buff, D::Buff, kElemNone, 8, 12, 10, 6, 1, K::ZoomCaster, 0.3f, true, kRed,
                  B::BuffLastResort),
        MakeSpell(168, C::Heal, D::Heal, kElemHoly, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kGreen),
        MakeSpell(169, C::Heal, D::Heal, kElemHoly, 10, 16, 14, 8, 1, K::OrbitSweep, 0.0f, true, kWhite, B::None, true),
        MakeSpell(172, C::AttackSpell, D::Damage, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.15f, true, kIce),
        MakeSpell(173, C::Debuff, D::Debuff, kElemNone, 6, 10, 8, 6, 1, K::ZoomCaster, 0.2f, false, kRed, B::None,
                  true),
        MakeSpell(213, C::Utility, D::Utility, kElemNone, 2, 4, 2, 2, 1, K::None),
        MakeSpell(216, C::Utility, D::Steal, kElemNone, 4, 8, 6, 6, 1, K::PanTargets),
        MakeSpell(218, C::DragonSpecial, D::Damage, kElemHoly, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kWhite,
                  B::None, true),
        MakeSpell(219, C::Breath, D::Damage, kElemFire | kElemEarth, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kRed,
                  B::None, true),
        MakeSpell(220, C::Breath, D::Damage, kElemEarth, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kEarth, B::None,
                  true),
        MakeSpell(222, C::AttackSpell, D::Damage, kElemFire, 8, 14, 12, 8, 1, K::WideDramatic, 0.4f, true, kRed,
                  B::None, true),
        MakeSpell(223, C::AttackSpell, D::Damage, kElemWind, 10, 16, 14, 8, 1, K::OrbitSweep, 0.45f, true, kGreen,
                  B::None, true),
        MakeSpell(225, C::Status, D::Status, kElemNone, 6, 10, 8, 6, 1, K::PanTargets, 0.0f, true, kViolet, B::None,
                  false, 5u),
        MakeSpell(226, C::DragonSpecial, D::Damage, kElemFire | kElemEarth, 12, 20, 16, 10, 3, K::OrbitSweep, 0.6f,
                  true, kRed, B::None, true),
    }};
}

} // namespace

SpellTimelineTable::SpellTimelineTable() : m_entries(BuildSpellTable()) {}

const SpellTimelineDef* SpellTimelineTable::Find(u16 effect_id) const noexcept {
    const auto it = std::ranges::lower_bound(m_entries, effect_id, {}, &SpellTimelineDef::effect_id);
    if (it != m_entries.end() && it->effect_id == effect_id) return &(*it);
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

void SpellPlayback::Start(const SpellTimelineDef& def) noexcept {
    m_def = &def;
    m_phase = SpellPhase::Windup;
    m_frame = 0u;
    m_hits_emitted = 0u;
    m_active = true;
}

void SpellPlayback::Reset() noexcept {
    m_def = nullptr;
    m_phase = SpellPhase::Idle;
    m_frame = 0u;
    m_hits_emitted = 0u;
    m_active = false;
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
