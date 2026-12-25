#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstddef>
#include <cstdint>

namespace bof3 {

// The stream signals its owning task once it has reached full length.
// The task starts the puff and shade actors on its next dispatch.
struct WhelpBreath {
    enum class Actor : u8 { Play, Loop, Puffs, Shade };
    enum class Owner : u8 { Caster, Task };
    struct Stream {
        u8 segments, ticks, step, task_signal;
    };

    static constexpr u8 kDefaultAimDelayTicks = 4u;
    static constexpr u8 kDefaultGrowthTicks = 8u;
    static constexpr u8 kDefaultSegmentsPerTick = 3u;

    u8 aim_delay{kDefaultAimDelayTicks};
    u8 growth_ticks{kDefaultGrowthTicks};
    u8 segments_per_tick{kDefaultSegmentsPerTick};

    template <class Spawn> void Start(u8 facing, Spawn spawn) const {
        spawn(Actor::Play, Owner::Caster);
        if ((facing & 2u) == 0u) spawn(Actor::Loop, Owner::Caster);
    }

    [[nodiscard]] Stream Grow(Stream stream) const noexcept {
        stream.segments += segments_per_tick;
        if (++stream.ticks == growth_ticks) {
            stream.task_signal = 1u;
            ++stream.step;
        }
        return stream;
    }

    template <class Spawn> void WaitGrown(u8 signal, u8& mode, Spawn spawn) const {
        if (signal != 1u) return;
        spawn(Actor::Puffs, Owner::Task);
        spawn(Actor::Shade, Owner::Task);
        ++mode;
    }
};

enum class BMagicPaletteFadeDirection : u8 {
    Brighten = 0,
    Darken = 1,
};

struct BMagicPaletteFadeStep {
    i8 delta{};
    bool finished{};
};

enum class BMagicRingSpell : u8 {
    Ebonfire = 0,
    Flare = 1,
};

struct BMagicRingSpec {
    u8 effect_id{};
    u8 band_count{};
    u8 first_delay{};
    u8 stagger{};
    u8 expand_limit{};
    bool apply_damage_before_sound{};
};

enum class BMagicBuffSpell : u8 {
    Celerity = 0,
    Steroids = 1,
    LastResort = 2,
    Revive = 3,
};

struct BMagicBuffSpec {
    u8 effect_id{};
    u8 initial_count{};
    u8 child_count{};
    u8 root_arg_count{};
    bool copy_palette{};
    bool copy_revive_palettes{};
    bool copy_variant_to_children{};
    bool clear_local_pool{};
};

struct BMagicBuffChildInit {
    u8 param_timer{};
    u8 arg_count{};
    u8 pick_vars{};
    bool set_pick_vars{};
    bool copy_owner_pos{};
    bool copy_owner_count_to_timer{};
};

struct BMagicBuffSpikeSpinStep {
    u8 glow_mask{};
    bool play_sound{};
    bool advanced{};
};

struct BMagicBuffSpikeOrbitStep {
    i16 angle{};
    i32 radius{};
    bool finished{};
};

enum class BMagicBoltSpell : u8 {
    Jolt = 0,
    Lightning = 1,
};

enum class BMagicGroupHealSpell : u8 {
    Vitalize = 0,
    Vigor = 1,
};

struct BMagicGroupHealSpec {
    u8 fade_handler_id{};
    u8 task_variant{};
    u8 stagger_frames{};
};

// Stateless battle-magic family rules shared by native simulation and the
// transitional overlay adapters.
class BMagicRules {
public:
    static constexpr u8 kNoSlot = 0xFFu;
    static constexpr usize kNoSlotWide = static_cast<usize>(-1);
    static constexpr u8 kPaletteFadeFrames = 8u;
    static constexpr u8 kSparkleWaitThreshold = 5u;
    static constexpr u8 kBoltStaggerFrames = 10u;

    // Claims the first free slot in an arbitrarily sized record pool whose
    // flags byte sits at `flags_base + index * stride`. Returns kNoSlot without
    // mutating the pool when the first free slot cannot be represented.
    [[nodiscard]] static u8 AllocFreeSlot(u8* flags_base, usize stride, usize count, u8 in_use_mask = 1u) noexcept;

    // Wide variant for pools whose slot index does not fit in the byte API.
    [[nodiscard]] static usize AllocFreeSlotWide(u8* flags_base, usize stride, usize count,
                                                 u8 in_use_mask = 1u) noexcept;

