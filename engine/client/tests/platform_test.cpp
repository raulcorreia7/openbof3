#include <engine/client/editor/platform.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>

#include <algorithm>
#include <chrono>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>

namespace {

using namespace client;
namespace fs = std::filesystem;

TEST_CASE("platform: frame schedule, RAM query, and module path resolution") {
    const FrameSchedule::Clock::time_point start;
    const auto dt = FrameSchedule::kInterval;
    FrameSchedule frames(start);
    CHECK((frames.Advance(start) == 1 && frames.Advance(start + dt / 2) == 0 &&
           frames.Advance(start + 3 * dt + dt / 2) == 3 && frames.Deadline() == start + 4 * dt &&
           frames.Advance(start + 500 * dt) == FrameSchedule::kCatchUpLimit && frames.Deadline() == start + 501 * dt &&
           frames.Advance(start + 501 * dt) == 1));

    FrameSchedule present(start, std::chrono::milliseconds{4});
    present.BeginPresentation(start);
    CHECK(present.SleepDuration(start + std::chrono::milliseconds{6}).count() == 0);
    present.BeginPresentation(start + std::chrono::milliseconds{6});
    CHECK(present.Deadline() == start + std::chrono::milliseconds{10});

    FrameSchedule pal(start, std::chrono::milliseconds{20});
    CHECK((pal.Advance(start + std::chrono::milliseconds{79}) == 4 &&
           pal.Deadline() == start + std::chrono::milliseconds{80} &&
           pal.SleepDuration(start + std::chrono::milliseconds{75}) == std::chrono::milliseconds{5} &&
           pal.SleepDuration(start + std::chrono::milliseconds{80}) == std::chrono::nanoseconds{0} &&
           pal.SleepDuration(start + std::chrono::milliseconds{95}) == std::chrono::nanoseconds{0}));
    CHECK(QuerySystemRamMb() > 0u);

    const auto program = fs::temp_directory_path() / "package" / "bin" / "player";
    const auto absolute = (program.parent_path() / "custom").string();
    CHECK((ResolveDefaultModulePath("", program.string()).empty() &&
           ResolveDefaultModulePath(absolute, program.string()) == absolute));
    auto base = program.parent_path();
    if (const Str dir = platform::os::ExecutableDir(); !dir.empty()) base = core::PathFromUtf8(dir);
    CHECK(fs::path{ResolveDefaultModulePath("sub/game", program.string())} ==
          (base / ".." / "lib" / "sub" / "game").lexically_normal());

    // UTF-8 preservation and embedded NUL rejection.
    constexpr StrView kUtf8 = "\xE6\xB8\xAC\xE8\xA9\xA6";
    const Str rel = "sub/game_" + Str{kUtf8};
    const Str res = ResolveDefaultModulePath(rel, core::PathToUtf8(program));
    REQUIRE_FALSE(res.empty());
    CHECK((StrView{res}.contains(kUtf8) &&
           core::PathFromUtf8(res) == (base / ".." / "lib" / core::PathFromUtf8(rel)).lexically_normal()));
    const Str abs_u = core::PathToUtf8(fs::temp_directory_path() / core::PathFromUtf8(rel));
    CHECK(ResolveDefaultModulePath(abs_u, core::PathToUtf8(program)) == abs_u);
    Str nul = rel;
    nul.push_back('\0');
    CHECK(ResolveDefaultModulePath(StrView{nul.data(), nul.size()}, core::PathToUtf8(program)).empty());
}

TEST_CASE("platform: shared defaults and exclusive modern and classic keyboard presets") {
    using namespace platform;
    constexpr std::pair<u32, u32> kShared[] = {
        {82u, InputKeyUp},
        {81u, InputKeyDown},
        {80u, InputKeyLeft},
        {79u, InputKeyRight},
        {40u, InputKeyConfirm},
        {44u, InputKeyConfirm},
        {29u, InputKeyConfirm},
        {42u, InputKeyCancel},
        {27u, InputKeyCancel},
        {225u, InputKeyDash},
        {229u, InputKeyDash},
        {12u, InputKeyPartyMenu},
        {6u, InputKeyPartyMenu},
        {9u, InputKeyAction},
        {25u, InputKeyAction},
        {20u, InputKeyPrevious},
        {75u, InputKeyPrevious},
        {78u, InputKeyNext},
        {30u, InputKeyLeftTrigger},
        {31u, InputKeyRightTrigger},
        {32u, InputKeyLeftStick},
        {33u, InputKeyRightStick},
        {23u, InputKeyMenu},
        {88u, InputKeyMenu},
        {16u, InputKeySelect},
        {49u, InputKeySelect},
        {15u, InputKeyLeader},
        {62u, InputKeySave},
        {66u, InputKeyLoad},
        {69u, InputKeyScreenshot},
        {kKeyCtrl | 63u, InputKeyReload},
        {kKeyCtrl | 64u, InputKeyReloadGame},
        {67u, InputKeyMods},
        {kKeyCtrl | 66u, InputKeyMods},
        {kKeyCtrl | 68u, InputKeyDevOverlay},
        {53u, InputKeyDevConsole},
        {kKeyCtrl | kKeyShift | 6u, InputKeyDevConsole},
    };
    constexpr std::pair<u32, Shortcut> kHost[] = {
        {41u, Shortcut::Back},
        {10u, Shortcut::Radial},
        {58u, Shortcut::Controls},
        {63u, Shortcut::Guide},
        {68u, Shortcut::Fullscreen},
        {kKeyAlt | 40u, Shortcut::Fullscreen},
        {kKeyAlt | 61u, Shortcut::Quit},
        {kKeyCtrl | 20u, Shortcut::Quit},
        {kKeyCtrl | 67u, Shortcut::Profiler},
        {kKeyCtrl | 69u, Shortcut::Editor},
        {kKeyAlt | 30u, Shortcut::Station1},
        {kKeyAlt | 38u, Shortcut::Station9},
    };
    CHECK(ShortcutForKey(InputActionMap::ScancodeFromName("Alt+Enter")) == Shortcut::Fullscreen);
    for (const auto profile : {InputProfile::Default, InputProfile::Classic}) {
        InputActionMap map;
        map.ResetDefaults(profile);
        const bool classic = profile == InputProfile::Classic;
        CHECK(map.ActionMaskForKey(26u) == (classic ? InputKeyNext : InputKeyUp));
        CHECK(map.ActionMaskForKey(22u) == (classic ? InputKeyAction : InputKeyDown));
        CHECK(map.ActionMaskForKey(4u) == (classic ? InputKeyPartyMenu : InputKeyLeft));
        CHECK(map.ActionMaskForKey(7u) == (classic ? InputKeyNone : InputKeyRight));
        CHECK(map.ActionMaskForKey(19u) == (classic ? InputKeyMenu : InputKeyPause));
        CHECK(map.ActionMaskForKey(InputActionMap::ScancodeFromName("Enter")) == InputKeyConfirm);
        CHECK(map.ActionMaskForKey(InputActionMap::ScancodeFromName("LShift")) == InputKeyDash);
        CHECK(map.ActionMaskForKey(InputActionMap::ScancodeFromName("NumpadEnter")) == InputKeyMenu);
        for (const auto& [sc, bit] : kShared) CHECK(map.ActionMaskForKey(sc) == bit);
        for (const auto& [sc, command] : kHost) CHECK(ShortcutForKey(sc) == command);
        InputActionMap restored;
        REQUIRE(restored.ApplyOverrides(map.SerializeToml()));
        for (const auto& [code, action] : map.KeyBindings()) {
            CHECK(std::ranges::count(map.KeyBindings(), code, &std::pair<u32, u32>::first) == 1);
            CHECK(ShortcutForKey(code) == Shortcut::None);
            CHECK(restored.ActionMaskForKey(code) == action);
        }
        for (const auto& [button, action] : map.GamepadBindings()) {
            CHECK(std::ranges::count(map.GamepadBindings(), button, &std::pair<u32, u32>::first) == 1);
            CHECK(restored.ActionMaskForGamepadButton(button) == action);
        }
    }
}

TEST_CASE("platform: printed labels follow the confirm button, camera and recovery chords stay separate") {
    using Button = platform::GamepadButton;
    using Label = platform::GamepadLabel;
    using Glyph = sim::InputActionGlyph;
    const auto mask = [](Button button) { return core::u64{1u} << static_cast<u32>(button); };
    InputActionMap map;
    const auto confirm = [&](Label label) {
        return sim::ResolveButtonGlyph(map.GlyphFamily(label), Glyph::Confirm).text;
    };
    CHECK(confirm(Label::A) == "A");
    CHECK(confirm(Label::B) == "B");
    CHECK(confirm(Label::Cross) == "X");
    map.SetSwapConfirmCancel(true);
    CHECK(confirm(Label::A) == "B");
    CHECK(confirm(Label::B) == "A");
    CHECK(confirm(Label::Cross) == "O");
    GamepadSampler sampler;
    platform::RawGamepadState pad{};
    pad.buttons_down_mask = mask(Button::East);
    pad.right_stick.x = -1.0f;
    pad.left_trigger = 0.25f;
    pad.right_trigger = 0.26f;
    const auto frame = sampler.Sample(pad, {}, map, 0.0);
    CHECK(frame.held == (InputKeyConfirm | InputKeyRightTrigger));
    CHECK(frame.look.x == -1.0f);
    pad = {};
    pad.buttons_down_mask = mask(Button::Start) | mask(Button::Back);
    const auto first = sampler.Sample(pad, {}, map, 0.25);
    CHECK(first.shortcut == Shortcut::Controls);
    CHECK(first.held == 0u);
    CHECK(sampler.Sample(pad, {}, map, 0.75).shortcut == Shortcut::HostMenu);
    CHECK(sampler.Sample(pad, {}, map, 1.0).shortcut == Shortcut::None);
    pad.buttons_down_mask = mask(Button::Start);
    CHECK(sampler.Sample(pad, {}, map, 0.0).held == 0u);
    pad.buttons_down_mask = mask(Button::LeftStick) | mask(Button::RightStick);
    CHECK(sampler.Sample(pad, {}, map, 0.0).shortcut == Shortcut::HostMenu);
    pad.buttons_down_mask = mask(Button::Back) | mask(Button::North);
    CHECK(sampler.Sample(pad, {}, map, 0.0).shortcut == Shortcut::Guide);
}

TEST_CASE("platform: rebinding replaces aliases and evicts any previous owner") {
    InputActionMap map;
    CHECK(((map.ActionMaskForKey(29u) & InputKeyConfirm) != 0u && (map.ActionMaskForKey(9u) & InputKeyAction) != 0u));

    REQUIRE(map.BindKey(InputKeyConfirm, 13u));
    CHECK(((map.ActionMaskForKey(13u) & InputKeyConfirm) != 0u && (map.ActionMaskForKey(29u) & InputKeyConfirm) == 0u));
    REQUIRE(map.BindKey(InputKeyAction, 13u));
    CHECK(((map.ActionMaskForKey(13u) & InputKeyAction) != 0u && (map.ActionMaskForKey(13u) & InputKeyConfirm) == 0u));

    REQUIRE(map.BindKey(InputKeyCancel, 49u)); // Backslash escaping in TOML.
    InputActionMap restored;
    REQUIRE(restored.ApplyOverrides(map.SerializeToml()));
    CHECK((restored.ActionMaskForKey(49u) == InputKeyCancel &&
           restored.ActionMaskForKey(13u) == map.ActionMaskForKey(13u)));
    CHECK_FALSE(restored.ApplyOverrides("[keyboard]\nconfirm = []\nconfirm = [\"Z\"]"));
    CHECK(restored.ActionMaskForKey(13u) == InputKeyAction);
    restored.ResetDefaults();
    CHECK((restored.ActionMaskForKey(29u) & InputKeyConfirm) != 0u);
}

TEST_CASE("platform: invalid controls reject both device changes atomically") {
    InputActionMap map;
    const auto original = map.SerializeToml();
    CHECK_FALSE(map.BindKey(InputKeyConfirm, InputActionMap::ScancodeFromName("Escape")));
    for (const auto* bad : {"Escape", "F6", "Ctrl+F10", "Key#512", "Key#4294967336", "Key#", "Key#40z"}) {
        const auto result = map.ApplyOverrides(Str{"[keyboard]\nconfirm = [\""} + bad + "\"]");
        REQUIRE_FALSE(result);
        CHECK(result.error().contains(bad));
    }
    CHECK_FALSE(map.ApplyOverrides("[keyboard]\nconfirm = [\"J\"]\ncancel = [\"J\"]"));
    CHECK_FALSE(
        map.ApplyOverrides("[keyboard]\nconfirm = [\"J\"]\n[gamepad]\nconfirm = [\"east\"]\ncancel = [\"east\"]"));
    CHECK(map.SerializeToml() == original);
}

TEST_CASE("platform: host controls stay isolated when loading partial overrides") {
    InputActionMap host;
    CHECK((InputKeyPause == (1u << 25u) && InputKeyFrameStep == (1u << 26u) && InputKeyFastForward == (1u << 27u) &&
           InputKeyScreenshot == (1u << 28u) && InputKeyMods == (1u << 29u)));
    CHECK((host.ActionName(InputKeyPause) == "pause" && host.ActionName(InputKeyFrameStep) == "frame_step" &&
           host.ActionName(InputKeyFastForward) == "fast_forward" &&
           host.ActionName(InputKeyScreenshot) == "screenshot" && host.ActionName(InputKeyMods) == "mods"));
    for (const auto& [bit, name] : host.SummaryLabels()) {
        CHECK(bit != InputKeyMods);
        CHECK_FALSE(name.empty());
    }
    REQUIRE(host.ApplyOverrides("[keyboard]\nconfirm = [\"Key#40\"]\n"));
    CHECK(((host.ActionMaskForKey(19u) & InputKeyPause) != 0u && host.ActionMaskForKey(62u) == InputKeySave &&
           host.ActionMaskForKey(67u) == InputKeyMods));
    REQUIRE(host.ApplyOverrides(
        "[keyboard]\npause = [\"Key#70\"]\nframe_step = []\nfast_forward = [\"Key#71\"]\nscreenshot = [\"Key#72\"]\n"));
    CHECK((host.ActionMaskForKey(70u) == InputKeyPause && host.ActionMaskForKey(71u) == InputKeyFastForward &&
           host.ActionMaskForKey(72u) == InputKeyScreenshot && host.ActionMaskForKey(19u) == InputKeyNone &&
           host.ActionMaskForKey(55u) == InputKeyNone));
    REQUIRE(host.BindKey(InputKeyPause, 73u));
    CHECK((host.ActionMaskForKey(73u) == InputKeyPause && host.ActionMaskForKey(70u) == InputKeyNone));
}

TEST_CASE("platform: file watchers classify, debounce, track multi-roots, and handle UTF-8/NUL") {
    CHECK((io::ClassifyWatchedPath("scripts/control.luau") == io::WatchAssetKind::Script &&
           io::ClassifyWatchedPath("textures/hero.png") == io::WatchAssetKind::Texture &&
           io::ClassifyWatchedPath("locales/en.toml") == io::WatchAssetKind::Locale &&
           io::ClassifyWatchedPath("data/items.toml") == io::WatchAssetKind::Data));

    // Single root create/modify/remove + debounce.
    {
        fixtures::TemporaryDirectory tmp;
        const fs::path root = tmp.Path();
        fixtures::WriteTextFile(root / "scripts/control.luau", "return 1\n");
        fixtures::WriteTextFile(root / "locales/en.toml", "hello = \"world\"\n");

        auto w = MakePollingFileWatcher(0u);
        REQUIRE(w->WatchDirectory(root.string()));
        CHECK(w->PollChanges().empty());

        fixtures::WriteTextFile(root / "scripts/control.luau", "return 2 -- edited\n");
        fixtures::WriteTextFile(root / "hero.png", "PNGDATA");
        const auto ch = w->PollChanges();
        REQUIRE(ch.size() == 2u);
        bool saw_script = false;
        bool saw_tex = false;
        for (const auto& ev : ch) {
            saw_script |= (ev.path == "scripts/control.luau" && ev.kind == io::WatchAssetKind::Script && !ev.removed);
            saw_tex |= (ev.path == "hero.png" && ev.kind == io::WatchAssetKind::Texture && !ev.removed);
        }
        CHECK((saw_script && saw_tex));

        fs::remove(root / "locales/en.toml");
        const auto rem = w->PollChanges();
        REQUIRE(rem.size() == 1u);
        CHECK((rem[0].path == "locales/en.toml" && rem[0].kind == io::WatchAssetKind::Locale && rem[0].removed));

        auto debounced = MakePollingFileWatcher(60'000u);
        REQUIRE(debounced->WatchDirectory(root.string()));
        fixtures::WriteTextFile(root / "debounced.luau", "return 3\n");
        CHECK(debounced->PollChanges().empty());
        debounced->Stop();
        w->Stop();
    }

    // Multi-root full-path PollFileWatcher + relative factory isolation.
    {
        fixtures::TemporaryDirectory tmp;
        const fs::path a = tmp.Path() / "a";
        const fs::path b = tmp.Path() / "b";
        fixtures::WriteTextFile(a / "scripts/shared.luau", "return 1\n");
        fixtures::WriteTextFile(b / "scripts/shared.luau", "return 1\n");

        PollFileWatcher full;
        REQUIRE((full.WatchDirectory(a.string()) && full.WatchDirectory(b.string()) && full.PollChanges().empty()));
        const Str pa = (a / "scripts/shared.luau").string();
        const Str pb = (b / "scripts/shared.luau").string();

        fixtures::WriteTextFile(b / "scripts/shared.luau", "return 22\n");
        const auto single = full.PollChanges();
        REQUIRE((single.size() == 1u && single[0].path == pb && single[0].kind == io::WatchAssetKind::Script));

        fixtures::WriteTextFile(a / "scripts/shared.luau", "return 333\n");
        fixtures::WriteTextFile(b / "scripts/shared.luau", "return 4444\n");
        const auto both = full.PollChanges();
        REQUIRE((both.size() == 2u && both[0].path == std::min(pa, pb) && both[1].path == std::max(pa, pb)));

        fs::remove(b / "scripts/shared.luau");
        const auto rem = full.PollChanges();
        REQUIRE((rem.size() == 1u && rem[0].path == pb && rem[0].removed));

        full.Stop();
        fixtures::WriteTextFile(a / "scripts/shared.luau", "return 55555\n");
        CHECK(full.PollChanges().empty());

        fixtures::WriteTextFile(b / "scripts/shared.luau", "return 55555\n");
        auto rel = MakePollingFileWatcher(0u);
        REQUIRE((rel->WatchDirectory(a.string()) && rel->WatchDirectory(b.string()) && rel->PollChanges().empty()));
        fixtures::WriteTextFile(b / "scripts/shared.luau", "return 666666\n");
        const auto rch = rel->PollChanges();
        REQUIRE((rch.size() == 1u && rch[0].path == "scripts/shared.luau"));
        rel->Stop();
    }

    // UTF-8 paths + embedded NUL root rejection.
    {
        fixtures::TemporaryDirectory tmp;
        constexpr StrView kUtf8 = "\xE6\xB8\xAC\xE8\xA9\xA6";
        const fs::path root = tmp.Path() / core::PathFromUtf8("utf8_" + Str{kUtf8});
        const Str s_rel = "scripts/control_" + Str{kUtf8} + ".luau";
        const Str n_rel = "note_" + Str{kUtf8} + ".toml";
        const fs::path script = root / core::PathFromUtf8(s_rel);
        const fs::path note = root / core::PathFromUtf8(n_rel);
        fixtures::WriteTextFile(script, "return 1\n");

        auto w = MakePollingFileWatcher(0u);
        constexpr char kBad[] = "bad\0root";
        CHECK_FALSE(w->WatchDirectory(StrView{kBad, sizeof(kBad) - 1}));
        REQUIRE((w->WatchDirectory(core::PathToUtf8(root)) && w->PollChanges().empty()));

        fixtures::WriteTextFile(script, "return 22\n");
        fixtures::WriteTextFile(note, "value = 1\n");
        const auto ch = w->PollChanges();
        REQUIRE(ch.size() == 2u);
        bool saw_s = false;
        bool saw_n = false;
        for (const auto& ev : ch) {
            saw_s |= (ev.path == s_rel && ev.kind == io::WatchAssetKind::Script && !ev.removed);
            saw_n |= (ev.path == n_rel && ev.kind == io::WatchAssetKind::Data && !ev.removed);
        }
        CHECK((saw_s && saw_n));
        w->Stop();

        PollFileWatcher full;
        REQUIRE(full.WatchDirectory(core::PathToUtf8(root)));
        fixtures::WriteTextFile(script, "return 333\n");
        const auto touched = full.PollChanges();
        REQUIRE((touched.size() == 1u && touched[0].path == core::PathToUtf8(script) &&
                 StrView{touched[0].path}.contains(kUtf8) && !touched[0].removed));
        full.Stop();
    }
}

} // namespace
