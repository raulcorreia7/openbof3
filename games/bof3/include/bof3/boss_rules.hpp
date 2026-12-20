#pragma once

#include <cstdint>
#include <span>

namespace bof3 {

enum class BossEnemyInitKind : std::uint8_t {
    Standard,
    ContestGarr,
    Boss023Variant,
    Ammonite,
    UnusedStub,
};

enum class BossEnemyDefeatKind : std::uint8_t {
    Standard,
    EndDefeat,
    RequestScript1Mirror,
    RequestScript0,
};

// Parameterized enemy AI spec for one retired pure-data boss form.
struct BossEnemySpec {
    bool parameterized{false};
    BossEnemyInitKind init_kind{BossEnemyInitKind::Standard};
    BossEnemyDefeatKind defeat_kind{BossEnemyDefeatKind::Standard};
    bool has_entrance_step{false};
    bool own_mode{false};
    std::span<const std::uint8_t> scripts{};
    std::span<const std::uint16_t> sound_ids{};
};

enum class BossEndingKind : std::uint8_t {
    None,
    StandardVictory,
    ContestGarrAlwaysArea,
};

enum class BossEndBattleKind : std::uint8_t {
    None,
    ShowActors,
    ClearActors,
    ShowAndSelectScript,
};

enum class BossEndingExit : std::uint8_t {
    None,
    Victory,
    Defeat,
    ToArea,
};

// Parameterized scripted-encounter hook spec for one retired pure-data boss encounter.
struct BossEncounterSpec {
    bool parameterized_hooks{false};
    bool center_camera_on_enemy7{false};
    BossEndingKind ending_kind{BossEndingKind::None};
    BossEndBattleKind end_battle_kind{BossEndBattleKind::None};
    std::uint8_t victory_sub_step{0};
    std::uint8_t victory_script_var0{0};
    std::uint8_t victory_bgm_id{0};
    bool set_sub_step{false};
    bool set_script_var0{false};
    bool inc_script_var0{false};
    bool set_bgm{false};
    bool bgm_before_exit{false};
    bool set_no_bgm{false};
    bool set_result_bit8{false};
    bool clear_keep_bgm_on_defeat{false};
    bool send_party_pose{false};
    std::uint8_t actor_mask{0};
    std::uint16_t end_scene_record{0};
    std::uint8_t end_script_id{0};
    bool end_set_scene_record{false};
    bool end_set_current_actor{false};
    bool end_set_mirror{false};
    bool end_mirror_value{false};
    bool end_clear_scale{false};
};

struct BossEndingDecision {
    BossEndingExit exit{BossEndingExit::None};
    bool set_sub_step{false};
    std::uint8_t sub_step{0};
    bool set_script_var0{false};
    std::uint8_t script_var0{0};
    bool set_party_order{false};
    std::uint8_t party_order{0};
    bool set_bgm{false};
    bool bgm_before_exit{false};
    std::uint8_t bgm_id{0};
    bool set_no_bgm{false};
    bool set_result_bit8{false};
    bool clear_keep_bgm{false};
    bool send_party_pose{false};
};

struct BossEndBattleDecision {
    std::uint8_t show_actor_mask{0};
    std::uint8_t clear_actor_mask{0};
    bool select_actor0_script{false};
    bool set_scene_record{false};
    std::uint16_t scene_record{0};
    std::uint8_t script_id{0};
    bool set_current_actor{false};
    bool set_mirror{false};
    bool mirror_value{false};
    bool clear_scale{false};
};

enum class MineCollapsePhase : std::uint8_t { None, Start, Wait, Drop, Animate };

enum class MineCollapseActor : std::uint8_t { Gary, Mogu, MineCrew };

struct MineCollapse {
    MineCollapsePhase phase{};
    std::uint16_t timer{};
    MineCollapseActor actor{};
    bool mirror{};
    std::uint8_t script_id{};
    std::span<const std::uint8_t> scripts{};
};
struct BossRules {
    static constexpr std::uint8_t kBattleResultVictory = 0x02;

    [[nodiscard]] static MineCollapse mine_collapse(unsigned ai_id, unsigned encounter_id, std::uint8_t step,
                                                    std::uint16_t shared_timer, std::uint8_t actor_timer) noexcept;
    [[nodiscard]] static BossEnemySpec enemy_spec(unsigned ai_id, std::uint8_t var2 = 0) noexcept;
    [[nodiscard]] static BossEncounterSpec encounter_spec(unsigned encounter_id) noexcept;
    [[nodiscard]] static BossEndingDecision evaluate_ending(unsigned encounter_id, std::uint8_t result_flags,
                                                            std::uint8_t current_script_var0) noexcept;
    [[nodiscard]] static BossEndBattleDecision evaluate_end_battle(unsigned encounter_id) noexcept;
};

} // namespace bof3
