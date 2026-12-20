/* Dauna Mine keeps its scripted encounter hooks separate from enemy AI. */

#ifdef BOF3_BOSS_BRIDGE_AI

enum { BOSS_CONTEST_GARR_ENTRANCE_RECORD = 0x153 };

static void bof3_boss_noop_script_handler(s32 mode) {
    (void)mode;
}

static void bof3_boss_finish_defeat(uint8_t defeat_kind) {
    EnemyBattler* work;

    if (defeat_kind == BOSS_DEFEAT_REQUEST_SCRIPT1_MIRROR) {
        Script_Request(1U);
        SELF(Actor)->mirror = 1;
    } else if (defeat_kind == BOSS_DEFEAT_REQUEST_SCRIPT0) {
        Script_Request(0U);
    }

    Script_AnimStepOnce();
    Battle_DefeatEnemy();
    work = g_BattleCurrentEnemy;
    work->turn.damage_flags.value |= BATTLER_DAMAGE_SKIP_ACTION_STEP;
    SELF(Actor)->header.flags &= ~ACTOR_FLAG_HIDDEN;
    ACTOR_SET_MODE(BATTLE_ENEMY_MODE_IDLE);
    SELF(Actor)->header.step = 0;
    SELF(Actor)->vars[0] = 0;
}

static void bof3_boss_run_hit_step(uint8_t defeat_kind) {
    switch (SELF(Actor)->header.step) {
    case 0:
    case 2:
        Battle_EnemyEnterStep1();
        break;
    case 1:
        Battle_EnemyUpdateDamage();
        break;
    case 3:
        Battle_EnemyUpdateRecoil();
        break;
    case 4:
        bof3_boss_finish_defeat(defeat_kind);
        break;
    case 5:
        Battle_EnemyRunHPChange();
        break;
    default:
        break;
    }
}

static void bof3_boss_init_enemy(const BossEnemyMeta* meta) {
    EnemyBattler* work = g_BattleCurrentEnemy;

    if (meta->init_kind == BOSS_INIT_CONTEST_GARR) {
        EnemyBattler_SetScript(work, (u8*)meta->scripts, bof3_boss_noop_script_handler, (u16*)meta->sound_ids);
        ACTOR_SET_MODE(BATTLE_ENEMY_MODE_ENTRANCE);
        Area_SceneSelectRecord(BOSS_CONTEST_GARR_ENTRANCE_RECORD);
        SELF(Actor)->mirror = 0;
        Script_Select(0U);
        return;
    }

    work->script = (u8*)meta->scripts;
    work->script_handler = bof3_boss_noop_script_handler;
    if (meta->own_mode) {
        work->turn.action_flags.value |= BATTLER_ACTION_OWN_MODE;
    }
    work->sound_ids = (u16*)meta->sound_ids;
    ACTOR_SET_MODE(BATTLE_ENEMY_MODE_STANCE);
    Script_AnimStepLoop();

    if (meta->init_kind == BOSS_INIT_AMMONITE && SYS_TestFlag(g_SceneFlags, 2) != 0) {
        bof3_boss_load_ammonite_alt(work->slot);
    }
}

static void bof3_boss_react(unsigned ai_id) {
    const MineCollapseMeta d = session_mine_collapse(ai_id, g_Battle.encounter, SELF(PartyMember)->header.step,
                                                     g_Battle.work, SELF(PartyMember)->arg.count);
    if (d.phase == COLLAPSE_NONE) {
        Battle_EnemyReact();
        return;
    }
    if (d.phase == COLLAPSE_ANIMATE) {
        Script_AnimStepLoop();
        return;
    }
    if (d.phase == COLLAPSE_START) {
        Battle_RequestEnemyScript(4);
    }
    if (d.actor == COLLAPSE_MINE_CREW) {
        SELF(PartyMember)->arg.count = (u8)d.timer;
    } else if (d.actor == COLLAPSE_MOGU) {
        g_Battle.work = d.timer;
    }
    if (d.phase == COLLAPSE_START) {
        if (d.actor == COLLAPSE_GARY) {
            Area_CellSetPalette(99, 20);
        }
        SELF(PartyMember)->header.step++;
        return;
    }
    if (d.phase == COLLAPSE_DROP) {
        if (d.actor == COLLAPSE_MINE_CREW) {
            Area_SceneSelectRecord(0x5F);
            SELF(PartyMember)->mirror = d.mirror;
        }
        if (d.mirror) {
            SELF(PartyMember)->pos.x.fixed += TO_COORD(1) + COORD_HALF;
        } else {
            SELF(PartyMember)->pos.y.fixed += d.actor == COLLAPSE_MINE_CREW ? TO_COORD(1) + COORD_HALF : COORD_HALF;
        }
        COORD_INT(SELF(PartyMember)->pos.z) =
            Area_HeightSample(SELF(PartyMember)->pos.x.fixed, SELF(PartyMember)->pos.y.fixed);
        if (d.actor != COLLAPSE_MINE_CREW) {
            Area_SceneSelectRecord(0x5F);
        }
        g_BattleCurrentEnemy->script = (u8*)d.scripts;
        if (d.actor != COLLAPSE_MINE_CREW) {
            SELF(PartyMember)->mirror = 0;
        }
        Script_Select(d.script_id);
        if (d.actor != COLLAPSE_MOGU) {
            g_Battle.outcome.result |= 4;
        }
        if (d.actor == COLLAPSE_GARY) {
            Area_CellSetPalette(100, 20);
        }
        if (d.actor == COLLAPSE_MINE_CREW) {
            g_Battle.boss_flags |= 1U << SELF(PartyMember)->slot;
        }
        SELF(PartyMember)->header.step++;
    }
    Script_AnimStepLoop();
}

