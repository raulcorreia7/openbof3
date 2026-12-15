--!strict
-- OpenBOF SDK Luau 0.750 type definitions (baseline; also emitted dynamically via LuauHost::emit_dts)

export type Entity = number
export type StrId = number
export type SimPhase = "PreSim" | "Input" | "Sim" | "Rules" | "Physics" | "PostSim" | "RenderPrep"
export type RuleStage = "before" | "resolve" | "after"

export type Prototype = {
    type: string,
    id: string,
    [string]: any,
}

export type CustomAreaPrototype = Prototype & {
    type: "custom_area",
    name: string?,
    atlas_source: string?,
    width: number,
    height: number,
    spawn_x: number?,
    spawn_y: number?,
    wall_border: boolean?,
    safe_zone: boolean?,
    all_items_shop: boolean?,
    guaranteed_escape: boolean?,
    unlock_sandbox_kit: boolean?,
    bgm_area: string?,
    bgm_track: number?,
}

export type CustomAreaRegionPrototype = Prototype & {
    type: "custom_area_region",
    area: string,
    order: number?,
    x: number,
    y: number,
    w: number?,
    h: number?,
    cell_code: number?,
    height: number?,
    ramp_dir: ("none" | "north" | "south" | "east" | "west")?,
    height_start: number?,
    height_end: number?,
}

export type CustomAreaEntityPrototype = Prototype & {
    type: "custom_area_entity",
    area: string,
    kind: string,
    x: number,
    y: number,
    label: string?,
    dialogue: string?,
    sprite_area: string?,
    sprite_kind: string?,
    character_sprite: number?,
    target_area: string?,
    target_x: number?,
    target_y: number?,
    target_activity: string?,
    target_chapter: number?,
    spawner_mode: string?,
    control_event: string?,
    control_payload: number?,
}

export type CustomAreaTriggerPrototype = Prototype & {
    type: "custom_area_trigger",
    area: string,
    x: number,
    y: number,
    w: number?,
    h: number?,
    once: boolean?,
    banner: string?,
    event: string?,
    payload: number?,
    warp_area: string?,
    warp_x: number?,
    warp_y: number?,
}

export type EcsApi = {
    create: () -> Entity,
    destroy: (entity: Entity) -> (),
    valid: (entity: Entity) -> boolean,
    set_transform: (entity: Entity, pos: vector) -> (),
    get_transform: (entity: Entity) -> vector?,
    define_component: (name: string, fields: { [string]: string }) -> boolean,
    set_component: (entity: Entity, name: string, values: { [string]: any }) -> boolean,
    get_component: (entity: Entity, name: string) -> { [string]: any }?,
    set_relation: (src: Entity, rel: string, tgt: Entity, slot: string?) -> (),
    get_relation: (src: Entity, rel: string, slot: string?) -> Entity?,
    add_multi_relation: (src: Entity, rel: string, tgt: Entity) -> (),
    query_relations: (src: Entity, rel: string) -> { Entity },
}

export type DataApi = {
    extend: (prototypes: { Prototype }) -> (),
    patch: (category: string, id: string, delta: { [string]: any }) -> boolean,
    remove: (category: string, id: string) -> boolean,
    count: (category: string?) -> number,
}

export type EventsApi = {
    subscribe: (name: string, fn: (payload: number) -> ()) -> (),
    emit: (name: string, payload: number?) -> (),
}

export type RulesApi = {
    add: (pipeline: string, ruleId: string, stage: RuleStage, priority: number, fn: (value: number, cancelled: boolean) -> (number, boolean)) -> (),
}

export type SystemsApi = {
    disable: (name: string) -> boolean,
    enable: (name: string) -> boolean,
    replace: (name: string, fn: (dt: number) -> ()) -> boolean,
    register: (phase: SimPhase, name: string, fn: (dt: number) -> (), priority: number?) -> (),
}

export type SavesApi = {
    set: (key: string, value: string) -> (),
    get: (key: string) -> string?,
}

export type MenuRow = {
    id: string,
    label: string,
    parent: string?,
    visible_when: string?,
    equals: (number | boolean)?,
}

export type NumericRow = MenuRow & {
    min: number?,
    max: number?,
    step: number?,
    default: number?,
    on_change: ((number) -> ())?,
}

export type UiApi = {
    toggle: (MenuRow & { default: boolean?, on_change: ((boolean) -> ())? }) -> (),
    int: (NumericRow) -> (),
    slider: (NumericRow) -> (),
    choice: (MenuRow & { choices: {string}, default: number?, on_change: ((number) -> ())? }) -> (),
    action: (MenuRow & { on_press: () -> string? }) -> (),
    section: (MenuRow) -> (),
    submenu: (MenuRow) -> (),
}

return {}
