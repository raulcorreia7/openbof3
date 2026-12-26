#include <engine/sim/luau_host.hpp>

#include <Luau/Allocator.h>
#include <Luau/Parser.h>
#include <algorithm>
#include <sstream>

namespace sim {

namespace {

[[nodiscard]] StrView LuauTypeForField(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::Bool:
        return "boolean";
    case FieldKind::I32:
    case FieldKind::I64:
    case FieldKind::U32:
    case FieldKind::U64:
    case FieldKind::F32:
    case FieldKind::F64:
    case FieldKind::StrID:
    case FieldKind::TextID:
    case FieldKind::Entity:
        return "number";
    case FieldKind::Vec3:
        return "vector";
    case FieldKind::Quat:
        return "Quat";
    case FieldKind::Bytes:
        return "buffer";
    }
    return "unknown";
}

constexpr cstr kLuauCoreApiTypes = R"luau(export type SettingScope = "startup" | "runtime-global" | "runtime-per-user"
export type ScalarValue = number | string | boolean
export type PrototypeValue = ScalarValue | PrototypeTable | PrototypeArray
export type PrototypeArray = { PrototypeValue }
export type PrototypeTable = { [string]: PrototypeValue }
export type PrototypeCategoryMap = { [string]: PrototypeTable }
export type PrototypeRawMap = { [string]: PrototypeCategoryMap }
export type ComponentValue = number | string | boolean | vector | buffer
export type FieldSchemaMap = { [string]: string }
export type ComponentValues = { [string]: ComponentValue }
export type PrototypePatch = { [string]: PrototypeValue }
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

)luau";

} // namespace

Str LuauHost::EmitDts(const SimWorld& world, StrView module_title) {
    std::ostringstream out;
    out << "--!strict\n";
    out << "-- Generated Luau type definitions for " << module_title << "\n\n";
    out << "export type Entity = number\n";
    out << "export type StrID = number\n";
    out << "export type StrId = StrID\n";
    out << "export type SimPhase = \"PreSim\" | \"Input\" | \"Sim\" | \"Rules\" | \"Physics\" | \"PostSim\" | "
           "\"RenderPrep\"\n";
    out << "export type RuleStage = \"before\" | \"resolve\" | \"after\"\n";
    out << "export type Quat = {\n"
        << "    w: number,\n"
        << "    x: number,\n"
        << "    y: number,\n"
        << "    z: number,\n"
        << "}\n\n";

    // Emit reflected component schemas from ReflectionCatalog in deterministic name order.
    auto schemas = world.Reflection().AllSchemas();
    std::ranges::sort(schemas, [](const SchemaDesc* a, const SchemaDesc* b) { return a->name < b->name; });

    for (const SchemaDesc* schema : schemas) {
        if (schema == nullptr || schema->name.empty()) continue;
        out << "export type " << schema->name << " = {\n";
        for (const FieldDesc& f : schema->fields) {
            out << "    " << f.name << ": " << LuauTypeForField(f.kind) << ",\n";
        }
        out << "}\n\n";
    }

    out << kLuauCoreApiTypes;
    out << "return {}\n";
    return out.str();
}

Str LuauHost::EmitScriptDocsMarkdown(const SimWorld& world, StrView module_title) {
    std::ostringstream out;
    out << "# " << module_title << " scripting reference\n\n";
    out << "Generated from the live reflection catalog and sandbox API.\n\n";
    out << "## Simulation phases\n\n";
    out << "`PreSim`, `Input`, `Sim`, `Rules`, `Physics`, `PostSim`, `RenderPrep`.\n\n";
    out << "## Rule stages\n\n";
    out << "`before`, `resolve`, `after`.\n\n";
    out << "## Sandbox globals\n\n";
    out << "| Global | Purpose |\n";
    out << "| --- | --- |\n";
    out << "| `ecs` | Entity lifecycle, transforms, reflected components, relations, and queries |\n";
    out << "| `data` | Stage-1 prototype registration, patching, removal, and lookup |\n";
    out << "| `script` | Lifecycle callbacks (`on_init`, `on_load`, `on_nth_tick`, `on_event`) |\n";
    out << "| `remote` | Cross-mod remote interface registration and invocation |\n";
    out << "| `events` | Deferred (`emit`) and immediate (`trigger`) event dispatch |\n";
    out << "| `rules` | Ordered rule pipeline registration and execution |\n";
    out << "| `systems` | Phase scheduler enable, disable, replace, wrap, and priority control |\n";
    out << "| `saves` | Per-mod isolated key-value persistence |\n";
    out << "| `log` | Structured logging (`trace`, `debug`, `info`, `warn`, `error`) |\n";
    out << "| `ui` | Declarative mod menu rows (`toggle`, `int`, `slider`, `choice`, `action`) |\n\n";
    out << "## Reflected components\n\n";

    auto schemas = world.Reflection().AllSchemas();
    std::ranges::sort(schemas, [](const SchemaDesc* a, const SchemaDesc* b) { return a->name < b->name; });
    if (schemas.empty()) {
        out << "_No reflected component schemas registered._\n";
        return out.str();
    }
    for (const SchemaDesc* schema : schemas) {
        if (schema == nullptr || schema->name.empty()) continue;
        out << "### `" << schema->name << "`\n\n";
        out << "| Field | Luau type |\n";
        out << "| --- | --- |\n";
        for (const FieldDesc& f : schema->fields) {
            out << "| `" << f.name << "` | `" << LuauTypeForField(f.kind) << "` |\n";
        }
        out << '\n';
    }
    return out.str();
}

Expected<void, LuauError> LuauHost::ValidateLuauSyntax(StrView source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions options{};
    const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, options);
    if (!result.errors.empty()) {
        return std::unexpected(LuauError{result.errors.front().getMessage()});
    }
    return {};
}

} // namespace sim