static int bof3_boss_try_enemy_ai(unsigned ai_id) {
    const uint8_t var2 = SELF(Actor)->vars[2];
    const BossEnemyMeta meta = session_boss_enemy_meta(ai_id, var2);
    if (!meta.parameterized) {
        return 0;
    }
    if (meta.init_kind == BOSS_INIT_UNUSED_STUB) {
        return 1;
    }

    switch (SELF(Actor)->header.mode) {
    case BATTLE_ENEMY_MODE_INIT:
        bof3_boss_init_enemy(&meta);
        break;
    case BATTLE_ENEMY_MODE_ENTRANCE:
        if (meta.has_entrance_step) {
            if (Script_AnimStepOnce() != 0) {
                ACTOR_SET_MODE(BATTLE_ENEMY_MODE_STANCE);
            }
        } else {
            Battle_EnemyDoNothing();
        }
        break;
    case BATTLE_ENEMY_MODE_STANCE:
        Battle_EnemyRequestStance();
        break;
    case BATTLE_ENEMY_MODE_IDLE:
        Battle_EnemyUpdateIdle();
        break;
    case BATTLE_ENEMY_MODE_START_ACTION:
        Battle_EnemyModeStartAction();
        break;
    case BATTLE_ENEMY_MODE_STRIKE:
        Battle_EnemyUpdateStrike();
        break;
    case BATTLE_ENEMY_MODE_HIT:
        if (meta.defeat_kind != BOSS_DEFEAT_STANDARD) {
            bof3_boss_run_hit_step(meta.defeat_kind);
        } else {
            Battle_EnemyUpdateHit();
        }
        break;
    case BATTLE_ENEMY_MODE_CAST:
        Battle_EnemyUpdateCast();
        break;
    case BATTLE_ENEMY_MODE_ACTION:
        Battle_EnemyUpdateAction();
        break;
    case BATTLE_ENEMY_MODE_ESCAPE:
        Battle_EnemyRunEscapeStep();
        break;
    case BATTLE_ENEMY_MODE_UNK_10:
        Battle_EnemyDoNothing();
        break;
    case BATTLE_ENEMY_MODE_REACT:
        bof3_boss_react(ai_id);
        break;
    default:
        break;
    }
    return 1;
}

#endif /* BOF3_BOSS_BRIDGE_AI */

#ifdef BOF3_BOSS_BRIDGE_ENCOUNTER

enum {
    BOSS_ACTIVE_PARTY_SLOTS = 3,
    BOSS_KO_POSE_SCRIPT_BASE = 0x1C,
    BOSS_IDLE_POSE_SCRIPT_BASE = 4,
    BOSS_PARTY_SCRIPT_STRIDE_BYTES = 0x1800,
    BATTLE_RESULT_UNK_08 = 0x08,
    BOSS_AMMONITE_CAMERA_SPEED = 0x20,
    BATTLE_ENEMY_SLOT_OFFSET = 3
};

static u8 bof3_boss_run_event_none(u32 mode) {
    (void)mode;
    return 0;
}

static void bof3_boss_send_party_pose(void) {
    s32 i;

    for (i = 0; i < BOSS_ACTIVE_PARTY_SLOTS; ++i) {
        if (g_Game.members[i].header.flags & 1) {
            Battle_CancelTurn(g_Game.members[i].slot);
            SELF_SET(&g_Game.members[i]);
            if (g_Game.members[i].chr.status & STATUS_KO) {
                Script_Switch(g_Game.members[i].facing + BOSS_KO_POSE_SCRIPT_BASE, MEM_PTR(u8, BATTLE_SCRIPT_TABLE),
                              BOSS_PARTY_SCRIPT_STRIDE_BYTES);
            } else {
                Script_Switch(g_Game.members[i].facing + BOSS_IDLE_POSE_SCRIPT_BASE, MEM_PTR(u8, BATTLE_SCRIPT_TABLE),
                              BOSS_PARTY_SCRIPT_STRIDE_BYTES);
            }
        }
    }
}

