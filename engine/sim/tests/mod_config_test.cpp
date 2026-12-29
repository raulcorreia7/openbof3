#include <engine/core/bytes.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace mod_options_test_section {

namespace {

using namespace sim;
using namespace core;

usize RequireRow(const ModOptions& options, StrView mod_id, StrView option_id) {
    const auto rows = options.Rows();
    for (usize i = 0; i < rows.size(); ++i) {
        if (rows[i].mod_id == mod_id && rows[i].option.id == option_id) return i;
    }
    REQUIRE_MESSAGE(false, "missing option row");
    return rows.size();
}

void RequireSaves(LuauHost& host, StrView mod_id, StrView check_source) {
    auto result = host.EvalModChunk(mod_id, "mod_options_saves_check", check_source);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message.c_str()));
}

TEST_CASE("mod_options_test: defaults, per-mod duplicate ids, visibility, and actions") {
    SimRuntime world;
    LuauHost host{world};
    const Str source = R"luau(
        ui.toggle { id = "enabled", label = "Enabled", default = true,
                    on_change = function(v) saves.set("enabled", tostring(v)) end }
        ui.toggle { id = "disabled_note", label = "Note", visible_when = "enabled", equals = 0 }
        ui.submenu { id = "page", label = "Details", visible_when = "enabled" }
        ui.section { id = "section", label = "More", parent = "page" }
        ui.choice { id = "color", label = "Color", choices = { "Amber", "Blue" }, default = 2, parent = "section" }
        ui.int { id = "count", label = "Count", min = -5, max = 10, step = 3, default = 4 }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 4 }
        ui.action { id = "ping", label = "Ping", on_press = function()
            saves.set("pinged", "yes")
            return "pong"
        end }
    )luau";
    REQUIRE(host.EvalModChunk("alpha", "ui", source).has_value());
    REQUIRE(host.EvalModChunk("beta", "ui", source).has_value());

    const std::vector<Str> packs{"alpha", "beta"};
    auto built = ModOptions::Build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);
    REQUIRE(options.Rows().size() == 16u);

    const usize a_enabled = RequireRow(options, "alpha", "enabled");
    const usize b_enabled = RequireRow(options, "beta", "enabled");
    CHECK(options.Rows()[a_enabled].mod_id == "alpha");
    CHECK(options.Rows()[b_enabled].mod_id == "beta");
    CHECK(options.Rows()[a_enabled].option.id == options.Rows()[b_enabled].option.id);
    CHECK(a_enabled != b_enabled);

    const usize a_note = RequireRow(options, "alpha", "disabled_note");
    const usize a_page = RequireRow(options, "alpha", "page");
    const usize a_section = RequireRow(options, "alpha", "section");
    const usize a_color = RequireRow(options, "alpha", "color");
    const usize a_count = RequireRow(options, "alpha", "count");
    const usize a_scale = RequireRow(options, "alpha", "scale");
    const usize a_ping = RequireRow(options, "alpha", "ping");
    const usize b_page = RequireRow(options, "beta", "page");
    const usize b_color = RequireRow(options, "beta", "color");

    CHECK(options.Rows()[a_enabled].value == 1);
    CHECK(options.Rows()[b_enabled].value == 1);
    CHECK(options.Rows()[a_color].value == 2);
    CHECK(options.Rows()[a_count].value == 4);
    CHECK(options.Rows()[a_scale].value == 4);
    CHECK(options.Rows()[a_page].value == 0);
    CHECK(options.Rows()[a_ping].value == 0);

    RequireSaves(host, "alpha", R"luau(
        assert(saves.get("enabled") == "true")
        assert(saves.get("pinged") == nil)
    )luau");
    RequireSaves(host, "beta", R"luau(
        assert(saves.get("enabled") == "true")
        assert(saves.get("pinged") == nil)
    )luau");

    CHECK(options.Visible(a_enabled));
    CHECK_FALSE(options.Visible(a_note));
    CHECK(options.Visible(a_page));
    CHECK(options.Visible(a_section));
    CHECK(options.Visible(a_color));
    CHECK(options.Visible(a_count));
    CHECK(options.Visible(b_page));
    CHECK(options.Visible(b_color));

    auto disable = options.Change(a_enabled, 0);
    REQUIRE(disable.has_value());
    CHECK(options.Rows()[a_enabled].value == 0);
    CHECK(options.Visible(a_enabled));
    CHECK(options.Visible(a_note));
    CHECK_FALSE(options.Visible(a_page));
    CHECK_FALSE(options.Visible(a_section));
    CHECK_FALSE(options.Visible(a_color));
    CHECK(options.Visible(a_count));
    CHECK(options.Rows()[b_enabled].value == 1);
    CHECK(options.Visible(b_page));
    CHECK(options.Visible(b_color));

    RequireSaves(host, "alpha", R"luau(assert(saves.get("enabled") == "false"))luau");
    RequireSaves(host, "beta", R"luau(assert(saves.get("enabled") == "true"))luau");

    auto enable = options.Change(a_enabled, 1);
    REQUIRE(enable.has_value());
    CHECK(options.Visible(a_page));
    CHECK(options.Visible(a_section));
    CHECK(options.Visible(a_color));
    CHECK_FALSE(options.Visible(a_note));

    auto ping = options.Change(a_ping, 0);
    REQUIRE(ping.has_value());
    CHECK(ping.value() == "pong");
    CHECK(options.Rows()[a_ping].value == 0);
    RequireSaves(host, "alpha", R"luau(assert(saves.get("pinged") == "yes"))luau");
    RequireSaves(host, "beta", R"luau(assert(saves.get("pinged") == nil))luau");

    ModOptions moved = std::move(options);
    CHECK(moved.Rows().size() == 16u);
    CHECK(moved.Visible(a_page));
}

