#include <bof3/audio_cues.hpp>
#include <bof3/dialogue_facial_bridge.hpp>
#include <bof3/ui/bof3_ui_system.hpp>
#include <engine/sim/world.hpp>

#include "menus_and_world.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

using namespace bof3;
using namespace sim;

struct AudioCueCollector {
    std::vector<AudioCueEvent> events;
    EventSubscription sub;

    explicit AudioCueCollector(EventBus& bus) {
        sub = bus.Subscribe<AudioCueEvent>([this](const AudioCueEvent& ev) { events.push_back(ev); });
    }

    void Flush(EventBus& bus) { bus.Flush(); }

    [[nodiscard]] bool Has(AudioCueKind kind) const noexcept {
        return std::ranges::any_of(events, [kind](const AudioCueEvent& ev) { return ev.kind == kind; });
    }
};

struct TestFixture {
    SimWorld world{};
    GameContent content{};
    RuntimeSessionState session{};
    RuntimeFeatureFlags features{};
    FieldStory story{};
    ScenarioState scenario{};
    FlagStore flags{};
    FadeState fade{};
    MenusAndWorldController menus{};

    TestFixture() {
        FieldMap area{};
        area.area_id = "area024";
        area.display_name = "Dauna Mine";
        area.width = 16u;
        area.height = 16u;
        content.areas.push_back(area);
        FieldMap woods{};
        woods.area_id = "area001";
        woods.display_name = "Cedar Woods";
        woods.width = 16u;
        woods.height = 16u;
        content.areas.push_back(woods);
        InitializeDefaultSession(world.Registry(), session, "Ryu", content);
        menus.AttachEventBus(&world.EventsBus());
        menus.Dialogue().AttachWorldState(&scenario, &flags);
    }

    OverlayTickArgs MakeArgs() noexcept {
        return OverlayTickArgs{
            .world = world,
            .content = content,
            .session = session,
            .features = features,
            .story = story,
            .scenario = scenario,
            .flags = flags,
            .fade = fade,
            .area_index = 0u,
            .scene_id = 5u,
            .scene_step = 0u,
            .position = {12.5f, 8.0f},
            .sim_seconds = 125.0,
        };
    }
};

class FacialBridgeTestSink final : public IDialogueFacialSink {
public:
    DialogueFacialBridge bridge{};
    client::FacialRig rig{};
    std::vector<client::FacialMood> moods_seen;
    u32 syllable_steps = 0u;
    u32 resets = 0u;

    void OnDialogueFrame(const DialogueFrame& frame) override {
        bridge.BindFrame(frame);
        moods_seen.push_back(bridge.CurrentMood());
    }

    void OnDialogueStep(f32 dt_sec, const DialogueFacialSnapshot& snapshot) override {
        bridge.ApplyToRig(dt_sec, rig);
        if (snapshot.has_syllable) ++syllable_steps;
    }

    void OnDialogueReset() override {
        bridge.Reset();
        ++resets;
    }
};

class RmlUiBridgeTestSink final : public IUiBridgeSink {
public:
    ui::Bof3UISystem system{};
    client::RmlUiBackend backend{};
    u32 theme_changes = 0u;
    u32 screen_changes = 0u;
    u32 snapshot_syncs = 0u;
    Str last_dialogue_body;
    Str last_shop_title;
    usize last_party_count = 0u;
    usize last_save_slot_count = 0u;

    RmlUiBridgeTestSink() {
        system.RegisterScreen(ui::UIScreenSource{.screen = ui::Bof3UIScreen::FieldHud, .rml_markup = "<rml/>"});
        system.RegisterScreen(ui::UIScreenSource{.screen = ui::Bof3UIScreen::DialogueOverlay, .rml_markup = "<rml/>"});
        system.RegisterScreen(ui::UIScreenSource{.screen = ui::Bof3UIScreen::CampMenu, .rml_markup = "<rml/>"});
        system.RegisterScreen(ui::UIScreenSource{.screen = ui::Bof3UIScreen::ShopMenu, .rml_markup = "<rml/>"});
        system.AttachBackend(&backend);
    }

    void OnThemeChanged(UiThemeMode theme) override {
        ++theme_changes;
        system.SetTheme(theme == UiThemeMode::Classic ? ui::Bof3UITheme::Classic : ui::Bof3UITheme::Modern);
        (void)system.SyncAndUpdate(0.0f);
    }

    void OnScreenChanged(UiScreenKind screen) override {
        ++screen_changes;
        const ui::Bof3UIScreen mapped = screen == UiScreenKind::DialogueOverlay ? ui::Bof3UIScreen::DialogueOverlay
                                        : screen == UiScreenKind::ShopMenu      ? ui::Bof3UIScreen::ShopMenu
                                        : screen == UiScreenKind::CampMenu      ? ui::Bof3UIScreen::CampMenu
                                                                                : ui::Bof3UIScreen::FieldHud;
        (void)system.SetActiveScreen(mapped);
    }

