/* Battle magic transition bridge.
 * Operates directly on each overlay's own typed C slot arrays and pointers. */

#ifdef BOF3_BMAGIC_BRIDGE_ALLOC

static inline u32 bof3_bmagic_alloc_slot(u8* flags_base, size_t stride, size_t count, u8 in_use_mask) {
    return session_bmagic_alloc_slot(flags_base, stride, count, in_use_mask);
}

static inline void bof3_bmagic_clear_sparkle(BMagicEffect* rec) {
    rec->header.flags = 0;
    rec->header.mode = 0;
    rec->header.step = 0;
    rec->color_index = 0;
    rec->sparkle_type = 0;
}

static inline void bof3_bmagic_clear_local_work(void) {
    BMagic_ResetLocalWork();
}

#endif /* BOF3_BMAGIC_BRIDGE_ALLOC */

#ifdef BOF3_BMAGIC_BRIDGE_FADE

static inline void bof3_bmagic_replace_palette_fade(void) {
    PartyMember* work = SELF(PartyMember);
    if (session_bmagic_step_countdown_advance(&work->arg.count, &work->header.mode, 8u)) {
        PartyMember* actor = g_Battle.selected_actor;
        GFX_PaletteFreeFadeTarget(actor);
        work->timer = GFX_PaletteAllocFade((u8*)actor, 0, 0, 0, 1);
    }
}

static inline void bof3_bmagic_brighten_palette(void) {
    PartyMember* work = SELF(PartyMember);
    const BMagicFadeStepMeta step =
        session_bmagic_step_palette_fade(BMAGIC_FADE_BRIGHTEN, &work->arg.count, &work->header.mode);
    g_PaletteFades[work->timer].offset.r += step.delta;
    g_PaletteFades[work->timer].offset.g += step.delta;
    g_PaletteFades[work->timer].offset.b += step.delta;
}

static inline void bof3_bmagic_sparkle_wait(void) {
    PartyMember* work = SELF(PartyMember);
    (void)session_bmagic_step_wait_below(work->param.timer, 5u, &work->arg.count, &work->header.mode);
}

static inline void bof3_bmagic_fade_palette_out(void) {
    PartyMember* work = SELF(PartyMember);
    const BMagicFadeStepMeta step =
        session_bmagic_step_palette_fade(BMAGIC_FADE_DARKEN, &work->arg.count, &work->header.mode);
    g_PaletteFades[work->timer].offset.r += step.delta;
    g_PaletteFades[work->timer].offset.g += step.delta;
    g_PaletteFades[work->timer].offset.b += step.delta;
    if (step.finished) {
        GFX_PaletteFreeFadeTarget(g_Battle.selected_actor);
        Battle_FadePoisonedBattler(g_Battle.target_selector);
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_FADE */

#ifdef BOF3_BMAGIC_BRIDGE_SPARKLE

static inline void bof3_bmagic_sparkle_update(BMagicEffect* slots, size_t count, BMagicEffect** active_slot,
                                              const Callback* mode_handlers, Callback slot_step) {
    size_t i;

    mode_handlers[SELF(PartyMember)->header.mode]();
    for (i = 0u; i < count; ++i) {
        if (slots[i].header.flags & 1u) {
            PartyMember* saved = g_BattleEffectBattler;
            *active_slot = &slots[i];
            g_BattleEffectBattler = slots[i].battler;
            slot_step();
            g_BattleEffectBattler = saved;
        }
    }
}

static inline void bof3_bmagic_sparkle_init(BMagicEffect* slots, size_t count, u8 sparkle_type, const u8* counts,
                                            const u8* delays, int queue_sound_before_spawn) {
    PartyMember* battler;
    PartyMember* work = SELF(PartyMember);
    size_t i;
    u8 spawn_count;

    for (i = 0u; i < count; ++i) {
        slots[i].header.flags = 0;
        slots[i].header.mode = 0;
        slots[i].header.step = 0;
    }
    work->pick.variant = sparkle_type;
    battler = g_Battle.selected_actor;
    work->facing = battler->facing;
    work->pos.x = battler->pos.x;
    work->pos.y = battler->pos.y;
    work->pos.z = battler->pos.z;
    Battle_ProjectRange();
    work->param.timer = 0;
    work->arg.count = 8;
    work->timer = 0;
    work->header.mode++;
    if (queue_sound_before_spawn) {
        SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 0));
    }

    spawn_count = counts[work->pick.variant];
    for (i = 0u; i < spawn_count; ++i) {
        const u8 slot = session_bmagic_alloc_slot(&slots[0].header.flags, sizeof(*slots), count, 1u);
        if (slot != 0xFFu) {
            slots[slot].header.mode = 0;
            slots[slot].header.step = 0;
            slots[slot].battler = work;
            slots[slot].color_index = RANDOM_MASK(3);
            slots[slot].sparkle_type = work->pick.variant;
            slots[slot].index = (u8)i;
            slots[slot].timer_05 = session_bmagic_sparkle_delay(delays[work->pick.variant], (u8)i);
            work->param.timer++;
        }
    }
    if (!queue_sound_before_spawn) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 0));
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_SPARKLE */

