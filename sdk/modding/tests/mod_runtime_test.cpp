#include <openbof3/modding/mod_runtime.hpp>

#include <doctest/doctest.h>

namespace {

using namespace engine::core::literals;
using namespace engine::sim;
using namespace openbof3::sdk;
using namespace openbof3::sdk::modding;

PackManifest make_manifest(StrView id, StrView kind = "mod", StrView dependency = {}) {
    Str toml = "[pack]\nid = \"" + Str(id) + "\"\nversion = \"1.0.0\"\nrequires_sdk = \"1.0.0\"\ntype = \"" +
               Str(kind) + "\"\n";
    if (!dependency.empty()) toml += "[dependencies]\n\"" + Str(dependency) + "\" = \"1.0.0\"\n";
    auto parsed = parse_pack_manifest(toml);
    REQUIRE(parsed.has_value());
    return std::move(*parsed);
}

ByteSpan bytes_of(const Str& text) {
    return ByteSpan{reinterpret_cast<const byte*>(text.data()), text.size()};
}

const ModSetting* find_setting(const std::vector<ModSetting>& settings, StrView mod_id, StrView id) {
    for (const ModSetting& setting : settings) {
        if (setting.mod_id == mod_id && setting.id == id) return &setting;
    }
    return nullptr;
}

std::string saved_text(const ModStateSnapshot& snapshot, StrView mod_id) {
    const auto blob = snapshot.saves.get(mod_id);
    if (!blob) return {};
    return {reinterpret_cast<const char*>(blob->data()), blob->size()};
}

TEST_CASE("mod_runtime: plan order, restored options, snapshot merge, tick, and rule errors") {
    const Str disabled_blob = "disabled-opaque";
    ModStateSnapshot initial;
    initial.saves.set("disabled.mod", bytes_of(disabled_blob));
    initial.settings = {
        ModSetting{"disabled.mod", "keep", 42},
        ModSetting{"alpha", "volume", 7},
        ModSetting{"alpha", "unrelated_setting", 9},
    };

    SimWorld world;
    ModRuntime runtime{world, initial};

    ModPackage alpha;
    alpha.manifest = make_manifest("alpha", "base");
    alpha.control_luau = R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true,
                    on_change = function(v) saves.set("flag", tostring(v)) end }
        ui.int { id = "volume", label = "Volume", min = 0, max = 10, step = 1, default = 2,
                 on_change = function(v) saves.set("volume", tostring(v)) end }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v)
                        if v then error("rejected") end
                        saves.set("guarded", tostring(v))
                    end }
        ui.section { id = "page", label = "Page" }
        rules.add("battle.damage", "alpha_bonus", "before", 5, function(v, cancelled)
            return v + 10, cancelled
        end)
        rules.add("battle.damage", "bad_cancel", "after", 10, function(v, cancelled)
            return v + 5, "invalid"
        end)
        saves.set("loaded", "yes")
    )luau";

    ModPackage beta;
    beta.manifest = make_manifest("beta", "mod", "alpha");
    beta.control_luau = R"luau(
        ui.int { id = "count", label = "Count", min = 0, max = 10, step = 1, default = 3 }
    )luau";

    auto plan = runtime.loader().plan_mods({beta, alpha});
    REQUIRE_MESSAGE(plan.has_value(), (plan ? "" : plan.error().message.c_str()));
    REQUIRE(plan->order.size() == 2u);
    CHECK(plan->order[0].id == "alpha");
    CHECK(plan->order[1].id == "beta");
    CHECK(runtime.options() == nullptr);

    auto stage1 = runtime.loader().run_stage1_data();
    REQUIRE_MESSAGE(stage1.has_value(), (stage1 ? "" : stage1.error().message.c_str()));

    auto started = runtime.start_control();
    REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().c_str()));
    ModOptions* options = runtime.options();
    REQUIRE(options != nullptr);
    REQUIRE(options->rows().size() == 5u);
    CHECK(options->rows()[0].mod_id == "alpha");
    CHECK(options->rows()[0].option.id == "flag");
    CHECK(options->rows()[1].option.id == "volume");
    CHECK(options->rows()[2].option.id == "guarded");
    CHECK(options->rows()[3].option.id == "page");
    CHECK(options->rows()[4].mod_id == "beta");
    CHECK(options->rows()[4].option.id == "count");
    CHECK(options->rows()[0].value == 1);
    CHECK(options->rows()[1].value == 7);
    CHECK(options->rows()[4].value == 3);

    auto changed = options->change(1, 9);
    REQUIRE_MESSAGE(changed.has_value(), (changed ? "" : changed.error().message.c_str()));
    CHECK(options->rows()[1].value == 9);

    auto rejected = options->change(2, 1);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().message.contains("rejected"));
    CHECK(options->rows()[2].value == 0);

    runtime.world().mod_saves().blobs.erase(Str("alpha"));
    CHECK_FALSE(runtime.world().mod_saves().get("alpha").has_value());

    const ModStateSnapshot snap = runtime.snapshot();
    REQUIRE(snap.saves.get("alpha").has_value());
    REQUIRE(snap.saves.get("disabled.mod").has_value());
    const auto disabled_saved = snap.saves.get("disabled.mod");
    CHECK(Str(reinterpret_cast<const char*>(disabled_saved->data()), disabled_saved->size()) == disabled_blob);

    const ModSetting* disabled_keep = find_setting(snap.settings, "disabled.mod", "keep");
    REQUIRE(disabled_keep != nullptr);
    CHECK(disabled_keep->value == 42);
    const ModSetting* volume = find_setting(snap.settings, "alpha", "volume");
    REQUIRE(volume != nullptr);
    CHECK(volume->value == 9);
    const ModSetting* unrelated = find_setting(snap.settings, "alpha", "unrelated_setting");
    REQUIRE(unrelated != nullptr);
    CHECK(unrelated->value == 9);
    const ModSetting* flag = find_setting(snap.settings, "alpha", "flag");
    REQUIRE(flag != nullptr);
    CHECK(flag->value == 1);
    const ModSetting* count = find_setting(snap.settings, "beta", "count");
    REQUIRE(count != nullptr);
    CHECK(count->value == 3);
    CHECK(find_setting(snap.settings, "alpha", "page") == nullptr);

    runtime.world().tick(1.0f);
    auto& pipeline = runtime.world().rules().get_or_create<LuauRuleContext>("battle.damage"_id);
    LuauRuleContext ctx{100.0, "hit", {}};
    REQUIRE(pipeline.execute(ctx));
    CHECK(ctx.value == doctest::Approx(110.0));
    auto rule_error = runtime.take_rule_error();
    REQUIRE(rule_error.has_value());
    CHECK(rule_error->message.contains("alpha"));
    CHECK(rule_error->message.contains("bad_cancel"));
    CHECK_FALSE(runtime.take_rule_error().has_value());
}

