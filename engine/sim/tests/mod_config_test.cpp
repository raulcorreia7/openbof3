#include <engine/core/bytes.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <tuple>
#include <vector>

namespace {

using namespace sim;
using namespace core;

usize RequireRow(const ModOptions& opts, StrView mod_id, StrView opt_id) {
    const auto rows = opts.Rows();
    for (usize i = 0; i < rows.size(); ++i)
        if (rows[i].mod_id == mod_id && rows[i].option.id == opt_id) return i;
    REQUIRE_MESSAGE(false, "missing option row");
    return rows.size();
}

void RequireSaves(LuauHost& host, StrView mod_id, StrView src) {
    auto r = host.EvalModChunk(mod_id, "saves_check", src);
    REQUIRE_MESSAGE(r.has_value(), (r ? "" : r.error().message.c_str()));
}

TEST_CASE("mod_options: defaults, duplicate ids, visibility, restores, edits, merge, and revision") {
    // 1. Per-mod duplicate ids, defaults, visibility cascades, actions, move.
    {
        SimRuntime w;
        LuauHost host{w};
        const Str src = R"luau(
            ui.toggle { id = "enabled", label = "E", default = true, on_change = function(v) saves.set("enabled", tostring(v)) end }
            ui.toggle { id = "note", label = "N", visible_when = "enabled", equals = 0 }
            ui.submenu { id = "page", label = "P", visible_when = "enabled" }
            ui.section { id = "sec", label = "S", parent = "page" }
            ui.choice { id = "color", label = "C", choices = { "A", "B" }, default = 2, parent = "sec" }
            ui.int { id = "count", label = "Cnt", min = -5, max = 10, step = 3, default = 4 }
            ui.slider { id = "scale", label = "Sc", min = 0, max = 10, step = 2, default = 4 }
            ui.action { id = "ping", label = "Pg", on_press = function() saves.set("pinged", "yes") return "pong" end }
        )luau";
        REQUIRE(
            (host.EvalModChunk("alpha", "ui", src).has_value() && host.EvalModChunk("beta", "ui", src).has_value()));
        auto built = ModOptions::Build(host, std::vector<Str>{"alpha", "beta"});
        REQUIRE(built.has_value());
        ModOptions opts = std::move(*built);
        REQUIRE(opts.Rows().size() == 16u);

        const usize ae = RequireRow(opts, "alpha", "enabled");
        const usize an = RequireRow(opts, "alpha", "note");
        const usize ap = RequireRow(opts, "alpha", "page");
        const usize as = RequireRow(opts, "alpha", "sec");
        const usize ac = RequireRow(opts, "alpha", "color");
        const usize apg = RequireRow(opts, "alpha", "ping");
        const usize bp = RequireRow(opts, "beta", "page");
        CHECK((opts.Rows()[ae].value == 1 && opts.Rows()[ac].value == 2 && opts.Visible(ap) && !opts.Visible(an)));
        RequireSaves(host, "alpha", "assert(saves.get('enabled') == 'true' and saves.get('pinged') == nil)");

        REQUIRE(opts.Change(ae, 0).has_value());
        CHECK((opts.Visible(an) && !opts.Visible(ap) && !opts.Visible(as) && !opts.Visible(ac) && opts.Visible(bp)));
        RequireSaves(host, "alpha", "assert(saves.get('enabled') == 'false')");
        RequireSaves(host, "beta", "assert(saves.get('enabled') == 'true')");
        REQUIRE(opts.Change(ae, 1).has_value());
        CHECK((opts.Visible(ap) && !opts.Visible(an)));
        CHECK(opts.Change(apg, 0).value() == "pong");
        RequireSaves(host, "alpha", "assert(saves.get('pinged') == 'yes')");
        RequireSaves(host, "beta", "assert(saves.get('pinged') == nil)");
        ModOptions moved = std::move(opts);
        CHECK((moved.Rows().size() == 16u && moved.Visible(ap)));
    }