#ifdef BOF3_BMAGIC_BRIDGE_RING

static inline void bof3_bmagic_ring_draw_actor(const Callback* mode_handlers, Callback draw_disc, Callback set_matrix,
                                               Callback draw_shade) {
    mode_handlers[SELF(PartyMember)->header.mode]();
    if (SELF(PartyMember)->header.flags != 0) {
        Battle_ProjectRange();
        SELF(PartyMember)->screen_y.value -= 0x10;
        draw_disc();
        set_matrix();
        draw_shade();
        PopMatrix();
    }
}

static inline void bof3_bmagic_ring_start(u8 spell) {
    const BMagicRingMeta spec = session_bmagic_ring_spec(spell);
    PartyMember* actor = g_Battle.selected_actor;
    PartyMember* task = SELF(PartyMember);
    u8 i;
    u8 delay = spec.first_delay;

    task->facing = actor->facing;
    WorldPos_Copy(&task->pos, &actor->pos);
    task->param.timer = 0;
    for (i = 0u; i < spec.band_count; ++i) {
        const u8 slot = Battle_AllocEffect(BATTLE_EFFECT_MODE_MAGIC, spec.effect_id) & BYTE_MASK;
        g_BattleEffects[slot].arg.count = delay;
        g_BattleEffects[slot].target.party = task;
        task->param.timer += 1;
        delay = (u8)(delay + spec.stagger);
    }
    for (i = 1u; i < 16u; ++i) {
        g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW][i] =
            g_AreaPaletteArena[AREA_PALETTE_BATL_OVR_ROW][i] | PSX_COLOR_STP_BIT;
    }
    g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW][0] = 0;
    g_GfxPalettePending = 1;
    if (spec.apply_damage_before_sound) {
        Battle_ApplyDamageFlags(g_Battle.target_selector, 0x10);
        SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 0));
    } else {
        SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 0));
        Battle_ApplyDamageFlags(g_Battle.target_selector, 0x10);
    }
    task->arg.count = 1;
    task->timer = 1;
    task->header.mode += 1;
}

static inline void bof3_bmagic_ring_expand(u8 spell) {
    const BMagicRingMeta spec = session_bmagic_ring_spec(spell);
    PartyMember* task = SELF(PartyMember);
    (void)session_bmagic_step_ring_expand(&task->arg.count, &task->timer, &task->header.mode, spec.expand_limit);
}

