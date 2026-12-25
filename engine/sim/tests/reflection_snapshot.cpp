#include <engine/sim/world.hpp>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <doctest/doctest.h>
#include <span>

namespace reflection_test {

using core::f32;
using core::i32;

struct SampleHealth {
    i32 current = 0;
    i32 maximum = 0;
    f32 regen = 0.0f;
};

struct SampleHealthV2 {
    i32 current = 0;
    i32 maximum = 0;
    f32 regen = 0.0f;
    i32 shield = 0; // newly added field in V2
};

} // namespace reflection_test

namespace {

using namespace sim;
using namespace core::literals;
using namespace reflection_test;

TEST_CASE("reflection_snapshot: test_reflection_and_schema_roundtrip") {
    SimWorld world;
    auto& catalog = world.Reflection();

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"current", "current"_id, offsetof(SampleHealth, current), sizeof(i32), FieldKind::I32},
        FieldDesc{"maximum", "maximum"_id, offsetof(SampleHealth, maximum), sizeof(i32), FieldKind::I32},
        FieldDesc{"regen", "regen"_id, offsetof(SampleHealth, regen), sizeof(f32), FieldKind::F32},
    };

    constexpr StrID kTypeId = "SampleHealth"_id;
    catalog.RegisterType<SampleHealth>(kTypeId, "SampleHealth", schema);

    // Verify entt::meta resolve by 64-bit StrID hash
    const entt::meta_type mt = entt::resolve(world.MetaCtx(), kTypeId.hash);
    REQUIRE_MESSAGE(static_cast<bool>(mt), "entt::resolve failed for registered StrID");

    const SchemaDesc* desc = catalog.find(kTypeId);
    REQUIRE_MESSAGE((desc != nullptr && desc->layout_hash != 0), "SchemaDesc lookup failed");

    SampleHealth src{75, 100, 2.5f};
    const auto bin = ReflectionCatalog::SerializeBinary(*desc, &src);
    SampleHealth from_bin{};
    REQUIRE_MESSAGE(ReflectionCatalog::DeserializeBinary(*desc, ByteSpan{bin.data(), bin.size()}, &from_bin),
                    "binary deserialize failed");
    REQUIRE_MESSAGE((from_bin.current == 75 && from_bin.maximum == 100 && std::abs(from_bin.regen - 2.5f) < 1e-5f),
                    "binary roundtrip mismatch");

    const Str json = ReflectionCatalog::SerializeJson(*desc, &src);
    SampleHealth from_json{};
    REQUIRE_MESSAGE(ReflectionCatalog::DeserializeJson(*desc, json, &from_json), "JSON deserialize failed");
    REQUIRE_MESSAGE((from_json.current == 75 && from_json.maximum == 100 && std::abs(from_json.regen - 2.5f) < 1e-5f),
                    "JSON roundtrip mismatch");

    // Clean DLL unload reset via entt::meta_reset
    catalog.UnregisterType(kTypeId);
    REQUIRE_MESSAGE(!static_cast<bool>(entt::resolve(world.MetaCtx(), kTypeId.hash)), "meta_reset did not clear type");
    REQUIRE_MESSAGE(catalog.find(kTypeId) == nullptr, "catalog did not remove unregistered schema");
}

