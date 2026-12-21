--!strict
-- OpenBOF SDK Luau 0.750 strict ambient type definitions for luau-lsp and mods.
-- Keep in sync with engine/sim/src/luau_dts_emitter.cpp and engine/sim/src/luau_ecs_bridge.cpp.

export type Entity = number
export type StrId = number
export type SimPhase = "PreSim" | "Input" | "Sim" | "Rules" | "Physics" | "PostSim" | "RenderPrep"
export type RuleStage = "before" | "resolve" | "after"
export type RampDirection = "none" | "north" | "south" | "east" | "west"

export type Quat = {
    w: number,
    x: number,
    y: number,
    z: number,
}

export type PrototypeValue = number | string | boolean
export type ComponentValue = number | string | boolean | vector | buffer
export type FieldSchemaMap = { [string]: string }
export type ComponentValues = { [string]: ComponentValue }
export type PrototypePatch = { [string]: PrototypeValue }
export type EntityList = { Entity }
export type StringList = { string }

export type Prototype = {
    read type: string,
    read id: string,
}

export type PrototypeList = {
    read [number]: Prototype,
}

export type CustomAreaPrototype = {
    type: "custom_area",
    id: string,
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
    floor_tile_x: number?,
    floor_tile_y: number?,
    floor_alt_tile_x: number?,
    floor_alt_tile_y: number?,
}

export type CustomAreaRegionPrototype = {
    type: "custom_area_region",
    id: string,
    area: string,
    order: number?,
    x: number,
    y: number,
    w: number?,
    h: number?,
    cell_code: number?,
    height: number?,
    ramp_dir: RampDirection?,
    height_start: number?,
    height_end: number?,
    tile_x: number?,
    tile_y: number?,
}

export type CustomAreaEntityPrototype = {
    type: "custom_area_entity",
    id: string,
    area: string,
    kind: string,
    x: number,
    y: number,
    label: string?,
    dialogue: string?,
    value: number?,
    pace: boolean?,
    target_kind: string?,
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

export type CustomAreaTriggerPrototype = {
    type: "custom_area_trigger",
    id: string,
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

export type EventHandler = (payload: number) -> ()
export type RuleCallback = (value: number, cancelled: boolean) -> (number, boolean)
export type SystemCallback = (dt: number) -> ()
export type BoolChangeHandler = (value: boolean) -> ()
export type NumberChangeHandler = (value: number) -> ()
export type ActionPressHandler = () -> string?
export type VisibilityValue = number | boolean

export type EcsApi = {
    create: () -> Entity,
    destroy: (entity: Entity) -> (),
    valid: (entity: Entity) -> boolean,
    set_transform: (entity: Entity, pos: vector) -> (),
    get_transform: (entity: Entity) -> vector?,
    define_component: (name: string, fields: FieldSchemaMap) -> boolean,
    set_component: (entity: Entity, name: string, values: ComponentValues) -> boolean,
    get_component: (entity: Entity, name: string) -> ComponentValues?,
    set_relation: (src: Entity, rel: string, tgt: Entity, slot: string?) -> (),
    get_relation: (src: Entity, rel: string, slot: string?) -> Entity?,
    add_multi_relation: (src: Entity, rel: string, tgt: Entity) -> (),
    query_relations: (src: Entity, rel: string) -> EntityList,
}

export type DataApi = {
    extend: (prototypes: PrototypeList) -> (),
    patch: (category: string, id: string, delta: PrototypePatch) -> boolean,
    remove: (category: string, id: string) -> boolean,
    count: (category: string?) -> number,
}

export type EventsApi = {
    subscribe: (name: string, fn: EventHandler) -> (),
    emit: (name: string, payload: number?) -> (),
}

export type RulesApi = {
    param: (name: string) -> number?,
    tag: () -> string?,
    add: (pipeline: string, ruleId: string, stage: RuleStage, priority: number, fn: RuleCallback) -> (),
}

export type SystemsApi = {
    disable: (name: string) -> boolean,
    enable: (name: string) -> boolean,
    replace: (name: string, fn: SystemCallback) -> boolean,
    register: (phase: SimPhase, name: string, fn: SystemCallback, priority: number?) -> boolean,
}

export type SavesApi = {
    set: (key: string, value: string) -> (),
    get: (key: string) -> string?,
}

export type LogApi = {
    trace: (message: string) -> (),
    debug: (message: string) -> (),
    info: (message: string) -> (),
    warn: (message: string) -> (),
    error: (message: string) -> (),
}

export type MenuRow = {
    id: string,
    label: string,
    parent: string?,
    visible_when: string?,
    equals: VisibilityValue?,
}

export type ToggleRow = MenuRow & {
    default: boolean?,
    on_change: BoolChangeHandler?,
}

export type NumericRow = MenuRow & {
    min: number?,
    max: number?,
    step: number?,
    default: number?,
    on_change: NumberChangeHandler?,
}

export type ChoiceRow = MenuRow & {
    choices: StringList,
    default: number?,
    on_change: NumberChangeHandler?,
}

export type ActionRow = MenuRow & {
    on_press: ActionPressHandler,
}

export type UiApi = {
    toggle: (row: ToggleRow) -> (),
    int: (row: NumericRow) -> (),
    slider: (row: NumericRow) -> (),
    choice: (row: ChoiceRow) -> (),
    action: (row: ActionRow) -> (),
    section: (row: MenuRow) -> (),
    submenu: (row: MenuRow) -> (),
}

declare ecs: EcsApi
declare data: DataApi
declare events: EventsApi
declare rules: RulesApi
declare systems: SystemsApi
declare saves: SavesApi
declare ui: UiApi
declare log: LogApi
