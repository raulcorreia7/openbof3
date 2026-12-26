#include <bof3/systems/field/dialogue_box.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3::dialogue;

TEST_CASE("DialogueBox parses portrait/mood/pause tags, expands tokens, emits FacialCue, and resolves choices") {
    DialogueBox box;
    sim::EventBus bus{};
    usize started = 0u;
    i32 ended_choice = -99;

    struct Listener {
        usize* started = nullptr;
        i32* choice = nullptr;
        void OnStart(const bof3::DialogueStarted&) const noexcept { ++(*started); }
        void OnEnd(const bof3::DialogueFinished& e) const noexcept { *choice = e.choice; }
    } listener{&started, &ended_choice};

    auto sub_start = bus.Connect<bof3::DialogueStarted, &Listener::OnStart>(listener);
    auto sub_end = bus.Connect<bof3::DialogueFinished, &Listener::OnEnd>(listener);

    RetailMessageRequest req{};
    req.area_index = 24u;
    req.message_index = 1u;
    req.speaker = "Rei";
    req.raw_text = "[portrait:4][mood:happy]Hey {hero}! Ready to go?";
    req.choices = {"Yes", "No"};

    DialogueTokens tokens{.hero_name = "Ryu", .gene_name = "Whelp"};
    box.Open(req, tokens, &bus);
    bus.Flush();

    CHECK(box.Active());
    CHECK(started == 1u);
    CHECK(box.PortraitId() == 4);
    CHECK(box.CurrentMood() == PortraitMood::Happy);
    CHECK(box.Speaker() == "Rei");

    // Advance typewriter via ticks and verify facial cues fire.
    bool saw_mood_change = false;
    bool saw_syllable = false;
    for (u32 i = 0u; i < 60u; ++i) {
        const auto cue = box.Tick(1.0 / 30.0, 0u, 0u, &bus);
        if (cue.mood_changed) saw_mood_change = true;
        if (cue.syllable_pulse) saw_syllable = true;
    }
    CHECK(saw_mood_change);
    CHECK(saw_syllable);
    CHECK(box.State() == BoxState::WaitPage);
    CHECK(box.VisiblePageText() == "Hey Ryu! Ready to go?");

    // Confirm -> enters Choosing, move Down -> select "No" (index 1) -> Confirm.
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    CHECK(box.State() == BoxState::Choosing);
    (void)box.Tick(1.0 / 30.0, DialogueBox::kInputDown, 0u, &bus);
    CHECK(box.SelectedChoice() == 1u);
    (void)box.Tick(1.0 / 30.0, 0u, DialogueBox::kInputConfirm, &bus);
    bus.Flush();

    CHECK_FALSE(box.Active());
    CHECK(box.LastChoice() == 1);
    CHECK(ended_choice == 1);
}

} // namespace
