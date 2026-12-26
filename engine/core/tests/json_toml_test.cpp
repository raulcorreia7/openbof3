#include <engine/core/json/json.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/toml/toml.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>

TEST_CASE("json::escape follows RFC 8259 control and delimiter rules") {
    CHECK(core::json::Escape("plain utf8") == "plain utf8");
    CHECK(core::json::Escape("a\"b\\c\b\f\n\r\t") == R"(a\"b\\c\b\f\n\r\t)");

    Str controls;
    controls.push_back('\x00');
    controls.push_back('\x01');
    controls.push_back('\x1f');
    CHECK(core::json::Escape(controls) == R"(\u0000\u0001\u001f)");

    const Str utf8 = "caf\xC3\xA9";
    CHECK(core::json::Escape(utf8) == utf8);
}

TEST_CASE("json::Writer round-trips nested values through parse_text") {
    core::json::Writer w;
    w.BeginObject()
        .Key("name")
        .value("hero \"one\"\nline2")
        .Key("flag")
        .value(true)
        .Key("off")
        .value(false)
        .Key("neg")
        .value(static_cast<i64>(-42))
        .Key("big")
        .value(static_cast<u64>(9000000000ULL))
        .Key("ratio")
        .value(1.25)
        .Key("missing")
        .NullValue()
        .Key("cnull")
        .value(static_cast<cstr>(nullptr))
        .Key("nan_val")
        .value(std::numeric_limits<f64>::quiet_NaN())
        .Key("inf_val")
        .value(std::numeric_limits<f64>::infinity())
        .Key("raw")
        .RawJson(R"({"x":3})")
        .Key("items")
        .BeginArray()
        .value(1)
        .value("two")
        .BeginObject()
        .EndObject()
        .BeginArray()
        .EndArray()
        .EndArray()
        .EndObject();

    const Str text = w.Take();
    CHECK(w.View().empty());

    const auto parsed = core::json::ParseText(text);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->IsObject());

    CHECK(parsed->find("name")->AsString() == StrView{"hero \"one\"\nline2"});
    CHECK(parsed->find("flag")->AsBool() == true);
    CHECK(parsed->find("off")->AsBool() == false);
    CHECK(parsed->find("neg")->AsI64() == -42);
    CHECK(parsed->find("big")->AsU64() == 9000000000ULL);
    REQUIRE(parsed->find("ratio")->AsF64().has_value());
    CHECK(*parsed->find("ratio")->AsF64() == doctest::Approx(1.25));
    CHECK(parsed->find("missing")->IsNull());
    CHECK(parsed->find("cnull")->IsNull());
    CHECK(parsed->find("nan_val")->IsNull());
    CHECK(parsed->find("inf_val")->IsNull());

    const auto* raw = parsed->find("raw");
    REQUIRE(raw != nullptr);
    CHECK(raw->find("x")->AsI64() == 3);

    const auto* items = parsed->find("items")->AsArray();
    REQUIRE(items != nullptr);
    REQUIRE(items->size() == 4u);
    CHECK((*items)[0].AsI64() == 1);
    CHECK((*items)[1].AsString() == StrView{"two"});
    CHECK((*items)[2].IsObject());
    CHECK((*items)[3].IsArray());

    // Reusing the writer after take() emits a clean standalone payload.
    w.BeginObject().Key("reused").value(true).EndObject();
    const auto reused = core::json::ParseText(w.View());
    REQUIRE(reused.has_value());
    CHECK(reused->find("reused")->AsBool() == true);
}

TEST_CASE("json::parse_text rejects malformed and overly nested input") {
    CHECK_FALSE(core::json::ParseText("").has_value());
    CHECK_FALSE(core::json::ParseText("{").has_value());
    CHECK_FALSE(core::json::ParseText("{\"a\":1} trailing").has_value());
    CHECK_FALSE(core::json::ParseText(R"("\q")").has_value());

    Str deep;
    constexpr usize kDepth = core::json::kMaxParseDepth + 8u;
    deep.append(kDepth, '[');
    deep.append(kDepth, ']');
    CHECK_FALSE(core::json::ParseText(deep).has_value());
}

TEST_CASE("toml::parse_text and serialize round-trip tables and typed getters") {
    core::toml::Table root;
    root.Set("title", core::toml::Value{Str{"Engine \"Core\"\nTest"}});
    root.Set("enabled", core::toml::Value{true});
    root.Set("count", core::toml::Value{static_cast<i64>(7)});
    root.Set("scale", core::toml::Value{1.5});
    core::toml::Array tags;
    tags.emplace_back(Str{"alpha"});
    tags.emplace_back(static_cast<i64>(2));
    root.Set("tags", core::toml::Value{std::move(tags)});

    core::toml::Table video;
    video.Set("width", core::toml::Value{static_cast<i64>(1280)});
    video.Set("height", core::toml::Value{static_cast<i64>(720)});
    video.Set("weird key", core::toml::Value{false});
    root.Set("video", core::toml::Value{std::move(video)});

    const Str serialized = core::toml::Serialize(root);
    const auto parsed = core::toml::ParseText(serialized);
    REQUIRE(parsed.has_value());

    CHECK(parsed->GetString("title") == StrView{"Engine \"Core\"\nTest"});
    CHECK(parsed->GetBool("enabled") == true);
    CHECK(parsed->GetI64("count") == 7);
    REQUIRE(parsed->GetF64("scale").has_value());
    CHECK(*parsed->GetF64("scale") == doctest::Approx(1.5));
    CHECK(*parsed->GetF64("count") == doctest::Approx(7.0));
    CHECK_FALSE(parsed->GetString("absent").has_value());
    CHECK_FALSE(parsed->GetBool("title").has_value());

    const auto* parsed_tags = parsed->GetArray("tags");
    REQUIRE(parsed_tags != nullptr);
    REQUIRE(parsed_tags->size() == 2u);
    CHECK((*parsed_tags)[0].AsString() == StrView{"alpha"});
    CHECK((*parsed_tags)[1].AsI64() == 2);

    const auto* parsed_video = parsed->GetTable("video");
    REQUIRE(parsed_video != nullptr);
    CHECK(parsed_video->GetI64("width") == 1280);
    CHECK(parsed_video->GetI64("height") == 720);
    CHECK(parsed_video->GetBool("weird key") == false);
}