TEST_CASE("mod_options_test: restores, invalid edits, and callback failures") {
    SimRuntime world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("gamma", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = false,
                    on_change = function(v) saves.set("flag", tostring(v)) end }
        ui.toggle { id = "flag_note", label = "Flag Note", visible_when = "flag", equals = 1 }
        ui.int { id = "count", label = "Count", min = 0, max = 12, step = 3, default = 0,
                 on_change = function(v) saves.set("count", tostring(v)) end }
        ui.int { id = "volume", label = "Volume", min = 0, max = 10, step = 1, default = 1,
                 on_change = function(v) saves.set("volume", tostring(v)) end }
        ui.choice { id = "color", label = "Color", choices = { "A", "B", "C" }, default = 1,
                    on_change = function(v) saves.set("color", tostring(v)) end }
        ui.slider { id = "scale", label = "Scale", min = 0, max = 10, step = 2, default = 2,
                    on_change = function(v) saves.set("scale", tostring(v)) end }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v)
                        if v then error("rejected") end
                        saves.set("guarded", "off")
                    end }
        ui.submenu { id = "page", label = "Page" }
        ui.action { id = "fail", label = "Fail", on_press = function() error("action failed") end }
        ui.action { id = "ok", label = "Ok", on_press = function() return "done" end }
    )luau")
                .has_value());

    const std::vector<ModSetting> restored{
        ModSetting{"gamma", "flag", 1},    ModSetting{"gamma", "count", 6},
        ModSetting{"gamma", "color", 3},   ModSetting{"gamma", "scale", 5}, // Off step: falls back to initial 2.
        ModSetting{"gamma", "volume", 99},                                  // Out of range: falls back to initial 1.
        ModSetting{"gamma", "missing", 7},                                  // Unknown option is ignored.
        ModSetting{"ghost", "flag", 0},                                     // Unknown mod is ignored.
    };
    const std::vector<Str> packs{"gamma"};
    auto built = ModOptions::Build(host, packs, restored);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);

    const usize flag = RequireRow(options, "gamma", "flag");
    const usize note = RequireRow(options, "gamma", "flag_note");
    const usize count = RequireRow(options, "gamma", "count");
    const usize volume = RequireRow(options, "gamma", "volume");
    const usize color = RequireRow(options, "gamma", "color");
    const usize scale = RequireRow(options, "gamma", "scale");
    const usize guarded = RequireRow(options, "gamma", "guarded");
    const usize page = RequireRow(options, "gamma", "page");
    const usize fail = RequireRow(options, "gamma", "fail");
    const usize ok = RequireRow(options, "gamma", "ok");

    CHECK(options.Rows()[flag].value == 1);
    CHECK(options.Rows()[count].value == 6);
    CHECK(options.Rows()[color].value == 3);
    CHECK(options.Rows()[scale].value == 2);
    CHECK(options.Rows()[volume].value == 1);
    CHECK(options.Rows()[guarded].value == 0);
    CHECK(options.Visible(note));

    RequireSaves(host, "gamma", R"luau(
        assert(saves.get("flag") == "true")
        assert(saves.get("count") == "6")
        assert(saves.get("color") == "3")
        assert(saves.get("scale") == "2")
        assert(saves.get("volume") == "1")
        assert(saves.get("guarded") == "off")
    )luau");

    CHECK_FALSE(options.Change(flag, 2).has_value());
    CHECK(options.Rows()[flag].value == 1);
    CHECK_FALSE(options.Change(count, 5).has_value());
    CHECK(options.Rows()[count].value == 6);
    CHECK_FALSE(options.Change(count, 13).has_value());
    CHECK_FALSE(options.Change(color, 0).has_value());
    CHECK_FALSE(options.Change(color, 4).has_value());
    CHECK(options.Rows()[color].value == 3);
    CHECK_FALSE(options.Change(scale, 3).has_value());
    CHECK(options.Rows()[scale].value == 2);
    CHECK_FALSE(options.Change(page, 0).has_value());
    CHECK_FALSE(options.Change(options.Rows().size(), 0).has_value());
    RequireSaves(host, "gamma", R"luau(
        assert(saves.get("flag") == "true")
        assert(saves.get("count") == "6")
        assert(saves.get("color") == "3")
        assert(saves.get("scale") == "2")
    )luau");

    auto valid_flag = options.Change(flag, 0);
    REQUIRE(valid_flag.has_value());
    CHECK(options.Rows()[flag].value == 0);
    CHECK_FALSE(options.Visible(note));
    RequireSaves(host, "gamma", R"luau(assert(saves.get("flag") == "false"))luau");

    auto valid_count = options.Change(count, 9);
    REQUIRE(valid_count.has_value());
    CHECK(options.Rows()[count].value == 9);
    RequireSaves(host, "gamma", R"luau(assert(saves.get("count") == "9"))luau");

    auto rejected = options.Change(guarded, 1);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().message.contains("rejected"));
    CHECK(options.Rows()[guarded].value == 0);
    RequireSaves(host, "gamma", R"luau(assert(saves.get("guarded") == "off"))luau");

    auto off = options.Change(guarded, 0);
    REQUIRE(off.has_value());
    CHECK(options.Rows()[guarded].value == 0);
    RequireSaves(host, "gamma", R"luau(assert(saves.get("guarded") == "off"))luau");

    auto ok_result = options.Change(ok, 0);
    REQUIRE(ok_result.has_value());
    CHECK(ok_result.value() == "done");
    CHECK(options.Rows()[ok].value == 0);

    auto fail_result = options.Change(fail, 0);
    REQUIRE_FALSE(fail_result.has_value());
    CHECK(fail_result.error().message.contains("action failed"));
    CHECK(options.Rows()[fail].value == 0);
}

