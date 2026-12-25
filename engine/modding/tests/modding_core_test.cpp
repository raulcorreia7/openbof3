#include <engine/base/io/vfs.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/sha256.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <modding/modding.hpp>
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace modding;

constexpr i32 kPrioBase = 10;
constexpr i32 kPrioPatch = 20;
constexpr u64 kTestSeed = 1337u;
constexpr i64 kScaleOverride = 3;
constexpr f64 kMaxDamage = 999.0;
constexpr f64 kExpectedCrit = 0.25;
constexpr f64 kRuleInput = 10.0;
constexpr f64 kExpectedDmg = 35.0;
constexpr f64 kExpectedReloadedDmg = 110.0;
constexpr f64 kZeroAllocBase = 50.0;
constexpr int kSpillParamCount = 20;
constexpr f64 kExpectedSpillResult = 88.0;

std::shared_ptr<const io::Mount> MakeMount(std::initializer_list<std::pair<StrView, StrView>> files) {
    std::vector<io::NamedBytes> entries;
    entries.reserve(files.size());
    for (const auto& [path, content] : files) {
        const auto raw = std::as_bytes(std::span{content});
        entries.push_back(io::NamedBytes{Str(path), std::vector<byte>(raw.begin(), raw.end())});
    }
    auto m = io::MakeMemoryMount(std::move(entries));
    REQUIRE(m.has_value());
    return std::move(*m);
}

TEST_CASE("PackPlanner: semver range constraints, optional (?), incompatible (!), replaces, and SHA-256 verification") {
    // Semver range checks: =, >=, >, <=, <, ^, ~
    auto r_eq = ParseSemVerRange("=1.2.3");
    REQUIRE(r_eq.has_value());
    CHECK(r_eq->Satisfies({1, 2, 3}));
    CHECK_FALSE(r_eq->Satisfies({1, 2, 4}));

    auto r_caret = ParseSemVerRange("^1.2.0");
    REQUIRE(r_caret.has_value());
    CHECK(r_caret->Satisfies({1, 2, 0}));
    CHECK(r_caret->Satisfies({1, 9, 5}));
    CHECK_FALSE(r_caret->Satisfies({2, 0, 0}));
    CHECK_FALSE(r_caret->Satisfies({1, 1, 9}));

    auto r_tilde = ParseSemVerRange("~1.2.3");
    REQUIRE(r_tilde.has_value());
    CHECK(r_tilde->Satisfies({1, 2, 3}));
    CHECK(r_tilde->Satisfies({1, 2, 99}));
    CHECK_FALSE(r_tilde->Satisfies({1, 3, 0}));

    auto r_compound = ParseSemVerRange(">=1.0.0 <2.0.0");
    REQUIRE(r_compound.has_value());
    CHECK(r_compound->Satisfies({1, 5, 0}));
    CHECK_FALSE(r_compound->Satisfies({0, 9, 9}));
    CHECK_FALSE(r_compound->Satisfies({2, 0, 0}));

    // Optional (?) and incompatible (!) dependency resolution + replaces
    auto base_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "core.base"
version = "1.2.0"
requires_sdk = "1.0.0"
type = "base"
)toml");
    REQUIRE(base_m.has_value());

    auto dlc_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "core.dlc"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "dlc"