static void bof3_boss_choose_ending(void) {
    const BossEndingMeta d =
        session_boss_evaluate_ending(g_Battle.encounter, g_Battle.outcome.result, g_ScriptVars[0]);
    if (d.send_party_pose) {
        bof3_boss_send_party_pose();
    }
    if (d.set_script_var0) {
        g_ScriptVars[0] = d.script_var0;
    }
    if (d.set_party_order) {
        g_BattlePartyOrder = d.party_order;
    }
    if (d.set_bgm && d.bgm_before_exit) {
        g_SaveData.snd_bgm_id = d.bgm_id;
    }
    if (d.set_sub_step) {
        g_ScenarioState.sub_step = d.sub_step;
    }
    if (d.set_no_bgm) {
        g_Battle.outcome.result |= BATTLE_RESULT_NO_BGM;
    }
    if (d.set_result_bit8) {
        g_Battle.outcome.result |= BATTLE_RESULT_UNK_08;
    }
    if (d.clear_keep_bgm) {
        g_Battle.outcome.options &= ~BATTLE_OPT_KEEP_BGM;
    }

    switch (d.exit) {
    case BOSS_EXIT_VICTORY:
        Battle_EndVictory();
        break;
    case BOSS_EXIT_DEFEAT:
        Battle_EndDefeat();
        break;
    case BOSS_EXIT_TO_AREA:
        Battle_EndToArea();
        break;
    default:
        break;
    }

    if (d.set_bgm && !d.bgm_before_exit) {
        g_SaveData.snd_bgm_id = d.bgm_id;
    }
}

static void bof3_boss_end_battle(void) {
    const BossEndBattleMeta d = session_boss_evaluate_end_battle(g_Battle.encounter);
    unsigned i;

    for (i = 0; i < 8u; ++i) {
        if (d.show_actor_mask & (1u << i)) {
            Battle_ShowActorEntry((s32)i);
        }
        if (d.clear_actor_mask & (1u << i)) {
            Battle_ClearActorEntry((s32)i);
        }
    }

    if (d.select_actor0_script) {
        Actor* entry = Battle_FindActorEntry(0);
        if (d.set_current_actor) {
            g_CurrentActor = entry;
        }
        SELF_SET(entry);
        if (d.set_scene_record) {
            Area_SceneSelectRecord(d.scene_record);
        }
        if (d.set_mirror && !d.mirror_value) {
            SELF(Actor)->mirror = 0;
        }
        if (d.clear_scale) {
            SELF(Actor)->scale_flag = 0;
        }
        Script_Select(d.script_id);
        if (d.set_mirror && d.mirror_value) {
            SELF(Actor)->mirror = 1;
        }
    }
}

static int bof3_boss_try_install_encounter(unsigned encounter_id) {
    const BossEncounterMeta meta = session_boss_encounter_meta(encounter_id);
    if (!meta.parameterized_hooks) {
        return 0;
    }
    g_Battle.choose_ending_hook = bof3_boss_choose_ending;
    g_Battle.end_hook = bof3_boss_end_battle;
    g_Battle.boss_event_hook = bof3_boss_run_event_none;
    if (meta.center_camera_on_enemy7) {
        g_Battle.target_selector = BATTLE_TARGET_ENEMY_SIDE;
        SELF_SET(&g_BattleEnemyBattlers[7]);
        Battle_CenterCamera();
        g_AreaScrollTargetCoordX.fixed =
            g_AreaEncounterPlacement.origin.x.fixed +
            (SELF(PartyMember)->pos.x.fixed - g_AreaEncounterPlacement.origin.x.fixed) / 2;
        g_AreaScrollTargetCoordY.fixed =
            g_AreaEncounterPlacement.origin.y.fixed +
            (SELF(PartyMember)->pos.y.fixed - g_AreaEncounterPlacement.origin.y.fixed) / 2;
        g_AreaCameraSpeed = BOSS_AMMONITE_CAMERA_SPEED;
    }
    return 1;
}

void bof3_boss_load_ammonite_alt(uint8_t battler_slot) {
    Battle_LoadEnemyBattler((battler_slot - BATTLE_ENEMY_SLOT_OFFSET) & BYTE_MASK,
                            Battle_FindEnemySlotById(ENEMY_ID_AMMONITE_ALT) & BYTE_MASK);
}

#endif /* BOF3_BOSS_BRIDGE_ENCOUNTER */
