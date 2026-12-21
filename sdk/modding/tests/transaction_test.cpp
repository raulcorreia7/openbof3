#include <engine/sim/world.hpp>
#include <openbof3/modding/mod_loader.hpp>

#include <doctest/doctest.h>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;
using namespace engine::sim;

PackManifest must_manifest(StrView toml_src) {
    auto res = parse_pack_manifest(toml_src);
    REQUIRE(res.has_value());
    return std::move(*res);
}

ModPackage make_package(StrView id, StrView control = {}, StrView dependency = {}) {
    Str toml = "[pack]\nid = \"" + Str(id) + "\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    if (!dependency.empty()) toml += "[dependencies]\n\"" + Str(dependency) + "\" = \"1.0.0\"\n";
    ModPackage pkg;
    pkg.manifest = must_manifest(toml);
    pkg.control_luau = Str(control);
    return pkg;
}

usize live_entities(const SimWorld& world) {
    const auto* storage = world.registry().storage<entt::entity>();
    return storage != nullptr ? storage->free_list() : 0u;
}

f64 execute_rule(SimWorld& world, StrId pipe, f64 input) {
    auto* pipeline = world.rules().find<LuauRuleContext>(pipe);
    REQUIRE(pipeline != nullptr);
    LuauRuleContext ctx{input, "test", {}};
    REQUIRE(pipeline->execute(ctx));
    return ctx.value;
}

} // namespace

