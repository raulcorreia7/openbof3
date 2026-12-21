#include <engine/sim/luau_host.hpp>

#include <Luau/Allocator.h>
#include <Luau/Parser.h>
#include <algorithm>
#include <sstream>

namespace engine::sim {

namespace {

[[nodiscard]] StrView luau_type_for_field(FieldKind kind) noexcept {
    switch (kind) {
    case FieldKind::Bool:
        return "boolean";
    case FieldKind::I32:
    case FieldKind::I64:
    case FieldKind::U32:
    case FieldKind::U64:
    case FieldKind::F32:
    case FieldKind::F64:
    case FieldKind::StrId:
    case FieldKind::TextId:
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

} // namespace

Str LuauHost::emit_dts(const SimWorld& world, StrView module_title) {
    std::ostringstream out;
    out << "--!strict\n";
    out << "-- Generated Luau type definitions for " << module_title << "\n\n";
    out << "export type Entity = number\n";
    out << "export type StrId = number\n";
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
    auto schemas = world.reflection().all_schemas();
    std::ranges::sort(schemas, [](const SchemaDesc* a, const SchemaDesc* b) { return a->name < b->name; });

    for (const SchemaDesc* schema : schemas) {
        if (schema == nullptr || schema->name.empty()) continue;
        out << "export type " << schema->name << " = {\n";
        for (const FieldDesc& f : schema->fields) {
            out << "    " << f.name << ": " << luau_type_for_field(f.kind) << ",\n";
        }
        out << "}\n\n";
    }

    out << R"luau(export type PrototypeValue = number | string | boolean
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

)luau";
    out << "return {}\n";
    return out.str();
}

Expected<void, LuauError> LuauHost::validate_luau_syntax(StrView source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions options{};
    const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, options);
    if (!result.errors.empty()) {
        return std::unexpected(LuauError{result.errors.front().getMessage()});
    }
    return {};
}

} // namespace engine::sim
