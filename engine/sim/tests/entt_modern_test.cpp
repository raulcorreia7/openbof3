#include <engine/sim/reactive.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <entt/locator/locator.hpp>
#include <entt/meta/factory.hpp>
#include <entt/meta/resolve.hpp>
#include <thread>
#include <utility>
#include <vector>

static_assert(sizeof(entt::id_type) == sizeof(core::u64), "EnTT targets must share 64-bit ENTT_ID_TYPE");
#if !defined(ENTT_USE_ATOMIC)
  #error "EnTT targets must define ENTT_USE_ATOMIC"
#endif

namespace {

struct ThreadOnlyTagA {
    core::i32 v = 1;
};
struct ThreadOnlyTagB {
    core::i32 v = 2;
};
struct MetaProbeA {
    core::i32 x = 0;
};
struct MetaProbeB {
    core::i32 x = 0;
    core::i32 y = 0;
};

using namespace sim;
using namespace core::literals;

struct ReactiveItem {
    i32 value = 0;
};

struct ItemV1 {
    i32 a = 0;
    f32 b = 0.0f;
};

struct ItemV2 {
    f32 b = 0.0f;
    i32 a = 0;
    u32 c = 0u;
};

SchemaDesc MakeItemV1Schema(StrID type_id) {
    SchemaDesc schema{};
    schema.type_id = type_id;
    schema.name = "Item";
    schema.size = sizeof(ItemV1);
    schema.align = alignof(ItemV1);
    schema.fields.push_back(FieldDesc{"a", "a"_id, offsetof(ItemV1, a), sizeof(i32), FieldKind::I32});
    schema.fields.push_back(FieldDesc{"b", "b"_id, offsetof(ItemV1, b), sizeof(f32), FieldKind::F32});
    return schema;
}

SchemaDesc MakeItemV2Schema(StrID type_id) {
    SchemaDesc schema{};
    schema.type_id = type_id;
    schema.name = "Item";
    schema.size = sizeof(ItemV2);
    schema.align = alignof(ItemV2);
    schema.fields.push_back(FieldDesc{"b", "b"_id, offsetof(ItemV2, b), sizeof(f32), FieldKind::F32});
    schema.fields.push_back(FieldDesc{"a", "a"_id, offsetof(ItemV2, a), sizeof(i32), FieldKind::I32});
    schema.fields.push_back(FieldDesc{"c", "c"_id, offsetof(ItemV2, c), sizeof(u32), FieldKind::U32});
    return schema;
}

Vec3 WorldPos(const entt::registry& reg, entt::entity e) {
    const Vec4 p = reg.get<WorldTransform>(e).matrix * Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    return Vec3{p.x, p.y, p.z};
}

constexpr f32 kPosEpsilon = 1e-4f;
constexpr f32 kRootAPosX = 1.0f;
constexpr f32 kRootARemovedX = 10.0f;
constexpr f32 kRootBPosX = 100.0f;
constexpr f32 kNode1PosX = 2.0f;
constexpr f32 kNode2PosX = 4.0f;
constexpr f32 kNode3PosX = 8.0f;
constexpr u32 kDepthRoot = 0u;
constexpr u32 kDepthChild = 1u;
constexpr u32 kDepthGrandchild = 2u;
constexpr usize kInitialPodCount = 5u;
constexpr i32 kItemValueStep = 10;
constexpr f32 kItemFloatOffset = 0.5f;
constexpr i32 kOverwrittenItemA = 999;
constexpr f32 kOverwrittenItemB = 42.5f;
constexpr i32 kFirstRemainingItemA = 20;
constexpr i32 kLastRemainingItemA = 50;
constexpr i32 kRecycledItemA = 777;
constexpr f32 kRecycledItemB = 7.5f;
constexpr i32 kReactivePatchedValue = 42;
constexpr i32 kReactivePostResetValue = 99;
constexpr i32 kReactiveTempValue = 3;
constexpr usize kExpectedRestoredPods = 2u;
constexpr usize kInitialChildCount = 4u;
constexpr usize kAfterFirstDestroyCount = 3u;
constexpr usize kAfterSecondDestroyCount = 2u;

void CheckPos(const Vec3& actual, const Vec3& expected) {
    CHECK(std::abs(actual.x - expected.x) < kPosEpsilon);
    CHECK(std::abs(actual.y - expected.y) < kPosEpsilon);
    CHECK(std::abs(actual.z - expected.z) < kPosEpsilon);
}

std::vector<entt::entity> CollectChildren(const entt::registry& reg, entt::entity parent) {
    std::vector<entt::entity> out;
    const auto* ch = reg.try_get<Children>(parent);
    if (ch == nullptr) return out;
    entt::entity cur = ch->first_child;
    while (cur != entt::null && reg.valid(cur)) {
        out.push_back(cur);
        const auto* links = reg.try_get<Children>(cur);
        cur = links != nullptr ? links->next_sibling : entt::null;
    }
    return out;
}

TEST_CASE("entt_modern: hierarchy dirty tracking and deep reparenting") {
    SimWorld world;
    auto& reg = world.Registry();

    auto* state = reg.ctx().find<HierarchyState>();
    REQUIRE(state != nullptr);
    CHECK(state->sort_dirty);

    const entt::entity root_a = reg.create();
    const entt::entity root_b = reg.create();
    const entt::entity n1 = reg.create();
    const entt::entity n2 = reg.create();
    const entt::entity n3 = reg.create();

    reg.emplace<Transform>(root_a, Transform{Vec3{kRootAPosX, 0.0f, 0.0f}});
    reg.emplace<Transform>(root_b, Transform{Vec3{kRootBPosX, 0.0f, 0.0f}});
    reg.emplace<Transform>(n1, Transform{Vec3{kNode1PosX, 0.0f, 0.0f}});
    reg.emplace<Transform>(n2, Transform{Vec3{kNode2PosX, 0.0f, 0.0f}});
    reg.emplace<Transform>(n3, Transform{Vec3{kNode3PosX, 0.0f, 0.0f}});

    // Attach deepest first to force out-of-order insertion in Parent pool.
    REQUIRE(AttachChild(reg, n3, n2));
    REQUIRE(AttachChild(reg, n2, n1));
    REQUIRE(AttachChild(reg, n1, root_a));
    CHECK(state->sort_dirty);

    PropagateTransforms(reg);
    CHECK(!state->sort_dirty);
    CheckPos(WorldPos(reg, n3), Vec3{kRootAPosX + kNode1PosX + kNode2PosX + kNode3PosX, 0.0f, 0.0f});

    // Steady-state update modifies transforms without dirtying hierarchy sort order.
    reg.get<Transform>(root_a).position.x = kRootARemovedX;
    PropagateTransforms(reg);
    CHECK(!state->sort_dirty);
    CheckPos(WorldPos(reg, n3), Vec3{kRootARemovedX + kNode1PosX + kNode2PosX + kNode3PosX, 0.0f, 0.0f});

    // Deep reparenting marks dirty and recomputes entire subtree.
    REQUIRE(AttachChild(reg, n2, root_b));
    CHECK(state->sort_dirty);
    CHECK(reg.get<Parent>(n2).depth == kDepthChild);
    CHECK(reg.get<Parent>(n3).depth == kDepthGrandchild);
    PropagateTransforms(reg);
    CHECK(!state->sort_dirty);
    CheckPos(WorldPos(reg, n3), Vec3{kRootBPosX + kNode2PosX + kNode3PosX, 0.0f, 0.0f});

    // patch<Parent> marks dirty via on_update signal.
    reg.patch<Parent>(n1, [](Parent& p) { p.depth = kDepthChild; });
    CHECK(state->sort_dirty);
    PropagateTransforms(reg);
    CHECK(!state->sort_dirty);

    // detach_child marks dirty and resets subtree root world transform.
    DetachChild(reg, n2);
    CHECK(state->sort_dirty);
    PropagateTransforms(reg);
    CHECK(!state->sort_dirty);
    CheckPos(WorldPos(reg, n2), Vec3{kNode2PosX, 0.0f, 0.0f});
    CheckPos(WorldPos(reg, n3), Vec3{kNode2PosX + kNode3PosX, 0.0f, 0.0f});
}

TEST_CASE("entt_modern: standalone registry hierarchy correctness") {
    constexpr f32 kStandaloneRootX = 10.0f;
    constexpr f32 kStandaloneMidY = 2.0f;
    constexpr f32 kStandaloneLeafZ = 3.0f;
    constexpr f32 kExtraMidX = 5.0f;
    constexpr f32 kExtraLeafX = 1.0f;

    entt::registry reg;

    const entt::entity root = reg.create();
    const entt::entity mid = reg.create();
    const entt::entity leaf = reg.create();
    const entt::entity extra_mid = reg.create();
    const entt::entity extra_leaf = reg.create();

    reg.emplace<Transform>(root, Transform{Vec3{kStandaloneRootX, 0.0f, 0.0f}});
    reg.emplace<Transform>(mid, Transform{Vec3{0.0f, kStandaloneMidY, 0.0f}});
    reg.emplace<Transform>(leaf, Transform{Vec3{0.0f, 0.0f, kStandaloneLeafZ}});
    reg.emplace<Transform>(extra_mid, Transform{Vec3{kExtraMidX, 0.0f, 0.0f}});
    reg.emplace<Transform>(extra_leaf, Transform{Vec3{kExtraLeafX, 0.0f, 0.0f}});

    // Direct Parent insertion without signals after an initial propagation must still sort safely.
    reg.emplace<Parent>(leaf, Parent{mid, kDepthGrandchild});
    reg.emplace<Parent>(mid, Parent{root, kDepthChild});
    PropagateTransforms(reg);
    CheckPos(WorldPos(reg, leaf), Vec3{kStandaloneRootX, kStandaloneMidY, kStandaloneLeafZ});

    // Emplace depth-2 before depth-1 directly on standalone registry (no SimWorld signals).
    reg.emplace<Parent>(extra_leaf, Parent{extra_mid, kDepthGrandchild});
    reg.emplace<Parent>(extra_mid, Parent{root, kDepthChild});
    PropagateTransforms(reg);
    CheckPos(WorldPos(reg, extra_leaf), Vec3{kStandaloneRootX + kExtraMidX + kExtraLeafX, 0.0f, 0.0f});
}

TEST_CASE("entt_modern: direct destroy unlinks parent child siblings") {
    SimWorld world;
    auto& reg = world.Registry();

    const entt::entity parent = reg.create();
    const entt::entity c1 = reg.create();
    const entt::entity c2 = reg.create();
    const entt::entity c3 = reg.create();
    const entt::entity c4 = reg.create();

    // attach_child prepends: list order is c4 -> c3 -> c2 -> c1.
    REQUIRE(AttachChild(reg, c1, parent));
    REQUIRE(AttachChild(reg, c2, parent));
    REQUIRE(AttachChild(reg, c3, parent));
    REQUIRE(AttachChild(reg, c4, parent));
    CHECK(reg.get<Children>(parent).count == kInitialChildCount);

    // Destroy middle child (c3).
    reg.destroy(c3);
    CHECK(reg.get<Children>(parent).count == kAfterFirstDestroyCount);
    CHECK(CollectChildren(reg, parent) == std::vector<entt::entity>{c4, c2, c1});
    CHECK(reg.get<Children>(c4).next_sibling == c2);
    CHECK(reg.get<Children>(c2).prev_sibling == c4);

    // Destroy head child (c4).
    reg.destroy(c4);
    CHECK(reg.get<Children>(parent).count == kAfterSecondDestroyCount);
    CHECK(CollectChildren(reg, parent) == std::vector<entt::entity>{c2, c1});
    CHECK(reg.get<Children>(c2).prev_sibling == entt::null);

    // Destroy tail child (c1).
    reg.destroy(c1);
    CHECK(reg.get<Children>(parent).count == 1u);
    CHECK(CollectChildren(reg, parent) == std::vector<entt::entity>{c2});
    CHECK(reg.get<Children>(c2).next_sibling == entt::null);

    // Destroy only remaining child (c2).
    reg.destroy(c2);
    CHECK(reg.get<Children>(parent).count == kDepthRoot);
    CHECK(reg.get<Children>(parent).first_child == entt::null);
    CHECK(CollectChildren(reg, parent).empty());
}

TEST_CASE("entt_modern: dynamic pod storage sparse set operations and snapshots") {
    constexpr StrID kItemId = "ModernItem"_id;
    constexpr usize kOverwriteIndex = 2u;
    constexpr usize kRemoveMiddleIndex = 2u;
    constexpr usize kRemoveLastIndex = 3u;
    constexpr usize kSurvivingFirstIndex = 1u;
    constexpr usize kSurvivingLastIndex = 4u;

    SimWorld world;
    auto& reg = world.Registry();
    auto& dyn = world.DynamicStorage();

    REQUIRE(dyn.RegisterComponent(MakeItemV1Schema(kItemId)));

    std::vector<entt::entity> ents(kInitialPodCount);
    for (usize i = 0u; i < ents.size(); ++i) {
        ents[i] = reg.create();
        const ItemV1 val{static_cast<i32>(i + 1u) * kItemValueStep, static_cast<f32>(i) + kItemFloatOffset};
        void* p = dyn.emplace(kItemId, ents[i], ByteSpan{reinterpret_cast<const byte*>(&val), sizeof(val)});
        REQUIRE(p != nullptr);
    }
    CHECK(dyn.Count(kItemId) == kInitialPodCount);

    // Overwrite existing entry.
    const ItemV1 updated{kOverwrittenItemA, kOverwrittenItemB};
    REQUIRE(dyn.emplace(kItemId, ents[kOverwriteIndex],
                        ByteSpan{reinterpret_cast<const byte*>(&updated), sizeof(updated)}) != nullptr);
    CHECK(static_cast<const ItemV1*>(dyn.get(kItemId, ents[kOverwriteIndex]))->a == kOverwrittenItemA);

    // Swap-and-pop remove first, middle, and last.
    REQUIRE(dyn.Remove(kItemId, ents[0]));
    CHECK(!dyn.Has(kItemId, ents[0]));
    CHECK(dyn.Count(kItemId) == kInitialPodCount - 1u);
    CHECK(static_cast<const ItemV1*>(dyn.get(kItemId, ents[kSurvivingLastIndex]))->a == kLastRemainingItemA);

    REQUIRE(dyn.Remove(kItemId, ents[kRemoveMiddleIndex]));
    CHECK(!dyn.Has(kItemId, ents[kRemoveMiddleIndex]));
    CHECK(dyn.Count(kItemId) == kInitialPodCount - 2u);

    REQUIRE(dyn.Remove(kItemId, ents[kRemoveLastIndex]));
    CHECK(!dyn.Has(kItemId, ents[kRemoveLastIndex]));
    CHECK(dyn.Count(kItemId) == kExpectedRestoredPods);
    CHECK(static_cast<const ItemV1*>(dyn.get(kItemId, ents[kSurvivingFirstIndex]))->a == kFirstRemainingItemA);
    CHECK(static_cast<const ItemV1*>(dyn.get(kItemId, ents[kSurvivingLastIndex]))->a == kLastRemainingItemA);

    // Entity version recycling safety via SimWorld on_entity_destroyed hook.
    const entt::entity old_e = ents[kSurvivingFirstIndex];
    reg.destroy(old_e);
    CHECK(!dyn.Has(kItemId, old_e));
    CHECK(dyn.get(kItemId, old_e) == nullptr);
    CHECK(dyn.Count(kItemId) == 1u);

    const entt::entity recycled = reg.create();
    CHECK(!dyn.Has(kItemId, recycled));
    const ItemV1 recycled_val{kRecycledItemA, kRecycledItemB};
    REQUIRE(dyn.emplace(kItemId, recycled, ByteSpan{reinterpret_cast<const byte*>(&recycled_val), sizeof(ItemV1)}) !=
            nullptr);
    CHECK(!dyn.Has(kItemId, old_e));
    CHECK(dyn.Has(kItemId, recycled));
    CHECK(static_cast<const ItemV1*>(dyn.get(kItemId, recycled))->a == kRecycledItemA);

    // Schema migration preserves surviving fields and zero-initializes new fields.
    REQUIRE(dyn.MigrateSchema(kItemId, MakeItemV2Schema(kItemId)));
    const auto* migrated = static_cast<const ItemV2*>(dyn.get(kItemId, recycled));
    REQUIRE(migrated != nullptr);
    CHECK(migrated->a == kRecycledItemA);
    CHECK(std::abs(migrated->b - kRecycledItemB) < kPosEpsilon);
    CHECK(migrated->c == 0u);

    // Copy construction rebuilds the sparse set preserving exact indices and values.
    {
        DynamicPodStorage copied{dyn};
        CHECK(copied.Count(kItemId) == dyn.Count(kItemId));
        const auto* orig_v = static_cast<const ItemV2*>(dyn.get(kItemId, recycled));
        const auto* copy_v = static_cast<const ItemV2*>(copied.get(kItemId, recycled));
        REQUIRE(copy_v != nullptr);
        CHECK(copy_v != orig_v);
        CHECK(copy_v->a == orig_v->a);
        REQUIRE(copied.Remove(kItemId, recycled));
        CHECK(!copied.Has(kItemId, recycled));
        CHECK(dyn.Has(kItemId, recycled));
    }

    // Binary and JSON snapshot round-trip.
    const auto bin = SaveWorldBinary(reg, &dyn, &world.ModSaves());
    REQUIRE(!bin.bytes.empty());
    {
        SimWorld restored;
        REQUIRE(restored.DynamicStorage().RegisterComponent(MakeItemV2Schema(kItemId)));
        REQUIRE(LoadWorldBinary(restored.Registry(), ByteSpan{bin.bytes.data(), bin.bytes.size()},
                                &restored.DynamicStorage(), &restored.ModSaves()));
        CHECK(restored.DynamicStorage().Count(kItemId) == kExpectedRestoredPods);
        bool saw_recycled = false;
        for (const entt::entity e : restored.DynamicStorage().Entities(kItemId)) {
            const auto* v = static_cast<const ItemV2*>(restored.DynamicStorage().get(kItemId, e));
            if (v != nullptr && v->a == kRecycledItemA) saw_recycled = true;
        }
        CHECK(saw_recycled);
    }

    const Str json = SaveWorldJson(reg, &dyn, &world.ModSaves());
    REQUIRE(!json.empty());
    {
        SimWorld restored;
        REQUIRE(restored.DynamicStorage().RegisterComponent(MakeItemV2Schema(kItemId)));
        REQUIRE(LoadWorldJson(restored.Registry(), json, &restored.DynamicStorage(), &restored.ModSaves()));
        CHECK(restored.DynamicStorage().Count(kItemId) == kExpectedRestoredPods);
    }
}

TEST_CASE("entt_modern: reactive storage tracks construct update and destroy") {
    constexpr StrID kDirtyId = "ReactiveItemDirty"_id;
    constexpr i32 kItemOneValue = 1;
    constexpr i32 kItemTwoValue = 2;
    constexpr usize kExpectedConstructCount = 2u;

    entt::registry reg;

    auto& dirty = ObserveConstruct<ReactiveItem>(reg, kDirtyId);
    ObserveUpdate<ReactiveItem>(reg, kDirtyId);
    ObserveDestroy<ReactiveItem>(reg, kDirtyId);

    const auto& const_reg = std::as_const(reg);
    CHECK(GetReactiveStorage(const_reg, kDirtyId) == &dirty);

    const entt::entity e1 = reg.create();
    const entt::entity e2 = reg.create();
    reg.emplace<ReactiveItem>(e1, ReactiveItem{kItemOneValue});
    reg.emplace<ReactiveItem>(e2, ReactiveItem{kItemTwoValue});
    CHECK(dirty.size() == kExpectedConstructCount);

    usize seen = 0u;
    for (const auto [entity, item] : std::as_const(dirty).view<const ReactiveItem>().each()) {
        CHECK((entity == e1 || entity == e2));
        CHECK(item.value > 0);
        ++seen;
    }
    CHECK(seen == kExpectedConstructCount);

    dirty.clear();
    CHECK(dirty.empty());

    reg.patch<ReactiveItem>(e1, [](ReactiveItem& item) { item.value = kReactivePatchedValue; });
    CHECK(dirty.size() == 1u);
    CHECK(dirty.contains(e1));
    dirty.clear();

    reg.remove<ReactiveItem>(e2);
    CHECK(dirty.size() == 1u);
    CHECK(dirty.contains(e2));
    // Removed component is absent from the ReactiveItem pool, so filtered view yields 0 entries.
    CHECK(std::as_const(dirty).view<const ReactiveItem>().size_hint() == 1u);
    usize alive_seen = 0u;
    for (const auto [entity, item] : std::as_const(dirty).view<const ReactiveItem>().each()) {
        (void)entity;
        (void)item;
        ++alive_seen;
    }
    CHECK(alive_seen == 0u);

    dirty.clear();
    // EnTT removes destroyed entities from every pool in reverse registration order; because
    // `dirty` was created before ReactiveItem, destroying e3 removes e3 from both pools.
    const entt::entity e3 = reg.create();
    reg.emplace<ReactiveItem>(e3, ReactiveItem{kReactiveTempValue});
    dirty.clear();
    reg.destroy(e3);
    CHECK(dirty.empty());

    dirty.reset();
    reg.patch<ReactiveItem>(e1, [](ReactiveItem& item) { item.value = kReactivePostResetValue; });
    CHECK(dirty.empty());
}

TEST_CASE("entt_modern: independent worlds isolate meta contexts across threads") {
    {
        SimWorld cold_world;
        CHECK_FALSE(static_cast<bool>(entt::resolve(cold_world.MetaCtx(), "MissingType"_id.hash)));
    }

    const entt::meta_ctx* const sentinel_ctx = &entt::locator<entt::meta_ctx>::value_or();

    SimWorld world_a;
    SimWorld world_b;

    (void)entt::meta_factory<MetaProbeA>{world_a.MetaCtx()}.type("MetaProbe"_id.hash, "MetaProbe");
    (void)entt::meta_factory<MetaProbeB>{world_b.MetaCtx()}.type("MetaProbe"_id.hash, "MetaProbe");

    SchemaDesc schema_a{};
    schema_a.type_id = "MetaProbe"_id;
    schema_a.name = "MetaProbe";
    schema_a.size = sizeof(MetaProbeA);
    schema_a.align = alignof(MetaProbeA);
    world_a.Reflection().RegisterSchema(schema_a);

    SchemaDesc schema_b{};
    schema_b.type_id = "MetaProbe"_id;
    schema_b.name = "MetaProbe";
    schema_b.size = sizeof(MetaProbeB);
    schema_b.align = alignof(MetaProbeB);
    world_b.Reflection().RegisterSchema(schema_b);

    REQUIRE(entt::locator<entt::meta_ctx>::has_value());
    CHECK(&entt::locator<entt::meta_ctx>::value() == sentinel_ctx);
    CHECK_FALSE(static_cast<bool>(entt::resolve(*sentinel_ctx, "MetaProbe"_id.hash)));

    REQUIRE(static_cast<bool>(entt::resolve(world_a.MetaCtx(), "MetaProbe"_id.hash)));
    REQUIRE(static_cast<bool>(entt::resolve(world_b.MetaCtx(), "MetaProbe"_id.hash)));
    CHECK(world_a.Reflection().find("MetaProbe"_id)->size == sizeof(MetaProbeA));
    CHECK(world_b.Reflection().find("MetaProbe"_id)->size == sizeof(MetaProbeB));

    world_b.Reflection().UnregisterType("MetaProbe"_id);
    CHECK_FALSE(static_cast<bool>(entt::resolve(world_b.MetaCtx(), "MetaProbe"_id.hash)));
    CHECK(world_b.Reflection().find("MetaProbe"_id) == nullptr);
    CHECK(static_cast<bool>(entt::resolve(world_a.MetaCtx(), "MetaProbe"_id.hash)));
    CHECK(world_a.Reflection().find("MetaProbe"_id) != nullptr);
    CHECK(&entt::locator<entt::meta_ctx>::value() == sentinel_ctx);

    entt::id_type id_a = 0;
    entt::id_type id_b = 0;
    std::thread t1([&] {
        SimWorld w;
        const auto e = w.Registry().create();
        w.Registry().emplace<ThreadOnlyTagA>(e);
        id_a = entt::type_index<ThreadOnlyTagA>::value();
    });
    std::thread t2([&] {
        SimWorld w;
        const auto e = w.Registry().create();
        w.Registry().emplace<ThreadOnlyTagB>(e);
        id_b = entt::type_index<ThreadOnlyTagB>::value();
    });
    t1.join();
    t2.join();
    CHECK(id_a != id_b);
}

} // namespace