TEST_CASE("transaction: failed stage2 batch rolls back effects and keeps prior active registrations") {
    SimWorld world;
    auto& registry = world.registry();

    u32 native_runs = 0;
    REQUIRE(world.scheduler().try_register_system(SimPhase::Sim, "native.sys"_id,
                                                  [&](entt::registry&, f64) { ++native_runs; }));

    auto& native_pipe = world.rules().get_or_create<LuauRuleContext>("txn.pipe"_id);
    native_pipe.add_rule("shared"_id, RuleStage::Resolve, 0, [](LuauRuleContext& ctx, bool&) { ctx.value += 1.0; });

    const entt::entity native_entity = registry.create();
    registry.emplace<Transform>(native_entity, Transform{Vec3{1.0f, 2.0f, 3.0f}});
    const entt::entity native_target = registry.create();
    world.relations().set_exclusive(native_entity, "linked"_id, native_target, "main"_id);

    std::vector<f64> native_events;
    auto native_sub = world.event_bus().subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "txn.event"_id) native_events.push_back(ev.payload);
    });
    u32 prior_ticks = 0;
    auto prior_tick_sub = world.event_bus().subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "prior.tick"_id) ++prior_ticks;
    });

    TwoStageModLoader prior{world};
    auto prior_pkg = make_package("prior.mod", R"luau(
        saves.set("marker", "prior")
        systems.register("Sim", "prior.mod.sys", function(dt)
            events.emit("prior.tick", 1)
        end)
        rules.add("txn.pipe", "shared", "resolve", 0, function(v, cancelled)
            return v + 10, cancelled
        end)
        events.subscribe("txn.event", function(payload)
            saves.set("seen", tostring(payload))
        end)
    )luau");
    auto prior_loaded = prior.load_all({prior_pkg});
    REQUIRE_MESSAGE(prior_loaded.has_value(), (prior_loaded ? "" : prior_loaded.error().message.c_str()));
    CHECK(prior.stage() == ModLoaderStage::Stage2Active);
    CHECK(execute_rule(world, "txn.pipe"_id, 5.0) == doctest::Approx(16.0));
    world.events().flush();
    CHECK(native_events.empty());
    CHECK(prior_ticks == 0u);

    const auto baseline_saves = world.mod_saves().blobs;
    const usize baseline_entities = live_entities(world);
    const usize baseline_transforms = registry.view<Transform>().size();
    const usize baseline_subs = world.events().subscription_count();

    TwoStageModLoader failing{world};
    auto good_pkg = make_package("batch.good", R"luau(
        saves.set("good", "yes")
        local e = ecs.create()
        ecs.set_transform(e, vector.create(1, 1, 1))
        systems.register("Sim", "batch.good.sys", function(dt)
            events.emit("batch.good.tick", 1)
        end)
        rules.add("batch.pipe", "good_rule", "resolve", 0, function(v, cancelled)
            return v + 1000, cancelled
        end)
    )luau");
    const Str fail_script = Str("local native_id = ") + std::to_string(entt::to_integral(native_entity)) +
                            "\nlocal target_id = " + std::to_string(entt::to_integral(native_target)) + R"luau(
        saves.set("leak", "yes")
        local spawned = ecs.create()
        ecs.set_transform(spawned, vector.create(9, 8, 7))
        ecs.set_transform(native_id, vector.create(99, 0, 0))
        ecs.destroy(target_id)
        ecs.define_component("LeakedComp", { value = "i32" })
        ecs.set_component(spawned, "LeakedComp", { value = 5 })
        ecs.set_relation(spawned, "leaked.rel", spawned)
        ecs.add_multi_relation(native_id, "leaked.multi", spawned)
        assert(systems.replace("native.sys", function(dt) end) == true)
        assert(systems.replace("prior.mod.sys", function(dt) end) == true)
        assert(systems.register("Sim", "batch.fail.sys", function(dt) end) == true)
        rules.add("batch.pipe", "fail_rule", "resolve", 0, function(v, cancelled)
            return v + 10000, cancelled
        end)
        rules.add("txn.pipe", "shared", "resolve", 0, function(v, cancelled)
            return v + 10000, cancelled
        end)
        events.subscribe("txn.event", function(payload)
            saves.set("failed_seen", tostring(payload))
        end)
        events.emit("txn.event", 41)
        error("stage2 body failure after effects")
    )luau";
    auto fail_pkg = make_package("batch.fail", fail_script, "batch.good");

    auto failed = failing.load_all({fail_pkg, good_pkg});
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("stage2 body failure after effects"));
    CHECK(failing.stage() == ModLoaderStage::Stage1Frozen);
    CHECK(failing.prototypes().is_frozen());
    CHECK(failing.luau().prototypes().frozen());

    CHECK(world.mod_saves().blobs == baseline_saves);
    world.events().flush();
    CHECK(native_events.empty());
    CHECK(world.events().subscription_count() == baseline_subs);
    CHECK(world.mod_saves().blobs == baseline_saves);

    CHECK(live_entities(world) == baseline_entities);
    CHECK(registry.view<Transform>().size() == baseline_transforms);
    CHECK(registry.valid(native_entity));
    CHECK(registry.valid(native_target));
    REQUIRE(registry.try_get<Transform>(native_entity) != nullptr);
    CHECK(registry.get<Transform>(native_entity).position.x == doctest::Approx(1.0f));
    CHECK(registry.get<Transform>(native_entity).position.y == doctest::Approx(2.0f));
    CHECK(registry.get<Transform>(native_entity).position.z == doctest::Approx(3.0f));
    CHECK(world.relations().get_exclusive(native_entity, "linked"_id, "main"_id) == native_target);
    CHECK(world.relations().get_multi(native_entity, "leaked.multi"_id).empty());
    CHECK(world.dynamic_storage().schema("LeakedComp"_id) == nullptr);
    CHECK(world.reflection().find("LeakedComp"_id) == nullptr);

    CHECK(execute_rule(world, "txn.pipe"_id, 5.0) == doctest::Approx(16.0));
    CHECK(world.rules().find<LuauRuleContext>("batch.pipe"_id) == nullptr);
    CHECK_FALSE(world.scheduler().disable_system("batch.good.sys"_id));
    CHECK_FALSE(world.scheduler().disable_system("batch.fail.sys"_id));

    native_runs = 0;
    prior_ticks = 0;
    world.tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    CHECK(prior_ticks == 1u);
    CHECK(world.mod_saves().blobs == baseline_saves);
}

