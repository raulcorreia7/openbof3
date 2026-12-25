#include <engine/client/ui_document.hpp>
#include <engine/core/memory/arena.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;

TEST_CASE("ui_document_test: data_store_reactivity_interpolation_and_conditions") {
    UIDataStore store;
    usize key_hits = 0u;
    usize wildcard_hits = 0u;
    const auto h_hp = store.Subscribe("player.hp", [&key_hits](StrView, const UIDataValue&) { ++key_hits; });
    const auto h_all = store.Subscribe("", [&wildcard_hits](StrView, const UIDataValue&) { ++wildcard_hits; });
    CHECK(h_hp.IsValid());
    CHECK(h_all.IsValid());

    CHECK(store.Set("player.hp", i64{75}));
    CHECK(!store.Set("player.hp", i64{75})); // No-op does not bump revision or notify.
    CHECK(store.Revision() == 1u);
    CHECK(key_hits == 1u);
    CHECK(wildcard_hits == 1u);

    CHECK(store.Set("player.name", Str{"Hero"}));
    CHECK(store.Set("player.alive", true));
    CHECK(store.Set("player.ratio", 0.75));
    CHECK(store.GetInt("player.hp") == 75);
    CHECK(store.GetString("player.name") == "Hero");
    CHECK(store.GetBool("player.alive") == true);
    CHECK(store.GetFloat("player.ratio").value() == doctest::Approx(0.75));

    CHECK(store.Unsubscribe(h_hp));
    CHECK(store.Set("player.hp", i64{50}));
    CHECK(key_hits == 1u);
    CHECK(wildcard_hits == 5u);

    CHECK(store.Interpolate("${player.name}: ${player.hp}/${missing|100} $${raw}") == "Hero: 50/100 ${raw}");

    CHECK(store.EvaluateCondition("player.alive"));
    CHECK(!store.EvaluateCondition("!player.alive"));
    CHECK(store.EvaluateCondition("player.hp >= 50 && player.name == \"Hero\""));
    CHECK(store.EvaluateCondition("player.hp < 10 || player.ratio > 0.5"));
    CHECK(!store.EvaluateCondition("player.hp < 10 && player.alive"));
}

TEST_CASE("ui_document_test: view_state_fsm_enforces_valid_transitions") {
    UIViewFSM fsm;
    CHECK(fsm.State() == UIViewState::Hidden);
    CHECK(!fsm.IsRendered());
    CHECK(!fsm.IsInteractive());

    CHECK(!fsm.TransitionTo(UIViewState::Focused)); // Invalid directly from Hidden.
    CHECK(fsm.TransitionTo(UIViewState::Entering));
    CHECK(fsm.IsRendered());
    CHECK(!fsm.IsInteractive());

    CHECK(fsm.TransitionTo(UIViewState::Visible));
    CHECK(fsm.IsInteractive());
    CHECK(fsm.TransitionTo(UIViewState::Focused));
    CHECK(fsm.TransitionTo(UIViewState::Disabled));
    CHECK(!fsm.IsInteractive());
    CHECK(!fsm.TransitionTo(UIViewState::Focused)); // Must return to Visible first.
    CHECK(fsm.TransitionTo(UIViewState::Exiting));
    CHECK(!fsm.TransitionTo(UIViewState::Visible)); // Cannot jump out of Exiting.
    CHECK(fsm.TransitionTo(UIViewState::Hidden));
    CHECK(!fsm.IsRendered());
    CHECK(fsm.TransitionCount() == 6u);
}

TEST_CASE("ui_document_test: schema1_toml_loader_and_draw_list_integration") {
    CHECK(!ParseUiDocumentToml("[root]\nid = \"x\"\n").has_value());
    CHECK(!ParseUiDocumentToml("schema = 2\n[root]\nid = \"x\"\n").has_value());
    CHECK(!ParseUiDocumentToml("schema = 1\n[root]\nid = \"x\"\ncolor = \"nope\"\n").has_value());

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

    const auto doc = ParseUiDocumentToml(kToml);
    REQUIRE(doc.has_value());
    CHECK(doc->schema == 1);

    UIDataStore store;
    store.Set("show_banner", true);
    store.Set("show_secret", false);
    store.Set("title", Str{"Status"});

    UITextureBank bank;
    const auto sprite_h =
        bank.RegisterSlot("banner_frame", 9u, 32u, 32u, UIUVRect{}, UINineSliceBorders{4.0f, 4.0f, 4.0f, 4.0f});
    REQUIRE(sprite_h.has_value());

    const UIResolvedTree tree = BuildUiTree(*doc, store, 640.0f, 360.0f);
    CHECK(tree.elements.size() == 4u); // hud, bg, banner, notes (hidden_panel filtered out)
    CHECK(tree.elements[3].text.find("# Status") != Str::npos);
    CHECK(tree.layout_root.computed.w == doctest::Approx(640.0f));
    CHECK(tree.layout_root.computed.h == doctest::Approx(360.0f));

    core::VirtualArena arena(core::VirtualArenaConfig{.reserve_bytes = usize{64} * 1024u});
    ArenaUIDrawList draw_list(arena);
    UIMarkdownLayoutCache md_cache;
    const usize emitted = EmitUiTreeQuads(draw_list, tree, bank, md_cache, 5u);
    CHECK(emitted >= 11u); // 1 panel + 9-slice sprite + >=1 markdown code-block quad
    CHECK(draw_list.Count() == emitted);
    CHECK(md_cache.RebuildCount() == 1u);
}

} // namespace
