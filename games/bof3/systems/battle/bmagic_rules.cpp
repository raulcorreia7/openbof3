#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/assets/schema/types.hpp>

namespace bof3 {

namespace {

constexpr u8 kRingRadiusDecayThreshold = 4u;
constexpr u8 kRingShadeDecayThreshold = 3u;
constexpr u8 kBuffTimerStep = 8u;
constexpr u8 kLastResortTimerMask = 3u;
constexpr u8 kLastResortArgStride = 40u;
constexpr u8 kLastResortArgBase = 17u;
constexpr i32 kSpikeMaxSpeed = 4;
constexpr i32 kSpikeSpeedUpTickMask = 7;
constexpr u8 kSpikeFinalGlowFrames = 5u;
constexpr u8 kSpikeFinalGlowMask = 0x40u;
constexpr u8 kSpikeSpinGlowMask = 0x18u;
constexpr i32 kSpikePostSpinCount = 8;
constexpr i32 kSpikeOrbitAccel = 4;
constexpr u8 kSpikeOrbitPhaseMask = 0x1Fu;
constexpr u16 kSpikeOrbitAngleShift = 7u;
constexpr i32 kSpikeOrbitBaseRadius = 0xB0;
constexpr u8 kSpikeOrbitEndTimer = 0x10u;
constexpr u8 kBoltJoltEffectId = 20u;
constexpr u8 kBoltLightningEffectId = 14u;
constexpr u8 kRandomNibbleMask = 0x0Fu;
constexpr u8 kBoltRiseStep = 4u;
constexpr u8 kBoltRiseLimit = 16u;
constexpr u8 kBoltReleaseFrames = 8u;
constexpr u8 kEnemyBattlerOffset = 3u;

constexpr BMagicRingSpec kEbonfireRingSpec{52u, 6u, 1u, 6u, 16u, false};
constexpr BMagicRingSpec kFlareRingSpec{22u, 6u, 1u, 6u, 16u, true};
constexpr BMagicBuffSpec kCelerityBuffSpec{74u, 16u, 4u, 0u, true, false, false, false};
constexpr BMagicBuffSpec kSteroidsBuffSpec{5u, 16u, 4u, 0u, true, false, true, false};
constexpr BMagicBuffSpec kLastResortBuffSpec{0x47u, 16u, 8u, 0u, false, false, false, false};
constexpr BMagicBuffSpec kReviveBuffSpec{98u, 60u, 0u, 1u, false, true, false, true};
constexpr BMagicGroupHealSpec kVitalizeHealSpec{0x26u, 0u, 28u};
constexpr BMagicGroupHealSpec kVigorHealSpec{0x24u, 1u, 28u};

usize FindFreeSlot(const u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    if (flags_base == nullptr || stride == 0u) {
        return BMagicRules::kNoSlotWide;
    }
    for (usize index = 0u; index < count; ++index) {
        if ((flags_base[index * stride] & in_use_mask) == 0u) {
            return index;
        }
    }
    return BMagicRules::kNoSlotWide;
}

void MarkSlot(u8* flags_base, usize stride, usize index, u8 in_use_mask) noexcept {
    auto& flags = flags_base[index * stride];
    flags = static_cast<u8>(flags | in_use_mask);
}

} // namespace

u8 BMagicRules::AllocFreeSlot(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = FindFreeSlot(flags_base, stride, count, in_use_mask);
    if (index >= static_cast<usize>(kNoSlot)) {
        return kNoSlot;
    }
    MarkSlot(flags_base, stride, index, in_use_mask);
    return static_cast<u8>(index);
}

usize BMagicRules::AllocFreeSlotWide(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = FindFreeSlot(flags_base, stride, count, in_use_mask);
    if (index == kNoSlotWide) {
        return kNoSlotWide;
    }
    MarkSlot(flags_base, stride, index, in_use_mask);
    return index;
}

bool BMagicRules::StepCountdownAdvance(u8& count, u8& mode, u8 reload_count) noexcept {
    count = static_cast<u8>(count - 1u);
    if (count != 0u) {
        return false;
    }
    count = reload_count;
    mode = static_cast<u8>(mode + 1u);
    return true;
}

BMagicPaletteFadeStep BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count, u8& mode) noexcept {
    BMagicPaletteFadeStep result{};
    result.delta = (direction == BMagicPaletteFadeDirection::Brighten) ? i8{1} : i8{-1};
    count = static_cast<u8>(count - 1u);
    if (count == 0u) {
        mode = static_cast<u8>(mode + 1u);
        result.finished = true;
    }
    return result;
}