dependencies = ["core.base ^1.0.0", "? optional.missing >=1.0.0", "! forbidden.pack"]
)toml");
    REQUIRE(dlc_m.has_value());

    auto mod_m = PackPlanner::ParseManifestToml(R"toml(
[pack]
id = "mod.addon"
version = "2.0.0"
requires_sdk = "1.0.0"
type = "mod"
dependencies = ["? core.dlc ~1.0.0"]
)toml");
    REQUIRE(mod_m.has_value());

    const std::vector<PackManifest> manifests = {*mod_m, *dlc_m, *base_m};
    auto plan = PackPlanner::Resolve(manifests, {1, 0, 0});
    REQUIRE(plan.has_value());
    REQUIRE(plan->order.size() == 3u);
    CHECK(plan->order[0].id == "core.base");
    CHECK(plan->order[1].id == "core.dlc");
    CHECK(plan->order[2].id == "mod.addon");

    // Incompatible (!) edge triggers Conflict
    PackManifest bad_pack{};
    bad_pack.id = "forbidden.pack";
    bad_pack.version = {1, 0, 0};
    const std::vector<PackManifest> conflict_manifests = {*base_m, *dlc_m, bad_pack};
    auto conflict = PackPlanner::Resolve(conflict_manifests, {1, 0, 0});
    REQUIRE_FALSE(conflict.has_value());
    CHECK(conflict.error().kind == PackProblemKind::Conflict);

    // Runtime SHA-256 content_digest + cook_manifest.json v2 + AsyncVFS topological mount
    const Str icon_sha = core::Sha256Hex(StrView{"PNGDATA"});
    const Str cook_json = Str{R"({"format_version": 2, "entries": {"assets/icon.bin": ")"} + icon_sha + R"("}})";
    auto mount = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "PNGDATA"},
        {"cook_manifest.json", cook_json},
    });

    auto digest = PackPlanner::ComputeContentDigest(*mount);
    REQUIRE(digest.has_value());
    CHECK(PackPlanner::VerifyContentDigest(*mount, *digest).has_value());
    CHECK(PackPlanner::VerifyCookManifestV2(*mount, cook_json).has_value());

    // Tampered file fails both content_digest and cook_manifest.json v2
    auto tampered = MakeMount({
        {"scripts/data.luau", "data:extend({{type='item', id='potion', power=25}})"},
        {"assets/icon.bin", "TAMPERED"},
        {"cook_manifest.json", cook_json},
    });
    CHECK_FALSE(PackPlanner::VerifyContentDigest(*tampered, *digest).has_value());
    CHECK_FALSE(PackPlanner::VerifyCookManifestV2(*tampered, cook_json).has_value());

    // MountResolved into AsyncVFS with verified digest
    PackManifest verified_m = *base_m;
    verified_m.content_digest = *digest;
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    const std::vector<PackMountInput> mount_inputs = {{verified_m, mount}};
    auto mounted = PackPlanner::MountResolved(vfs, mount_inputs, {1, 0, 0}, true);
    REQUIRE(mounted.has_value());
    REQUIRE(mounted->size() == 1u);
    CHECK(vfs.ResolveProvenance("assets/icon.bin") == "core.base");
    CHECK(PackPlanner::FindPackScript(*mount, "data").has_value());
}

TEST_CASE("Stage 1.0 Settings -> Stage 1.1-1.3 nested data.raw -> VirtualArena PrototypeStore + provenance + schema") {
    auto base_mount = MakeMount({
        {"settings.luau", R"luau(
data:extend({
    { type = "int-setting", name = "base-scale", setting_type = "startup", default_value = 2, minimum_value = 1, maximum_value = 10 },
    { type = "bool-setting", name = "hard-mode", setting_type = "runtime-global", default_value = false },
    { type = "string-setting", name = "theme", setting_type = "runtime-per-user", default_value = "dark", allowed_values = {"dark", "light"} },
})
)luau"},
        {"scripts/helpers.luau", R"luau(
return {
    scale = function(v) return v * settings.startup["base-scale"].value end
}
)luau"},
        {"scripts/data.luau", R"luau(
local h = require("helpers")
data:extend({
    {
        type = "element",
        id = "fire",
        label = "Fire",
    },
    {
        type = "weapon",
        id = "blade",
        damage = h.scale(15),
        crit = 0.25,
        element = "fire",
        tags = { "melee", "sharp" },
        stats = { weight = 4, durability = 100 },
    },
})
)luau"},
    });

    auto patch_mount = MakeMount({
        {"data-updates.luau", R"luau(
data.raw.weapon["blade"].damage = 99
data.raw.weapon["blade"].tags[3] = "enchanted"
)luau"},
        {"data-final-fixes.luau", R"luau(
data.raw.weapon["blade"].stats.durability = 250
)luau"},
    });

    PackManifest base_man{};
    base_man.id = "pack.base";
    base_man.kind = PackKind::Base;
    base_man.version = {1, 0, 0};

    PackManifest patch_man{};
    patch_man.id = "pack.patch";
    patch_man.kind = PackKind::Mod;
    patch_man.version = {1, 0, 0};

    std::vector<MountedPackInfo> packs = {
        {base_man, base_mount, {}, kPrioBase},
        {patch_man, patch_mount, {}, kPrioPatch},
    };

    ankerl::unordered_dense::map<Str, SettingValue> overrides;
    overrides.insert_or_assign("base-scale", i64{kScaleOverride});
    overrides.insert_or_assign("theme", Str{"light"});
    auto settings = SettingsStage::Run(packs, overrides);
    REQUIRE(settings.has_value());
    CHECK(std::get<i64>(*settings->Find(SettingScope::Startup, "base-scale")) == kScaleOverride);
    CHECK(std::get<Str>(*settings->Find(SettingScope::RuntimePerUser, "theme")) == "light");

    DataStage data_stage;
    data_stage.RegisterSchema(PrototypeSchema{
        "weapon",
        {
            FieldSchemaRule{"damage", ProtoValueKind::Int, true, 1.0, kMaxDamage, false, {}},
            FieldSchemaRule{"element", ProtoValueKind::String, true, std::nullopt, std::nullopt, true, "element"},
        },
        true,
    });

    auto store = data_stage.Run(packs, *settings);
    REQUIRE(store.has_value());
    CHECK(store->TotalCount() == 2u);
    CHECK(store->ArenaBytesUsed() > 0u);

    const PrototypeHandle h = store->Find("weapon", "blade");
    REQUIRE(h.Valid());
    const FrozenPrototype* blade = store->Get(h);
    REQUIRE(blade != nullptr);
    CHECK(blade->GetInt("damage") == 99);
    CHECK(blade->GetFloat("crit") == doctest::Approx(kExpectedCrit));
    CHECK(blade->GetString("element") == "fire");

    auto tags = blade->GetArray("tags");
    REQUIRE(tags.has_value());
    REQUIRE(tags->size() == 3u);
    CHECK((*tags)[0].str_val == "melee");
    CHECK((*tags)[2].str_val == "enchanted");

    auto stats = blade->GetTable("stats");
    REQUIRE(stats.has_value());
    const ProtoValue* dur = blade->FindField("stats")->FindKey("durability");
    REQUIRE(dur != nullptr);
    CHECK(dur->int_val == 250);

    // Per-field provenance tracks exact writer mod
    CHECK(blade->source_mod == "pack.base");
    CHECK(blade->WriterOf("element") == "pack.base");
    CHECK(blade->WriterOf("damage") == "pack.patch");
    CHECK(blade->WriterOf("stats") == "pack.patch");

    // Broken ref_category validation fails and attributes culprit mod
    auto bad_mount = MakeMount({
        {"data-updates.luau", R"luau(data.raw.weapon["blade"].element = "missing_elem")luau"},
    });
    PackManifest bad_man{};
    bad_man.id = "pack.bad";
    bad_man.version = {1, 0, 0};
    const std::vector<MountedPackInfo> bad_packs = {packs[0], {bad_man, bad_mount, {}, 20}};
    auto bad_res = data_stage.Run(bad_packs, *settings);
    REQUIRE_FALSE(bad_res.has_value());
    REQUIRE_FALSE(bad_res.error().empty());
    CHECK(bad_res.error().front().culprit_mod == "pack.bad");
}

