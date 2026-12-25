--!strict
-- OpenBOF SDK Luau 0.750 strict ambient type definitions for luau-lsp and mods.
-- Keep in sync with engine/sim/src/script/luau_dts_emitter.cpp and engine/modding/.

export type Entity = number
export type StrID = number
export type StrId = StrID
export type SimPhase = "PreSim" | "Input" | "Sim" | "Rules" | "Physics" | "PostSim" | "RenderPrep"
export type RuleStage = "before" | "resolve" | "after"
export type RampDirection = "none" | "north" | "south" | "east" | "west"
export type SettingScope = "startup" | "runtime-global" | "runtime-per-user"

export type Quat = {
    w: number,
    x: number,
    y: number,
    z: number,
}

export type ScalarValue = number | string | boolean
export type PrototypeValue = ScalarValue | PrototypeTable | PrototypeArray
export type PrototypeArray = { PrototypeValue }
export type PrototypeTable = { [string]: PrototypeValue }
export type PrototypeCategoryMap = { [string]: PrototypeTable }
export type PrototypeRawMap = { [string]: PrototypeCategoryMap }
export type PrototypePatch = { [string]: PrototypeValue }
export type ComponentValue = number | string | boolean | vector | buffer
export type FieldSchemaMap = { [string]: string }
export type ComponentValues = { [string]: ComponentValue }
export type EventFieldValue = number | string | boolean
export type EventPayloadTable = { [string]: EventFieldValue }
export type EventPayload = number | EventPayloadTable
export type RuleParamMap = { [string]: number }
export type EntityList = { Entity }
export type StringList = { string }

export type Prototype = {
    read type: string,
    read id: string,
}

export type PrototypeList = {
    read [number]: Prototype,
}

export type SettingEntry = {
    read value: ScalarValue,
}

export type SettingScopeMap = {
    read [string]: SettingEntry,
}

export type SettingsApi = {
    read startup: SettingScopeMap,
    read global: SettingScopeMap,
    read player: SettingScopeMap,
}

export type ModVersionChange = {
    read old_version: string?,
    read new_version: string?,
}

export type ModChangeMap = {
    read [string]: ModVersionChange,
}

export type ConfigurationChangedData = {
    read mod_changes: ModChangeMap,
    read added: StringList,
    read missing: StringList,
    read changed: StringList,
}

export type NthTickEvent = {
    read tick: number,
    read nth_tick: number,
}

export type EventFilterSpec = {
    filter: string,
    value: EventFieldValue,
}

export type EventFilterList = { EventFilterSpec }

export type InitHandler = () -> ()
export type LoadHandler = () -> ()
export type ConfigurationChangedHandler = (data: ConfigurationChangedData) -> ()
export type NthTickHandler = (event: NthTickEvent) -> ()
export type EventHandler = (payload: EventPayload) -> ()
export type RuleCallback = (value: number, cancelled: boolean) -> (number, boolean)
export type SystemCallback = (dt: number) -> ()
export type SystemNextCallback = (dt: number?) -> ()
export type SystemWrapCallback = (dt: number, nextFn: SystemNextCallback) -> ()
export type BoolChangeHandler = (value: boolean) -> ()
export type NumberChangeHandler = (value: number) -> ()
export type ActionPressHandler = () -> string?
export type VisibilityValue = number | boolean
export type AreaRef = number | string
export type EntityOrId = number | string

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

export type EcsApi = {
    create: () -> Entity,
    destroy: (entity: Entity) -> (),
    valid: (entity: Entity) -> boolean,
    set_transform: (entity: Entity, pos: vector) -> (),
    get_transform: (entity: Entity) -> vector?,
    define_component: (name: string, fields: FieldSchemaMap) -> boolean,
    set_component: (entity: Entity, name: string, values: ComponentValues) -> boolean,
    get_component: (entity: Entity, name: string) -> ComponentValues?,
    has_component: (entity: Entity, name: string) -> boolean,
    remove_component: (entity: Entity, name: string) -> boolean,
    query: (name: string) -> EntityList,
    set_relation: (src: Entity, rel: string, tgt: Entity, slot: string?) -> (),
    get_relation: (src: Entity, rel: string, slot: string?) -> Entity?,
    add_multi_relation: (src: Entity, rel: string, tgt: Entity) -> (),
    query_relations: (src: Entity, rel: string) -> EntityList,
}

