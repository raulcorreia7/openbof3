#pragma once

#include <cstddef>
#include <cstdint>

namespace bof3 {

// The stream signals its owning task once it has reached full length.
// The task starts the puff and shade actors on its next dispatch.
struct WhelpBreath {
    enum class Actor : std::uint8_t { Play, Loop, Puffs, Shade };
    enum class Owner : std::uint8_t { Caster, Task };
    struct Stream {
        std::uint8_t segments, ticks, step, task_signal;
    };

    std::uint8_t aim_delay{4};
    std::uint8_t growth_ticks{8};
    std::uint8_t segments_per_tick{3};

    template <class Spawn> void start(std::uint8_t facing, Spawn spawn) const {
        spawn(Actor::Play, Owner::Caster);
        if ((facing & 2u) == 0u) spawn(Actor::Loop, Owner::Caster);
    }

    [[nodiscard]] Stream grow(Stream stream) const noexcept {
        stream.segments += segments_per_tick;
        if (++stream.ticks == growth_ticks) {
            stream.task_signal = 1u;
            ++stream.step;
        }
        return stream;
    }

    template <class Spawn> void wait_grown(std::uint8_t signal, std::uint8_t& mode, Spawn spawn) const {
        if (signal != 1u) return;
        spawn(Actor::Puffs, Owner::Task);
        spawn(Actor::Shade, Owner::Task);
        ++mode;
    }
};

enum class BMagicPaletteFadeDirection : std::uint8_t {
    Brighten = 0,
    Darken = 1,
};

struct BMagicPaletteFadeStep {
    std::int8_t delta{};
    bool finished{};
};

enum class BMagicRingSpell : std::uint8_t {
    Ebonfire = 0,
    Flare = 1,
};

struct BMagicRingSpec {
    std::uint8_t effect_id{};
    std::uint8_t band_count{};
    std::uint8_t first_delay{};
    std::uint8_t stagger{};
    std::uint8_t expand_limit{};
    bool apply_damage_before_sound{};
};

enum class BMagicBuffSpell : std::uint8_t {
    Celerity = 0,
    Steroids = 1,
    LastResort = 2,
    Revive = 3,
};

struct BMagicBuffSpec {
    std::uint8_t effect_id{};
    std::uint8_t initial_count{};
    std::uint8_t child_count{};
    std::uint8_t root_arg_count{};
    bool copy_palette{};
    bool copy_revive_palettes{};
    bool copy_variant_to_children{};
    bool clear_local_pool{};
};

struct BMagicBuffChildInit {
    std::uint8_t param_timer{};
    std::uint8_t arg_count{};
    std::uint8_t pick_vars{};
    bool set_pick_vars{};
    bool copy_owner_pos{};
    bool copy_owner_count_to_timer{};
};

struct BMagicBuffSpikeSpinStep {
    std::uint8_t glow_mask{};
    bool play_sound{};
    bool advanced{};
};

struct BMagicBuffSpikeOrbitStep {
    std::int16_t angle{};
    std::int32_t radius{};
    bool finished{};
};

enum class BMagicBoltSpell : std::uint8_t {
    Jolt = 0,
    Lightning = 1,
};

enum class BMagicGroupHealSpell : std::uint8_t {
    Vitalize = 0,
    Vigor = 1,
};

struct BMagicGroupHealSpec {
    std::uint8_t fade_handler_id{};
    std::uint8_t task_variant{};
    std::uint8_t stagger_frames{};
};

// Stateless battle-magic family rules shared by native simulation and the
// transitional overlay adapters.
class BMagicRules {
public:
    static constexpr std::uint8_t kNoSlot = 0xFFu;
    static constexpr std::size_t kNoSlotWide = static_cast<std::size_t>(-1);
    static constexpr std::uint8_t kPaletteFadeFrames = 8u;
    static constexpr std::uint8_t kSparkleWaitThreshold = 5u;

    // Claims the first free slot in an arbitrarily sized record pool whose
    // flags byte sits at `flags_base + index * stride`. Returns kNoSlot without
    // mutating the pool when the first free slot cannot be represented.
    [[nodiscard]] static std::uint8_t alloc_free_slot(std::uint8_t* flags_base, std::size_t stride, std::size_t count,
                                                      std::uint8_t in_use_mask = 1u) noexcept;

    // Wide variant for pools whose slot index does not fit in the byte API.
    [[nodiscard]] static std::size_t alloc_free_slot_wide(std::uint8_t* flags_base, std::size_t stride,
                                                          std::size_t count, std::uint8_t in_use_mask = 1u) noexcept;

    [[nodiscard]] static bool step_countdown_advance(std::uint8_t& count, std::uint8_t& mode,
                                                     std::uint8_t reload_count) noexcept;

    [[nodiscard]] static BMagicPaletteFadeStep step_palette_fade(BMagicPaletteFadeDirection direction,
                                                                 std::uint8_t& count, std::uint8_t& mode) noexcept;