    // 2. Restores, invalid edits, callback failures, revision tracking.
    {
        SimRuntime w;
        LuauHost host{w};
        REQUIRE(host.EvalModChunk("g", "ui", R"luau(
            ui.toggle { id = "flag", label = "F", default = false, on_change = function(v) saves.set("flag", tostring(v)) end }
            ui.toggle { id = "note", label = "N", visible_when = "flag", equals = 1 }
            ui.int { id = "count", label = "C", min = 0, max = 12, step = 3, default = 0, on_change = function(v) saves.set("count", tostring(v)) end }
            ui.int { id = "vol", label = "V", min = 0, max = 10, step = 1, default = 1 }
            ui.choice { id = "col", label = "Cl", choices = { "A", "B", "C" }, default = 1 }
            ui.slider { id = "sc", label = "S", min = 0, max = 10, step = 2, default = 2 }
            ui.toggle { id = "grd", label = "G", default = false, on_change = function(v) if v then error("rejected") end saves.set("grd", "off") end }
            ui.submenu { id = "page", label = "P" }
            ui.action { id = "fail", label = "Fl", on_press = function() error("action failed") end }
            ui.action { id = "ok", label = "Ok", on_press = function() return "done" end }
        )luau")
                    .has_value());

        const std::vector<ModSetting> restored{{"g", "flag", 1},    {"g", "count", 6}, {"g", "col", 3},
                                               {"g", "sc", 5},      {"g", "vol", 99},  {"g", "missing", 7},
                                               {"ghost", "flag", 0}};
        auto built = ModOptions::Build(host, std::vector<Str>{"g"}, restored);
        REQUIRE(built.has_value());
        ModOptions opts = std::move(*built);
        const usize flag = RequireRow(opts, "g", "flag");
        const usize note = RequireRow(opts, "g", "note");
        const usize cnt = RequireRow(opts, "g", "count");
        const usize vol = RequireRow(opts, "g", "vol");
        const usize col = RequireRow(opts, "g", "col");
        const usize sc = RequireRow(opts, "g", "sc");
        const usize grd = RequireRow(opts, "g", "grd");
        const usize page = RequireRow(opts, "g", "page");
        const usize fail = RequireRow(opts, "g", "fail");
        const usize ok = RequireRow(opts, "g", "ok");
        CHECK((opts.Rows()[flag].value == 1 && opts.Rows()[cnt].value == 6 && opts.Rows()[col].value == 3 &&
               opts.Rows()[sc].value == 2 && opts.Rows()[vol].value == 1 && opts.Visible(note)));

        const auto rev0 = opts.Revision();
        for (const auto& [idx, val] : std::array<std::pair<usize, i32>, 9>{{{flag, 2},
                                                                            {cnt, 5},
                                                                            {cnt, 13},
                                                                            {col, 0},
                                                                            {col, 4},
                                                                            {sc, 3},
                                                                            {page, 0},
                                                                            {opts.Rows().size(), 0},
                                                                            {grd, 1}}}) {
            CHECK_FALSE(opts.Change(idx, val).has_value());
        }
        CHECK(opts.Revision() == rev0);
        REQUIRE((opts.Change(flag, 0).has_value() && opts.Change(flag, 0).has_value() && opts.Revision() == rev0 + 1));
        REQUIRE((opts.Change(cnt, 9).has_value() && opts.Revision() == rev0 + 2));
        CHECK((opts.Change(ok, 0).value() == "done" && opts.Revision() == rev0 + 2));
        CHECK(opts.Change(fail, 0).error().message.contains("action failed"));
    }

    // 3. Build validation failures & MergeSettings.
    for (const auto& [src, expect_err] : std::array<std::pair<StrView, StrView>, 3>{
             {{"ui.toggle { id = 'bad', label = 'B', on_change = function() error('boom') end }", "boom"},
              {"ui.int { id = 'x', label = 'X', min = 0, max = 10, step = 3, default = 1 }", "step"},
              {"ui.toggle { id = 's', label = 'S' } ui.section { id = 'c', label = 'C', visible_when = 's', equals = 7 "
               "}",
               "equals"}}}) {
        SimRuntime w;
        LuauHost host{w};
        REQUIRE(host.EvalModChunk("m", "ui", src).has_value());
        const auto b = ModOptions::Build(host, std::vector<Str>{"m"});
        CHECK((!b.has_value() && b.error().message.contains(expect_err)));
    }
    {
        SimRuntime w;
        LuauHost host{w};
        CHECK(ModOptions::Build(host, std::vector<Str>{"dup", "dup"}).error().message.contains("Duplicate pack"));

        REQUIRE(host.EvalModChunk("merge", "ui", R"luau(
            ui.toggle { id = "flag", label = "F", default = true }
            ui.int { id = "count", label = "C", min = 0, max = 10, step = 1, default = 3 }
            ui.section { id = "page", label = "P" }
            ui.action { id = "run", label = "R", on_press = function() end }
        )luau")
                    .has_value());
        ModOptions opts = std::move(*ModOptions::Build(host, std::vector<Str>{"merge"}));
        std::vector<ModSetting> st{{"other", "keep", 5},
                                   {"merge", "unrel", 8},
                                   {"merge", "flag", 0},
                                   {"tail", "z", -1},
                                   {"merge", "unrel", 9}};
        opts.MergeSettings(st);
        CHECK(st == std::vector<ModSetting>{{"other", "keep", 5},
                                            {"merge", "unrel", 9},
                                            {"merge", "flag", 1},
                                            {"tail", "z", -1},
                                            {"merge", "count", 3}});
        REQUIRE(opts.Change(RequireRow(opts, "merge", "count"), 7).has_value());
        std::vector<ModSetting> fresh{{"merge", "count", 1}, {"other", "keep", 5}};
        opts.MergeSettings(fresh);
        CHECK(fresh == std::vector<ModSetting>{{"merge", "count", 7}, {"other", "keep", 5}, {"merge", "flag", 1}});
    }
}

