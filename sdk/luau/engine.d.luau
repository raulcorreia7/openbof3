--!strict
-- Engine SDK Luau 0.750 strict ambient type definitions for luau-lsp and mods.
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

export type EventHandler = (payload: EventPayload) -> ()
export type RuleCallback = (value: number, cancelled: boolean) -> (number, boolean)
export type SystemCallback = (dt: number) -> ()
export type SystemNextCallback = (dt: number?) -> ()
export type SystemWrapCallback = (dt: number, nextFn: SystemNextCallback) -> ()
export type BoolChangeHandler = (value: boolean) -> ()
export type NumberChangeHandler = (value: number) -> ()
export type ActionPressHandler = () -> string?
export type VisibilityValue = number | boolean

export type DataApi = {
    extend: (prototypes: PrototypeList) -> (),
    patch: (category: string, id: string, delta: PrototypePatch) -> boolean,
    remove: (category: string, id: string) -> boolean,
    count: (category: string?) -> number,
    get: (category: string, id: string) -> PrototypeTable?,
    ids: (category: string) -> StringList,
    categories: () -> StringList,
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

declare data: DataApi
declare events: EventsApi
declare rules: RulesApi
declare systems: SystemsApi
declare saves: SavesApi
declare ui: UiApi
declare log: LogApi