    [[nodiscard]] static bool StepCountdownAdvance(u8& count, u8& mode, u8 reload_count) noexcept;

    [[nodiscard]] static BMagicPaletteFadeStep StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count,
                                                               u8& mode) noexcept;

    [[nodiscard]] static bool StepWaitBelowThreshold(u8 live_count, u8 threshold, u8& arg_count, u8& mode) noexcept;

    [[nodiscard]] static u8 SparkleLaunchDelay(u8 delay_step, u8 index) noexcept;

    [[nodiscard]] static BMagicRingSpec RingSpec(BMagicRingSpell spell) noexcept;

    [[nodiscard]] static bool StepRingExpand(u8& radius_step, u8& shade_level, u8& mode, u8 expand_limit) noexcept;

    [[nodiscard]] static bool StepRingEnd(u8 live_rings, u8& radius_step, u8& shade_level) noexcept;

    [[nodiscard]] static BMagicBuffSpec BuffSpec(BMagicBuffSpell spell) noexcept;

    [[nodiscard]] static BMagicBuffChildInit BuffChildInit(BMagicBuffSpell spell, u8 index) noexcept;

    [[nodiscard]] static BMagicBuffSpikeSpinStep StepBuffSpikeSpin(i32& var0, i32& var1, i32& var2, i32& var5,
                                                                   u8& arg_count, u8& timer, u8 param_timer,
                                                                   u8& step) noexcept;

    [[nodiscard]] static BMagicBuffSpikeOrbitStep StepBuffSpikeOrbit(i32 var0, i32& var1, u8& arg_count,
                                                                     u8& param_timer, u8& timer) noexcept;

    template <class Blocked, class Spawn>
    [[nodiscard]] static u8 SpawnBolts(BMagicBoltSpell spell, u8 first, u8 count, Blocked blocked, Spawn spawn) {
        const auto effect = BoltChildEffectId(spell);
        u8 last_slot = 0;
        spawn_at_targets(first, count, kBoltStaggerFrames, blocked,
                         [&](u8 index, u8 battler, u8 delay) { last_slot = spawn(effect, index, battler, delay); });
        return last_slot;
    }

    template <class Blocked, class Spawn>
    static void SpawnHeals(BMagicGroupHealSpell spell, u8 first, u8 count, u8& variant, Blocked blocked, Spawn spawn) {
        const auto spec = GroupHealSpec(spell);
        variant = spec.task_variant;
        spawn_at_targets(first, count, spec.stagger_frames, blocked,
                         [&](u8, u8 battler, u8 delay) { spawn(spec.fade_handler_id, battler, delay); });
    }

    [[nodiscard]] static u8 BoltChildEffectId(BMagicBoltSpell spell) noexcept;

    [[nodiscard]] static bool StepCountdownPickRandom(u8& arg_count, u8& param_timer, u8& timer, u8& step,
                                                      u8 random_nibble) noexcept;

    [[nodiscard]] static bool StepBoltRise(u8& param_timer, u8& timer, u8& arg_count, u8& step) noexcept;

    // Retail Effect_ReleaseTarget increments param.timer every release tick
    // before decrementing arg.count so bolt flicker keeps animating until end.
    [[nodiscard]] static bool StepReleaseTarget(u8& param_timer, u8& arg_count, u8& step) noexcept;

    [[nodiscard]] static u8 TargetBattlerId(bool enemy_side, u8 sub_battler) noexcept;

    [[nodiscard]] static BMagicGroupHealSpec GroupHealSpec(BMagicGroupHealSpell spell) noexcept;

    [[nodiscard]] static bool ShouldFinishOnZeroTick(u8 live_count, u8 busy_count = 0u) noexcept;

private:
    // A successful target consumes one stagger interval. Probe each slot only
    // after the preceding child's allocation and live-count update.
    template <class Blocked, class Spawn>
    static void SpawnAtTargets(u8 first, u8 count, u8 stagger, Blocked blocked, Spawn spawn) {
        u8 delay = 1u;
        for (u8 index = 0; index < count; ++index) {
            const auto battler = static_cast<u8>(first + index);
            if (blocked(battler)) {
                continue;
            }
            spawn(index, battler, delay);
            delay = static_cast<u8>(delay + stagger);
        }
    }
};

} // namespace bof3