TEST_CASE("transaction: rollback preserves ambiguous hook and trigger ownership") {
    SimWorld world;
    TwoStageModLoader loader{world};

    REQUIRE(loader.hooks()
                .register_dynamic("txn.hook", {"shared", "mod_a", HookPhase::Main, 0},
                                  [](HookPayload& payload) -> Expected<HookControl, Str> {
                                      payload.value += 1;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(loader.hooks()
                .register_dynamic("txn.hook", {"shared", "mod_b", HookPhase::Main, 0},
                                  [](HookPayload& payload) -> Expected<HookControl, Str> {
                                      payload.value += 2;
                                      return HookControl::Continue;
                                  })
                .has_value());
    u32 trigger_fires = 0;
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"shared", "mod_a", "txn.trigger"}, TriggerCondition::always(),
                                  [&](TriggerContext&) { ++trigger_fires; })
                .has_value());
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"shared", "mod_b", "txn.trigger"}, TriggerCondition::always(),
                                  [&](TriggerContext&) { ++trigger_fires; })
                .has_value());
    CHECK_FALSE(loader.hooks().unregister("txn.hook", "shared"));
    CHECK_FALSE(loader.hooks().set_enabled("txn.hook", "shared", false));
    CHECK_FALSE(loader.triggers().unregister("shared"));
    CHECK_FALSE(loader.triggers().set_enabled("shared", false));
    CHECK(loader.hooks().handler_count("txn.hook") == 2u);
    CHECK(loader.triggers().count() == 2u);

    HookPayload before{};
    CHECK(loader.hooks().dispatch_dynamic("txn.hook", before).ok());
    CHECK(before.value == doctest::Approx(3.0));
    CHECK(loader.triggers().fire("txn.trigger").fired_count == 2u);
    CHECK(trigger_fires == 2u);

    auto failed = loader.load_all({make_package("mod_a", R"luau(
        saves.set("leak", "yes")
        rules.add("leak.pipe", "leak_rule", "resolve", 0, function(v, cancelled)
            return v + 1, cancelled
        end)
        ecs.create()
        error("rollback after effects")
    )luau")});
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("rollback after effects"));
    CHECK(loader.stage() == ModLoaderStage::Stage1Frozen);

    CHECK(loader.hooks().handler_count("txn.hook") == 2u);
    CHECK(loader.triggers().count() == 2u);
    CHECK_FALSE(loader.hooks().unregister("txn.hook", "shared"));
    CHECK_FALSE(loader.triggers().unregister("shared"));
    HookPayload after{};
    CHECK(loader.hooks().dispatch_dynamic("txn.hook", after).ok());
    CHECK(after.value == doctest::Approx(3.0));
    CHECK(loader.triggers().fire("txn.trigger").fired_count == 2u);
    CHECK(trigger_fires == 4u);
    CHECK(world.mod_saves().get("mod_a") == std::nullopt);
    CHECK(world.rules().find<LuauRuleContext>("leak.pipe"_id) == nullptr);
    CHECK(live_entities(world) == 0u);
}