bool BMagicRules::StepWaitBelowThreshold(u8 live_count, u8 threshold, u8& arg_count, u8& mode) noexcept {
    if (live_count >= threshold) {
        return false;
    }
    arg_count = kPaletteFadeFrames;
    mode = static_cast<u8>(mode + 1u);
    return true;
}

u8 BMagicRules::SparkleLaunchDelay(u8 delay_step, u8 index) noexcept {
    return static_cast<u8>((delay_step * static_cast<u8>(index >> 2u)) + 1u);
}

BMagicRingSpec BMagicRules::RingSpec(BMagicRingSpell spell) noexcept {
    switch (spell) {
    case BMagicRingSpell::Ebonfire:
        return kEbonfireRingSpec;
    case BMagicRingSpell::Flare:
        return kFlareRingSpec;
    }
    return {};
}

bool BMagicRules::StepRingExpand(u8& radius_step, u8& shade_level, u8& mode, u8 expand_limit) noexcept {
    radius_step = static_cast<u8>(radius_step + 1u);
    shade_level = static_cast<u8>(shade_level + 1u);
    if (radius_step == expand_limit) {
        mode = static_cast<u8>(mode + 1u);
        return true;
    }
    return false;
}

bool BMagicRules::StepRingEnd(u8 live_rings, u8& radius_step, u8& shade_level) noexcept {
    if (live_rings < kRingRadiusDecayThreshold && radius_step != 0u) {
        radius_step = static_cast<u8>(radius_step - 1u);
    }
    if (live_rings < kRingShadeDecayThreshold && shade_level != 0u) {
        shade_level = static_cast<u8>(shade_level - 1u);
    }
    return shade_level == 0u && live_rings == 0u;
}

BMagicBuffSpec BMagicRules::BuffSpec(BMagicBuffSpell spell) noexcept {
    switch (spell) {
    case BMagicBuffSpell::Celerity:
        return kCelerityBuffSpec;
    case BMagicBuffSpell::Steroids:
        return kSteroidsBuffSpec;
    case BMagicBuffSpell::LastResort:
        return kLastResortBuffSpec;
    case BMagicBuffSpell::Revive:
        return kReviveBuffSpec;
    }
    return {};
}

BMagicBuffChildInit BMagicRules::BuffChildInit(BMagicBuffSpell spell, u8 index) noexcept {
    switch (spell) {
    case BMagicBuffSpell::Celerity:
        return {.param_timer = static_cast<u8>(index * kBuffTimerStep),
                .arg_count = static_cast<u8>((index * kBuffTimerStep) + 1u),
                .pick_vars = index,
                .set_pick_vars = true,
                .copy_owner_pos = false,
                .copy_owner_count_to_timer = true};
    case BMagicBuffSpell::Steroids:
        return {.param_timer = static_cast<u8>(index * kBuffTimerStep),
                .arg_count = static_cast<u8>((index * kBuffTimerStep) + 1u),
                .pick_vars = 0u,
                .set_pick_vars = false,
                .copy_owner_pos = false,
                .copy_owner_count_to_timer = true};
    case BMagicBuffSpell::LastResort:
        return {.param_timer = static_cast<u8>((index & kLastResortTimerMask) * kBuffTimerStep),
                .arg_count = static_cast<u8>(((index >> 2u) * kLastResortArgStride) + kLastResortArgBase),
                .pick_vars = 0u,
                .set_pick_vars = false,
                .copy_owner_pos = true,
                .copy_owner_count_to_timer = false};
    case BMagicBuffSpell::Revive:
        return {};
    }
    return {};
}