namespace mod_profile_helpers {

constexpr u32 kSecSaves = 1u, kSecSettings = 2u;
const byte kEmpty{0};
ByteSpan SpanOf(const std::vector<byte>& b) {
    return b.empty() ? ByteSpan{&kEmpty, 0} : ByteSpan{b.data(), b.size()};
}
std::vector<byte> BlobOf(std::initializer_list<u8> v) {
    std::vector<byte> out;
    for (u8 x : v) out.push_back(static_cast<byte>(x));
    return out;
}
ModStateSnapshot Canonical(ModStateSnapshot s) {
    std::ranges::sort(s.settings, [](const auto& a, const auto& b) {
        return std::tie(a.mod_id, a.id, a.value) < std::tie(b.mod_id, b.id, b.value);
    });
    return s;
}
void AppendLenStr(std::vector<byte>& out, StrView s) {
    core::AppendLe(out, static_cast<u64>(s.size()));
    const auto* p = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), p, p + s.size());
}
std::vector<byte> SavePayload(const std::vector<std::pair<Str, std::vector<byte>>>& recs) {
    std::vector<byte> out;
    core::AppendLe(out, static_cast<u64>(recs.size()));
    for (const auto& [m, b] : recs) {
        AppendLenStr(out, m);
        core::AppendLe(out, static_cast<u64>(b.size()));
        out.insert(out.end(), b.begin(), b.end());
    }
    return out;
}
std::vector<byte> SettingsPayload(const std::vector<ModSetting>& recs) {
    std::vector<byte> out;
    core::AppendLe(out, static_cast<u64>(recs.size()));
    for (const auto& s : recs) {
        AppendLenStr(out, s.mod_id);
        AppendLenStr(out, s.id);
        core::AppendLe(out, std::bit_cast<u32>(s.value));
    }
    return out;
}
std::vector<byte> BuildRaw(const std::vector<std::pair<u32, std::vector<byte>>>& secs, u32 ver = kModStateFormatVersion,
                           u32 res = 0u, u32 decl = 0u) {
    std::vector<byte> out;
    core::AppendLe(out, kModStateFormatMagic);
    core::AppendLe(out, ver);
    core::AppendLe(out, decl == 0u ? static_cast<u32>(secs.size()) : decl);
    core::AppendLe(out, res);
    for (const auto& [tag, pay] : secs) {
        core::AppendLe(out, tag);
        core::AppendLe(out, static_cast<u64>(pay.size()));
        out.insert(out.end(), pay.begin(), pay.end());
    }
    return out;
}
ModStateSnapshot Sentinel() {
    ModStateSnapshot s;
    s.saves.Set("kept", SpanOf(BlobOf({0x10, 0x20, 0x30})));
    s.settings.push_back({"kept", "opt", 42});
    return s;
}
void ExpectRejected(ByteSpan data) {
    const auto sent = Sentinel();
    ModStateSnapshot snap = sent;
    CHECK((!DecodeModState(data, snap) && snap == sent));
    ModSaveStore saves = sent.saves;
    auto settings = sent.settings;
    CHECK((!DecodeModState(data, saves, settings) && saves.blobs == sent.saves.blobs && settings == sent.settings));
}

} // namespace mod_profile_helpers