TEST_CASE("transaction: successful stage2 commit, reload, and reset teardown") {
    SimWorld world;
    u32 native_runs = 0;
    REQUIRE(world.scheduler().try_register_system(SimPhase::Sim, "native.sys"_id,
                                                  [&](entt::registry&, f64) { ++native_runs; }));
    const entt::entity native_entity = world.registry().create();
    world.registry().emplace<Transform>(native_entity, Transform{Vec3{0.0f, 0.0f, 0.0f}});

    std::vector<f64> live_ticks;
    std::vector<f64> live_owns;
    auto sub = world.event_bus().subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "live.tick"_id) live_ticks.push_back(ev.payload);
        if (ev.name == "live.own"_id) live_owns.push_back(ev.payload);
    });
    const usize baseline_subs = world.events().subscription_count();

    TwoStageModLoader loader{world};
    auto pkg = make_package("live.mod", R"luau(
        saves.set("phase", "v1")
        local e = ecs.create()
        ecs.set_transform(e, vector.create(4, 5, 6))
        assert(ecs.define_component("LiveComp", { value = "i32" }))
        assert(ecs.set_component(e, "LiveComp", { value = 9 }))
        assert(systems.replace("native.sys", function(dt)
            events.emit("live.tick", 1)
        end))
        systems.register("Sim", "live.sys", function(dt)
            events.emit("live.own", 2)
        end)
        rules.add("live.pipe", "live_rule", "resolve", 0, function(v, cancelled)
            return v + 5, cancelled
        end)
        events.subscribe("live.event", function(payload)
            saves.set("event_seen", tostring(payload))
        end)
        events.emit("live.event", 3)
    )luau");
    auto loaded = loader.load_all({pkg});
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? "" : loaded.error().message.c_str()));
    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    CHECK(loaded->stage2.control_scripts_executed == 1u);
    CHECK(live_entities(world) == 2u);
    CHECK(world.registry().view<Transform>().size() == 2u);
    CHECK(world.dynamic_storage().schema("LiveComp"_id) != nullptr);
    CHECK(world.reflection().find("LiveComp"_id) != nullptr);
    CHECK(world.dynamic_storage().count("LiveComp"_id) == 1u);
    CHECK(execute_rule(world, "live.pipe"_id, 10.0) == doctest::Approx(15.0));
    world.events().flush();

    native_runs = 0;
    world.tick(1.0 / 60.0);
    CHECK(native_runs == 0u);
    REQUIRE(live_ticks.size() == 1u);
    CHECK(live_ticks[0] == doctest::Approx(1.0));
    REQUIRE(live_owns.size() == 1u);
    CHECK(live_owns[0] == doctest::Approx(2.0));

    REQUIRE(loader.hooks()
                .register_dynamic("live.hook", {"shared", "live.mod", HookPhase::Main, 0},
                                  [](HookPayload& payload) -> Expected<HookControl, Str> {
                                      payload.value += 10;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(loader.hooks()
                .register_dynamic("live.hook", {"shared", "native", HookPhase::Main, 0},
                                  [](HookPayload& payload) -> Expected<HookControl, Str> {
                                      payload.value += 20;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"shared", "live.mod", "live.trigger"}, TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"shared", "native", "live.trigger"}, TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());
    CHECK_FALSE(loader.hooks().unregister("live.hook", "shared"));
    CHECK(loader.hooks().handler_count("live.hook") == 2u);
    CHECK_FALSE(loader.triggers().unregister("shared"));
    CHECK(loader.triggers().count() == 2u);

    auto reloaded = loader.reload_control("live.mod", R"luau(
        assert(saves.get("event_seen") == "3")
        assert(saves.get("phase") == "v1")
        saves.set("phase", "v2")
        rules.add("live.pipe", "live_rule", "resolve", 0, function(v, cancelled)
            return v + 9, cancelled
        end)
    )luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded.has_value() ? "" : reloaded.error().message.c_str()));
    CHECK(execute_rule(world, "live.pipe"_id, 10.0) == doctest::Approx(19.0));
    CHECK(loader.hooks().handler_count("live.hook") == 1u);
    HookPayload rem{};
    CHECK(loader.hooks().dispatch_dynamic("live.hook", rem).ok());
    CHECK(rem.value == doctest::Approx(20.0));
    CHECK(loader.hooks().unregister("live.hook", "shared"));
    CHECK(loader.hooks().handler_count("live.hook") == 0u);
    CHECK(loader.triggers().count() == 1u);
    CHECK(loader.triggers().fire("live.trigger").fired_count == 1u);
    CHECK(loader.triggers().unregister("shared"));
    CHECK(loader.triggers().count() == 0u);

    native_runs = 0;
    live_ticks.clear();
    live_owns.clear();
    world.tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    CHECK(live_ticks.empty());
    CHECK(live_owns.empty());

    REQUIRE(loader.hooks()
                .register_dynamic("reset.hook", {"keep", "live.mod", HookPhase::Main, 0},
                                  [](HookPayload&) -> Expected<HookControl, Str> { return HookControl::Continue; })
                .has_value());
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"keep", "live.mod", "reset.trigger"}, TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());
    loader.reset();
    CHECK(loader.stage() == ModLoaderStage::Idle);
    CHECK(loader.prototypes().total_count() == 0u);
    CHECK(loader.plan().order.empty());
    CHECK(loader.hooks().handler_count("reset.hook") == 0u);
    CHECK(loader.triggers().count() == 0u);
    CHECK_FALSE(loader.merged_locale("en").has_value());

    native_runs = 0;
    live_ticks.clear();
    live_owns.clear();
    world.tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    CHECK(live_ticks.empty());
    CHECK(live_owns.empty());
    if (auto* pipeline = world.rules().find<LuauRuleContext>("live.pipe"_id)) {
        LuauRuleContext ctx{10.0, "test", {}};
        REQUIRE(pipeline->execute(ctx));
        CHECK(ctx.value == doctest::Approx(10.0));
    }
    CHECK(world.events().subscription_count() == baseline_subs);
    const auto saved_after_reset = world.mod_saves().blobs;
    world.events().enqueue(LuauNamedEvent{"live.event"_id, 5.0});
    world.events().flush();
    CHECK(world.mod_saves().blobs == saved_after_reset);
}

