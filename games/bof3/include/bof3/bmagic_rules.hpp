#pragma once

#include <cstddef>
#include <cstdint>

namespace bof3 {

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
    static constexpr std::uint8_t kPaletteFadeFrames = 8u;
    static constexpr std::uint8_t kSparkleWaitThreshold = 5u;

    // Claims the first free slot in an arbitrarily sized record pool whose
    // flags byte sits at `flags_base + index * stride`.
    [[nodiscard]] static std::uint8_t alloc_free_slot(std::uint8_t* flags_base, std::size_t stride, std::size_t count,
                                                      std::uint8_t in_use_mask = 1u) noexcept;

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
};

} // namespace bof3
