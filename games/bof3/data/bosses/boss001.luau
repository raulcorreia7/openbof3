--!strict
-- Boss boss001: Multi-phase encounter thresholds and destructible parts.

type BossRecord = {
    type: "boss",
    id: string,
    display_name: string,
    base_level: number,
    base_hp: number,
    base_power: number,
    base_defense: number,
    base_agility: number,
}

type BossPhaseRecord = {
    type: "boss_phase",
    id: string,
    boss: string,
    target_phase: string,
    hp_ratio_below: number,
    on_enter_event: string,
    power_pct_add: number,
    agility_pct_add: number,
}

type BossPartRecord = {
    type: "boss_part",
    id: string,
    boss: string,
    display_name: string,
    hp_ratio_of_core: number,
    blocks_core: boolean,
}

type Boss001Record = BossRecord | BossPhaseRecord | BossPartRecord
type Boss001RecordList = { Boss001Record }

local records: Boss001RecordList = {
    {
        type = "boss",
        id = "boss001",
        display_name = "Mine Guardian",
        base_level = 6,
        base_hp = 2400,
        base_power = 48,
        base_defense = 30,
        base_agility = 22,
    },
    {
        type = "boss_phase",
        id = "boss001_phase_two",
        boss = "boss001",
        target_phase = "phase_two",
        hp_ratio_below = 0.65,
        on_enter_event = "boss001.enter_phase_two",
        power_pct_add = 20,
        agility_pct_add = 15,
    },
    {
        type = "boss_phase",
        id = "boss001_enraged",
        boss = "boss001",
        target_phase = "enraged",
        hp_ratio_below = 0.30,
        on_enter_event = "boss001.enter_enraged",
        power_pct_add = 45,
        agility_pct_add = 30,
    },
    {
        type = "boss_part",
        id = "boss001_shell_left",
        boss = "boss001",
        display_name = "Chrysm Carapace Left",
        hp_ratio_of_core = 0.25,
        blocks_core = true,
    },
    {
        type = "boss_part",
        id = "boss001_shell_right",
        boss = "boss001",
        display_name = "Chrysm Carapace Right",
        hp_ratio_of_core = 0.25,
        blocks_core = false,
    },
}

data.extend(records)
