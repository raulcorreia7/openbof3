--!strict
-- OpenBOF3 SDK Luau 0.750 type definitions (baseline; also emitted dynamically via LuauHost::emit_dts)

export type Entity = number
export type StrId = number
export type SimPhase = "PreSim" | "Input" | "Sim" | "Rules" | "Physics" | "PostSim" | "RenderPrep"
export type RuleStage = "before" | "resolve" | "after"

export type Prototype = {
    type: string,
    id: string,
    [string]: any,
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

return {}