static inline void bof3_bmagic_ring_end(void) {
    PartyMember* task = SELF(PartyMember);
    if (session_bmagic_step_ring_end(task->param.timer, &task->arg.count, &task->timer)) {
        Battle_MarkDamaged(g_Battle.target_selector);
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_RING */

#ifdef BOF3_BMAGIC_BRIDGE_BUFF

static inline void bof3_bmagic_buff_start(u8 spell, u8 variant, BattleEffect* local_slots, size_t local_count) {
    const BMagicBuffMeta spec = session_bmagic_buff_spec(spell);
    PartyMember* actor;
    PartyMember* task = SELF(PartyMember);
    u8 root_slot;
    size_t i;

    if (spec.clear_local_pool && local_slots != 0) {
        for (i = 0u; i < local_count; ++i) {
            local_slots[i].header.flags = 0;
            local_slots[i].header.mode = 0;
            local_slots[i].header.step = 0;
        }
        task->pick.vars = variant;
    }

    actor = g_Battle.selected_actor;
    task->facing = actor->facing;
    task->pos.x.fixed = actor->pos.x.fixed;
    task->pos.y.fixed = actor->pos.y.fixed;
    task->pos.z.fixed = actor->pos.z.fixed;
    if (spec.copy_variant_to_children) {
        task->pick.variant = variant;
    }
    task->param.timer = 0;
    task->arg.count = spec.initial_count;
    if (spell == BMAGIC_BUFF_REVIVE) {
        task->timer = 0;
    }
    task->header.mode += 1;

    root_slot = Battle_AllocEffect(BATTLE_EFFECT_MODE_MAGIC, spec.effect_id) & BYTE_MASK;
    g_BattleEffects[root_slot].header.mode = 0;
    g_BattleEffects[root_slot].arg.count = spec.root_arg_count;
    g_BattleEffects[root_slot].target.party = task;
    if (spec.copy_variant_to_children) {
        g_BattleEffects[root_slot].pick.variant = task->pick.variant;
    }
    if (!spec.clear_local_pool) {
        g_BattleEffects[root_slot].pos.x.fixed = task->pos.x.fixed;
        g_BattleEffects[root_slot].pos.y.fixed = task->pos.y.fixed;
        if (spell == BMAGIC_BUFF_LAST_RESORT) {
            COORD_INT(g_BattleEffects[root_slot].pos.z) = COORD_INT(task->pos.z);
        } else {
            g_BattleEffects[root_slot].pos.z.fixed = task->pos.z.fixed;
        }
    }
    task->param.timer += 1;

    for (i = 0u; i < spec.child_count; ++i) {
        const BMagicBuffChildMeta child = session_bmagic_buff_child(spell, (u8)i);
        const u8 slot = Battle_AllocEffect(BATTLE_EFFECT_MODE_MAGIC, spec.effect_id) & BYTE_MASK;
        g_BattleEffects[slot].header.mode = 1;
        g_BattleEffects[slot].param.timer = child.param_timer;
        g_BattleEffects[slot].arg.count = child.arg_count;
        g_BattleEffects[slot].target.party = task;
        if (child.set_pick_vars) {
            g_BattleEffects[slot].pick.vars = child.pick_vars;
        }
        if (spec.copy_variant_to_children) {
            g_BattleEffects[slot].pick.variant = task->pick.variant;
        }
        if (child.copy_owner_count_to_timer) {
            g_BattleEffects[slot].timer = task->arg.count;
        }
        if (child.copy_owner_pos) {
            g_BattleEffects[slot].pos.x.fixed = task->pos.x.fixed;
            g_BattleEffects[slot].pos.y.fixed = task->pos.y.fixed;
            g_BattleEffects[slot].pos.z.fixed = task->pos.z.fixed;
        }
        task->param.timer += 1;
    }

    if (spec.copy_palette) {
        u16* dest = g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW];
        u16* src = g_AreaPaletteArena[AREA_PALETTE_BATL_OVR_ROW];
        for (i = 0u; i < 16u; ++i) {
            dest[i] = src[i];
            dest[i + 16u] = src[i + 16u];
        }
        g_GfxPalettePending = 1;
    }
    SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 0));
    if (spec.copy_revive_palettes) {
        for (i = 0u; i < AREA_PALETTE_COLORS; ++i) {
            g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW][i] =
                g_AreaPaletteArena[AREA_PALETTE_BATL_OVR_ROW][i] | PSX_COLOR_STP_BIT;
        }
        for (i = 0u; i < 16u; ++i) {
            g_AreaPaletteCopy[AREA_PALETTE_BMAGIC_ROW][i] = g_AreaPaletteArena[2][i] | PSX_COLOR_STP_BIT;
        }
        g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW][0] = g_AreaPaletteArena[AREA_PALETTE_BATL_OVR_ROW][0];
        g_AreaPaletteCopy[AREA_PALETTE_BMAGIC_ROW][0] = g_AreaPaletteArena[AREA_PALETTE_BMAGIC_ROW][0];
        g_GfxPalettePending = 1;
    }
}

