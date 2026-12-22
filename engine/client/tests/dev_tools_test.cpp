#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/log.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/world.hpp>

#include <doctest/doctest.h>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;
using namespace engine::core::literals;

TEST_CASE("dev_tools: inspector tab cycling, frame ring stats, memory, entities, reload events") {
    DevInspector inspector;
    CHECK_FALSE(inspector.is_open());
    CHECK(inspector.tab() == DevInspectorTab::Off);

    // Closed inspector adds zero quads/labels.
    RenderFrameOutput frame;
    DevInspectorSnapshot snap{};
    inspector.draw(frame, snap, 1280u, 720u);
    CHECK(frame.quads.empty());
    CHECK(frame.labels.empty());

    // Record 130 samples (> 120 ring capacity) and verify rolling stats.
    for (u32 i = 1u; i <= 130u; ++i) {
        inspector.record_frame(static_cast<f64>(i), 1u, 10u, 20u, 3u, 1u);
    }
    const DevFrameStats fs = inspector.frame_stats();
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
        inspector.record_reload_event("shaders", (i % 2u) == 0u, "ev" + std::to_string(i));
    }
    const auto evs = inspector.reload_events();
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
    world.reflection().register_schema(schema);
    REQUIRE(world.dynamic_storage().register_component(schema));
    const entt::entity e = world.registry().create();
    DummyStats init{77};
    void* ptr = world.dynamic_storage().emplace(schema.type_id, e,
                                                ByteSpan{reinterpret_cast<const byte*>(&init), sizeof(init)});
    REQUIRE(ptr != nullptr);

    snap.world = &world;
    snap.selected_entity = static_cast<u32>(entt::to_integral(e));
    CHECK(DevInspector::format_entities_summary(snap).contains("DummyStats"));
    CHECK(DevInspector::format_entity_detail(snap, snap.selected_entity).contains("77"));

    // Cycle every tab and confirm draw/reclaim leave frame untouched.
    for (u32 step = 0u; step < 5u; ++step) {
        inspector.cycle_tab();
        REQUIRE(inspector.is_open());
        inspector.draw(frame, snap, 1280u, 720u);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        for (const auto& q : frame.quads) CHECK(q.layer >= kDevInspectorLayerBase);
        for (const auto& l : frame.labels) CHECK(l.layer >= kDevInspectorLayerBase);
        inspector.reclaim(frame);
        CHECK(frame.quads.empty());
        CHECK(frame.labels.empty());
    }
    inspector.cycle_tab();
    CHECK(inspector.tab() == DevInspectorTab::Off);
    CHECK(parse_dev_inspector_tab("mem") == DevInspectorTab::Memory);
    CHECK(parse_dev_inspector_tab("ecs") == DevInspectorTab::Entities);
    CHECK(parse_dev_inspector_tab("bogus") == std::nullopt);
}

TEST_CASE("dev_tools: console log ring, sink detach, editing, history, commands, draw/reclaim") {
    {
        DevConsole console;
        console.attach_log_sink();
        CHECK(console.log_sink_attached());
        log_emit(LogChannel::Engine, LogLevel::Info, "hello_dev_console_ring");
        REQUIRE(console.log_count() >= 1u);

        for (u32 i = 0u; i < 150u; ++i) {
            console.append_line("line_" + std::to_string(i), LogLevel::Info, "test");
        }
        CHECK(console.log_count() == DevConsole::kMaxLogLines);
        console.set_log_filter_text("line_149");
        const auto filtered = console.snapshot_logs();
        REQUIRE(filtered.size() == 1u);
        CHECK(filtered.front().message == "line_149");
        console.set_log_filter_text({});

        // UTF-8 backspace & backtick stripping.
        console.append_text("`ab~é");
        CHECK(console.input_line() == "abé");
        console.backspace();
        CHECK(console.input_line() == "ab");

        // Custom command + history navigation + autocomplete.
        u32 calls = 0u;
        console.register_command("ping", "Ping test", [&](StrView args) {
            ++calls;
            return Str{"pong:"} + Str(args);
        });
        CHECK(console.autocomplete("pi") == "ping");
        console.set_input_line("ping 123");
        CHECK(console.submit() == "pong:123");
        CHECK(calls == 1u);
        console.history_prev();
        CHECK(console.input_line() == "ping 123");
        console.history_next();
        CHECK(console.input_line().empty());
        CHECK(console.execute("help").contains("ping"));
        CHECK(console.execute("clear") == "cleared");
        CHECK(console.log_count() == 1u); // "cleared" itself logged

        // Draw/reclaim layer isolation.
        RenderFrameOutput frame;
        console.draw(frame, 1280u, 720u);
        CHECK(frame.quads.empty());
        console.toggle();
        REQUIRE(console.is_open());
        console.draw(frame, 1280u, 720u);
        CHECK_FALSE(frame.quads.empty());
        CHECK_FALSE(frame.labels.empty());
        for (const auto& q : frame.quads) CHECK(q.layer >= kDevConsoleLayerBase);
        for (const auto& l : frame.labels) CHECK(l.layer >= kDevConsoleLayerBase);
        console.reclaim(frame);
        CHECK(frame.quads.empty());
        CHECK(frame.labels.empty());
    }
    // Emitting after DevConsole destruction must not crash (sink detached cleanly).
    log_emit(LogChannel::Engine, LogLevel::Info, "post_destroy_safe");
}

TEST_CASE("dev_tools: platform bindings reserve F11 and Grave outside summary_labels") {
    InputActionMap map;
    CHECK(InputKeyDevOverlay == (1u << 30u));
    CHECK(InputKeyDevConsole == (1u << 31u));
    CHECK(map.action_name(InputKeyDevOverlay) == "dev_overlay");
    CHECK(map.action_name(InputKeyDevConsole) == "dev_console");
    CHECK(map.action_mask_for_key(68u) == InputKeyDevOverlay);
    CHECK(map.action_mask_for_key(53u) == InputKeyDevConsole);
    for (const auto& [bit, label] : map.summary_labels()) {
        (void)label;
        CHECK(bit != InputKeyDevOverlay);
        CHECK(bit != InputKeyDevConsole);
    }
}

} // namespace