TEST_CASE("mod_runtime: callback error and failed candidate starts leave active runtime untouched") {
    const Str disabled_blob = "keep-me";
    ModStateSnapshot initial;
    initial.saves.set("disabled.mod", bytes_of(disabled_blob));
    initial.settings.push_back(ModSetting{"disabled.mod", "keep", 17});

    SimWorld world;
    ModRuntime active{world, initial};
    ModPackage worker;
    worker.manifest = make_manifest("worker");
    worker.control_luau = R"luau(
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v)
                        if v then error("rejected") end
                        saves.set("guarded", tostring(v))
                    end }
        rules.add("steady", "bonus", "resolve", 5, function(v, cancelled)
            return v + 7, cancelled
        end)
        saves.set("active_marker", "yes")
    )luau";
    REQUIRE(active.loader().plan_mods({worker}).has_value());
    REQUIRE(active.loader().run_stage1_data().has_value());
    auto active_started = active.start_control();
    REQUIRE_MESSAGE(active_started.has_value(), (active_started ? "" : active_started.error().c_str()));
    REQUIRE(active.options() != nullptr);
    const ModStateSnapshot before = active.snapshot();

    ModStateSnapshot candidate_state = before;
    candidate_state.settings.push_back(ModSetting{"bad", "guarded", 1});
    {
        ModRuntime candidate{world, candidate_state};
        ModPackage bad;
        bad.manifest = make_manifest("bad");
        bad.control_luau = R"luau(
            ui.toggle { id = "guarded", label = "Guarded", default = false,
                        on_change = function(v)
                            if v then error("activation rejected") end
                        end }
            saves.set("candidate_only", "yes")
        )luau";
        REQUIRE(candidate.loader().plan_mods({bad}).has_value());
        REQUIRE(candidate.loader().run_stage1_data().has_value());
        auto failed = candidate.start_control(&active);
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().contains("activation rejected"));
        CHECK(candidate.options() == nullptr);
    }

    {
        ModRuntime candidate{world, before};
        ModPackage broken;
        broken.manifest = make_manifest("broken");
        broken.control_luau = R"luau(
            saves.set("partial", "yes")
            error("control boom")
        )luau";
        REQUIRE(candidate.loader().plan_mods({broken}).has_value());
        REQUIRE(candidate.loader().run_stage1_data().has_value());
        auto failed = candidate.start_control(&active);
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().contains("control boom"));
        CHECK(candidate.options() == nullptr);
    }

    CHECK(active.snapshot() == before);
    REQUIRE(active.options() != nullptr);
    auto rejected = active.options()->change(0, 1);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().message.contains("rejected"));
    CHECK(active.options()->rows()[0].value == 0);
    LuauRuleContext ctx{10.0, "hit", {}};
    REQUIRE(active.world().rules().get_or_create<LuauRuleContext>("steady"_id).execute(ctx));
    CHECK(ctx.value == doctest::Approx(17.0));
}

