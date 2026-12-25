#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3 {

enum class BossEnemyInitKind : u8 {
    Standard,
    ContestGarr,
    Boss023Variant,
    Ammonite,
    UnusedStub,
};

enum class BossEnemyDefeatKind : u8 {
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
    std::span<const u8> scripts{};
    std::span<const u16> sound_ids{};
};

enum class BossEndingKind : u8 {
    None,
    StandardVictory,
    ContestGarrAlwaysArea,
};

enum class BossEndBattleKind : u8 {
    None,
    ShowActors,
    ClearActors,
    ShowAndSelectScript,
};

enum class BossEndingExit : u8 {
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
    u8 victory_sub_step{0};
    u8 victory_script_var0{0};
    u8 victory_bgm_id{0};
    bool set_sub_step{false};
    bool set_script_var0{false};
    bool inc_script_var0{false};
    bool set_bgm{false};
    bool bgm_before_exit{false};
    bool set_no_bgm{false};
    bool set_result_bit8{false};
    bool clear_keep_bgm_on_defeat{false};
    bool send_party_pose{false};
    u8 actor_mask{0};
    u16 end_scene_record{0};
    u8 end_script_id{0};
    bool end_set_scene_record{false};
    bool end_set_current_actor{false};
    bool end_set_mirror{false};
    bool end_mirror_value{false};
    bool end_clear_scale{false};
};

struct BossEndingDecision {
    BossEndingExit exit{BossEndingExit::None};
    bool set_sub_step{false};
    u8 sub_step{0};
    bool set_script_var0{false};
    u8 script_var0{0};
    bool set_party_order{false};
    u8 party_order{0};
    bool set_bgm{false};
    bool bgm_before_exit{false};
    u8 bgm_id{0};
    bool set_no_bgm{false};
    bool set_result_bit8{false};
    bool clear_keep_bgm{false};
    bool send_party_pose{false};
};

struct BossEndBattleDecision {
    u8 show_actor_mask{0};
    u8 clear_actor_mask{0};
    bool select_actor0_script{false};
    bool set_scene_record{false};
    u16 scene_record{0};
    u8 script_id{0};
    bool set_current_actor{false};
    bool set_mirror{false};
    bool mirror_value{false};
    bool clear_scale{false};
};

enum class MineCollapsePhase : u8 { None, Start, Wait, Drop, Animate };

enum class MineCollapseActor : u8 { Gary, Mogu, MineCrew };

struct MineCollapse {
    MineCollapsePhase phase{};
    u16 timer{};
    MineCollapseActor actor{};
    bool mirror{};
    u8 script_id{};
    std::span<const u8> scripts{};
};
struct BossPhaseHint {
    u8 phase_tier{1};
    u8 ticket_priority_tier{2};
    bool allow_signature{false};
    bool escalate_aoe{false};
};

struct BossRules {
    static constexpr u8 kBattleResultVictory = 0x02;

    [[nodiscard]] static bof3::MineCollapse EvaluateMineCollapse(u32 ai_id, u32 encounter_id, u8 step, u16 shared_timer,
                                                                 u8 actor_timer) noexcept;
    [[nodiscard]] static BossEnemySpec EnemySpec(u32 ai_id, u8 var2 = 0) noexcept;
    [[nodiscard]] static BossEncounterSpec EncounterSpec(u32 encounter_id) noexcept;
    [[nodiscard]] static BossEndingDecision EvaluateEnding(u32 encounter_id, u8 result_flags,
                                                           u8 current_script_var0) noexcept;
    [[nodiscard]] static BossEndBattleDecision EvaluateEndBattle(u32 encounter_id) noexcept;
    [[nodiscard]] static BossPhaseHint EvaluatePhaseHint(u32 ai_id, f64 hp_ratio) noexcept;
};

} // namespace bof3
