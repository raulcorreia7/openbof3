#include <engine/sim/luau_host.hpp>

#include <doctest/doctest.h>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;

const FieldDesc* field_named(const SchemaDesc* schema, StrView name) {
    if (schema == nullptr) return nullptr;
    for (const FieldDesc& field : schema->fields) {
        if (StrView{field.name.data(), field.name.size()} == name) return &field;
    }
    return nullptr;
}

TEST_CASE("luau_fields_test: all component field kinds round-trip deterministically") {
    SimWorld world;
    LuauHost luau{world};
    const auto result = luau.eval_mod_chunk("fields", "all_kinds", R"luau(
        assert(ecs.define_component("AllKinds", {
            flag = "bool", i = "i32", big = "i64", u = "u32", ubig = "u64",
            small = "f32", real = "f64", tag = "strid", ref = "entity", pos = "vec3"
        }))
        assert(ecs.define_component("OrderA", { b = "i32", a = "i32" }))
        assert(ecs.define_component("OrderB", { a = "i32", b = "i32" }))

        local actor = ecs.create()
        local target = ecs.create()
        assert(ecs.set_component(actor, "AllKinds", {
            flag = true, i = -7, big = -9007199254740992, u = 4000000000, ubig = 9007199254740992,
            small = 1.25, real = -2.5, tag = 123456789, ref = target, pos = vector.create(1, 2, 3)
        }))
        local values = ecs.get_component(actor, "AllKinds")
        assert(values.flag == true)
        assert(values.i == -7)
        assert(values.big == -9007199254740992)
        assert(values.u == 4000000000)
        assert(values.ubig == 9007199254740992)
        assert(values.small == 1.25)
        assert(values.real == -2.5)
        assert(values.tag == 123456789)
        assert(values.ref == target)
        assert(values.pos.x == 1 and values.pos.y == 2 and values.pos.z == 3)

        local patch = setmetatable({i = 9}, {__index = function() error("unexpected lookup") end})
        assert(ecs.set_component(actor, "AllKinds", patch))
        values = ecs.get_component(actor, "AllKinds")
        assert(values.i == 9 and values.real == -2.5 and values.ref == target)
    )luau");
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));

    const SchemaDesc* all = world.dynamic_storage().schema("AllKinds"_id);
    REQUIRE(all != nullptr);
    CHECK(all->fields.size() == 10u);
    for (usize i = 1; i < all->fields.size(); ++i) {
        CHECK(all->fields[i - 1].name < all->fields[i].name);
    }
    const SchemaDesc* order_a = world.dynamic_storage().schema("OrderA"_id);
    const SchemaDesc* order_b = world.dynamic_storage().schema("OrderB"_id);
    REQUIRE(order_a != nullptr);
    REQUIRE(order_b != nullptr);
    REQUIRE(order_a->fields.size() == 2u);
    REQUIRE(order_b->fields.size() == 2u);
    CHECK(order_a->fields[0].name == "a");
    CHECK(order_a->fields[1].name == "b");
    CHECK(order_a->fields[0].offset == 0u);
    CHECK(order_a->fields[1].offset == 4u);
    CHECK(order_b->fields[0].offset == order_a->fields[0].offset);
    CHECK(order_b->fields[1].offset == order_a->fields[1].offset);
    CHECK(order_b->layout_hash != 0u);
}

TEST_CASE("luau_fields_test: invalid values reject atomically without partial writes") {
    SimWorld world;
    auto& registry = world.registry();
    const entt::entity untouched = registry.create();
    LuauHost luau{world};
    const Str source = Str("local untouched = ") + std::to_string(entt::to_integral(untouched)) + R"luau(
        assert(ecs.define_component("Strict", {
            flag = "bool", i = "i32", big = "i64", u = "u32", ubig = "u64",
            small = "f32", real = "f64", tag = "strid", ref = "entity", pos = "vec3"
        }))
        local e = ecs.create()
        assert(ecs.set_component(e, "Strict", {
            flag = true, i = 1, big = 1, u = 1, ubig = 1, small = 1,
            real = 2.5, tag = 7, ref = e, pos = vector.create(1, 2, 3)
        }))
        local bad = {
            { i = 5, real = 0/0 },
            { i = 5, real = 1/0 },
            { i = 5, small = 1e39 },
            { i = 5, small = 0/0 },
            { i = 2.5 },
            { i = 2147483648 },
            { i = -2147483649 },
            { u = -1 },
            { u = 4294967296 },
            { u = 1.5 },
            { big = 2^63 },
            { big = 1/0 },
            { ubig = -1 },
            { ubig = 2^64 },
            { ubig = 1.5 },
            { flag = 1 },
            { tag = 2^64 },
            { tag = "abc" },
            { ref = -1 },
            { ref = 1.5 },
            { pos = { x = 1, y = 2, z = 3 } },
            { pos = vector.create(0/0, 0, 0) },
            { i = 5, missing = 1 },
            { [1] = 2 },
            { ["i" .. string.char(0)] = 6 },
        }
        for _, values in ipairs(bad) do
            assert(ecs.set_component(e, "Strict", values) == false)
        end
        local current = ecs.get_component(e, "Strict")
        assert(current.flag == true and current.i == 1 and current.big == 1)
        assert(current.u == 1 and current.ubig == 1 and current.small == 1)
        assert(current.real == 2.5 and current.tag == 7 and current.ref == e)
        assert(current.pos.x == 1 and current.pos.y == 2 and current.pos.z == 3)

        assert(ecs.set_component(untouched, "Strict", { i = 5, real = 0/0 }) == false)
        assert(ecs.get_component(untouched, "Strict") == nil)
    )luau";
    const auto result = luau.eval_mod_chunk("fields", "invalid_values", source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
    CHECK_FALSE(world.dynamic_storage().has("Strict"_id, untouched));
    CHECK(world.dynamic_storage().count("Strict"_id) == 1u);
}

