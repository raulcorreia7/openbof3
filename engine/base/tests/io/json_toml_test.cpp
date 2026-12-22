#include <engine/base/io/json.hpp>
#include <engine/base/io/toml.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <limits>

TEST_CASE("json::escape follows RFC 8259 control and delimiter rules") {
    CHECK(core::json::escape("plain utf8") == "plain utf8");
    CHECK(core::json::escape("a\"b\\c\b\f\n\r\t") == R"(a\"b\\c\b\f\n\r\t)");

    Str controls;
    controls.push_back('\x00');
    controls.push_back('\x01');
    controls.push_back('\x1f');
    CHECK(core::json::escape(controls) == R"(\u0000\u0001\u001f)");

    const Str utf8 = "caf\xC3\xA9";
    CHECK(core::json::escape(utf8) == utf8);
}

TEST_CASE("json::Writer round-trips nested values through parse_text") {
    core::json::Writer w;
    w.begin_object()
        .key("name")
        .value("hero \"one\"\nline2")
        .key("flag")
        .value(true)
        .key("off")
        .value(false)
        .key("neg")
        .value(static_cast<i64>(-42))
        .key("big")
        .value(static_cast<u64>(9000000000ULL))
        .key("ratio")
        .value(1.25)
        .key("missing")
        .null_value()
        .key("cnull")
        .value(static_cast<cstr>(nullptr))
        .key("nan_val")
        .value(std::numeric_limits<f64>::quiet_NaN())
        .key("inf_val")
        .value(std::numeric_limits<f64>::infinity())
        .key("raw")
        .raw_json(R"({"x":3})")
        .key("items")
        .begin_array()
        .value(1)
        .value("two")
        .begin_object()
        .end_object()
        .begin_array()
        .end_array()
        .end_array()
        .end_object();

    const Str text = w.take();
    CHECK(w.view().empty());

    const auto parsed = core::json::parse_text(text);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->is_object());

    CHECK(parsed->find("name")->as_string() == StrView{"hero \"one\"\nline2"});
    CHECK(parsed->find("flag")->as_bool() == true);
    CHECK(parsed->find("off")->as_bool() == false);
    CHECK(parsed->find("neg")->as_i64() == -42);
    CHECK(parsed->find("big")->as_u64() == 9000000000ULL);
    REQUIRE(parsed->find("ratio")->as_f64().has_value());
    CHECK(*parsed->find("ratio")->as_f64() == doctest::Approx(1.25));
    CHECK(parsed->find("missing")->is_null());
    CHECK(parsed->find("cnull")->is_null());
    CHECK(parsed->find("nan_val")->is_null());
    CHECK(parsed->find("inf_val")->is_null());

    const auto* raw = parsed->find("raw");
    REQUIRE(raw != nullptr);
    CHECK(raw->find("x")->as_i64() == 3);

    const auto* items = parsed->find("items")->as_array();
    REQUIRE(items != nullptr);
    REQUIRE(items->size() == 4u);
    CHECK((*items)[0].as_i64() == 1);
    CHECK((*items)[1].as_string() == StrView{"two"});
    CHECK((*items)[2].is_object());
    CHECK((*items)[3].is_array());

    // Reusing the writer after take() emits a clean standalone payload.
    w.begin_object().key("reused").value(true).end_object();
    const auto reused = core::json::parse_text(w.view());
    REQUIRE(reused.has_value());
    CHECK(reused->find("reused")->as_bool() == true);
}

TEST_CASE("json::parse_text rejects malformed and overly nested input") {
    CHECK_FALSE(core::json::parse_text("").has_value());
    CHECK_FALSE(core::json::parse_text("{").has_value());
    CHECK_FALSE(core::json::parse_text("{\"a\":1} trailing").has_value());
    CHECK_FALSE(core::json::parse_text(R"("\q")").has_value());

    Str deep;
    constexpr usize kDepth = core::json::kMaxParseDepth + 8u;
    deep.append(kDepth, '[');
    deep.append(kDepth, ']');
    CHECK_FALSE(core::json::parse_text(deep).has_value());
}

TEST_CASE("toml::parse_text and serialize round-trip tables and typed getters") {
    core::toml::Table root;
    root.set("title", core::toml::Value{Str{"Engine \"Core\"\nTest"}});
    root.set("enabled", core::toml::Value{true});
    root.set("count", core::toml::Value{static_cast<i64>(7)});
    root.set("scale", core::toml::Value{1.5});
    core::toml::Array tags;
    tags.emplace_back(Str{"alpha"});
    tags.emplace_back(static_cast<i64>(2));
    root.set("tags", core::toml::Value{std::move(tags)});

    core::toml::Table video;
    video.set("width", core::toml::Value{static_cast<i64>(1280)});
    video.set("height", core::toml::Value{static_cast<i64>(720)});
    video.set("weird key", core::toml::Value{false});
    root.set("video", core::toml::Value{std::move(video)});

    const Str serialized = core::toml::serialize(root);
    const auto parsed = core::toml::parse_text(serialized);
    REQUIRE(parsed.has_value());

    CHECK(parsed->get_string("title") == StrView{"Engine \"Core\"\nTest"});
    CHECK(parsed->get_bool("enabled") == true);
    CHECK(parsed->get_i64("count") == 7);
    REQUIRE(parsed->get_f64("scale").has_value());
    CHECK(*parsed->get_f64("scale") == doctest::Approx(1.5));
    CHECK(*parsed->get_f64("count") == doctest::Approx(7.0));
    CHECK_FALSE(parsed->get_string("absent").has_value());
    CHECK_FALSE(parsed->get_bool("title").has_value());

    const auto* parsed_tags = parsed->get_array("tags");
    REQUIRE(parsed_tags != nullptr);
    REQUIRE(parsed_tags->size() == 2u);
    CHECK((*parsed_tags)[0].as_string() == StrView{"alpha"});
    CHECK((*parsed_tags)[1].as_i64() == 2);

    const auto* parsed_video = parsed->get_table("video");
    REQUIRE(parsed_video != nullptr);
    CHECK(parsed_video->get_i64("width") == 1280);
    CHECK(parsed_video->get_i64("height") == 720);
    CHECK(parsed_video->get_bool("weird key") == false);
}

TEST_CASE("toml::parse_text reports syntax and schema errors without throwing") {
    CHECK_FALSE(core::toml::parse_text("[unclosed").has_value());
    CHECK_FALSE(core::toml::parse_text("a = 1\na = 2\n").has_value());
    CHECK_FALSE(core::toml::parse_text("name = \"unterminated").has_value());
}
