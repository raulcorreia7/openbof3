#include "boss.h"

#include <bof3/boss_rules.hpp>
#include <bof3/types.hpp>

using bof3::u16;
using bof3::u8;

MineCollapseMeta session_mine_collapse(bof3::u32 ai_id, bof3::u32 encounter_id, u8 step, u16 shared_timer,
                                       u8 actor_timer) {
    const auto d = bof3::BossRules::mine_collapse(ai_id, encounter_id, step, shared_timer, actor_timer);
    return {static_cast<u8>(d.phase), d.timer, static_cast<u8>(d.actor), d.mirror, d.script_id, d.scripts.data()};
}

BossEnemyMeta session_boss_enemy_meta(bof3::u32 ai_id, u8 var2) {
    const auto spec = bof3::BossRules::enemy_spec(ai_id, var2);
    return {
        static_cast<u8>(spec.parameterized ? 1 : 0),
        static_cast<u8>(spec.init_kind),
        static_cast<u8>(spec.defeat_kind),
        static_cast<u8>(spec.has_entrance_step ? 1 : 0),
        static_cast<u8>(spec.own_mode ? 1 : 0),
        spec.scripts.empty() ? nullptr : spec.scripts.data(),
        spec.sound_ids.empty() ? nullptr : spec.sound_ids.data(),
    };
}

BossEncounterMeta session_boss_encounter_meta(bof3::u32 encounter_id) {
    const auto spec = bof3::BossRules::encounter_spec(encounter_id);
    return {
        static_cast<u8>(spec.parameterized_hooks ? 1 : 0),
        static_cast<u8>(spec.center_camera_on_enemy7 ? 1 : 0),
    };
}

BossEndingMeta session_boss_evaluate_ending(bof3::u32 encounter_id, u8 result_flags, u8 current_script_var0) {
    const auto d = bof3::BossRules::evaluate_ending(encounter_id, result_flags, current_script_var0);
    return {
        static_cast<u8>(d.exit),
        static_cast<u8>(d.set_sub_step ? 1 : 0),
        d.sub_step,
        static_cast<u8>(d.set_script_var0 ? 1 : 0),
        d.script_var0,
        static_cast<u8>(d.set_party_order ? 1 : 0),
        d.party_order,
        static_cast<u8>(d.set_bgm ? 1 : 0),
        static_cast<u8>(d.bgm_before_exit ? 1 : 0),
        d.bgm_id,
        static_cast<u8>(d.set_no_bgm ? 1 : 0),
        static_cast<u8>(d.set_result_bit8 ? 1 : 0),
        static_cast<u8>(d.clear_keep_bgm ? 1 : 0),
        static_cast<u8>(d.send_party_pose ? 1 : 0),
    };
}

BossEndBattleMeta session_boss_evaluate_end_battle(bof3::u32 encounter_id) {
    const auto d = bof3::BossRules::evaluate_end_battle(encounter_id);
    return {
        d.show_actor_mask,
        d.clear_actor_mask,
        static_cast<u8>(d.select_actor0_script ? 1 : 0),
        static_cast<u8>(d.set_scene_record ? 1 : 0),
        d.scene_record,
        d.script_id,
        static_cast<u8>(d.set_current_actor ? 1 : 0),
        static_cast<u8>(d.set_mirror ? 1 : 0),
        static_cast<u8>(d.mirror_value ? 1 : 0),
        static_cast<u8>(d.clear_scale ? 1 : 0),
    };
}