TEST_CASE("mod_profile: roundtrip, embedded NUL, large loads, and malformed/duplicate rejection") {
    using namespace mod_profile_helpers;
    ModStateSnapshot s1;
    ModStateSnapshot s2;
    const auto ab = BlobOf({0xAA, 0x00, 0x55});
    const auto bb = BlobOf({1, 2, 3, 4});
    s1.saves.Set("b", SpanOf(bb));
    s1.saves.Set("a", SpanOf(ab));
    s1.settings = {{"b", "vol", 7}, {"a", "diff", 3}, {"a", "auto", 1}};
    s2.saves.Set("a", SpanOf(ab));
    s2.saves.Set("b", SpanOf(bb));
    s2.settings = {{"a", "auto", 1}, {"b", "vol", 7}, {"a", "diff", 3}};

    const auto b1 = EncodeModState(s1);
    const auto b2 = EncodeModState(s2);
    REQUIRE((b1 == b2 && b1.size() > 4u && std::memcmp(b1.data(), "MODS", 4) == 0));
    ModStateSnapshot dec = Sentinel();
    REQUIRE((DecodeModState(SpanOf(b1), dec) && dec == Canonical(s1)));
    REQUIRE((DecodeModState(SpanOf(EncodeModState(ModStateSnapshot{})), dec) && dec == ModStateSnapshot{}));

    // Embedded NULs, empty blob, extreme i32, and large payloads (>1 MiB, 4096 settings, 70k id).
    ModStateSnapshot edge;
    const Str nul_m("mod\0pack", 8);
    const Str nul_o("opt\0ion", 7);
    edge.saves.Set(nul_m, SpanOf(BlobOf({0, 0x41, 0, 0xFF, 0})));
    edge.saves.Set("empty", SpanOf({}));
    std::vector<byte> big(1u << 20, byte{0});
    big[4096u] = byte{0x7Au};
    edge.saves.Set("big", SpanOf(big));
    edge.settings = {{nul_m, nul_o, std::numeric_limits<i32>::min()},
                     {"h", "max", std::numeric_limits<i32>::max()},
                     {"h", "neg", -1},
                     {"", "", 123456789},
                     {"big", Str(70'000, 'x'), 99}};
    for (i32 i = 0; i < 4096; ++i) edge.settings.push_back({"bulk", "o_" + std::to_string(i), i * 1000});
    REQUIRE((DecodeModState(SpanOf(EncodeModState(edge)), dec) && dec == Canonical(edge)));

    // Malformed & truncated inputs never partially mutate output.
    const auto vb = BlobOf({1, 0, 2});
    const std::vector<std::pair<u32, std::vector<byte>>> vsecs{{kSecSaves, SavePayload({{"p", vb}})},
                                                               {kSecSettings, SettingsPayload({{"p", "o", -7}})}};
    const auto valid = BuildRaw(vsecs);
    REQUIRE(DecodeModState(SpanOf(valid), dec));
    for (usize cut = 0; cut < valid.size(); ++cut) ExpectRejected({valid.data(), cut});

    auto trail = valid;
    trail.push_back(byte{0});
    ExpectRejected(SpanOf(trail));
    auto bmag = valid;
    bmag[0] = byte{'X'};
    ExpectRejected(SpanOf(bmag));
    ExpectRejected(SpanOf(BuildRaw(vsecs, 0u)));
    ExpectRejected(SpanOf(BuildRaw(vsecs, kModStateFormatVersion + 1u)));
    ExpectRejected(SpanOf(BuildRaw(vsecs, kModStateFormatVersion, 1u)));
    ExpectRejected(SpanOf(BuildRaw(vsecs, kModStateFormatVersion, 0u, 3u)));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, SavePayload({{"p", vb}})}, {99u, {}}})));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, SavePayload({{"p", vb}})}, {kSecSaves, SavePayload({{"q", vb}})}})));
    ExpectRejected(
        SpanOf(BuildRaw({{kSecSaves, SavePayload({{"p", vb}, {"p", vb}})}, {kSecSettings, SettingsPayload({})}})));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, SavePayload({})},
                                    {kSecSettings, SettingsPayload({{"p", "a", 1}, {"p", "b", 2}, {"p", "a", 1}})}})));

    std::vector<byte> ovr_len;
    core::AppendLe(ovr_len, kModStateFormatMagic);
    core::AppendLe(ovr_len, kModStateFormatVersion);
    core::AppendLe(ovr_len, 1u);
    core::AppendLe(ovr_len, 0u);
    core::AppendLe(ovr_len, kSecSaves);
    core::AppendLe(ovr_len, std::numeric_limits<u64>::max());
    ExpectRejected(SpanOf(ovr_len));

    std::vector<byte> huge_cnt;
    std::vector<byte> huge_str;
    std::vector<byte> extra = SavePayload({{"p", vb}});
    std::vector<byte> trunc_set;
    core::AppendLe(huge_cnt, std::numeric_limits<u64>::max());
    core::AppendLe(huge_str, u64{1});
    core::AppendLe(huge_str, std::numeric_limits<u64>::max());
    extra.push_back(byte{0});
    core::AppendLe(trunc_set, u64{1});
    AppendLenStr(trunc_set, "p");
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, huge_cnt}, {kSecSettings, SettingsPayload({})}})));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, huge_str}, {kSecSettings, SettingsPayload({})}})));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, extra}, {kSecSettings, SettingsPayload({})}})));
    ExpectRejected(SpanOf(BuildRaw({{kSecSaves, SavePayload({})}, {kSecSettings, trunc_set}})));

    ModStateSnapshot dup;
    dup.settings = {{"p", "same", 1}, {"p", "same", 2}};
    ExpectRejected(SpanOf(EncodeModState(dup)));
}

} // namespace