TEST_CASE("reflection_snapshot: test_dynamic_pod_migration") {
    SimWorld world;
    auto& reg = world.Registry();
    auto& dyn = world.DynamicStorage();

    constexpr StrID kDynId = "ModHealth"_id;
    SchemaDesc v1{};
    v1.type_id = kDynId;
    v1.name = "ModHealth";
    v1.size = sizeof(SampleHealth);
    v1.align = alignof(SampleHealth);
    v1.fields = {
        FieldDesc{"current", "current"_id, offsetof(SampleHealth, current), sizeof(i32), FieldKind::I32},
        FieldDesc{"maximum", "maximum"_id, offsetof(SampleHealth, maximum), sizeof(i32), FieldKind::I32},
        FieldDesc{"regen", "regen"_id, offsetof(SampleHealth, regen), sizeof(f32), FieldKind::F32},
    };
    REQUIRE_MESSAGE(dyn.RegisterComponent(v1), "DynamicPodStorage register v1 failed");

    const entt::entity e1 = reg.create();
    const entt::entity e2 = reg.create();

    SampleHealth h1{40, 80, 1.5f};
    SampleHealth h2{90, 120, 3.0f};
    REQUIRE_MESSAGE(dyn.emplace(kDynId, e1, ByteSpan{reinterpret_cast<const byte*>(&h1), sizeof(h1)}) != nullptr,
                    "emplace e1 failed");
    REQUIRE_MESSAGE(dyn.emplace(kDynId, e2, ByteSpan{reinterpret_cast<const byte*>(&h2), sizeof(h2)}) != nullptr,
                    "emplace e2 failed");

    // Live schema migration: add `shield` field in V2
    SchemaDesc v2{};
    v2.type_id = kDynId;
    v2.name = "ModHealth";
    v2.size = sizeof(SampleHealthV2);
    v2.align = alignof(SampleHealthV2);
    v2.fields = {
        FieldDesc{"current", "current"_id, offsetof(SampleHealthV2, current), sizeof(i32), FieldKind::I32},
        FieldDesc{"maximum", "maximum"_id, offsetof(SampleHealthV2, maximum), sizeof(i32), FieldKind::I32},
        FieldDesc{"regen", "regen"_id, offsetof(SampleHealthV2, regen), sizeof(f32), FieldKind::F32},
        FieldDesc{"shield", "shield"_id, offsetof(SampleHealthV2, shield), sizeof(i32), FieldKind::I32},
    };
    const auto before = SaveWorldBinary(reg, &dyn).bytes;
    auto malformed = v2;
    malformed.fields.back().offset = ~usize{0};
    CHECK_FALSE(dyn.MigrateSchema(kDynId, malformed));
    CHECK(dyn.FindSchema(kDynId)->size == sizeof(h1));
    CHECK(SaveWorldBinary(reg, &dyn).bytes == before);

    REQUIRE_MESSAGE(dyn.MigrateSchema(kDynId, v2), "migrate_schema v1->v2 failed");

    SampleHealthV2 out1{};
    SampleHealthV2 out2{};
    std::memcpy(&out1, dyn.get(kDynId, e1), sizeof(out1));
    std::memcpy(&out2, dyn.get(kDynId, e2), sizeof(out2));

    REQUIRE_MESSAGE(
        (out1.current == 40 && out1.maximum == 80 && std::abs(out1.regen - 1.5f) < 1e-5f && out1.shield == 0),
        "migrated e1 fields mismatch");
    REQUIRE_MESSAGE(
        (out2.current == 90 && out2.maximum == 120 && std::abs(out2.regen - 3.0f) < 1e-5f && out2.shield == 0),
        "migrated e2 fields mismatch");
}

TEST_CASE("reflection_snapshot: hierarchy padding does not affect save bytes") {
    SimWorld world;
    auto& registry = world.Registry();
    const auto root = registry.create();
    const auto child = registry.create();
    auto& parent = registry.emplace<Parent>(child, root, 1u);
    auto& children = registry.emplace<Children>(root);
    children.first_child = child;
    children.count = 1;
    const auto save = [&](std::byte fill) {
        const auto pad = [fill](auto& record, usize end) {
            auto bytes = std::as_writable_bytes(std::span(&record, 1));
            for (auto& value : bytes.subspan(end)) value = fill;
        };
        pad(parent, offsetof(Parent, depth) + sizeof(parent.depth));
        pad(children, offsetof(Children, count) + sizeof(children.count));
        return SaveWorldBinary(registry).bytes;
    };
    const auto expected = save(std::byte{0});
    CHECK(save(std::byte{0x5A}) == expected);
    SimWorld restored;
    REQUIRE(LoadWorldBinary(restored.Registry(), expected));
    CHECK(SaveWorldBinary(restored.Registry()).bytes == expected);
}