    void OnSnapshotSynced(const UiBridgeStateSnapshot& snapshot) override {
        ++snapshot_syncs;
        auto& vm = system.ViewModel();
        vm.SetFieldState(snapshot.area_name, snapshot.play_clock, snapshot.currency);

        std::vector<ui::PartyMemberView> party;
        party.reserve(snapshot.party.size());
        for (const UiBridgePartyRow& row : snapshot.party) {
            party.push_back(ui::PartyMemberView{
                .name = row.name,
                .portrait_tag = {},
                .level = row.level,
                .hp = row.hp,
                .max_hp = row.max_hp,
                .ap = row.ap,
                .max_ap = row.max_ap,
            });
        }
        last_party_count = party.size();
        vm.SetParty(std::move(party));

        last_dialogue_body = snapshot.dialogue.body;
        vm.SetDialogue(ui::DialogueView{
            .speaker = snapshot.dialogue.speaker,
            .body = snapshot.dialogue.body,
            .choices = snapshot.dialogue.choices,
        });

        last_shop_title = snapshot.shop.title;
        std::vector<ui::ShopItemView> shop_items;
        shop_items.reserve(snapshot.shop.item_names.size());
        for (usize i = 0u; i < snapshot.shop.item_names.size(); ++i) {
            shop_items.push_back(ui::ShopItemView{
                .name = snapshot.shop.item_names[i],
                .count = 1,
                .price = snapshot.shop.item_prices[i],
            });
        }
        vm.SetShop(snapshot.shop.title, std::move(shop_items), snapshot.shop.confirm_open);

        std::vector<ui::SaveSlotDiffView> saves;
        saves.reserve(snapshot.save_slots.size());
        for (const UiBridgeSaveSlotSnapshot& s : snapshot.save_slots) {
            saves.push_back(ui::SaveSlotDiffView{.index = s.index, .label = s.label, .area_name = s.area_name});
        }
        last_save_slot_count = saves.size();
        vm.SetSaveSlots(std::move(saves));
        (void)system.SyncAndUpdate(0.0f);
    }
};

[[nodiscard]] DialogueStory BuildBranchingStory() {
    DialogueStory story{};
    story.id = "test.branching";
    story.initial = "intro";

    DialogueNode intro{};
    intro.id = "intro";
    intro.body = DialogueLine{
        .speaker_key = "Bunyan",
        .text_key = "[mood:happy] Line one\nLine two\nLine three\nPage two line one",
        .target = "choice",
    };

    DialogueChoice accept{};
    accept.id = "accept";
    accept.text_key = "Help out";
    accept.effects.push_back(DialogueFlagEffect{.key = "helped_bunyan", .op = DialogueFlagOp::Set});
    accept.effects.push_back(DialogueVariableEffect{.key = "trust", .op = DialogueVariableOp::Add, .value = 5});
    accept.target = "after_help";

    DialogueChoice decline{};
    decline.id = "decline";
    decline.text_key = "Maybe later";
    decline.target = "end";

    DialogueNode choice{};
    choice.id = "choice";
    choice.body = DialogueChoiceNode{.prompt_key = "Will you lend a hand?!", .choices = {accept, decline}};

    DialogueNode after{};
    after.id = "after_help";
    after.body = DialogueLine{.speaker_key = "Bunyan", .text_key = "Thank you!", .target = "end"};

    DialogueNode end{};
    end.id = "end";
    end.body = DialogueEnd{.ending_key = "done"};

    story.nodes = {intro, choice, after, end};
    return story;
}

} // namespace

