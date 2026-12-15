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
        return "{ w: number, x: number, y: number, z: number }";
    case FieldKind::Bytes:
        return "buffer";
    }
    return "any";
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
    out << "export type RuleStage = \"before\" | \"resolve\" | \"after\"\n\n";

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

    out << "export type Prototype = {\n"
        << "    type: string,\n"
        << "    id: string,\n"
        << "    [string]: any,\n"
        << "}\n\n";

    out << "export type EcsApi = {\n"
        << "    create: () -> Entity,\n"
        << "    destroy: (entity: Entity) -> (),\n"
        << "    valid: (entity: Entity) -> boolean,\n"
        << "    set_transform: (entity: Entity, pos: vector) -> (),\n"
        << "    get_transform: (entity: Entity) -> vector?,\n"
        << "    define_component: (name: string, fields: { [string]: string }) -> boolean,\n"
        << "    set_component: (entity: Entity, name: string, values: { [string]: any }) -> boolean,\n"
        << "    get_component: (entity: Entity, name: string) -> { [string]: any }?,\n"
        << "    set_relation: (src: Entity, rel: string, tgt: Entity, slot: string?) -> (),\n"
        << "    get_relation: (src: Entity, rel: string, slot: string?) -> Entity?,\n"
        << "    add_multi_relation: (src: Entity, rel: string, tgt: Entity) -> (),\n"
        << "    query_relations: (src: Entity, rel: string) -> { Entity },\n"
        << "}\n\n";

    out << "export type DataApi = {\n"
        << "    extend: (prototypes: { Prototype }) -> (),\n"
        << "    patch: (category: string, id: string, delta: { [string]: any }) -> boolean,\n"
        << "    remove: (category: string, id: string) -> boolean,\n"
        << "    count: (category: string?) -> number,\n"
        << "}\n\n";

    out << "export type EventsApi = {\n"
        << "    subscribe: (name: string, fn: (payload: number) -> ()) -> (),\n"
        << "    emit: (name: string, payload: number?) -> (),\n"
        << "}\n\n";

    out << "export type RulesApi = {\n"
        << "    add: (pipeline: string, ruleId: string, stage: RuleStage, priority: number, fn: (value: number, "
           "cancelled: boolean) -> (number, boolean)) -> (),\n"
        << "}\n\n";

    out << "export type SystemsApi = {\n"
        << "    disable: (name: string) -> boolean,\n"
        << "    enable: (name: string) -> boolean,\n"
        << "    replace: (name: string, fn: (dt: number) -> ()) -> boolean,\n"
        << "    register: (phase: SimPhase, name: string, fn: (dt: number) -> (), priority: number?) -> (),\n"
        << "}\n\n";

    out << "export type SavesApi = {\n"
        << "    set: (key: string, value: string) -> (),\n"
        << "    get: (key: string) -> string?,\n"
        << "}\n\n";

    out << R"luau(export type MenuRow = {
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