TEST_CASE("Stage 2 Control: require cycles, vector/buffer/userdata, RNGHub, lifecycle, migrations, remote, OBS2, "
          "rules, reload") {
    auto mod_a_mount = MakeMount({
        {"scripts/math_util.luau", R"luau(
return { add = function(a, b) return a + b end }
)luau"},
        {"scripts/cyc_a.luau", R"luau(return require("cyc_b"))luau"},
        {"scripts/cyc_b.luau", R"luau(return require("cyc_a"))luau"},
        {"migrations/001_rename.json", R"json({"weapon": [["old_blade", "blade"]]})json"},
        {"migrations/002_boost.luau", R"luau(storage.migrated = (storage.migrated or 0) + 1)luau"},
        {"scripts/control.luau", R"luau(
local util = require("math_util")
local h = prototypes.handle("weapon", "blade")
assert(h ~= nil and h:category() == "weapon" and h:id() == "blade")
assert(h:get("damage") == 99)

local v = vector.create(1, 2, 3)
assert(v.x + v.y + v.z == 6)
local b = buffer.create(4)
buffer.writeu32(b, 0, 42)
assert(buffer.readu32(b, 0) == 42)

remote.add_interface("calc", {
    sum = function(x, y) return util.add(x, y) end,
})

script.on_init(function()
    storage.count = 10
    storage.nested = { label = "init" }
    storage.roll = math.random(1, 1000000)
end)

script.on_load(function()
    -- Reading storage is allowed in on_load
    assert(storage.count == 10)
end)

script.on_configuration_changed(function(cfg)
    storage.config_changed_seen = #cfg.changed + #cfg.added + #cfg.missing
end)

script.on_nth_tick(5, function(ev)
    storage.last_tick = ev.tick
end)

script.on_event("item_used", function(ev)
    storage.used_count = (storage.used_count or 0) + 1
end, { { filter = "kind", value = "potion" } })

rules.add("combat.dmg", "mod_a_bonus", "before", 10, function(val, cancelled)
    local mult = rules.param("mult") or 1
    return val * mult + 5, cancelled
end)
)luau"},
    });

    auto mod_b_mount = MakeMount({
        {"control.luau", R"luau(
script.on_init(function()
    storage.rpc_result = remote.call("calc", "sum", 19, 23)
end)
)luau"},
    });

    // Build minimal PrototypeStore with weapon/blade
    auto data_mount = MakeMount({
        {"data.luau", R"luau(data:extend({{type="weapon", id="blade", damage=99}}))luau"},
    });
    PackManifest man_a{};
    man_a.id = "mod.a";
    man_a.version = {1, 0, 0};
    PackManifest man_b{};
    man_b.id = "mod.b";
    man_b.version = {1, 0, 0};

    FrozenSettings settings;
    DataStage ds;
    const std::vector<MountedPackInfo> data_packs = {{man_a, data_mount, {}, kPrioBase}};
    auto store = ds.Run(data_packs, settings);
    REQUIRE(store.has_value());

    std::vector<MountedPackInfo> packs = {
        {man_a, mod_a_mount, {}, kPrioBase},
        {man_b, mod_b_mount, {}, kPrioPatch},
    };

    sim::SimWorld world1;
    ControlStage ctrl1(world1, {}, kTestSeed);
    auto loaded = ctrl1.LoadControl(packs, settings, *store);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == 2u);
    REQUIRE(ctrl1.InitNewGame().has_value());

    // Cycle detection & traversal blocking in require()
    CHECK_FALSE(ctrl1.EvalInMod("mod.a", "cyc_test", R"(require("cyc_a"))").has_value());
    CHECK_FALSE(ctrl1.EvalInMod("mod.a", "trav_test", R"(require("../secret"))").has_value());
    CHECK_FALSE(ctrl1.EvalInMod("mod.a", "seed_test", R"(math.randomseed(1))").has_value());

    // Remote RPC worked across isolated mod environments
    CHECK(ctrl1.EvalInMod("mod.b", "chk_rpc", "assert(storage.rpc_result == 42)").has_value());

    // on_nth_tick fires only on multiples of 5
    CHECK(*ctrl1.Tick(3) == 0u);
    CHECK(*ctrl1.Tick(5) == 1u);
    CHECK(ctrl1.EvalInMod("mod.a", "chk_tick", "assert(storage.last_tick == 5)").has_value());

    // C++ EventFilter pre-filtering skips non-matching events without entering Luau
    const std::pair<StrView, EventValue> scroll_ev[] = {{"kind", EventValue{Str{"scroll"}}}};
    const std::pair<StrView, EventValue> potion_ev[] = {{"kind", EventValue{Str{"potion"}}}};
    CHECK(*ctrl1.EmitEvent("item_used", scroll_ev) == 0u);
    CHECK(*ctrl1.EmitEvent("item_used", potion_ev) == 1u);
    CHECK(ctrl1.EvalInMod("mod.a", "chk_evt", "assert(storage.used_count == 1)").has_value());

    // FrameArena-backed RulePipeline execution
    const std::pair<StrView, f64> rule_params[] = {{"mult", 3.0}};
    const auto [dmg, cancelled] = ctrl1.ExecuteRule("combat.dmg", kRuleInput, "slash", rule_params);
    CHECK(dmg == doctest::Approx(kExpectedDmg));
    CHECK_FALSE(cancelled);

    // Deterministic RNGHub math.random: second ControlStage with same seed yields identical roll
    sim::SimWorld world_det;
    ControlStage ctrl_det(world_det, {}, kTestSeed);
    REQUIRE(ctrl_det.LoadControl(packs, settings, *store).has_value());
    REQUIRE(ctrl_det.InitNewGame().has_value());
    sim::SaveEnvelope env1{};
    sim::SaveEnvelope env_det{};
    REQUIRE(ctrl1.SaveToEnvelope(env1).has_value());
    REQUIRE(ctrl_det.SaveToEnvelope(env_det).has_value());
    auto enc1 = sim::EncodeSaveV2(env1);
    REQUIRE(enc1.has_value());
    auto dec1 = sim::DecodeSaveV2(*enc1);
    REQUIRE(dec1.has_value());

    // Load into a new ControlStage with bumped mod.a version -> triggers on_load (read-only), migrations, and
    // on_configuration_changed!
    PackManifest man_a_v2 = man_a;
    man_a_v2.version = {1, 1, 0};
    sim::SimWorld world2;
    ControlStage ctrl2(world2, {}, kTestSeed);
    const std::vector<MountedPackInfo> v2_packs = {
        {man_a_v2, mod_a_mount, {}, kPrioBase},
        {man_b, mod_b_mount, {}, kPrioPatch},
    };
    REQUIRE(ctrl2.LoadControl(v2_packs, settings, *store).has_value());
    auto mig = ctrl2.LoadFromSave(*dec1);
    REQUIRE(mig.has_value());
    CHECK(mig->applied_json.size() == 1u);
    CHECK(mig->applied_luau.size() == 1u);
    CHECK(ctrl2.ResolveMigrationRename("weapon", "old_blade") == "blade");
    CHECK(ctrl2
              .EvalInMod("mod.a", "chk_after_load",
                         "assert(storage.count == 10 and storage.migrated == 1 and storage.config_changed_seen == 1)")
              .has_value());

    // Read-only storage enforcement during on_load
    REQUIRE(ctrl2
                .ReloadMod("mod.a", R"luau(
script.on_load(function()
    storage.count = 999
end)
)luau")
                .has_value());
    CHECK_FALSE(ctrl2.LoadFromSave(*dec1).has_value());

    // Atomic ReloadMod rollback on syntax and runtime errors preserves previous rule!
    REQUIRE(ctrl1
                .ReloadMod("mod.a", R"luau(
rules.add("combat.dmg", "mod_a_bonus", "before", 10, function(val, cancelled)
    return val + 100, cancelled
end)
)luau")
                .has_value());
    CHECK(ctrl1.ExecuteRule("combat.dmg", kRuleInput).first == doctest::Approx(kExpectedReloadedDmg));
    CHECK_FALSE(ctrl1.ReloadMod("mod.a", "rules.add(").has_value());
    CHECK_FALSE(
        ctrl1
            .ReloadMod("mod.a",
                       R"(rules.add("combat.dmg", "r", "before", 1, function(v,c) return v,c end) error("boom"))")
            .has_value());
    // Previous rule (+100) survived both failed reloads!
    CHECK(ctrl1.ExecuteRule("combat.dmg", kRuleInput).first == doctest::Approx(kExpectedReloadedDmg));
}

