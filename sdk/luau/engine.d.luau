--!strict
-- Engine SDK Luau 0.751 strict ambient type definitions for luau-lsp and mods.
-- Keep strictly in sync with engine/sim/script/luau_dts_emitter.cpp.

export type StrID = number
export type StrId = StrID
export type SimPhase = "PreSim" | "Input" | "Sim" | "Rules" | "Physics" | "PostSim" | "RenderPrep"
export type RuleStage = "before" | "resolve" | "after"

export type ScalarValue = number | string | boolean
export type PrototypeValue = ScalarValue | PrototypeTable | PrototypeArray
export type PrototypeArray = { PrototypeValue }
export type PrototypeTable = { [string]: PrototypeValue }
export type PrototypePatch = { [string]: PrototypeValue }
export type PrototypeCategoryMap = { [string]: PrototypeTable? }
export type PrototypeRawMap = { read [string]: PrototypeCategoryMap }
export type EventFieldValue = number | string | boolean
export type EventPayloadTable = { [string]: EventFieldValue }
export type EventPayload = number | EventPayloadTable
export type RuleParamMap = { [string]: number }
export type StringList = { string }

export type Prototype = {
    read type: string,
    read id: string,
}

export type PrototypeList = {
    read [number]: Prototype,
}

export type SettingScope = "startup" | "runtime-global" | "runtime-per-user"
export type SettingValue = boolean | number | string
export type SettingEntry = {
    read value: SettingValue,
}
export type SettingReadMap = {
    read [string]: SettingEntry,
}

export type SettingsApi = {
    read startup: SettingReadMap,
    read global: SettingReadMap,
}

export type UtilApi = {
    deepcopy: <T>(value: T) -> T,
}

export type StorageValue = ScalarValue | StorageArray | StorageTable
export type StorageArray = { StorageValue }
export type StorageTable = { [string]: StorageValue }

export type ModVersionChange = {
    read old_version: string?,
    read new_version: string?,
}
export type ModChangesMap = { [string]: ModVersionChange }
export type ConfigurationChangeEvent = {
    read mod_changes: ModChangesMap,
    read mod_startup_settings_changed: boolean,
}
export type NthTickEvent = {
    read tick: number,
    read nth_tick: number,
}

export type LifecycleCallback = () -> ()
export type ConfigurationChangedCallback = (event: ConfigurationChangeEvent) -> ()
export type NthTickCallback = (event: NthTickEvent) -> ()

export type ScriptApi = {
    on_init: (fn: LifecycleCallback?) -> (),
    on_load: (fn: LifecycleCallback?) -> (),
    on_configuration_changed: (fn: ConfigurationChangedCallback?) -> (),
    on_nth_tick: (interval: number, fn: NthTickCallback?) -> (),
}

export type RemoteValue = ScalarValue | RemoteTable | RemoteArray
export type RemoteArray = { RemoteValue }
export type RemoteTable = { [string]: RemoteValue }
export type RemoteFn = (...RemoteValue) -> ...RemoteValue
export type RemoteInterfaceMap = { [string]: RemoteFn }
export type RemoteMethodAllowlist = { [string]: boolean }
export type RemoteInterfacesTable = { [string]: RemoteMethodAllowlist }

export type RemoteApi = {
    add_interface: (name: string, methods: RemoteInterfaceMap) -> (),
    remove_interface: (name: string) -> boolean,
    call: (name: string, fnName: string, ...RemoteValue) -> ...RemoteValue,
    interfaces: () -> RemoteInterfacesTable,
}

export type CommandInvocation = {
    read name: string,
    read parameter: string,
}
export type CommandCallback = (command: CommandInvocation) -> string?

export type CommandsApi = {
    add_command: (name: string, help: string, fn: CommandCallback) -> (),
    remove_command: (name: string) -> boolean,
}

export type GuiAnchor = "top" | "left" | "center" | "right" | "screen"
export type GuiNodeType = "frame" | "flow" | "label" | "button" | "slider" | "progress_bar" | "table" | "scroll_pane"
export type GuiClearTarget = number | string

export type GuiNodeProps = {
    name: string?,
    caption: string?,
    tooltip: string?,
    style: string?,
    value: number?,
    min_value: number?,
    max_value: number?,
    column_count: number?,
    visible: boolean?,
    enabled: boolean?,
    horizontal: boolean?,
}

export type GuiNodeSpec = GuiNodeProps & {
    type: GuiNodeType,
}

export type GuiEvent = {
    read node_id: number,
    read owner_mod: string,
    read reload_generation: number,
    read value: number,
    read text: string,
}

export type GuiEventHandler = (event: GuiEvent) -> ()

export type GuiApi = {
    root: (anchor: GuiAnchor) -> number,
    add: (parent: number, spec: GuiNodeSpec) -> number,
    set: (id: number, props: GuiNodeProps) -> boolean,
    destroy: (id: number) -> boolean,
    clear: (target: GuiClearTarget?) -> (),
    on_click: (fn: GuiEventHandler?) -> (),
    on_value_changed: (fn: GuiEventHandler?) -> (),
}

export type EventHandler = (payload: EventPayload) -> ()
export type RuleCallback = (value: number, cancelled: boolean) -> (number, boolean)
export type SystemCallback = (dt: number) -> ()
export type SystemNextCallback = (dt: number?) -> ()
export type SystemWrapCallback = (dt: number, nextFn: SystemNextCallback) -> ()
export type BoolChangeHandler = (value: boolean) -> ()
export type NumberChangeHandler = (value: number) -> ()
export type ActionPressHandler = () -> string?
export type VisibilityValue = number | boolean