TEST_CASE("DialogueController drives real DialogueSession paging, typewriter, variables, and DialogueFacialBridge") {
    TestFixture fx;
    AudioCueCollector cues(fx.world.EventsBus());
    FacialBridgeTestSink facial_sink;

    auto& dlg = fx.menus.Dialogue();
    dlg.AttachFacialSink(&facial_sink);
    dlg.SetTypewriterBlocksConfirm(true);
    dlg.SetCharsPerSecond(60.0f);
    dlg.SetLinesPerPage(3u);

    REQUIRE(fx.menus.OpenDialogueStory(BuildBranchingStory()));
    REQUIRE(dlg.IsPresenting());
    CHECK(dlg.CurrentMood() == DialogueMood::Happy);
    CHECK(dlg.CurrentPage().pages == 2u);
    CHECK(dlg.CurrentPage().page == 0u);
    CHECK(dlg.VisiblePageText().empty());

    // Advance typewriter a few frames; facial rig receives real syllable pulses.
    for (u32 i = 0u; i < 6u; ++i) {
        dlg.AdvanceTypewriter(1.0f / 60.0f);
    }
    CHECK(!dlg.VisiblePageText().empty());
    CHECK(!dlg.PageComplete());
    CHECK(facial_sink.syllable_steps > 0u);
    CHECK(facial_sink.rig.State().mood == client::FacialMood::Happy);

    // First confirm reveals the entire first page without leaving page 0.
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(dlg.PageComplete());
    CHECK(dlg.CurrentPage().page == 0u);

    // Second confirm advances to page 1.
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(dlg.CurrentPage().page == 1u);

    // Reveal page 1 and advance to choice node.
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(dlg.Frame().kind == DialogueNodeKind::Choice);
    CHECK(dlg.CurrentMood() == DialogueMood::Surprised);
    CHECK(dlg.ChoiceLabels().size() == 2u);

    // Move choice cursor down then back up to verify MenuCursor cues.
    CHECK(fx.menus.TickDialogue(HostInputDown, HostInputDown) == OverlayResult::Stay);
    CHECK(fx.menus.TickDialogue(HostInputUp, HostInputUp) == OverlayResult::Stay);

    // Reveal prompt text then confirm "accept" choice.
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);

    bool helped = false;
    i64 trust = 0;
    CHECK(dlg.GetFlag("helped_bunyan", helped));
    CHECK(helped);
    CHECK(dlg.GetVariable("trust", trust));
    CHECK(trust == 5);
    CHECK(dlg.Frame().node_id == "after_help");

    // Finish final line and verify dialogue closes cleanly.
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::Stay);
    CHECK(fx.menus.TickDialogue(0u, HostInputConfirm) == OverlayResult::ReturnField);
    CHECK_FALSE(dlg.IsPresenting());

    cues.Flush(fx.world.EventsBus());
    CHECK(cues.Has(AudioCueKind::DialogueOpen));
    CHECK(cues.Has(AudioCueKind::DialogueAdvance));
    CHECK(cues.Has(AudioCueKind::MenuCursor));
    CHECK(cues.Has(AudioCueKind::DialogueChoice));
    CHECK(cues.Has(AudioCueKind::DialogueClose));
    CHECK(facial_sink.resets > 0u);
}

TEST_CASE("UiBridgeController supports zero-cost disabled mode and live classic/modern Bof3UISystem sync") {
    TestFixture fx;
    RmlUiBridgeTestSink sink;
    auto& bridge = fx.menus.UiBridge();
    bridge.AttachSink(&sink);

    // Disabled by default: zero allocations, zero syncs, zero sink callbacks.
    REQUIRE_FALSE(bridge.IsEnabled());
    fx.menus.OpenFieldMenu(fx.world.Registry(), fx.session);
    fx.menus.OpenDialogue({"Ryu", "Ignored while disabled", {}});
    CHECK(bridge.MenuUi() == nullptr);
    CHECK(bridge.SyncCount() == 0u);
    CHECK(sink.theme_changes == 0u);
    CHECK(sink.snapshot_syncs == 0u);

    // Enable with Classic theme.
    bridge.SetTheme(UiThemeMode::Classic);
    bridge.SetEnabled(true);
    REQUIRE(bridge.MenuUi() != nullptr);
    CHECK(bridge.MenuUi()->StyleName() == systems::kClassicStyleName);
    CHECK(sink.system.Theme() == ui::Bof3UITheme::Classic);

    fx.menus.OpenFieldMenu(fx.world.Registry(), fx.session);
    CHECK(sink.snapshot_syncs >= 1u);
    CHECK(sink.last_party_count == fx.session.roster.ActiveCount());

    // Live theme switch to Modern.
    bridge.SetTheme(UiThemeMode::Modern);
    CHECK(bridge.MenuUi()->StyleName() == systems::kModernStyleName);
    CHECK(sink.system.Theme() == ui::Bof3UITheme::Modern);
    CHECK(ui::Bof3ThemeLabel(sink.system.Theme()) == "bof3.modern");

    // Live sync dialogue, shop, camp, and save slots into Bof3UISystem.
    fx.menus.OpenDialogue({.speaker = "Nina", .text = "Let's go!", .choices = {}});
    (void)fx.menus.TickDialogue(0u, HostInputNone, 1.0f);
    CHECK(sink.system.ActiveScreen() == ui::Bof3UIScreen::DialogueOverlay);
    CHECK(sink.last_dialogue_body == "Let's go!");

    fx.menus.OpenShop({.title = "Windia Shop", .offers = {}});
    (void)fx.menus.TickShop(0u, HostInputConfirm, fx.session);
    CHECK(sink.system.ActiveScreen() == ui::Bof3UIScreen::ShopMenu);
    CHECK(sink.last_shop_title == "Windia Shop");

    OverlayTickArgs args = fx.MakeArgs();
    CHECK(fx.menus.SaveSlot(0u, args, "Ryu"));
    CHECK(sink.last_save_slot_count >= 1u);

    // Disable again releases lazy menu adapter and suppresses further syncs.
    const u64 count_before_disable = bridge.SyncCount();
    bridge.SetEnabled(false);
    CHECK(bridge.MenuUi() == nullptr);
    fx.menus.OpenFieldMenu(fx.world.Registry(), fx.session);
    CHECK(bridge.SyncCount() == count_before_disable);
}