TEST_CASE("mod_options_test: build validation and activation failures bubble out") {
    {
        SimRuntime world;
        LuauHost host{world};
        REQUIRE(host.EvalModChunk("bad_callback", "ui", R"luau(
            ui.toggle { id = "bad", label = "Bad", default = false,
                        on_change = function(v) error("boom") end }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_callback"};
        auto built = ModOptions::Build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("boom"));
    }

    {
        SimRuntime world;
        LuauHost host{world};
        REQUIRE(host.EvalModChunk("bad_step", "ui", R"luau(
            ui.int { id = "x", label = "X", min = 0, max = 10, step = 3, default = 1 }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_step"};
        auto built = ModOptions::Build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("step"));
    }

    {
        SimRuntime world;
        LuauHost host{world};
        REQUIRE(host.EvalModChunk("bad_equals", "ui", R"luau(
            ui.toggle { id = "src", label = "Source" }
            ui.section { id = "sec", label = "Section", visible_when = "src", equals = 7 }
        )luau")
                    .has_value());
        const std::vector<Str> packs{"bad_equals"};
        auto built = ModOptions::Build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("equals"));
    }

    {
        SimRuntime world;
        LuauHost host{world};
        const std::vector<Str> packs{"dup", "dup"};
        auto built = ModOptions::Build(host, packs);
        REQUIRE_FALSE(built.has_value());
        CHECK(built.error().message.contains("Duplicate pack"));
    }
}

TEST_CASE("mod_options_test: merge_settings updates keyed rows and preserves unrelated settings") {
    SimRuntime world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("merge", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true }
        ui.int { id = "count", label = "Count", min = 0, max = 10, step = 1, default = 3 }
        ui.section { id = "page", label = "Page" }
        ui.action { id = "run", label = "Run", on_press = function() end }
        ui.submenu { id = "sub", label = "Sub" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"merge"};
    auto built = ModOptions::Build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);

    std::vector<ModSetting> settings{
        ModSetting{"other", "keep", 5}, ModSetting{"merge", "unrelated", 8}, ModSetting{"merge", "flag", 0},
        ModSetting{"tail", "z", -1},    ModSetting{"merge", "unrelated", 9},
    };
    options.MergeSettings(settings);

    REQUIRE(settings.size() == 5u);
    CHECK(settings[0] == ModSetting{"other", "keep", 5});
    CHECK(settings[1] == ModSetting{"merge", "unrelated", 9});
    CHECK(settings[2] == ModSetting{"merge", "flag", 1});
    CHECK(settings[3] == ModSetting{"tail", "z", -1});
    CHECK(settings[4] == ModSetting{"merge", "count", 3});
    for (usize i = 0; i < settings.size(); ++i) {
        for (usize j = i + 1; j < settings.size(); ++j) {
            const bool duplicate_key = settings[i].mod_id == settings[j].mod_id && settings[i].id == settings[j].id;
            CHECK_FALSE(duplicate_key);
        }
    }

    const usize count = RequireRow(options, "merge", "count");
    REQUIRE(options.Change(count, 7).has_value());

    std::vector<ModSetting> fresh{ModSetting{"merge", "count", 1}, ModSetting{"other", "keep", 5}};
    options.MergeSettings(fresh);
    REQUIRE(fresh.size() == 3u);
    CHECK(fresh[0] == ModSetting{"merge", "count", 7});
    CHECK(fresh[1] == ModSetting{"other", "keep", 5});
    CHECK(fresh[2] == ModSetting{"merge", "flag", 1});
    for (const ModSetting& setting : fresh) CHECK(setting.id != "page");
}