export type DataMutateCallback = () -> ()

export type DataApi = {
    read raw: PrototypeRawMap,
    extend: (prototypes: PrototypeList) -> (),
    patch: (category: string, id: string, delta: PrototypePatch) -> boolean,
    remove: (category: string, id: string) -> boolean,
    restore: (category: string?, id: string?) -> boolean,
    unfreeze: () -> boolean,
    refreeze: () -> boolean,
    mutate: (fn: DataMutateCallback) -> boolean,
    is_frozen: () -> boolean,
    generation: () -> number,
    count: (category: string?) -> number,
    get: (category: string, id: string) -> PrototypeTable?,
    ids: (category: string) -> StringList,
    categories: () -> StringList,
    numeric_id: (category: string, id: string) -> number?,
}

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

export type RenderApi = {
    set_feature: (name: string, enabled: boolean) -> boolean,
    is_feature_enabled: (name: string) -> boolean,
    set_param: (name: string, value: number) -> boolean,
    get_param: (name: string) -> number?,
    set_post_effect: (name: string, intensity: number) -> boolean,
    viewport_size: () -> (number, number),
    set_exposure: (ev: number) -> boolean,
    set_camera_fov: (fovDeg: number) -> boolean,
}

export type VfxApi = {
    spawn: (effectId: string, x: number, y: number, z: number, scale: number?) -> number,
    stop: (handle: number) -> boolean,
    set_param: (handle: number, name: string, value: number) -> boolean,
    burst: (effectId: string, x: number, y: number, z: number, count: number?) -> boolean,
    clear_all: () -> (),
}

export type WeatherApi = {
    set_preset: (presetId: string, transitionSec: number?) -> boolean,
    current_preset: () -> string,
    set_intensity: (intensity: number) -> boolean,
    set_wind: (x: number, y: number, z: number, speed: number?) -> boolean,
    set_time_of_day: (hours: number) -> boolean,
}

export type AudioApi = {
    play_sfx: (clipId: string, volume: number?, pitch: number?) -> number,
    stop_sfx: (handle: number) -> boolean,
    play_music: (trackId: string, fadeSec: number?, loop: boolean?) -> boolean,
    stop_music: (fadeSec: number?) -> boolean,
    set_bus_volume: (busName: string, volume: number) -> boolean,
    get_bus_volume: (busName: string) -> number,
    set_reverb: (presetId: string, wetMix: number?) -> boolean,
}

export type InputApi = {
    is_action_down: (action: string) -> boolean,
    is_action_pressed: (action: string) -> boolean,
    get_axis: (axisName: string) -> number,
    get_pointer: () -> (number, number),
    set_context: (contextName: string) -> boolean,
    action_glyph: (action: string) -> string,
}

export type HapticsApi = {
    rumble: (lowFreq: number, highFreq: number, durationSec: number) -> boolean,
    trigger_preset: (presetId: string, scale: number?) -> boolean,
    stop: () -> (),
    is_supported: () -> boolean,
}

export type VfsApi = {
    exists: (path: string) -> boolean,
    read_text: (path: string) -> string?,
    file_size: (path: string) -> number?,
    is_directory: (path: string) -> boolean,
    resolve_path: (path: string) -> string?,
}

export type SpriteExtApi = {
    set_tint: (spriteId: string, r: number, g: number, b: number, a: number?) -> boolean,
    set_scale: (spriteId: string, sx: number, sy: number) -> boolean,
    set_shader_param: (spriteId: string, param: string, value: number) -> boolean,
    play_anim: (spriteId: string, animName: string, speed: number?) -> boolean,
    clear_override: (spriteId: string) -> boolean,
}

export type RmlUiApi = {
    load_document: (path: string, docId: string?) -> boolean,
    close_document: (docId: string) -> boolean,
    set_visible: (docId: string, visible: boolean) -> boolean,
    set_text: (docId: string, elementId: string, text: string) -> boolean,
    set_class: (docId: string, elementId: string, className: string, active: boolean) -> boolean,
    set_attr: (docId: string, elementId: string, attrName: string, value: string) -> boolean,
    dispatch_event: (docId: string, elementId: string, eventName: string, payload: string?) -> boolean,
}

export type TimerCallback = (timerId: number, elapsed: number) -> ()

export type TimersApi = {
    after: (delaySec: number, fn: TimerCallback) -> number,
    every: (intervalSec: number, fn: TimerCallback) -> number,
    cancel: (timerId: number) -> boolean,
    clear: () -> number,
    active_count: () -> number,
}

export type GameHookCallback = (value: number, tag: string, cancelled: boolean) -> (number?, boolean?)

export type GameHooksApi = {
    on: (hookName: string, fn: GameHookCallback, priority: number?) -> number,
    off: (handle: number) -> boolean,
    invoke: (hookName: string, value: number?, tag: string?) -> (number, boolean),
    has: (hookName: string) -> boolean,
    count: (hookName: string?) -> number,
}

declare data: DataApi
declare settings: SettingsApi
declare util: UtilApi
declare script: ScriptApi
declare remote: RemoteApi
declare commands: CommandsApi
declare storage: StorageTable
declare gui: GuiApi
declare events: EventsApi
declare rules: RulesApi
declare systems: SystemsApi
declare saves: SavesApi
declare ui: UiApi
declare log: LogApi
declare render: RenderApi
declare vfx: VfxApi
declare weather: WeatherApi
declare audio: AudioApi
declare input: InputApi
declare haptics: HapticsApi
declare vfs: VfsApi
declare sprite_ext: SpriteExtApi
declare rmlui: RmlUiApi
declare timers: TimersApi
declare game_hooks: GameHooksApi