BMagicBuffSpikeSpinStep BMagicRules::StepBuffSpikeSpin(i32& var0, i32& var1, i32& var2, i32& var5, u8& arg_count,
                                                       u8& timer, u8 param_timer, u8& step) noexcept {
    BMagicBuffSpikeSpinStep result{};
    result.glow_mask =
        (var0 == kSpikeMaxSpeed && timer < kSpikeFinalGlowFrames) ? kSpikeFinalGlowMask : kSpikeSpinGlowMask;
    if (var0 < kSpikeMaxSpeed) {
        var1 += 1;
        if ((var1 & kSpikeSpeedUpTickMask) == 0) {
            var0 += 1;
        }
    }
    arg_count = static_cast<u8>(arg_count + static_cast<u8>(var0));
    if (var0 == kSpikeMaxSpeed) {
        timer = static_cast<u8>(timer - 1u);
        if (timer == 0u) {
            result.play_sound = (param_timer == 0u);
            var1 = kSpikePostSpinCount;
            var2 = kSpikePostSpinCount;
            var5 = kSpikePostSpinCount;
            step = static_cast<u8>(step + 1u);
            result.advanced = true;
        }
    }
    return result;
}

BMagicBuffSpikeOrbitStep BMagicRules::StepBuffSpikeOrbit(i32 var0, i32& var1, u8& arg_count, u8& param_timer,
                                                         u8& timer) noexcept {
    var1 += kSpikeOrbitAccel;
    arg_count = static_cast<u8>(arg_count + static_cast<u8>(var0));
    param_timer = static_cast<u8>(param_timer + 2u);
    const auto phase = static_cast<u16>(param_timer & kSpikeOrbitPhaseMask);
    const auto angle = static_cast<i16>(phase << kSpikeOrbitAngleShift);
    const i32 radius = (static_cast<i32>(timer) * var1) + kSpikeOrbitBaseRadius;
    timer = static_cast<u8>(timer + 1u);
    return {.angle = angle, .radius = radius, .finished = (timer == kSpikeOrbitEndTimer)};
}

u8 BMagicRules::BoltChildEffectId(BMagicBoltSpell spell) noexcept {
    switch (spell) {
    case BMagicBoltSpell::Jolt:
        return kBoltJoltEffectId;
    case BMagicBoltSpell::Lightning:
        return kBoltLightningEffectId;
    }
    return 0u;
}

bool BMagicRules::StepCountdownPickRandom(u8& arg_count, u8& param_timer, u8& timer, u8& step,
                                          u8 random_nibble) noexcept {
    arg_count = static_cast<u8>(arg_count - 1u);
    if (arg_count != 0u) {
        return false;
    }
    param_timer = static_cast<u8>(random_nibble & kRandomNibbleMask);
    arg_count = 0u;
    timer = 0u;
    step = static_cast<u8>(step + 1u);
    return true;
}

bool BMagicRules::StepBoltRise(u8& param_timer, u8& timer, u8& arg_count, u8& step) noexcept {
    param_timer = static_cast<u8>(param_timer + 1u);
    timer = static_cast<u8>(timer + kBoltRiseStep);
    if (timer != kBoltRiseLimit) {
        return false;
    }
    arg_count = kBoltReleaseFrames;
    step = static_cast<u8>(step + 1u);
    return true;
}

bool BMagicRules::StepReleaseTarget(u8& param_timer, u8& arg_count, u8& step) noexcept {
    param_timer = static_cast<u8>(param_timer + 1u);
    arg_count = static_cast<u8>(arg_count - 1u);
    if (arg_count != 0u) {
        return false;
    }
    step = static_cast<u8>(step + 1u);
    return true;
}

u8 BMagicRules::TargetBattlerId(bool enemy_side, u8 sub_battler) noexcept {
    return enemy_side ? static_cast<u8>(sub_battler + kEnemyBattlerOffset) : sub_battler;
}

BMagicGroupHealSpec BMagicRules::GroupHealSpec(BMagicGroupHealSpell spell) noexcept {
    switch (spell) {
    case BMagicGroupHealSpell::Vitalize:
        return kVitalizeHealSpec;
    case BMagicGroupHealSpell::Vigor:
        return kVigorHealSpec;
    }
    return {};
}

bool BMagicRules::ShouldFinishOnZeroTick(u8 live_count, u8 busy_count) noexcept {
    return live_count == 0u && busy_count == 0u;
}

} // namespace bof3