TEST_CASE("mod_options_test: revision advances only when an editable value changes") {
    SimRuntime world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("rev", "ui", R"luau(
        ui.toggle { id = "flag", label = "Flag", default = true }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
        ui.toggle { id = "guarded", label = "Guarded", default = false,
                    on_change = function(v) if v then error("rejected") end end }
    )luau")
                .has_value());
    const std::vector<Str> packs{"rev"};
    auto built = ModOptions::Build(host, packs);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    ModOptions options = std::move(*built);
    const usize flag = RequireRow(options, "rev", "flag");
    const usize ping = RequireRow(options, "rev", "ping");
    const usize guarded = RequireRow(options, "rev", "guarded");
    const auto initial = options.Revision();

    REQUIRE(options.Change(flag, 0).has_value());
    CHECK(options.Revision() == initial + 1);
    REQUIRE(options.Change(flag, 0).has_value());
    CHECK(options.Revision() == initial + 1);
    REQUIRE(options.Change(flag, 1).has_value());
    CHECK(options.Revision() == initial + 2);

    auto action = options.Change(ping, 0);
    REQUIRE(action.has_value());
    CHECK(*action == "pong");
    CHECK(options.Revision() == initial + 2);

    REQUIRE_FALSE(options.Change(guarded, 1).has_value());
    CHECK(options.Revision() == initial + 2);
}

} // namespace

} // namespace mod_options_test_section