export type DataApi = {
    raw: PrototypeRawMap,
    extend: (prototypes: PrototypeList) -> (),
    patch: (category: string, id: string, delta: PrototypePatch) -> boolean,
    remove: (category: string, id: string) -> boolean,
    count: (category: string?) -> number,
    get: (category: string, id: string) -> PrototypeTable?,
    ids: (category: string) -> StringList,
    categories: () -> StringList,
}

export type ScriptApi = {
    on_init: (fn: InitHandler) -> (),
    on_load: (fn: LoadHandler) -> (),
    on_configuration_changed: (fn: ConfigurationChangedHandler) -> (),
    on_nth_tick: (nthTick: number, fn: NthTickHandler) -> (),
    on_event: (name: string, fn: EventHandler, filters: EventFilterList?) -> (),
}

export type RemoteFn = (...ScalarValue) -> ...ScalarValue
export type RemoteInterface = { [string]: RemoteFn }

export type RemoteApi = {
    add_interface: (name: string, functions: RemoteInterface) -> (),
    call: (name: string, fnName: string, ...ScalarValue) -> ...ScalarValue,
}

export type StorageMap = { [string]: PrototypeValue }

export type EventsApi = {
    subscribe: (name: string, fn: EventHandler) -> (),
    emit: (name: string, payload: EventPayload?) -> (),
    trigger: (name: string, payload: EventPayload?) -> (),
}

export type RulesApi = {
    param: (name: string) -> number?,
    tag: () -> string?,
    add: (pipeline: string, ruleId: string, stage: RuleStage, priority: number, fn: RuleCallback) -> (),
    remove: (pipeline: string, ruleId: string) -> boolean,
    execute: (pipeline: string, value: number, tag: string?, params: RuleParamMap?) -> (number, boolean),
}

export type SystemsApi = {
    disable: (name: string) -> boolean,
    enable: (name: string) -> boolean,
    replace: (name: string, fn: SystemCallback) -> boolean,
    wrap: (name: string, fn: SystemWrapCallback) -> boolean,
    set_priority: (name: string, priority: number) -> boolean,
    has: (name: string) -> boolean,
    register: (phase: SimPhase, name: string, fn: SystemCallback, priority: number?) -> boolean,
}

export type GameApi = {
    mode: () -> string,
    set_mode: (modeName: string) -> boolean,
    area: () -> (number, string),
    warp: (areaRef: AreaRef, x: number?, y: number?, pushReturn: boolean?) -> boolean,
    chapter: () -> number,
    set_chapter: (chapter: number) -> boolean,
    get_flag: (flagId: number) -> boolean,
    set_flag: (flagId: number, value: boolean) -> boolean,
    party_add: (idOrEntity: EntityOrId, active: boolean?) -> Entity?,
    party_remove: (entity: Entity) -> boolean,
    party_swap: (activeEntity: Entity, reserveEntity: Entity) -> boolean,
    party_leader: (entity: Entity) -> boolean,
    give_item: (itemId: EntityOrId, qty: number?) -> number,
    take_item: (itemId: EntityOrId, qty: number?) -> boolean,
    item_count: (itemId: EntityOrId) -> number,
    start_battle: (encounterSlot: number?, areaIndex: number?, scripted: boolean?) -> boolean,
    start_dialogue: (messageIndex: number, areaIndex: number?) -> boolean,
    open_shop: (storeIndex: number) -> boolean,
    play_music: (areaId: string, track: number?) -> boolean,
    play_sound: (cueName: string) -> boolean,
    notify: (message: string) -> boolean,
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
declare settings: SettingsApi
declare script: ScriptApi
declare remote: RemoteApi
declare storage: StorageMap
declare events: EventsApi
declare rules: RulesApi
declare systems: SystemsApi
declare saves: SavesApi
declare ui: UiApi
declare log: LogApi
declare game: GameApi