TEST_CASE("reflection_snapshot: test_snapshot_clone_and_mod_saves") {
    SimWorld src;
    auto& reg = src.Registry();

    const entt::entity e1 = reg.create();
    const entt::entity e2 = reg.create();
    reg.emplace<Transform>(e1, Transform{Vec3{3.0f, 4.0f, 5.0f}});
    reg.emplace<Name>(e1, Name{"hero"_id});
    reg.emplace<Teleported>(e1);
    reg.emplace<Transform>(e2, Transform{Vec3{7.0f, 8.0f, 9.0f}});
    reg.emplace<Name>(e2, Name{"companion"_id});
    REQUIRE_MESSAGE(AttachChild(reg, e2, e1), "attach_child failed");
    PropagateTransforms(reg);

    // Dynamic component + saves.mods[mod_id]
    constexpr StrID kTagComp = "ModCounter"_id;
    SchemaDesc sc{};
    sc.type_id = kTagComp;
    sc.name = "ModCounter";
    sc.size = sizeof(u64);
    sc.align = alignof(u64);
    sc.fields = {FieldDesc{"value", "value"_id, 0, sizeof(u64), FieldKind::U64}};
    REQUIRE_MESSAGE(src.DynamicStorage().RegisterComponent(sc), "register ModCounter failed");
    const u64 counter_val = 987654321ULL;
    REQUIRE_MESSAGE(src.DynamicStorage().emplace(
                        kTagComp, e1, ByteSpan{reinterpret_cast<const byte*>(&counter_val), sizeof(counter_val)}) !=
                        nullptr,
                    "emplace ModCounter failed");

    const Str mod_blob_str = "mod_quest_state_v1";
    src.ModSaves().Set("cool_mod", ByteSpan{reinterpret_cast<const byte*>(mod_blob_str.data()), mod_blob_str.size()});

    // 1. Binary snapshot roundtrip
    const WorldSnapshotBinary bin = SaveWorldBinary(src.Registry(), &src.DynamicStorage(), &src.ModSaves());
    SimWorld from_bin;
    REQUIRE_MESSAGE(LoadWorldBinary(from_bin.Registry(), ByteSpan{bin.bytes.data(), bin.bytes.size()},
                                    &from_bin.DynamicStorage(), &from_bin.ModSaves()),
                    "load_world_binary failed");
    REQUIRE_MESSAGE((from_bin.Registry().valid(e1) && from_bin.Registry().valid(e2)),
                    "binary snapshot entities missing");
    REQUIRE_MESSAGE(from_bin.Registry().all_of<Teleported>(e1), "binary snapshot Teleported tag missing");
    REQUIRE_MESSAGE(from_bin.Registry().get<Transform>(e1).position.x == 3.0f, "binary snapshot Transform mismatch");
    u64 restored_counter = 0;
    std::memcpy(&restored_counter, from_bin.DynamicStorage().get(kTagComp, e1), sizeof(u64));
    REQUIRE_MESSAGE(restored_counter == counter_val, "binary snapshot DynamicPodStorage mismatch");
    auto mod_opt = from_bin.ModSaves().get("cool_mod");
    REQUIRE_MESSAGE((mod_opt.has_value() && mod_opt->size() == mod_blob_str.size()),
                    "binary snapshot saves.mods mismatch");

    // 2. JSON snapshot roundtrip
    const Str json = SaveWorldJson(src.Registry(), &src.DynamicStorage(), &src.ModSaves());
    SimWorld from_json;
    REQUIRE_MESSAGE(LoadWorldJson(from_json.Registry(), json, &from_json.DynamicStorage(), &from_json.ModSaves()),
                    "load_world_json failed");
    REQUIRE_MESSAGE((from_json.Registry().valid(e1) && from_json.Registry().get<Name>(e2).id == "companion"_id),
                    "JSON snapshot roundtrip mismatch");
    REQUIRE_MESSAGE(from_json.ModSaves().get("cool_mod").has_value(), "JSON snapshot saves.mods missing");

    // 3. Full clone_world (for saves & PIE)
    SimWorld cloned;
    REQUIRE_MESSAGE(CloneWorld(src, cloned), "clone_world failed");
    REQUIRE_MESSAGE((cloned.Registry().valid(e1) && cloned.Registry().valid(e2)), "cloned entities missing");
    REQUIRE_MESSAGE(cloned.Registry().get<Parent>(e2).parent == e1, "cloned Parent link mismatch");
    REQUIRE_MESSAGE(cloned.ModSaves().get("cool_mod").has_value(), "cloned saves.mods missing");
}