    [[nodiscard]] static bool step_wait_below_threshold(std::uint8_t live_count, std::uint8_t threshold,
                                                        std::uint8_t& arg_count, std::uint8_t& mode) noexcept;

    [[nodiscard]] static std::uint8_t sparkle_launch_delay(std::uint8_t delay_step, std::uint8_t index) noexcept;

    [[nodiscard]] static BMagicRingSpec ring_spec(BMagicRingSpell spell) noexcept;

    [[nodiscard]] static bool step_ring_expand(std::uint8_t& radius_step, std::uint8_t& shade_level, std::uint8_t& mode,
                                               std::uint8_t expand_limit) noexcept;

    [[nodiscard]] static bool step_ring_end(std::uint8_t live_rings, std::uint8_t& radius_step,
                                            std::uint8_t& shade_level) noexcept;

    [[nodiscard]] static BMagicBuffSpec buff_spec(BMagicBuffSpell spell) noexcept;

    [[nodiscard]] static BMagicBuffChildInit buff_child_init(BMagicBuffSpell spell, std::uint8_t index) noexcept;

    [[nodiscard]] static BMagicBuffSpikeSpinStep step_buff_spike_spin(std::int32_t& var0, std::int32_t& var1,
                                                                      std::int32_t& var2, std::int32_t& var5,
                                                                      std::uint8_t& arg_count, std::uint8_t& timer,
                                                                      std::uint8_t param_timer,
                                                                      std::uint8_t& step) noexcept;

    [[nodiscard]] static BMagicBuffSpikeOrbitStep step_buff_spike_orbit(std::int32_t var0, std::int32_t& var1,
                                                                        std::uint8_t& arg_count,
                                                                        std::uint8_t& param_timer,
                                                                        std::uint8_t& timer) noexcept;

    template <class Blocked, class Spawn>
    [[nodiscard]] static std::uint8_t spawn_bolts(BMagicBoltSpell spell, std::uint8_t first, std::uint8_t count,
                                                  Blocked blocked, Spawn spawn) {
        const auto effect = bolt_child_effect_id(spell);
        std::uint8_t last_slot = 0;
        spawn_at_targets(first, count, 10u, blocked, [&](std::uint8_t index, std::uint8_t battler, std::uint8_t delay) {
            last_slot = spawn(effect, index, battler, delay);
        });
        return last_slot;
    }

    template <class Blocked, class Spawn>
    static void spawn_heals(BMagicGroupHealSpell spell, std::uint8_t first, std::uint8_t count, std::uint8_t& variant,
                            Blocked blocked, Spawn spawn) {
        const auto spec = group_heal_spec(spell);
        variant = spec.task_variant;
        spawn_at_targets(first, count, spec.stagger_frames, blocked,
                         [&](std::uint8_t, std::uint8_t battler, std::uint8_t delay) {
                             spawn(spec.fade_handler_id, battler, delay);
                         });
    }

    [[nodiscard]] static std::uint8_t bolt_child_effect_id(BMagicBoltSpell spell) noexcept;

    [[nodiscard]] static bool step_countdown_pick_random(std::uint8_t& arg_count, std::uint8_t& param_timer,
                                                         std::uint8_t& timer, std::uint8_t& step,
                                                         std::uint8_t random_nibble) noexcept;

    [[nodiscard]] static bool step_bolt_rise(std::uint8_t& param_timer, std::uint8_t& timer, std::uint8_t& arg_count,
                                             std::uint8_t& step) noexcept;

    // Retail Effect_ReleaseTarget increments param.timer every release tick
    // before decrementing arg.count so bolt flicker keeps animating until end.
    [[nodiscard]] static bool step_release_target(std::uint8_t& param_timer, std::uint8_t& arg_count,
                                                  std::uint8_t& step) noexcept;

    [[nodiscard]] static std::uint8_t target_battler_id(bool enemy_side, std::uint8_t sub_battler) noexcept;

    [[nodiscard]] static BMagicGroupHealSpec group_heal_spec(BMagicGroupHealSpell spell) noexcept;

    [[nodiscard]] static bool should_finish_on_zero_tick(std::uint8_t live_count,
                                                         std::uint8_t busy_count = 0u) noexcept;

private:
    // A successful target consumes one stagger interval. Probe each slot only
    // after the preceding child's allocation and live-count update.
    template <class Blocked, class Spawn>
    static void spawn_at_targets(std::uint8_t first, std::uint8_t count, std::uint8_t stagger, Blocked blocked,
                                 Spawn spawn) {
        std::uint8_t delay = 1u;
        for (std::uint8_t index = 0; index < count; ++index) {
            const auto battler = static_cast<std::uint8_t>(first + index);
            if (blocked(battler)) {
                continue;
            }
            spawn(index, battler, delay);
            delay = static_cast<std::uint8_t>(delay + stagger);
        }
    }
};

} // namespace bof3
