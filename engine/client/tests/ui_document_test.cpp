#include <engine/client/ui_document.hpp>
#include <engine/core/arena.hpp>

#include <doctest/doctest.h>

namespace {

using namespace engine::client;

TEST_CASE("ui_document_test: data_store_reactivity_interpolation_and_conditions") {
    UiDataStore store;
    usize key_hits = 0u;
    usize wildcard_hits = 0u;
    const auto h_hp = store.subscribe("player.hp", [&key_hits](StrView, const UiDataValue&) { ++key_hits; });
    const auto h_all = store.subscribe("", [&wildcard_hits](StrView, const UiDataValue&) { ++wildcard_hits; });
    CHECK(h_hp.is_valid());
    CHECK(h_all.is_valid());

    CHECK(store.set("player.hp", i64{75}));
    CHECK(!store.set("player.hp", i64{75})); // No-op does not bump revision or notify.
    CHECK(store.revision() == 1u);
    CHECK(key_hits == 1u);
    CHECK(wildcard_hits == 1u);

    CHECK(store.set("player.name", Str{"Hero"}));
    CHECK(store.set("player.alive", true));
    CHECK(store.set("player.ratio", 0.75));
    CHECK(store.get_int("player.hp") == 75);
    CHECK(store.get_string("player.name") == "Hero");
    CHECK(store.get_bool("player.alive") == true);
    CHECK(store.get_float("player.ratio").value() == doctest::Approx(0.75));

    CHECK(store.unsubscribe(h_hp));
    CHECK(store.set("player.hp", i64{50}));
    CHECK(key_hits == 1u);
    CHECK(wildcard_hits == 5u);

    CHECK(store.interpolate("${player.name}: ${player.hp}/${missing|100} $${raw}") == "Hero: 50/100 ${raw}");

    CHECK(store.evaluate_condition("player.alive"));
    CHECK(!store.evaluate_condition("!player.alive"));
    CHECK(store.evaluate_condition("player.hp >= 50 && player.name == \"Hero\""));
    CHECK(store.evaluate_condition("player.hp < 10 || player.ratio > 0.5"));
    CHECK(!store.evaluate_condition("player.hp < 10 && player.alive"));
}

TEST_CASE("ui_document_test: view_state_fsm_enforces_valid_transitions") {
    UiViewFsm fsm;
    CHECK(fsm.state() == UiViewState::Hidden);
    CHECK(!fsm.is_rendered());
    CHECK(!fsm.is_interactive());

    CHECK(!fsm.transition_to(UiViewState::Focused)); // Invalid directly from Hidden.
    CHECK(fsm.transition_to(UiViewState::Entering));
    CHECK(fsm.is_rendered());
    CHECK(!fsm.is_interactive());

    CHECK(fsm.transition_to(UiViewState::Visible));
    CHECK(fsm.is_interactive());
    CHECK(fsm.transition_to(UiViewState::Focused));
    CHECK(fsm.transition_to(UiViewState::Disabled));
    CHECK(!fsm.is_interactive());
    CHECK(!fsm.transition_to(UiViewState::Focused)); // Must return to Visible first.
    CHECK(fsm.transition_to(UiViewState::Exiting));
    CHECK(!fsm.transition_to(UiViewState::Visible)); // Cannot jump out of Exiting.
    CHECK(fsm.transition_to(UiViewState::Hidden));
    CHECK(!fsm.is_rendered());
    CHECK(fsm.transition_count() == 6u);
}

TEST_CASE("ui_document_test: schema1_toml_loader_and_draw_list_integration") {
    CHECK(!parse_ui_document_toml("[root]\nid = \"x\"\n").has_value());
    CHECK(!parse_ui_document_toml("schema = 2\n[root]\nid = \"x\"\n").has_value());
    CHECK(!parse_ui_document_toml("schema = 1\n[root]\nid = \"x\"\ncolor = \"nope\"\n").has_value());

    constexpr StrView kToml = R"(
schema = 1

[root]
id = "hud"
kind = "container"
direction = "column"
padding = 8.0
gap = 8.0

[[root.children]]
id = "bg"
kind = "panel"
height = 48.0
color = "#102030CC"

[[root.children]]
id = "banner"
kind = "sprite"
height = 40.0
sprite = "banner_frame"
visible_if = "show_banner"

[[root.children]]
id = "hidden_panel"
kind = "panel"
height = 32.0
visible_if = "show_secret"

[[root.children]]
id = "notes"
kind = "markdown"
flex_grow = 1.0
text = "# ${title}\n\n```txt\ncode\n```"
)";

    const auto doc = parse_ui_document_toml(kToml);
    REQUIRE(doc.has_value());
    CHECK(doc->schema == 1);

    UiDataStore store;
    store.set("show_banner", true);
    store.set("show_secret", false);
    store.set("title", Str{"Status"});

    UiTextureBank bank;
    const auto sprite_h =
        bank.register_slot("banner_frame", 9u, 32u, 32u, UiUvRect{}, UiNineSliceBorders{4.0f, 4.0f, 4.0f, 4.0f});
    REQUIRE(sprite_h.has_value());

    const UiResolvedTree tree = build_ui_tree(*doc, store, 640.0f, 360.0f);
    CHECK(tree.elements.size() == 4u); // hud, bg, banner, notes (hidden_panel filtered out)
    CHECK(tree.elements[3].text.find("# Status") != Str::npos);
    CHECK(tree.layout_root.computed.w == doctest::Approx(640.0f));
    CHECK(tree.layout_root.computed.h == doctest::Approx(360.0f));

    engine::core::VirtualArena arena(engine::core::VirtualArenaConfig{.reserve_bytes = usize{64} * 1024u});
    ArenaUiDrawList draw_list(arena);
    UiMarkdownLayoutCache md_cache;
    const usize emitted = emit_ui_tree_quads(draw_list, tree, bank, md_cache, 5u);
    CHECK(emitted >= 11u); // 1 panel + 9-slice sprite + >=1 markdown code-block quad
    CHECK(draw_list.count() == emitted);
    CHECK(md_cache.rebuild_count() == 1u);
}

} // namespace