TEST_CASE("reflection_snapshot: security_bounds_overflow_and_json_key_escaping") {
    // 1. Out-of-bounds & overflow field descriptors are rejected safely
    SchemaDesc bad_schema{};
    bad_schema.type_id = "BadComp"_id;
    bad_schema.name = "BadComp";
    bad_schema.size = 8u;
    bad_schema.align = 8u;
    bad_schema.fields.push_back(FieldDesc{"oob", "oob"_id, 6u, 4u, FieldKind::I32});
    bad_schema.fields.push_back(
        FieldDesc{"wrap", "wrap"_id, std::numeric_limits<usize>::max() - 2u, 4u, FieldKind::I32});

    DynamicPodStorage dyn;
    CHECK(!dyn.RegisterComponent(bad_schema));

    u64 dummy = 42u;
    i32 val = 0;
    CHECK(!ReflectionCatalog::ReadFieldBytes(bad_schema, "oob"_id, &dummy,
                                             MutByteSpan{reinterpret_cast<byte*>(&val), sizeof(val)}));
    CHECK(!ReflectionCatalog::ReadFieldBytes(bad_schema, "wrap"_id, &dummy,
                                             MutByteSpan{reinterpret_cast<byte*>(&val), sizeof(val)}));

    // 2. JSON object keys with quotes/backslashes/control chars are escaped cleanly
    SchemaDesc key_schema{};
    key_schema.type_id = "EscKey"_id;
    key_schema.name = "EscKey";
    key_schema.size = 4u;
    key_schema.align = 4u;
    key_schema.fields.push_back(FieldDesc{"a\"b\\c\n", "k"_id, 0u, 4u, FieldKind::I32});
    const i32 v = 7;
    const Str json = ReflectionCatalog::SerializeJson(key_schema, &v);
    CHECK(json == R"({"a\"b\\c\n":7})");
    i32 roundtripped = 0;
    CHECK(ReflectionCatalog::DeserializeJson(key_schema, json, &roundtripped));
    CHECK(roundtripped == 7);
    CHECK(!ReflectionCatalog::DeserializeJson(key_schema, R"({"a\"b\\c\n":7} trailing)", &roundtripped));
    CHECK(!ReflectionCatalog::DeserializeJson(key_schema, R"({"a\"b\\c\n":99999999999999999})", &roundtripped));
    CHECK(!ReflectionCatalog::DeserializeJson(key_schema, R"([])", &roundtripped));
    SchemaDesc bool_schema{};
    bool_schema.type_id = "BoolComp"_id;
    bool_schema.name = "BoolComp";
    bool_schema.size = 1u;
    bool_schema.align = 1u;
    bool_schema.fields.push_back(FieldDesc{"flag", "flag"_id, 0u, 1u, FieldKind::Bool});
    u8 flag = 0u;
    CHECK(!ReflectionCatalog::DeserializeJson(bool_schema, R"({"flag":"yes"})", &flag));
    CHECK(ReflectionCatalog::DeserializeJson(bool_schema, R"({"flag":true})", &flag));
    CHECK(flag == 1u);

    // 3. Crafted huge-count binary snapshot header fails cleanly without OOM
    std::vector<byte> crafted(64u, byte{0xFF});
    const u32 magic = 0x534E4150u;
    const u32 version = 1u;
    std::memcpy(crafted.data(), &magic, sizeof(magic));
    std::memcpy(crafted.data() + 4u, &version, sizeof(version));
    SimWorld dst;
    CHECK(!LoadWorldBinary(dst.Registry(), crafted, &dst.DynamicStorage(), &dst.ModSaves()));
}

