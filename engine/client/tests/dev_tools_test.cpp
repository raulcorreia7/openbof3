#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/log/log.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;
using namespace core;
using namespace sim;
using namespace core;
using namespace core::literals;

TEST_CASE("dev_tools: inspector tab cycling, frame ring stats, memory, entities, reload events") {
    DevInspector inspector;
    CHECK_FALSE(inspector.IsOpen());
    CHECK(inspector.Tab() == DevInspectorTab::Off);

    // Closed inspector adds zero quads/labels.
    RenderFrameOutput frame;
    DevInspectorSnapshot snap{};
    inspector.Draw(frame, snap, 1280u, 720u);
    CHECK(frame.quads.empty());
    CHECK(frame.labels.empty());

    // Record 130 samples (> 120 ring capacity) and verify rolling stats.
    for (u32 i = 1u; i <= 130u; ++i) {
        inspector.RecordFrame(static_cast<f64>(i), 1u, 10u, 20u, 3u, 1u);
    }
    const DevFrameStats fs = inspector.FrameStats();
    CHECK(fs.sample_count == DevInspector::kFrameHistoryCapacity);
    CHECK(fs.last_ms == doctest::Approx(130.0));
    CHECK(fs.fps == doctest::Approx(1000.0 / 130.0));
    CHECK(fs.min_ms == doctest::Approx(11.0));
    CHECK(fs.max_ms == doctest::Approx(130.0));
    CHECK(fs.p95_ms >= 120.0);
    CHECK(fs.quads == 10u);
    CHECK(fs.tris == 20u);

    // Reload event ring caps at 8 and reports newest first.
    for (u32 i = 0u; i < 10u; ++i) {
        inspector.RecordReloadEvent("shaders", (i % 2u) == 0u, "ev" + std::to_string(i));
    }
    const auto evs = inspector.ReloadEvents();
    REQUIRE(evs.size() == DevInspector::kReloadEventCapacity);
    CHECK(evs.front().sequence == 10u);
    CHECK(evs.front().detail == "ev9");
    CHECK_FALSE(evs.front().ok);
    CHECK(evs.back().sequence == 3u);

    // Entities + dynamic POD JSON preview.
    SimWorld world;
    struct DummyStats {
        i32 hp = 42;
    };
    SchemaDesc schema{};
    schema.type_id = "dummy_stats"_id;
    schema.name = "DummyStats";
    schema.size = sizeof(DummyStats);
    schema.align = alignof(DummyStats);
    schema.fields.push_back(FieldDesc{"hp", "hp"_id, 0u, sizeof(i32), FieldKind::I32});
    world.Reflection().RegisterSchema(schema);
    REQUIRE(world.DynamicStorage().RegisterComponent(schema));
    const entt::entity e = world.Registry().create();
    DummyStats init{77};
    void* ptr =
        world.DynamicStorage().emplace(schema.type_id, e, ByteSpan{reinterpret_cast<const byte*>(&init), sizeof(init)});
    REQUIRE(ptr != nullptr);

    snap.world = &world;
    snap.selected_entity = static_cast<u32>(entt::to_integral(e));
    CHECK(DevInspector::FormatEntitiesSummary(snap).contains("DummyStats"));
    CHECK(DevInspector::FormatEntityDetail(snap, snap.selected_entity).contains("77"));

    // Cycle every tab and confirm draw/reclaim leave frame untouched.
    for (u32 step = 0u; step < 5u; ++step) {
        inspector.CycleTab();
        REQUIRE(inspector.IsOpen());
        inspector.Draw(frame, snap, 1280u, 720u);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        for (const auto& q : frame.quads) CHECK(q.layer >= kDevInspectorLayerBase);
        for (const auto& l : frame.labels) CHECK(l.layer >= kDevInspectorLayerBase);
        inspector.Reclaim(frame);
        CHECK(frame.quads.empty());
        CHECK(frame.labels.empty());
    }
    inspector.CycleTab();
    CHECK(inspector.Tab() == DevInspectorTab::Off);
    CHECK(ParseDevInspectorTab("mem") == DevInspectorTab::Memory);
    CHECK(ParseDevInspectorTab("ecs") == DevInspectorTab::Entities);
    CHECK(ParseDevInspectorTab("bogus") == std::nullopt);
}

TEST_CASE("dev_tools: console log ring, sink detach, editing, history, commands, draw/reclaim") {
    {
        DevConsole console;
        console.AttachLogSink();
        CHECK(console.LogSinkAttached());
        LogEmit(LogChannel::Engine, LogLevel::Info, "hello_dev_console_ring");
        REQUIRE(console.LogCount() >= 1u);

        for (u32 i = 0u; i < 150u; ++i) {
            console.AppendLine("line_" + std::to_string(i), LogLevel::Info, "test");
        }
        CHECK(console.LogCount() == DevConsole::kMaxLogLines);
        console.SetLogFilterText("line_149");
        const auto filtered = console.SnapshotLogs();
        REQUIRE(filtered.size() == 1u);
        CHECK(filtered.front().message == "line_149");
        console.SetLogFilterText({});

        // UTF-8 backspace & backtick stripping.
        console.AppendText("`ab~é");
        CHECK(console.InputLine() == "abé");
        console.Backspace();
        CHECK(console.InputLine() == "ab");

        // Custom command + history navigation + autocomplete.
        u32 calls = 0u;
        console.RegisterCommand("ping", "Ping test", [&](StrView args) {
            ++calls;
            return Str{"pong:"} + Str(args);
        });
        CHECK(console.Autocomplete("pi") == "ping");
        console.SetInputLine("ping 123");
        CHECK(console.Submit() == "pong:123");
        CHECK(calls == 1u);
        console.HistoryPrev();
        CHECK(console.InputLine() == "ping 123");
        console.HistoryNext();
        CHECK(console.InputLine().empty());
        CHECK(console.Execute("help").contains("ping"));
        CHECK(console.Execute("clear") == "cleared");
        CHECK(console.LogCount() == 1u); // "cleared" itself logged

        // Draw/reclaim layer isolation.
        RenderFrameOutput frame;
        console.Draw(frame, 1280u, 720u);
        CHECK(frame.quads.empty());
        console.Toggle();
        REQUIRE(console.IsOpen());
        console.Draw(frame, 1280u, 720u);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        for (const auto& q : frame.quads) CHECK(q.layer >= kDevConsoleLayerBase);
        for (const auto& l : frame.labels) CHECK(l.layer >= kDevConsoleLayerBase);
        console.Reclaim(frame);
        CHECK(frame.quads.empty());
        CHECK(frame.labels.empty());
    }
    // Emitting after DevConsole destruction must not crash (sink detached cleanly).
    LogEmit(LogChannel::Engine, LogLevel::Info, "post_destroy_safe");
}

TEST_CASE("dev_tools: platform bindings reserve F11 and Grave outside summary_labels") {
    InputActionMap map;
    CHECK(InputKeyDevOverlay == (1u << 30u));
    CHECK(InputKeyDevConsole == (1u << 31u));
    CHECK(map.ActionName(InputKeyDevOverlay) == "dev_overlay");
    CHECK(map.ActionName(InputKeyDevConsole) == "dev_console");
    CHECK(map.ActionMaskForKey(68u) == InputKeyDevOverlay);
    CHECK(map.ActionMaskForKey(53u) == InputKeyDevConsole);
    for (const auto& [bit, label] : map.SummaryLabels()) {
        (void)label;
        CHECK(bit != InputKeyDevOverlay);
        CHECK(bit != InputKeyDevConsole);
    }
}

} // namespace