namespace mod_profile_test_section {

namespace {

using namespace sim;
using namespace core;

constexpr u32 kRawSectionSaves = 1u;
constexpr u32 kRawSectionSettings = 2u;

const byte kEmptyByte{0};

ByteSpan SpanOf(const std::vector<byte>& bytes) {
    if (bytes.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{bytes.data(), bytes.size()};
}

std::vector<byte> BlobOf(std::initializer_list<u8> values) {
    std::vector<byte> out;
    out.reserve(values.size());
    for (const u8 value : values) out.push_back(static_cast<byte>(value));
    return out;
}

void SetBlob(ModSaveStore& saves, StrView mod_id, const std::vector<byte>& bytes) {
    saves.Set(mod_id, SpanOf(bytes));
}

ModStateSnapshot Canonical(ModStateSnapshot state) {
    std::ranges::sort(state.settings, [](const ModSetting& lhs, const ModSetting& rhs) {
        if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
        if (lhs.id != rhs.id) return lhs.id < rhs.id;
        return lhs.value < rhs.value;
    });
    return state;
}

void RequireBlob(const ModSaveStore& saves, StrView mod_id, const std::vector<byte>& expected) {
    const auto blob = saves.get(mod_id);
    REQUIRE(blob.has_value());
    CHECK(std::ranges::equal(*blob, expected));
}

i32 RequireSettingValue(const std::vector<ModSetting>& settings, StrView mod_id, StrView id) {
    const auto it = std::ranges::find_if(
        settings, [&](const ModSetting& setting) { return setting.mod_id == mod_id && setting.id == id; });
    REQUIRE(it != settings.end());
    return it->value;
}

struct RawSection {
    u32 tag = 0;
    std::vector<byte> payload;
};

void AppendU32(std::vector<byte>& out, u32 value) {
    core::AppendLe(out, value);
}

void AppendU64(std::vector<byte>& out, u64 value) {
    core::AppendLe(out, value);
}

void AppendLenBytes(std::vector<byte>& out, const byte* data, usize size) {
    AppendU64(out, static_cast<u64>(size));
    if (size != 0) out.insert(out.end(), data, data + size);
}

void AppendLenString(std::vector<byte>& out, StrView text) {
    AppendLenBytes(out, reinterpret_cast<const byte*>(text.data()), text.size());
}

void AppendLenBlob(std::vector<byte>& out, const std::vector<byte>& blob) {
    AppendLenBytes(out, blob.data(), blob.size());
}

std::vector<byte> BuildRawSnapshot(const std::vector<RawSection>& sections, u32 version = kModStateFormatVersion,
                                   u32 reserved = 0, u32 declared_sections = 0) {
    const u32 section_count = declared_sections == 0 ? static_cast<u32>(sections.size()) : declared_sections;
    std::vector<byte> out;
    AppendU32(out, kModStateFormatMagic);
    AppendU32(out, version);
    AppendU32(out, section_count);
    AppendU32(out, reserved);
    for (const RawSection& section : sections) {
        AppendU32(out, section.tag);
        AppendU64(out, static_cast<u64>(section.payload.size()));
        out.insert(out.end(), section.payload.begin(), section.payload.end());
    }
    return out;
}

std::vector<byte> SavePayload(const std::vector<std::pair<Str, std::vector<byte>>>& records) {
    std::vector<byte> out;
    AppendU64(out, static_cast<u64>(records.size()));
    for (const auto& [mod_id, blob] : records) {
        AppendLenString(out, mod_id);
        AppendLenBlob(out, blob);
    }
    return out;
}

std::vector<byte> SettingsPayload(const std::vector<ModSetting>& records) {
    std::vector<byte> out;
    AppendU64(out, static_cast<u64>(records.size()));
    for (const ModSetting& setting : records) {
        AppendLenString(out, setting.mod_id);
        AppendLenString(out, setting.id);
        AppendU32(out, std::bit_cast<u32>(setting.value));
    }
    return out;
}

ModStateSnapshot SentinelState() {
    ModStateSnapshot state;
    const std::vector<byte> kept = BlobOf({0x10, 0x20, 0x30});
    SetBlob(state.saves, "kept_mod", kept);
    state.settings.push_back(ModSetting{"kept_mod", "kept_option", 42});
    return state;
}

void ExpectRejected(ByteSpan data) {
    const ModStateSnapshot sentinel = SentinelState();

    ModStateSnapshot snapshot = sentinel;
    CHECK_FALSE(DecodeModState(data, snapshot));
    CHECK(snapshot == sentinel);

    ModSaveStore saves = sentinel.saves;
    std::vector<ModSetting> settings = sentinel.settings;
    CHECK_FALSE(DecodeModState(data, saves, settings));
    CHECK(saves.blobs == sentinel.saves.blobs);
    CHECK(settings == sentinel.settings);
}

} // namespace

TEST_CASE("mod_profile: deterministic roundtrip and output replacement") {
    ModStateSnapshot first;
    const std::vector<byte> alpha_blob = BlobOf({0xAA, 0x00, 0x55});
    const std::vector<byte> beta_blob = BlobOf({0x01, 0x02, 0x03, 0x04});
    first.saves.Set("beta_pack", SpanOf(beta_blob));
    first.saves.Set("alpha_pack", SpanOf(alpha_blob));
    first.settings = {
        ModSetting{"beta_pack", "volume", 7},
        ModSetting{"alpha_pack", "difficulty", 3},
        ModSetting{"alpha_pack", "autosave", 1},
    };

    ModStateSnapshot second;
    second.saves.Set("alpha_pack", SpanOf(alpha_blob));
    second.saves.Set("beta_pack", SpanOf(beta_blob));
    second.settings = {
        ModSetting{"alpha_pack", "autosave", 1},
        ModSetting{"beta_pack", "volume", 7},
        ModSetting{"alpha_pack", "difficulty", 3},
    };

    const std::vector<byte> first_bytes = EncodeModState(first);
    const std::vector<byte> second_bytes = EncodeModState(second);
    REQUIRE(first_bytes.size() > 4u);
    CHECK(first_bytes == second_bytes);
    CHECK(std::memcmp(first_bytes.data(), "MODS", 4) == 0);

    const ModStateSnapshot expected = Canonical(first);
    ModStateSnapshot decoded;
    SetBlob(decoded.saves, "stale_mod", BlobOf({0xFF}));
    decoded.settings.push_back(ModSetting{"stale_mod", "stale_option", -99});
    REQUIRE(DecodeModState(SpanOf(first_bytes), decoded));
    CHECK(decoded == expected);
    RequireBlob(decoded.saves, "alpha_pack", alpha_blob);
    RequireBlob(decoded.saves, "beta_pack", beta_blob);

    ModSaveStore saves = SentinelState().saves;
    std::vector<ModSetting> settings = SentinelState().settings;
    REQUIRE(DecodeModState(SpanOf(first_bytes), saves, settings));
    CHECK(saves.blobs == expected.saves.blobs);
    CHECK(settings == expected.settings);

    ModStateSnapshot empty;
    const std::vector<byte> empty_bytes = EncodeModState(empty);
    REQUIRE(DecodeModState(SpanOf(empty_bytes), decoded));
    CHECK(decoded == empty);
}

TEST_CASE("mod_profile: embedded zero bytes, empty payloads, and high values") {
    ModStateSnapshot state;
    const Str nul_mod("mod\0pack", 8);
    const Str nul_option("opt\0ion", 7);
    const std::vector<byte> nul_blob = BlobOf({0x00, 0x41, 0x00, 0x00, 0xFF, 0x00});
    const std::vector<byte> empty_blob;
    state.saves.Set(nul_mod, SpanOf(nul_blob));
    SetBlob(state.saves, "empty_payload", empty_blob);
    state.settings.push_back(ModSetting{nul_mod, nul_option, std::numeric_limits<i32>::min()});
    state.settings.push_back(ModSetting{"high_pack", "max", std::numeric_limits<i32>::max()});
    state.settings.push_back(ModSetting{"high_pack", "min", std::numeric_limits<i32>::min()});
    state.settings.push_back(ModSetting{"high_pack", "negative_one", -1});
    state.settings.push_back(ModSetting{"high_pack", "zero", 0});
    state.settings.push_back(ModSetting{"", "", 123456789});

    const std::vector<byte> bytes = EncodeModState(state);
    ModStateSnapshot decoded;
    REQUIRE(DecodeModState(SpanOf(bytes), decoded));
    CHECK(decoded == Canonical(state));
    RequireBlob(decoded.saves, nul_mod, nul_blob);
    RequireBlob(decoded.saves, "empty_payload", empty_blob);
    CHECK(decoded.settings.size() == state.settings.size());
    CHECK(RequireSettingValue(decoded.settings, nul_mod, nul_option) == std::numeric_limits<i32>::min());
    CHECK(RequireSettingValue(decoded.settings, "high_pack", "max") == std::numeric_limits<i32>::max());
    CHECK(RequireSettingValue(decoded.settings, "high_pack", "min") == std::numeric_limits<i32>::min());
    CHECK(RequireSettingValue(decoded.settings, "high_pack", "negative_one") == -1);
    CHECK(RequireSettingValue(decoded.settings, "high_pack", "zero") == 0);
    CHECK(RequireSettingValue(decoded.settings, "", "") == 123456789);
}

TEST_CASE("mod_profile: reasonable host loads beyond narrow caps") {
    ModStateSnapshot state;
    std::vector<byte> large_blob(1u << 20, byte{0x00});
    for (usize i = 0; i < large_blob.size(); i += 4096u) {
        large_blob[i] = static_cast<byte>(static_cast<u8>((i / 4096u) & 0xFFu));
    }
    state.saves.Set("large_pack", SpanOf(large_blob));

    const Str long_id(70'000, 'x');
    state.settings.push_back(ModSetting{"large_pack", long_id, std::numeric_limits<i32>::max()});
    for (i32 i = 0; i < 4096; ++i) {
        state.settings.push_back(ModSetting{"bulk_pack", "opt_" + std::to_string(i), i * 1000});
    }

    const std::vector<byte> bytes = EncodeModState(state);
    ModStateSnapshot decoded;
    REQUIRE(DecodeModState(SpanOf(bytes), decoded));
    CHECK(decoded == Canonical(state));
    CHECK(decoded.settings.size() == 4097u);
}

TEST_CASE("mod_profile: rejects malformed input without partial changes") {
    const std::vector<byte> valid_blob = BlobOf({0x01, 0x00, 0x02});
    const std::vector<RawSection> valid_sections = {
        RawSection{kRawSectionSaves, SavePayload({{"pack", valid_blob}})},
        RawSection{kRawSectionSettings, SettingsPayload({{"pack", "option", -7}})},
    };
    const std::vector<byte> valid = BuildRawSnapshot(valid_sections);
    ModStateSnapshot decoded;
    REQUIRE(DecodeModState(SpanOf(valid), decoded));
    CHECK(decoded.settings.size() == 1u);

    for (usize cut = 0; cut < valid.size(); ++cut) {
        const ByteSpan prefix{valid.data(), cut};
        ExpectRejected(prefix);
    }

    std::vector<byte> trailing = valid;
    trailing.push_back(byte{0});
    ExpectRejected(SpanOf(trailing));

    std::vector<byte> bad_magic = valid;
    bad_magic[0] = byte{'X'};
    ExpectRejected(SpanOf(bad_magic));

    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, 0)));
    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, kModStateFormatVersion + 1u)));
    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, 0xFFFFFFFFu)));
    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, kModStateFormatVersion, 1u)));
    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, kModStateFormatVersion, 0u, 1u)));
    ExpectRejected(SpanOf(BuildRawSnapshot(valid_sections, kModStateFormatVersion, 0u, 3u)));

    const std::vector<RawSection> unknown_tag = {
        RawSection{kRawSectionSaves, SavePayload({{"pack", valid_blob}})},
        RawSection{99u, {}},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(unknown_tag)));

    const std::vector<RawSection> duplicate_section = {
        RawSection{kRawSectionSaves, SavePayload({{"pack", valid_blob}})},
        RawSection{kRawSectionSaves, SavePayload({{"other", valid_blob}})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(duplicate_section)));

    const std::vector<RawSection> duplicate_saves = {
        RawSection{kRawSectionSaves, SavePayload({{"pack", valid_blob}, {"pack", valid_blob}})},
        RawSection{kRawSectionSettings, SettingsPayload({})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(duplicate_saves)));

    const std::vector<RawSection> non_adjacent_duplicate_settings = {
        RawSection{kRawSectionSaves, SavePayload({})},
        RawSection{kRawSectionSettings, SettingsPayload({{"pack", "a", 1}, {"pack", "b", 2}, {"pack", "a", 1}})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(non_adjacent_duplicate_settings)));

    std::vector<byte> oversized_section_length;
    AppendU32(oversized_section_length, kModStateFormatMagic);
    AppendU32(oversized_section_length, kModStateFormatVersion);
    AppendU32(oversized_section_length, 1u);
    AppendU32(oversized_section_length, 0u);
    AppendU32(oversized_section_length, kRawSectionSaves);
    AppendU64(oversized_section_length, std::numeric_limits<u64>::max());
    ExpectRejected(SpanOf(oversized_section_length));

    std::vector<byte> huge_count;
    AppendU64(huge_count, std::numeric_limits<u64>::max());
    const std::vector<RawSection> huge_save_count = {
        RawSection{kRawSectionSaves, huge_count},
        RawSection{kRawSectionSettings, SettingsPayload({})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(huge_save_count)));

    std::vector<byte> huge_string;
    AppendU64(huge_string, 1u);
    AppendU64(huge_string, std::numeric_limits<u64>::max());
    const std::vector<RawSection> huge_save_string = {
        RawSection{kRawSectionSaves, huge_string},
        RawSection{kRawSectionSettings, SettingsPayload({})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(huge_save_string)));

    std::vector<byte> extra_section_byte = SavePayload({{"pack", valid_blob}});
    extra_section_byte.push_back(byte{0});
    const std::vector<RawSection> extra_payload = {
        RawSection{kRawSectionSaves, extra_section_byte},
        RawSection{kRawSectionSettings, SettingsPayload({})},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(extra_payload)));

    std::vector<byte> wrong_setting_count;
    AppendU64(wrong_setting_count, 1u);
    AppendLenString(wrong_setting_count, "pack");
    const std::vector<RawSection> truncated_setting = {
        RawSection{kRawSectionSaves, SavePayload({})},
        RawSection{kRawSectionSettings, wrong_setting_count},
    };
    ExpectRejected(SpanOf(BuildRawSnapshot(truncated_setting)));
}

TEST_CASE("mod_profile: duplicate settings rejected even if encoder input has duplicates") {
    ModStateSnapshot duplicate;
    duplicate.settings.push_back(ModSetting{"pack", "same", 1});
    duplicate.settings.push_back(ModSetting{"pack", "same", 2});

    const std::vector<byte> bytes = EncodeModState(duplicate);
    const ModStateSnapshot sentinel = SentinelState();
    ModStateSnapshot snapshot = sentinel;
    CHECK_FALSE(DecodeModState(SpanOf(bytes), snapshot));
    CHECK(snapshot == sentinel);
}

} // namespace mod_profile_test_section
