#include "boss.h"

#include <bof3/boss_rules.hpp>

MineCollapseMeta session_mine_collapse(unsigned ai_id, unsigned encounter_id, uint8_t step, uint16_t shared_timer,
                                       uint8_t actor_timer) {
    const auto d = bof3::BossRules::mine_collapse(ai_id, encounter_id, step, shared_timer, actor_timer);
    return {
        static_cast<uint8_t>(d.phase), d.timer, static_cast<uint8_t>(d.actor), d.mirror, d.script_id, d.scripts.data()};
}

BossEnemyMeta session_boss_enemy_meta(unsigned ai_id, uint8_t var2) {
    const auto spec = bof3::BossRules::enemy_spec(ai_id, var2);
    return {
        static_cast<uint8_t>(spec.parameterized ? 1 : 0),
        static_cast<uint8_t>(spec.init_kind),
        static_cast<uint8_t>(spec.defeat_kind),
        static_cast<uint8_t>(spec.has_entrance_step ? 1 : 0),
        static_cast<uint8_t>(spec.own_mode ? 1 : 0),
        spec.scripts.empty() ? nullptr : spec.scripts.data(),
        spec.sound_ids.empty() ? nullptr : spec.sound_ids.data(),
    };
}

BossEncounterMeta session_boss_encounter_meta(unsigned encounter_id) {
    const auto spec = bof3::BossRules::encounter_spec(encounter_id);
    return {
        static_cast<uint8_t>(spec.parameterized_hooks ? 1 : 0),
        static_cast<uint8_t>(spec.center_camera_on_enemy7 ? 1 : 0),
    };
}

BossEndingMeta session_boss_evaluate_ending(unsigned encounter_id, uint8_t result_flags, uint8_t current_script_var0) {
    const auto d = bof3::BossRules::evaluate_ending(encounter_id, result_flags, current_script_var0);
    return {
        static_cast<uint8_t>(d.exit),
        static_cast<uint8_t>(d.set_sub_step ? 1 : 0),
        d.sub_step,
        static_cast<uint8_t>(d.set_script_var0 ? 1 : 0),
        d.script_var0,
        static_cast<uint8_t>(d.set_party_order ? 1 : 0),
        d.party_order,
        static_cast<uint8_t>(d.set_bgm ? 1 : 0),
        static_cast<uint8_t>(d.bgm_before_exit ? 1 : 0),
        d.bgm_id,
        static_cast<uint8_t>(d.set_no_bgm ? 1 : 0),
        static_cast<uint8_t>(d.set_result_bit8 ? 1 : 0),
        static_cast<uint8_t>(d.clear_keep_bgm ? 1 : 0),
        static_cast<uint8_t>(d.send_party_pose ? 1 : 0),
    };
}

BossEndBattleMeta session_boss_evaluate_end_battle(unsigned encounter_id) {
    const auto d = bof3::BossRules::evaluate_end_battle(encounter_id);
    return {
        d.show_actor_mask,
        d.clear_actor_mask,
        static_cast<uint8_t>(d.select_actor0_script ? 1 : 0),
        static_cast<uint8_t>(d.set_scene_record ? 1 : 0),
        d.scene_record,
        d.script_id,
        static_cast<uint8_t>(d.set_current_actor ? 1 : 0),
        static_cast<uint8_t>(d.set_mirror ? 1 : 0),
        static_cast<uint8_t>(d.mirror_value ? 1 : 0),
        static_cast<uint8_t>(d.clear_scale ? 1 : 0),
    };
}