TEST_CASE("mod_runtime: publish_snapshot updates only dirty state and failed reload rolls back saves") {
    ModStateSnapshot initial;
    initial.saves.set("prior.mod", bytes_of("prior-blob"));
    initial.settings.push_back(ModSetting{"prior.mod", "keep", 42});

    SimWorld world;
    ModRuntime runtime{world, initial};
    ModPackage worker;
    worker.manifest = make_manifest("worker");
    worker.control_luau = R"luau(
        saves.set("boot", "yes")
        ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2,
                 on_change = function(v) saves.set("power", tostring(v)) end }
        ui.action { id = "ping", label = "Ping", on_press = function()
            saves.set("pinged", "yes")
            return "pong"
        end }
    )luau";
    REQUIRE(runtime.loader().plan_mods({worker}).has_value());
    REQUIRE(runtime.loader().run_stage1_data().has_value());
    auto started = runtime.start_control();
    REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().c_str()));
    REQUIRE(runtime.options() != nullptr);
    CHECK(runtime.dirty());

    ModStateSnapshot host;
    CHECK(runtime.publish_snapshot(host));
    CHECK_FALSE(runtime.dirty());
    CHECK(saved_text(host, "prior.mod") == "prior-blob");
    CHECK(saved_text(host, "worker").contains("boot"));
    CHECK(find_setting(host.settings, "prior.mod", "keep")->value == 42);
    CHECK(find_setting(host.settings, "worker", "power")->value == 2);
    CHECK_FALSE(runtime.publish_snapshot(host));

    REQUIRE(runtime.options()->change(0, 8).has_value());
    CHECK(runtime.dirty());
    CHECK(runtime.publish_snapshot(host));
    CHECK_FALSE(runtime.dirty());
    CHECK(find_setting(host.settings, "worker", "power")->value == 8);

    auto action = runtime.options()->change(1, 0);
    REQUIRE(action.has_value());
    CHECK(*action == "pong");
    CHECK(runtime.dirty());
    CHECK(runtime.publish_snapshot(host));
    CHECK_FALSE(runtime.dirty());
    CHECK(saved_text(host, "worker").contains("pinged"));
    CHECK(saved_text(host, "prior.mod") == "prior-blob");

    const ModStateSnapshot before_failed_reload = host;
    auto failed =
        runtime.loader().reload_control("worker", R"luau(saves.set("partial", "yes") error("reload-failed"))luau");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().message.contains("reload-failed"));
    CHECK_FALSE(runtime.dirty());
    CHECK_FALSE(runtime.publish_snapshot(host));
    CHECK(host == before_failed_reload);
    CHECK_FALSE(saved_text(runtime.snapshot(), "worker").contains("partial"));
    CHECK(saved_text(runtime.snapshot(), "worker").contains("boot"));

    auto reloaded = runtime.loader().reload_control("worker", R"luau(
        saves.set("reloaded", "yes")
        ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2 }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
    )luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded.has_value() ? "" : reloaded.error().message.c_str()));
    CHECK(runtime.dirty());
    CHECK(runtime.publish_snapshot(host));
    CHECK_FALSE(runtime.dirty());
    CHECK(saved_text(host, "worker").contains("reloaded"));
    CHECK(saved_text(host, "prior.mod") == "prior-blob");
}

} // namespace