TEST_CASE("luau_fields_test: invalid entity ids and transform positions reject before casts") {
    SimWorld world;
    LuauHost luau{world};
    const auto result = luau.eval_mod_chunk("fields", "invalid_entities", R"luau(
        assert(ecs.define_component("Box", { x = "i32" }))
        local actor = ecs.create()
        local target = ecs.create()
        local bad = { 0/0, 1/0, -1/0, 1.5, -1, 2^64, "1", {} }
        for _, id in ipairs(bad) do
            assert(not pcall(ecs.valid, id))
            assert(not pcall(ecs.destroy, id))
            assert(not pcall(ecs.get_transform, id))
            assert(not pcall(ecs.set_transform, id, vector.create(1, 2, 3)))
            assert(not pcall(ecs.set_component, id, "Box", { x = 1 }))
            assert(not pcall(ecs.get_component, id, "Box"))
            assert(not pcall(ecs.set_relation, id, "rel", target))
            assert(not pcall(ecs.set_relation, actor, "rel", id))
            assert(not pcall(ecs.get_relation, id, "rel"))
            assert(not pcall(ecs.add_multi_relation, id, "rel", target))
            assert(not pcall(ecs.add_multi_relation, actor, "rel", id))
            assert(not pcall(ecs.query_relations, id, "rel"))
        end
        assert(ecs.valid(2^64 - 2048) == false)
        assert(ecs.get_transform(2^64 - 2048) == nil)
        assert(not pcall(ecs.set_transform, actor, vector.create(0/0, 0, 0)))
        assert(ecs.get_transform(actor) == nil)
        assert(not pcall(ecs.set_transform, actor, vector.create(0, 1/0, 0)))
        ecs.destroy(target)
        assert(not pcall(ecs.set_relation, actor, "dead", target))
        assert(not pcall(ecs.add_multi_relation, target, "dead", actor))
        assert(ecs.get_relation(actor, "dead") == nil)
    )luau");
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("luau_fields_test: malformed and duplicate schemas never overwrite live schemas") {
    SimWorld world;
    {
        SchemaDesc native{};
        native.type_id = "Native"_id;
        native.name = "Native";
        native.size = 8u;
        native.align = 8u;
        native.fields = {FieldDesc{"only", "only"_id, 0u, sizeof(i32), FieldKind::I32}};
        native.layout_hash = compute_schema_hash(native);
        world.reflection().register_schema(native);
    }
    LuauHost luau{world};
    const auto live = luau.eval_mod_chunk("fields", "live_schema", R"luau(
        assert(ecs.define_component("Live", { hp = "i32", speed = "f64" }))
        local e = ecs.create()
        assert(ecs.set_component(e, "Live", { hp = 10, speed = 2.5 }))
        assert(ecs.define_component("Live", { hp = "i64" }) == false)
        assert(ecs.define_component("Native", { x = "i32" }) == false)
        local bad = {
            { "", { hp = "i32" } },
            { "NoTable", "bad" },
            { "BadKey", { [1] = "i32" } },
            { "BadValue", { hp = 42 } },
            { "BadKind", { hp = "u128" } },
            { "EmptyField", { [""] = "i32" } },
        }
        for _, args in ipairs(bad) do
            assert(not pcall(ecs.define_component, args[1], args[2]))
        end
        assert(not pcall(ecs.define_component, "Bad" .. string.char(0) .. "Name", { hp = "i32" }))
        assert(not pcall(ecs.define_component, "NullField", { [string.char(0)] = "i32" }))
        assert(not pcall(ecs.define_component, "Live", { hp = "bogus" }))
        local current = ecs.get_component(e, "Live")
        assert(current.hp == 10 and current.speed == 2.5)
        assert(ecs.set_component(e, "Live", { speed = 4.5 }))
        assert(ecs.get_component(e, "Live").speed == 4.5)
    )luau");
    REQUIRE_MESSAGE(live.has_value(), (live ? "" : live.error().message.c_str()));

    const SchemaDesc* schema = world.dynamic_storage().schema("Live"_id);
    REQUIRE(schema != nullptr);
    REQUIRE(schema->fields.size() == 2u);
    const FieldDesc* hp = field_named(schema, "hp");
    const FieldDesc* speed = field_named(schema, "speed");
    REQUIRE(hp != nullptr);
    REQUIRE(speed != nullptr);
    CHECK(hp->kind == FieldKind::I32);
    CHECK(speed->kind == FieldKind::F64);
    const SchemaDesc* reflected = world.reflection().find("Live"_id);
    REQUIRE(reflected != nullptr);
    CHECK(reflected->layout_hash == schema->layout_hash);
    CHECK(reflected->fields.size() == 2u);
    CHECK(world.dynamic_storage().schema("BadKind"_id) == nullptr);
    CHECK(world.reflection().find("BadKind"_id) == nullptr);

    const SchemaDesc* native = world.reflection().find("Native"_id);
    REQUIRE(native != nullptr);
    REQUIRE(native->fields.size() == 1u);
    CHECK(native->fields[0].name == "only");
    CHECK(world.dynamic_storage().schema("Native"_id) == nullptr);
}

TEST_CASE("luau_fields_test: large sparse patches and a rejected reload preserve every other field") {
    SimWorld world;
    LuauHost luau{world};
    const auto init = luau.eval_mod_chunk("stats", "large", R"luau(
        local schema, values = {}, {}
        for i = 1, 512 do
            local name = "stat" .. i
            schema[name], values[name] = "i32", i
        end
        local actor = ecs.create()
        assert(ecs.define_component("Stats", schema))
        assert(ecs.set_component(actor, "Stats", values))
        assert(ecs.set_component(actor, "Stats", {stat501 = 9999}))
        saves.set("actor", tostring(actor))
    )luau");
    REQUIRE_MESSAGE(init, (init ? "" : init.error().message.c_str()));

    const auto failed = luau.reload_mod("stats", R"luau(
        local actor = tonumber(saves.get("actor"))
        assert(ecs.set_component(actor, "Stats", {stat501 = 7}))
        assert(ecs.get_component(actor, "Stats").stat501 == 7)
        error("abort candidate")
    )luau");
    REQUIRE_FALSE(failed);
    CHECK(failed.error().message.contains("abort candidate"));
    const auto check = luau.eval_mod_chunk("stats", "read", R"luau(
        local actor = tonumber(saves.get("actor"))
        assert(not ecs.set_component(actor, "Stats", {stat500 = 3, missing = 4}))
        local values = ecs.get_component(actor, "Stats")
        for i = 1, 512 do
            assert(values["stat" .. i] == (if i == 501 then 9999 else i))
        end
    )luau");
    REQUIRE_MESSAGE(check, (check ? "" : check.error().message.c_str()));
}

TEST_CASE("luau_fields_test: hot component updates stay allocation-free and deterministic") {
    SimWorld world;
    LuauHost luau{world};
    REQUIRE(luau.eval_mod_chunk("fields", "hot_init", R"luau(
        assert(ecs.define_component("Hot", { x = "i32", y = "f64" }))
        local e = ecs.create()
        local tick = 0
        local values = { x = 0, y = 0 }
        systems.register("Sim", "hot_updater", function(dt)
            tick += 1
            values.x = tick
            values.y = tick + 0.5
            assert(ecs.set_component(e, "Hot", values))
        end)
        saves.set("hot_entity", tostring(e))
    )luau")
                .has_value());
    world.tick(1.0 / 60.0);
    const usize used = luau.memory_used();
    for (i32 i = 0; i < 100; ++i) world.tick(1.0 / 60.0);
    CHECK(luau.memory_used() == used);
    REQUIRE(luau.eval_mod_chunk("fields", "hot_check", R"luau(
        local e = tonumber(saves.get("hot_entity"))
        local c = ecs.get_component(e, "Hot")
        assert(c.x == 101 and c.y == 101.5)
    )luau")
                .has_value());
}

} // namespace