TEST_CASE("toml::parse_text reports syntax and schema errors without throwing") {
    CHECK_FALSE(core::toml::ParseText("[unclosed").has_value());
    CHECK_FALSE(core::toml::ParseText("a = 1\na = 2\n").has_value());
    CHECK_FALSE(core::toml::ParseText("name = \"unterminated").has_value());
}

TEST_CASE("rules::ApplyPatchOperation mutates JSON prototypes non-destructively") {
    auto parsed = core::json::ParseText(R"({"id":"spell.flare","stats":{"hp":80},"tags":["fire"]})");
    REQUIRE(parsed.has_value());
    StringSet loaded;
    loaded.emplace("hardmode");

    Str err;
    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Replace, "stats.hp", core::json::Value{i64{140}}, ""}, loaded,
              &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("stats")->find("hp")->AsI64() == 140);

    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Append, "tags", core::json::Value{Str{"burn"}}, "hardmode"}, loaded,
              &err) == core::rules::PatchResult::Applied);
    REQUIRE(parsed->find("tags")->AsArray()->size() == 2u);
    CHECK((*parsed->find("tags")->AsArray())[1].AsString() == StrView{"burn"});

    CHECK(core::rules::ApplyPatchOperation(
              *parsed, {core::rules::PatchOpKind::Replace, "stats.hp", core::json::Value{i64{999}}, "missing_mod"},
              loaded, &err) == core::rules::PatchResult::SkippedCondition);
    CHECK(parsed->find("stats")->find("hp")->AsI64() == 140);

    CHECK(core::rules::ApplyPatchOperation(*parsed,
                                           {core::rules::PatchOpKind::Add, "meta.tier", core::json::Value{i64{2}}, ""},
                                           loaded, &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("meta")->find("tier")->AsI64() == 2);

    CHECK(core::rules::ApplyPatchOperation(*parsed, {core::rules::PatchOpKind::Remove, "stats.hp", {}, ""}, loaded,
                                           &err) == core::rules::PatchResult::Applied);
    CHECK(parsed->find("stats")->find("hp") == nullptr);
}

TEST_CASE("rules::DataPipeline stages Register, Patch, FinalFixes, and Freeze") {
    core::rules::DataPipeline pipe;
    CHECK(pipe.Stage() == core::rules::DataStage::Register);

    auto flare = core::json::ParseText(R"({"name":"Flare","power":50,"tags":["fire"]})");
    auto ice = core::json::ParseText(R"({"name":"Ice","power":40,"tags":["ice"]})");
    REQUIRE(flare.has_value());
    REQUIRE(ice.has_value());

    CHECK(pipe.Extend("spell", "spell/flare", *flare).has_value());
    CHECK(pipe.Extend("spell", "spell/ice", *ice).has_value());
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Replace, "power", core::json::Value{i64{80}}, ""},
                     {}) == core::rules::PatchResult::Failed);

    REQUIRE(pipe.AdvanceStage(core::rules::DataStage::Patch));
    CHECK_FALSE(pipe.Extend("spell", "spell/bad", *ice).has_value());

    StringSet mods;
    mods.emplace("mod.a");
    mods.emplace("mod.b");
    Str err;
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Replace, "power", core::json::Value{i64{90}}, "mod.a"}, mods,
                     &err) == core::rules::PatchResult::Applied);
    CHECK(pipe.Patch("spell", "spell/flare",
                     {core::rules::PatchOpKind::Append, "tags", core::json::Value{Str{"burn"}}, "mod.b"}, mods,
                     &err) == core::rules::PatchResult::Applied);

    REQUIRE(pipe.AdvanceStage(core::rules::DataStage::FinalFixes));
    CHECK(pipe.Extend("spell", "spell/bolt", *ice).has_value());

    pipe.Freeze();
    CHECK(pipe.Stage() == core::rules::DataStage::Frozen);
    CHECK_FALSE(pipe.Extend("spell", "spell/late", *ice).has_value());
    CHECK_FALSE(pipe.AdvanceStage(core::rules::DataStage::FinalFixes));

    // Sorted lexicographically: bolt (0), flare (1), ice (2).
    const auto all = pipe.Category("spell");
    REQUIRE(all.size() == 3u);
    CHECK(all[0].id == "spell/bolt");
    CHECK(all[0].runtime_id == 0u);
    CHECK(all[1].id == "spell/flare");
    CHECK(all[1].runtime_id == 1u);
    CHECK(pipe.FindByRuntimeId("spell", 1u)->data.find("power")->AsI64() == 90);
    CHECK(pipe.Find("spell", "spell/flare")->data.find("tags")->AsArray()->size() == 2u);
    CHECK(pipe.Find("spell", "spell/missing") == nullptr);
}