TEST_CASE("reflection_snapshot: compressed_snpz_and_async_snapshot_saver") {
    SimWorld src;
    for (u32 i = 0; i < 64u; ++i) {
        const auto e = src.Registry().create();
        src.Registry().emplace<Transform>(e, Transform{Vec3{static_cast<f32>(i), 2.0f, 3.0f}});
        src.Registry().emplace<Name>(e, Name{StrID{"entity_" + std::to_string(i)}});
    }

    const WorldSnapshotBinary raw = SaveWorldBinary(src.Registry(), &src.DynamicStorage(), &src.ModSaves());
    const WorldSnapshotBinary comp = SaveWorldCompressed(src.Registry(), &src.DynamicStorage(), &src.ModSaves(), 3);
    REQUIRE(!raw.bytes.empty());
    REQUIRE(!comp.bytes.empty());
    CHECK(comp.bytes.size() < raw.bytes.size());

    // Compressed SNPZ roundtrips cleanly and legacy uncompressed SNAP is also accepted.
    SimWorld dst1;
    CHECK(LoadWorldCompressed(dst1.Registry(), comp.bytes, &dst1.DynamicStorage(), &dst1.ModSaves()));
    CHECK(dst1.Registry().view<Transform>().size() == 64u);

    SimWorld dst2;
    CHECK(LoadWorldCompressed(dst2.Registry(), raw.bytes, &dst2.DynamicStorage(), &dst2.ModSaves()));
    CHECK(dst2.Registry().view<Transform>().size() == 64u);

    // AsyncSnapshotSaver works in both async and deterministic sync modes.
    core::JobSystem jobs{1u};
    AsyncSnapshotSaver saver{jobs};
    WorldSnapshotBinary async_out;
    saver.Submit(raw, [&](WorldSnapshotBinary out) { async_out = std::move(out); }, true, 3);
    saver.WaitAll();
    CHECK(saver.PendingCount() == 0u);
    CHECK(saver.Stats().completed_saves == 1u);
    CHECK(async_out.bytes == comp.bytes);

    WorldSnapshotBinary sync_out;
    saver.Submit(raw, [&](WorldSnapshotBinary out) { sync_out = std::move(out); }, false, 3);
    CHECK(saver.Stats().completed_saves == 2u);
    CHECK(sync_out.bytes == comp.bytes);
}

TEST_CASE("reflection_snapshot: dynamic_pod_attached_counts_and_destroy") {
    SimWorld world;
    auto& reg = world.Registry();
    auto& dyn = world.DynamicStorage();

    constexpr usize kPoolCount = 128u;
    std::vector<StrID> ids;
    ids.reserve(kPoolCount);
    for (usize i = 0u; i < kPoolCount; ++i) {
        const Str name = "dyn_destroy_" + std::to_string(i);
        const StrID id{name};
        ids.push_back(id);
        SchemaDesc sc{};
        sc.type_id = id;
        sc.name = name;
        sc.size = sizeof(u64);
        sc.align = alignof(u64);
        sc.fields = {FieldDesc{"v", "v"_id, 0u, sizeof(u64), FieldKind::U64}};
        REQUIRE(dyn.RegisterComponent(std::move(sc)));
    }

    const entt::entity empty_ent = reg.create();
    const entt::entity attached_ent = reg.create();
    const u64 val = 77u;
    const ByteSpan payload{reinterpret_cast<const byte*>(&val), sizeof(val)};
    REQUIRE(dyn.emplace(ids[0], attached_ent, payload) != nullptr);
    REQUIRE(dyn.emplace(ids[63], attached_ent, payload) != nullptr);
    REQUIRE(dyn.emplace(ids[127], attached_ent, payload) != nullptr);

    // Destroying an unattached entity leaves all attached entries intact.
    dyn.OnEntityDestroyed(empty_ent);
    CHECK(dyn.Count(ids[0]) == 1u);
    CHECK(dyn.Count(ids[63]) == 1u);
    CHECK(dyn.Count(ids[127]) == 1u);

    // Explicit Remove updates the per-entity count cleanly before destroy.
    CHECK(dyn.Remove(ids[63], attached_ent));
    CHECK(dyn.Count(ids[63]) == 0u);
    dyn.OnEntityDestroyed(attached_ent);
    CHECK(dyn.Count(ids[0]) == 0u);
    CHECK(dyn.Count(ids[127]) == 0u);
}

} // namespace