TEST_CASE("transaction: failed load releases IDs for a clean retry") {
    SimWorld world;
    u32 system_ticks = 0;
    auto sub = world.event_bus().subscribe<LuauNamedEvent>([&](const LuauNamedEvent& ev) {
        if (ev.name == "reuse.sys"_id) ++system_ticks;
    });

    TwoStageModLoader loader{world};
    auto failed = loader.load_all({make_package("reuse.mod", R"luau(
        saves.set("attempt", "first")
        local e = ecs.create()
        ecs.set_transform(e, vector.create(2, 3, 4))
        assert(systems.register("Sim", "reuse.sys", function(dt)
            events.emit("reuse.sys", 1)
        end))
        rules.add("reuse.pipe", "reuse.rule", "resolve", 0, function(v, cancelled)
            return v + 100, cancelled
        end)
        events.subscribe("reuse.event", function(payload)
            saves.set("reuse_seen", tostring(payload))
        end)
        error("first attempt failed after effects")
    )luau")});
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("first attempt failed after effects"));
    CHECK(loader.stage() == ModLoaderStage::Stage1Frozen);
    CHECK(live_entities(world) == 0u);
    CHECK(world.rules().find<LuauRuleContext>("reuse.pipe"_id) == nullptr);
    CHECK_FALSE(world.scheduler().disable_system("reuse.sys"_id));
    CHECK_FALSE(world.mod_saves().get("reuse.mod").has_value());

    auto retried = loader.load_all({make_package("reuse.mod", R"luau(
        saves.set("attempt", "second")
        local e = ecs.create()
        ecs.set_transform(e, vector.create(5, 6, 7))
        assert(systems.register("Sim", "reuse.sys", function(dt)
            events.emit("reuse.sys", 1)
        end))
        rules.add("reuse.pipe", "reuse.rule", "resolve", 0, function(v, cancelled)
            return v + 3, cancelled
        end)
        events.subscribe("reuse.event", function(payload)
            saves.set("reuse_seen", tostring(payload))
        end)
    )luau")});
    REQUIRE_MESSAGE(retried.has_value(), (retried ? "" : retried.error().message.c_str()));
    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    CHECK(execute_rule(world, "reuse.pipe"_id, 10.0) == doctest::Approx(13.0));
    world.tick(1.0 / 60.0);
    CHECK(system_ticks == 1u);
    world.events().enqueue(LuauNamedEvent{"reuse.event"_id, 8.0});
    world.events().flush();
    const auto blob = world.mod_saves().get("reuse.mod");
    REQUIRE(blob.has_value());
    const Str text(reinterpret_cast<const char*>(blob->data()), blob->size());
    CHECK(text.contains("reuse_seen"));
    CHECK(text.contains("8"));
}

TEST_CASE("transaction: empty batch and no-control packs change nothing") {
    SimWorld world;
    u32 native_runs = 0;
    REQUIRE(world.scheduler().try_register_system(SimPhase::Sim, "native.sys"_id,
                                                  [&](entt::registry&, f64) { ++native_runs; }));
    const entt::entity entity = world.registry().create();
    world.registry().emplace<Transform>(entity, Transform{Vec3{2.0f, 3.0f, 4.0f}});
    auto& native_pipe = world.rules().get_or_create<LuauRuleContext>("native.pipe"_id);
    native_pipe.add_rule("base"_id, RuleStage::Resolve, 0, [](LuauRuleContext& ctx, bool&) { ctx.value += 2.0; });
    const auto baseline_saves = world.mod_saves().blobs;
    const usize baseline_entities = live_entities(world);
    const usize baseline_subs = world.events().subscription_count();

    TwoStageModLoader loader{world};
    REQUIRE(loader.hooks()
                .register_dynamic("native.hook", {"keep", "native", HookPhase::Main, 0},
                                  [](HookPayload& payload) -> Expected<HookControl, Str> {
                                      payload.value += 1;
                                      return HookControl::Continue;
                                  })
                .has_value());
    REQUIRE(loader.triggers()
                .register_trigger(TriggerSpec{"keep", "native", "native.event"}, TriggerCondition::always(),
                                  [](TriggerContext&) {})
                .has_value());

    auto empty_batch = loader.load_all({});
    REQUIRE_MESSAGE(empty_batch.has_value(), (empty_batch ? "" : empty_batch.error().message.c_str()));
    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    CHECK(loader.plan().order.empty());
    CHECK(loader.prototypes().total_count() == 0u);
    CHECK(empty_batch->stage2.control_scripts_executed == 0u);
    CHECK(live_entities(world) == baseline_entities);
    CHECK(execute_rule(world, "native.pipe"_id, 10.0) == doctest::Approx(12.0));
    CHECK(world.mod_saves().blobs == baseline_saves);
    CHECK(world.events().subscription_count() == baseline_subs);
    CHECK(loader.hooks().handler_count("native.hook") == 1u);
    CHECK(loader.triggers().count() == 1u);
    native_runs = 0;
    world.tick(1.0 / 60.0);
    CHECK(native_runs == 1u);
    loader.reset();
    CHECK(loader.stage() == ModLoaderStage::Idle);

    auto no_control = loader.load_all({make_package("empty.mod")});
    REQUIRE_MESSAGE(no_control.has_value(), (no_control ? "" : no_control.error().message.c_str()));
    CHECK(no_control->stage2.control_scripts_executed == 0u);
    CHECK(loader.stage() == ModLoaderStage::Stage2Active);
    CHECK(live_entities(world) == baseline_entities);
    CHECK(world.mod_saves().blobs == baseline_saves);
    CHECK(world.events().subscription_count() == baseline_subs);
    CHECK(execute_rule(world, "native.pipe"_id, 10.0) == doctest::Approx(12.0));
    loader.reset();
    CHECK(loader.stage() == ModLoaderStage::Idle);
}