TEST_CASE("All AudioCueKind transitions emit onto EventBus and bounded AudioCueRing") {
    TestFixture fx;
    AudioCueCollector cues(fx.world.EventsBus());

    // Dialogue cues.
    fx.menus.OpenDialogue({.speaker = "Teepo", .text = "Hi!", .choices = {"Yes", "No"}});
    (void)fx.menus.TickDialogue(HostInputDown, HostInputDown);
    (void)fx.menus.TickDialogue(0u, HostInputConfirm);

    // Menu tab, confirm, cancel.
    fx.menus.OpenFieldMenu(fx.world.Registry(), fx.session);
    (void)fx.menus.TickFieldMenu(HostInputDown, 0u, fx.world.Registry(), fx.session);
    (void)fx.menus.TickFieldMenu(0u, HostInputCancel, fx.world.Registry(), fx.session);

    // Shop buy, sell, insufficient.
    fx.menus.OpenShop({.title = "Shop", .offers = {}});
    fx.session.inventory.currency = 20;
    (void)fx.menus.TickShop(0u, HostInputConfirm, fx.session);            // Buy
    (void)fx.menus.TickShop(HostInputDown, HostInputConfirm, fx.session); // Sell
    fx.session.inventory.currency = 0;
    (void)fx.menus.TickShop(HostInputUp, HostInputConfirm, fx.session); // Buy insufficient

    // Inn rest & fanfare.
    OverlayTickArgs args = fx.MakeArgs();
    fx.session.inventory.currency = 50;
    fx.menus.OpenInn({.title = "Inn", .base_cost = 20});
    (void)fx.menus.TickInn(HostInputConfirm, args);
    for (u32 i = 0u; i < 6u; ++i) {
        (void)fx.menus.TickInn(0u, args);
    }
    (void)fx.menus.TickInn(HostInputConfirm, args);

    // Camp open & rest.
    fx.menus.OpenCamp();
    (void)fx.menus.TickCamp(0u, HostInputConfirm, args);

    // Save/Load/Fail.
    CHECK(fx.menus.SaveSlot(0u, args, "Ryu"));
    Str loaded_name;
    AreaLoadRequest warp{};
    CHECK(fx.menus.LoadSlot(0u, args, loaded_name, warp));
    CHECK_FALSE(fx.menus.LoadSlot(9u, args, loaded_name, warp));

    // GameOver.
    fx.menus.OpenGameOver();

    // Flush and verify every menu/world cue kind arrived on EventBus.
    cues.Flush(fx.world.EventsBus());
    for (usize raw = 1u; raw <= static_cast<usize>(AudioCueKind::GameOver); ++raw) {
        const auto kind = static_cast<AudioCueKind>(raw);
        if (kind == AudioCueKind::DialogueAdvance) continue;
        CHECK_MESSAGE(cues.Has(kind), "Missing cue: ", AudioCueName(kind));
    }
    // Verify DialogueAdvance as well with a multi-page request.
    fx.menus.OpenDialogue({.speaker = "Ryu", .text = "A\nB\nC\nD", .choices = {}});
    (void)fx.menus.TickDialogue(0u, HostInputConfirm);
    cues.Flush(fx.world.EventsBus());
    CHECK(cues.Has(AudioCueKind::DialogueAdvance));

    // Verify bounded ring overflow and DrainTo without SDL3.
    AudioCueRing ring;
    for (usize i = 0u; i < kAudioCueRingCapacity + 5u; ++i) {
        ring.Push(AudioCueEvent{
            .kind = AudioCueKind::MenuCursor,
            .channel = AudioCueChannel::Ui,
            .tag = static_cast<u32>(i),
        });
    }
    CHECK(ring.Size() == kAudioCueRingCapacity);
    CHECK(ring.OverflowCount() == 5u);
    CHECK(ring.TotalPushed() == kAudioCueRingCapacity + 5u);
    EventBus drain_bus;
    AudioCueCollector drained(drain_bus);
    ring.DrainTo(drain_bus);
    drain_bus.Flush();
    CHECK(ring.Empty());
    CHECK(drained.events.size() == kAudioCueRingCapacity);
    CHECK(drained.events.front().tag == 5u);
}