static inline void bof3_bmagic_revive_update(BattleEffect* slots, size_t count, const Callback* mode_handlers,
                                             Callback slot_step) {
    size_t i;

    mode_handlers[SELF(PartyMember)->header.mode]();
    for (i = 0u; i < count; ++i) {
        if (slots[i].header.flags & 1u) {
            PartyMember* saved_task = SELF(PartyMember);
            PartyMember* saved_battler = g_BattleEffectBattler;
            SELF_SET((PartyMember*)&slots[i]);
            g_BattleEffectBattler = slots[i].target.party;
            slot_step();
            g_BattleEffectBattler = saved_battler;
            SELF_SET(saved_task);
        }
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_BUFF */

#ifdef BOF3_BMAGIC_BRIDGE_SPIKE

static inline void bof3_bmagic_buff_spike_spin(void (*draw_glow)(s32), Callback draw_body) {
    PartyMember* work = SELF(PartyMember);
    int32_t var0 = work->vars[0];
    int32_t var1 = work->vars[1];
    int32_t var2 = work->vars[2];
    int32_t var5 = work->vars[5];
    u8 arg_count = work->arg.count;
    u8 timer = work->timer;
    u8 step = work->header.step;
    const BMagicBuffSpikeSpinMeta res = session_bmagic_step_buff_spike_spin(
        &var0, &var1, &var2, &var5, &arg_count, &timer, work->param.timer, &step);

    Battle_ProjectRange();
    draw_glow((s32)(RANDOM_MASK(3) | res.glow_mask));
    BMAGIC_DRAW_IN_ACTOR_MATRIX(draw_body);

    work->vars[0] = var0;
    work->vars[1] = var1;
    work->vars[2] = var2;
    work->vars[5] = var5;
    work->arg.count = arg_count;
    work->timer = timer;
    work->header.step = step;
    if (res.play_sound) {
        SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 1));
    }
}