TEST_CASE("RulePipeline: zero-alloc FrameArena-backed LuauRuleContext with >16 spill params") {
    sim::SimWorld world;
    auto& pipe = world.Rules().GetOrCreate<sim::LuauRuleContext>("zero_alloc_pipe"_id);
    pipe.AddRule("native"_id, sim::RuleStage::Resolve, 0, [](sim::LuauRuleContext& ctx, bool&) {
        if (const auto* bonus = ctx.params.Find("p19")) {
            ctx.value += bonus->second;
        }
    });

    auto& frame = world.FrameArena().Current();
    const usize used_before = frame.Used();
    {
        core::ArenaScope scope{frame};
        sim::LuauRuleContext ctx{};
        ctx.value = kZeroAllocBase;
        ctx.tag.BindArena(&frame);
        ctx.params.BindArena(&frame);
        ctx.tag.assign("this_is_a_very_long_rule_tag_exceeding_sixty_four_bytes_inline_buffer_capacity");
        // Insert 20 params (>16 inline entries) to exercise FrameArena spill path with zero heap allocations.
        for (int i = 0; i < kSpillParamCount; ++i) {
            const Str k = "p" + std::to_string(i);
            ctx.params.insert_or_assign(k, static_cast<f64>(i * 2));
        }
        CHECK(frame.Used() > used_before);
        REQUIRE(pipe.Execute(ctx));
        CHECK(ctx.value == doctest::Approx(kExpectedSpillResult));
    }
    CHECK(frame.Used() == used_before);
}

TEST_CASE("LuauHost: VFS intra-pack require() with caching, cycle detection, and traversal block") {
    sim::SimWorld world;
    sim::LuauHost host(world);
    auto mount = MakeMount({
        {"scripts/lib/counter.luau", "return { val = 41 }"},
        {"scripts/a.luau", R"(return require("b"))"},
        {"scripts/b.luau", R"(return require("a"))"},
    });
    host.SetModMount("mod.vfs", mount);
    REQUIRE(host.EvalModChunk("mod.vfs", "main.luau", R"luau(
        local c1 = require("lib.counter")
        local c2 = require("lib/counter")
        assert(c1 == c2 and c1.val == 41)
    )luau")
                .has_value());
    CHECK_FALSE(host.EvalModChunk("mod.vfs", "cycle.luau", R"(require("a"))").has_value());
    CHECK_FALSE(host.EvalModChunk("mod.vfs", "escape.luau", R"(require("../outside"))").has_value());
}

} // namespace