static inline void bof3_bmagic_buff_spike_orbit(void (*draw_glow)(s32), Callback draw_body, Callback clear_actor) {
    PartyMember* work = SELF(PartyMember);
    BMagicBuffSpikeOrbitMeta res;

    Battle_ProjectRange();
    draw_glow((s32)(RANDOM_MASK(3) | 0x20));
    BMAGIC_DRAW_IN_ACTOR_MATRIX(draw_body);

    res = session_bmagic_step_buff_spike_orbit(work->vars[0], &work->vars[1], &work->arg.count, &work->param.timer,
                                               &work->timer);
    g_ScratchPad.cells.halves[2] = res.angle;
    g_ScratchPadHalves = (s16)res.radius;
    work->pos.x.fixed = g_BattleEffectBattler->pos.x.fixed + ((rsin(res.angle) * g_ScratchPadHalves) >> 3);
    work->pos.y.fixed = g_BattleEffectBattler->pos.y.fixed + ((rcos(res.angle) * g_ScratchPadHalves) >> 3);
    if (res.finished) {
        g_BattleEffectBattler->param.timer--;
        clear_actor();
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_SPIKE */

#ifdef BOF3_BMAGIC_BRIDGE_BOLT

static inline void bof3_bmagic_start_on_zero_tick(void) {
    if (session_bmagic_should_finish_zero_tick(SELF(PartyMember)->param.timer, 0u)) {
        g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
        Effect_Reset();
    }
}

static inline u8 bof3_bmagic_spawn_bolt(u8 effect_id, u8 index, u8 battler, u8 delay) {
    const u8 slot = Battle_AllocEffect(1, effect_id) & BYTE_MASK;
    PartyMember* work = SELF(PartyMember);
    BattleEffect* child = &g_BattleEffects[slot];
    child->header.mode = 0;
    child->sub.battler = index;
    child->target.party = work;
    child->pos = battler >= BATTLE_PARTY_CHARACTERS_COUNT ? g_BattleEnemyBattlers[index].pos : g_Game.members[index].pos;
    child->arg.count = delay;
    work->param.timer++;
    return slot;
}

static inline void bof3_bmagic_bolt_start(u8 spell) {
    PartyMember* work = SELF(PartyMember);
    const u8 enemies = g_Battle.target_selector & BATTLE_TARGET_ENEMY_SIDE;
    work->param.timer = 0;
    const u8 slot = session_bmagic_spawn_bolts(spell, enemies ? BATTLE_PARTY_CHARACTERS_COUNT : 0u,
                                              enemies ? 8u : BATTLE_PARTY_CHARACTERS_COUNT, Battle_SlotIsBlocked,
                                              bof3_bmagic_spawn_bolt);
    work->pos = g_BattleEffects[slot].pos;
    SND_SEQueueSelection(0x100);
    work->header.mode++;
}

static inline void bof3_bmagic_countdown_pick_random(void) {
    PartyMember* work = SELF(PartyMember);
    const u8 nibble = (work->arg.count == 1u) ? (u8)RANDOM_MASK(0xF) : 0u;
    (void)session_bmagic_step_countdown_pick_random(&work->arg.count, &work->param.timer, &work->timer,
                                                    &work->header.step, nibble);
}

static inline void bof3_bmagic_bolt_rise(void) {
    PartyMember* work = SELF(PartyMember);
    if (session_bmagic_step_bolt_rise(&work->param.timer, &work->timer, &work->arg.count, &work->header.step)) {
        const u8 enemy_side = (g_Battle.target_selector & BATTLE_TARGET_ENEMY_SIDE) ? 1u : 0u;
        void* battler = enemy_side ? (void*)&g_BattleEnemyBattlers[work->sub.battler]
                                   : (void*)&g_Game.members[work->sub.battler];
        GFX_PaletteFreeFadeTarget(battler);
        GFX_PaletteAllocFade(battler, -8, -8, -8, 1);
        Battle_ApplyDamageFlags(session_bmagic_target_battler_id(enemy_side, work->sub.battler), 0x10);
    }
}

static inline void bof3_bmagic_release_target(void) {
    PartyMember* work = SELF(PartyMember);
    if (session_bmagic_step_release_target(&work->param.timer, &work->arg.count, &work->header.step)) {
        const u8 enemy_side = (g_Battle.target_selector & BATTLE_TARGET_ENEMY_SIDE) ? 1u : 0u;
        const u8 target_id = session_bmagic_target_battler_id(enemy_side, work->sub.battler);
        void* battler = enemy_side ? (void*)&g_BattleEnemyBattlers[work->sub.battler]
                                   : (void*)&g_Game.members[work->sub.battler];
        Battle_MarkDamaged(target_id);
        GFX_PaletteFreeFadeTarget(battler);
        Battle_FadePoisonedBattler(target_id);
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_BOLT */

#ifdef BOF3_BMAGIC_BRIDGE_GROUP_HEAL

static inline void bof3_bmagic_spawn_heal(u8 effect_id, u8 battler, u8 delay) {
    const u8 slot = Battle_AllocEffect(1, effect_id) & BYTE_MASK;
    PartyMember* work = SELF(PartyMember);
    BattleEffect* child = &g_BattleEffects[slot];
    child->target.party = work;
    child->header.mode = 0;
    child->pick.battler = battler;
    child->arg.count = delay;
    work->param.timer++;
}

static inline void bof3_bmagic_group_heal_spawn(u8 spell, BMagicEffect* slots, size_t count) {
    PartyMember* work = SELF(PartyMember);
    const u8 enemies = g_Battle.target_selector & BATTLE_TARGET_ENEMY_SIDE;
    size_t i;

    for (i = 0u; i < count; ++i) {
        slots[i].header.flags = 0;
        slots[i].header.mode = 0;
        slots[i].header.step = 0;
    }
    work->param.timer = 0;
    work->header.mode += 1;
    session_bmagic_spawn_heals(spell, enemies ? BATTLE_PARTY_CHARACTERS_COUNT : 0u,
                               enemies ? 8u : BATTLE_PARTY_CHARACTERS_COUNT, &work->pick.battler,
                               Battle_SlotIsBlocked, bof3_bmagic_spawn_heal);
    SND_SEQueueSelection(EMI_SE_ID(SND_BANK_COMMON, 0));
}

static inline void bof3_bmagic_group_heal_end(u8 (*count_busy)(void)) {
    if (SELF(PartyMember)->param.timer == 0u) {
        const u8 busy = count_busy ? count_busy() : 0u;
        if (session_bmagic_should_finish_zero_tick(0u, busy)) {
            g_Battle.flags |= BATTLE_STATE_EFFECT_PLAYING;
            Effect_Reset();
        }
    }
}

static inline void bof3_bmagic_group_heal_task(u8 spell, BMagicEffect* slots, size_t count, BMagicEffect** active_slot,
                                               Callback slot_update, u8 (*count_busy)(void)) {
    size_t i;

    if (SELF(PartyMember)->header.mode == 0u) {
        bof3_bmagic_group_heal_spawn(spell, slots, count);
    } else if (SELF(PartyMember)->header.mode == 1u) {
        bof3_bmagic_group_heal_end(count_busy);
    }

    for (i = 0u; i < count; ++i) {
        if (slots[i].header.flags & 1u) {
            PartyMember* saved = g_BattleEffectBattler;
            *active_slot = &slots[i];
            g_BattleEffectBattler = slots[i].battler;
            slot_update();
            g_BattleEffectBattler = saved;
        }
    }
}

#endif /* BOF3_BMAGIC_BRIDGE_GROUP_HEAL */

#ifdef BOF3_BMAGIC_BRIDGE_WHELP

static inline BattleEffect* bof3_bmagic_breath_child(u8 mode) {
    const u8 slot = Battle_AllocEffect(BATTLE_EFFECT_MODE_MAGIC, BMAGIC_EFFECT_WHELP_BREATH) & BYTE_MASK;
    g_BattleEffects[slot].header.mode = mode;
    return &g_BattleEffects[slot];
}

static inline void bof3_bmagic_breath_actor(u8 actor, u8 task_owner) {
    BattleEffect* child = bof3_bmagic_breath_child(BMAGIC_WHELP_BREATH_EFFECT_ACTOR);
    child->param.timer = actor;
    child->target.party = task_owner ? SELF(PartyMember) : g_BattleEffectBattler;
}

static inline void bof3_bmagic_breath_init(void) {
    PartyMember* task = SELF(PartyMember);
    BattleEffect* stream;
    const u16* src;
    u16* dest;
    u16 blend;
    u32 base;
    u32 i;

    task->facing = g_BattleEffectBattler->facing;
    WorldPos_Copy(&task->pos, &g_BattleEffectBattler->pos);
    stream = bof3_bmagic_breath_child(BMAGIC_WHELP_BREATH_EFFECT_STREAM);
    stream->target.party = task;
    session_bmagic_breath_start(task->facing, &stream->arg.count, bof3_bmagic_breath_actor);

    src = g_AreaPaletteArena[AREA_PALETTE_BATL_OVR_ROW];
    dest = g_AreaPaletteCopy[AREA_PALETTE_BATL_OVR_ROW];
    for (base = 0; base < 48; base += 16) {
        blend = base == 16 ? 0 : PSX_COLOR_STP_BIT;
        dest[base] = 0;
        for (i = 1; i < 16; ++i) dest[base + i] = src[base + i] | blend;
    }
    g_GfxPalettePending = 1;
    task->param.timer = 0;
    task->arg.count = 0;
    ++task->header.mode;
}

static inline void bof3_bmagic_breath_wait(void) {
    PartyMember* task = SELF(PartyMember);
    session_bmagic_breath_wait(task->param.timer, &task->header.mode, bof3_bmagic_breath_actor);
}

static inline void bof3_bmagic_breath_grow(void) {
    PartyMember* stream = SELF(PartyMember);
    session_bmagic_breath_grow(&stream->timer, &stream->arg.count, &stream->header.step,
                               &g_BattleEffectBattler->param.timer);
}

#endif /* BOF3_BMAGIC_BRIDGE_WHELP */
