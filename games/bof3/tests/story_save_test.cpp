#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "sys/dialogue/story_save.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

DialogueStory orchard_story() {
    DialogueStory story;
    story.id = "orchard_gate";
    story.initial = "arrival";
    story.nodes = {
        DialogueNode{"arrival", DialogueLine{"mira", "orchard.arrival", "ask"}},
        DialogueNode{
            "ask",
            DialogueChoiceNode{
                "orchard.ask",
                {
                    DialogueChoice{
                        "share",
                        "orchard.choice.share",
                        {},
                        {
                            DialogueFlagEffect{"shared_apple", DialogueFlagOp::Set},
                            DialogueFlagEffect{"17", DialogueFlagOp::Set},
                            DialogueVariableEffect{"trust", DialogueVariableOp::Add, 1},
                            DialogueVariableEffect{"7", DialogueVariableOp::Set, 12345},
                            DialogueChapterEffect{5},
                        },
                        "ledger",
                    },
                    DialogueChoice{
                        "keep",
                        "orchard.choice.keep",
                        {},
                        {
                            DialogueFlagEffect{"kept_apple", DialogueFlagOp::Set},
                            DialogueVariableEffect{"trust", DialogueVariableOp::Subtract, 1},
                        },
                        "ledger",
                    },
                    DialogueChoice{
                        "leave",
                        "orchard.choice.leave",
                        {DialogueFlagCondition{"dismissed", false}},
                        {},
                        "farewell",
                    },
                },
            },
        },
        DialogueNode{
            "ledger",
            DialogueBranch{
                {
                    DialogueBranchEdge{
                        {DialogueVariableCondition{"trust", DialogueCompare::GreaterEqual, 1}},
                        {DialogueFlagEffect{"blessed", DialogueFlagOp::Set}},
                        "trusted",
                    },
                    DialogueBranchEdge{{}, {}, "farewell"},
                },
            },
        },
        DialogueNode{"trusted", DialogueLine{"mira", "orchard.trusted", "done"}},
        DialogueNode{"farewell", DialogueLine{"", "orchard.farewell", "done"}},
        DialogueNode{"done", DialogueEnd{"orchard.ending"}},
    };
    return story;
}

DialogueStory blocked_story() {
    DialogueStory story;
    story.id = "blocked_gate";
    story.initial = "gate";
    story.nodes = {
        DialogueNode{"gate", DialogueBranch{{
                                 DialogueBranchEdge{{DialogueFlagCondition{"gate_open", true}}, {}, "open"},
                             }}},
        DialogueNode{"open", DialogueEnd{"gate.ending"}},
    };
    return story;
}

void fill_scenario(ScenarioState& scenario) {
    scenario.scenario_id = 42;
    scenario.flags = 0xDEADBEEFu;
    scenario.mode = 7u;
    scenario.staged_actor_slot = 3u;
    scenario.step = -12;
    scenario.sub_step = 99u;
    scenario.timer = 123456u;
    scenario.last_encounter_steps = 555u;
    scenario.variables.resize(1200u);
    for (usize i = 0; i < scenario.variables.size(); ++i) {
        scenario.variables[i] = static_cast<i32>(i) * 1009 - 500000;
    }
    scenario.variables[0] = std::numeric_limits<i32>::min();
    scenario.variables[1] = std::numeric_limits<i32>::max();
    scenario.variables[7] = 3;
}

void fill_flags(FlagStore& flags) {
    flags.words.assign(70u, 0u);
    flags.words[0] = 0x8000000000000001ULL;
    flags.words[3] = 0xFFFF'FFFF'FFFF'FFFFULL;
    flags.words[69] = u64{1} << 63u;
    flags.script_vars = {111, -222, 333};
}

void register_extra_names(DialogueState& dialogue) {
    REQUIRE(dialogue.register_flag("legacy_gate"));
    REQUIRE(dialogue.register_variable("legacy_wide"));
}

struct LiveState {
    ScenarioState scenario;
    std::vector<u64> words;
    std::vector<i32> script_vars;
    std::vector<DialogueState::NamedFlag> named_flags;
    std::vector<DialogueState::NamedVariable> named_variables;
};

LiveState capture_live(const ScenarioState& scenario, const FlagStore& flags, const DialogueState& dialogue) {
    const auto named_flags = dialogue.named_flags();
    const auto named_variables = dialogue.named_variables();
    return LiveState{
        .scenario = scenario,
        .words = flags.words,
        .script_vars = flags.script_vars,
        .named_flags = std::vector<DialogueState::NamedFlag>(named_flags.begin(), named_flags.end()),
        .named_variables = std::vector<DialogueState::NamedVariable>(named_variables.begin(), named_variables.end()),
    };
}

bool same_named(const std::vector<DialogueState::NamedFlag>& lhs, const std::vector<DialogueState::NamedFlag>& rhs) {
    if (lhs.size() != rhs.size()) return false;
    for (usize i = 0; i < lhs.size(); ++i) {
        if (lhs[i].key != rhs[i].key || lhs[i].value != rhs[i].value) return false;
    }
    return true;
}

bool same_named(const std::vector<DialogueState::NamedVariable>& lhs,
                const std::vector<DialogueState::NamedVariable>& rhs) {
    if (lhs.size() != rhs.size()) return false;
    for (usize i = 0; i < lhs.size(); ++i) {
        if (lhs[i].key != rhs[i].key || lhs[i].value != rhs[i].value) return false;
    }
    return true;
}

bool same_live(const LiveState& lhs, const LiveState& rhs) {
    return lhs.scenario == rhs.scenario && lhs.words == rhs.words && lhs.script_vars == rhs.script_vars &&
           same_named(lhs.named_flags, rhs.named_flags) && same_named(lhs.named_variables, rhs.named_variables);
}

TEST_CASE("Story save continues in a fresh world and preserves registered names") {
    const DialogueStory story = orchard_story();
    ScenarioState scenario_a;
    FlagStore flags_a;
    fill_scenario(scenario_a);
    fill_flags(flags_a);

    DialogueState dialogue_a(scenario_a, flags_a, 4096u);
    dialogue_a.register_story(story);
    register_extra_names(dialogue_a);
    const std::array<DialogueWrite, 3> initial_a = {{
        {.key = "legacy_gate", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = std::numeric_limits<i64>::min(), .key = "legacy_wide", .kind = DialogueValueKind::Variable},
        {.value = 3, .key = "trust", .kind = DialogueValueKind::Variable},
    }};
    REQUIRE(dialogue_a.commit(initial_a));

    const DialogueContext context_a = dialogue_a.context("en");
    DialogueRunner runner_a(story, context_a);
    REQUIRE(runner_a.start());
    REQUIRE(runner_a.advance());
    CHECK(runner_a.cursor().node == "ask");

    const DialogueCursor saved_cursor = runner_a.cursor();
    const auto archive = encode_story_state(capture_story_state(scenario_a, flags_a, dialogue_a, saved_cursor));
    REQUIRE(archive.has_value());
    const ScenarioState saved_scenario = scenario_a;
    const std::vector<u64> saved_words = flags_a.words;

    const auto decoded = decode_story_state(*archive);
    REQUIRE(decoded.has_value());
    CHECK(decoded->scenario == saved_scenario);
    CHECK(decoded->flag_words == saved_words);
    CHECK(decoded->cursor == saved_cursor);
    CHECK(decoded->named_flags.size() == dialogue_a.named_flags().size());
    CHECK(decoded->named_variables.size() == dialogue_a.named_variables().size());

    ScenarioState scenario_b;
    FlagStore flags_b;
    flags_b.script_vars = {777, -888};
    DialogueState dialogue_b(scenario_b, flags_b, 4096u);
    dialogue_b.register_story(story);
    register_extra_names(dialogue_b);
    REQUIRE(dialogue_b.register_flag("target_only"));
    const std::array<DialogueWrite, 1> initial_b = {{
        {.key = "target_only", .kind = DialogueValueKind::Flag, .flag = true},
    }};
    REQUIRE(dialogue_b.commit(initial_b));

    const DialogueContext context_b = dialogue_b.context("en");
    CHECK(restore_story_state(*archive, scenario_b, flags_b, dialogue_b, story, context_b) == StorySaveError::None);

    CHECK(scenario_b == saved_scenario);
    CHECK(flags_b.words == saved_words);
    CHECK((flags_b.script_vars == std::vector<i32>{777, -888}));
    bool flag = false;
    REQUIRE(dialogue_b.read_flag("legacy_gate", flag));
    CHECK(flag);
    REQUIRE(dialogue_b.read_flag("target_only", flag));
    CHECK(flag);
    REQUIRE(dialogue_b.read_flag("shared_apple", flag));
    CHECK_FALSE(flag);
    i64 wide = 0;
    REQUIRE(dialogue_b.read_variable("legacy_wide", wide));
    CHECK(wide == std::numeric_limits<i64>::min());
    REQUIRE(dialogue_b.read_variable("trust", wide));
    CHECK(wide == 3);

    DialogueRunner runner_b(story, context_b);
    REQUIRE(runner_b.resume(saved_cursor));
    CHECK(runner_b.cursor() == saved_cursor);
    CHECK(runner_b.frame().node_id == "ask");

    REQUIRE(runner_a.choose("share"));
    REQUIRE(runner_b.choose("share"));
    CHECK(runner_b.cursor() == runner_a.cursor());
    CHECK(runner_b.cursor().node == "trusted");
    CHECK(scenario_b == scenario_a);
    CHECK(flags_b.words == flags_a.words);
    CHECK((flags_b.words[0] & (u64{1} << 17u)) != 0u);
    CHECK(scenario_b.scenario_id == 5);
    CHECK(scenario_b.variables[7] == 12345);
    REQUIRE(dialogue_b.read_flag("shared_apple", flag));
    CHECK(flag);
    REQUIRE(dialogue_b.read_flag("blessed", flag));
    CHECK(flag);
    REQUIRE(dialogue_b.read_variable("trust", wide));
    CHECK(wide == 4);
    REQUIRE(dialogue_b.read_flag("target_only", flag));
    CHECK(flag);
    CHECK((flags_b.script_vars == std::vector<i32>{777, -888}));

    for (const auto& entry : dialogue_a.named_flags()) {
        bool other = false;
        REQUIRE(dialogue_b.read_flag(entry.key, other));
        CHECK(other == entry.value);
    }
    for (const auto& entry : dialogue_a.named_variables()) {
        i64 other = 0;
        REQUIRE(dialogue_b.read_variable(entry.key, other));
        CHECK(other == entry.value);
    }

    REQUIRE(runner_a.advance());
    REQUIRE(runner_a.cursor().status == DialogueStatus::Ended);
    const auto ended_archive =
        encode_story_state(capture_story_state(scenario_a, flags_a, dialogue_a, runner_a.cursor()));
    REQUIRE(ended_archive.has_value());
    CHECK(restore_story_state(*ended_archive, scenario_b, flags_b, dialogue_b, story, context_b) ==
          StorySaveError::None);
    DialogueRunner ended_runner(story, context_b);
    REQUIRE(ended_runner.resume(runner_a.cursor()));
    CHECK(ended_runner.cursor() == runner_a.cursor());
    CHECK(ended_runner.cursor().status == DialogueStatus::Ended);
}

TEST_CASE("Story save stabilizes a blocked cursor") {
    const DialogueStory story = blocked_story();
    ScenarioState scenario_a;
    FlagStore flags_a;
    DialogueState dialogue_a(scenario_a, flags_a, 64u);
    dialogue_a.register_story(story);
    const DialogueContext context_a = dialogue_a.context();
    DialogueRunner runner_a(story, context_a);
    CHECK_FALSE(runner_a.start());
    const DialogueCursor cursor = runner_a.cursor();
    CHECK(cursor.status == DialogueStatus::Blocked);
    CHECK(cursor.blocked == DialogueBlock::NoBranch);
    const auto archive = encode_story_state(capture_story_state(scenario_a, flags_a, dialogue_a, cursor));
    REQUIRE(archive.has_value());

    ScenarioState scenario_b;
    FlagStore flags_b;
    DialogueState dialogue_b(scenario_b, flags_b, 64u);
    dialogue_b.register_story(story);
    const DialogueContext context_b = dialogue_b.context();
    CHECK(restore_story_state(*archive, scenario_b, flags_b, dialogue_b, story, context_b) == StorySaveError::None);
    DialogueRunner runner_b(story, context_b);
    REQUIRE(runner_b.resume(cursor));
    CHECK(runner_b.cursor() == cursor);
}

TEST_CASE("Story save validates structural cursors while keeping resumable states") {
    const DialogueStory story = orchard_story();
    ScenarioState scenario;
    FlagStore flags;
    fill_scenario(scenario);
    fill_flags(flags);
    DialogueState dialogue(scenario, flags, 4096u);
    dialogue.register_story(story);
    const DialogueContext context = dialogue.context();
    DialogueRunner runner(story, context);
    REQUIRE(runner.start());
    REQUIRE(runner.advance());
    const DialogueCursor active = runner.cursor();
    const auto archive = encode_story_state(capture_story_state(scenario, flags, dialogue, active));
    REQUIRE(archive.has_value());

    const DialogueCursor invalid_cursors[] = {
        {.story = "orchard_gate", .node = "ask", .status = DialogueStatus::Empty},
        {.story = "", .node = "ask", .status = DialogueStatus::Active},
        {.story = "orchard_gate", .node = "", .status = DialogueStatus::Active},
        {.story = "orchard_gate", .node = "ask", .status = DialogueStatus::Active, .blocked = DialogueBlock::NoBranch},
        {.story = "orchard_gate", .node = "", .status = DialogueStatus::Ended},
        {.story = "orchard_gate",
         .node = "done",
         .status = DialogueStatus::Ended,
         .blocked = DialogueBlock::CommitFailed},
        {.story = "orchard_gate", .node = "ask", .status = DialogueStatus::Blocked},
        {.story = "orchard_gate",
         .node = "ask",
         .status = DialogueStatus::Blocked,
         .blocked = DialogueBlock::MalformedStory},
        {.story = "orchard_gate", .node = "", .status = DialogueStatus::Blocked, .blocked = DialogueBlock::NoBranch},
    };
    for (const DialogueCursor& cursor : invalid_cursors) {
        const auto encoded = encode_story_state(capture_story_state(scenario, flags, dialogue, cursor));
        REQUIRE_FALSE(encoded.has_value());
        CHECK(encoded.error() == StorySaveError::InvalidState);
    }

    const auto rebuild = [](std::span<const byte> payload) {
        StoryArchive out;
        out.reserve(story_save_header_size + payload.size());
        foundation::base::append_le<u32>(out, story_save_magic);
        foundation::base::append_le<u32>(out, story_save_version);
        foundation::base::append_le<u64>(out, static_cast<u64>(payload.size()));
        foundation::base::append_le<u32>(out, foundation::base::crc32(payload));
        out.insert(out.end(), payload.begin(), payload.end());
        return out;
    };
    const auto decoded_bad = [&](DialogueStatus status, DialogueBlock blocked) {
        const std::span<const byte> current{archive->data() + story_save_header_size,
                                            archive->size() - story_save_header_size};
        std::vector<byte> payload(current.begin(), current.end());
        payload[payload.size() - 2u] = static_cast<byte>(static_cast<u8>(status));
        payload[payload.size() - 1u] = static_cast<byte>(static_cast<u8>(blocked));
        return decode_story_state(rebuild(payload));
    };
    const std::pair<DialogueStatus, DialogueBlock> bad_states[] = {
        {DialogueStatus::Empty, DialogueBlock::None},
        {DialogueStatus::Active, DialogueBlock::NoBranch},
        {DialogueStatus::Blocked, DialogueBlock::None},
        {DialogueStatus::Blocked, DialogueBlock::MalformedStory},
    };
    for (const auto& [status, blocked] : bad_states) {
        const auto decoded = decoded_bad(status, blocked);
        REQUIRE_FALSE(decoded.has_value());
        CHECK(decoded.error() == StorySaveError::InvalidCursor);
    }

    const DialogueStory blocked = blocked_story();
    const DialogueBlock resumable[] = {DialogueBlock::InvalidCondition, DialogueBlock::InvalidEffect,
                                       DialogueBlock::CommitFailed,     DialogueBlock::MissingNode,
                                       DialogueBlock::NoBranch,         DialogueBlock::BranchStepLimit};
    for (const DialogueBlock reason : resumable) {
        ScenarioState target_scenario;
        FlagStore target_flags;
        DialogueState target_dialogue(target_scenario, target_flags, 64u);
        target_dialogue.register_story(blocked);
        const DialogueCursor cursor{
            .story = blocked.id, .node = "gate", .status = DialogueStatus::Blocked, .blocked = reason};
        const auto encoded =
            encode_story_state(capture_story_state(target_scenario, target_flags, target_dialogue, cursor));
        REQUIRE(encoded.has_value());
        const auto decoded = decode_story_state(*encoded);
        REQUIRE(decoded.has_value());
        CHECK(decoded->cursor == cursor);
        CHECK(apply_story_state(*decoded, target_scenario, target_flags, target_dialogue, blocked,
                                target_dialogue.context("en")) == StorySaveError::None);
    }
}

TEST_CASE("Story save rejects bad names, cursors and bytes without touching live state") {
    const DialogueStory story = orchard_story();
    ScenarioState scenario;
    FlagStore flags;
    fill_scenario(scenario);
    fill_flags(flags);
    DialogueState dialogue(scenario, flags, 4096u);
    dialogue.register_story(story);
    register_extra_names(dialogue);
    const std::array<DialogueWrite, 3> initial = {{
        {.key = "legacy_gate", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = std::numeric_limits<i64>::max(), .key = "legacy_wide", .kind = DialogueValueKind::Variable},
        {.value = 5, .key = "trust", .kind = DialogueValueKind::Variable},
    }};
    REQUIRE(dialogue.commit(initial));
    const DialogueContext context = dialogue.context();
    DialogueRunner runner(story, context);
    REQUIRE(runner.start());
    REQUIRE(runner.advance());
    const DialogueCursor cursor = runner.cursor();

    const auto valid_archive = encode_story_state(capture_story_state(scenario, flags, dialogue, cursor));
    REQUIRE(valid_archive.has_value());
    const LiveState baseline = capture_live(scenario, flags, dialogue);

    const auto expect = [&](std::span<const byte> bytes, StorySaveError error) {
        CHECK(restore_story_state(bytes, scenario, flags, dialogue, story, context) == error);
        CHECK(same_live(capture_live(scenario, flags, dialogue), baseline));
    };

    expect(std::span<const byte>{}, StorySaveError::Truncated);
    expect(std::span<const byte>{valid_archive->data(), story_save_header_size - 1u}, StorySaveError::Truncated);

    auto bad_magic = *valid_archive;
    bad_magic[0] = byte{0};
    expect(bad_magic, StorySaveError::BadMagic);

    auto future = *valid_archive;
    foundation::base::store_le<u32>(future.data() + 4u, story_save_version + 1u);
    expect(future, StorySaveError::UnsupportedVersion);

    auto shorter = *valid_archive;
    shorter.pop_back();
    expect(shorter, StorySaveError::SizeMismatch);

    auto longer = *valid_archive;
    longer.push_back(byte{0});
    expect(longer, StorySaveError::SizeMismatch);

    auto corrupt = *valid_archive;
    corrupt[story_save_header_size] ^= byte{1};
    expect(corrupt, StorySaveError::ChecksumMismatch);

    const std::span<const byte> payload{valid_archive->data() + story_save_header_size,
                                        valid_archive->size() - story_save_header_size};
    const auto rebuild = [&](std::span<const byte> body) {
        StoryArchive out;
        out.reserve(story_save_header_size + body.size());
        foundation::base::append_le<u32>(out, story_save_magic);
        foundation::base::append_le<u32>(out, story_save_version);
        foundation::base::append_le<u64>(out, static_cast<u64>(body.size()));
        foundation::base::append_le<u32>(out, foundation::base::crc32(body));
        out.insert(out.end(), body.begin(), body.end());
        return out;
    };

    std::vector<byte> malformed{payload.begin(), payload.end()};
    malformed.back() = byte{0xFF};
    expect(rebuild(malformed), StorySaveError::Malformed);

    std::vector<byte> huge_count{payload.begin(), payload.end()};
    foundation::base::store_le<u64>(huge_count.data() + 32u, std::numeric_limits<u64>::max());
    expect(rebuild(huge_count), StorySaveError::Malformed);

    std::vector<byte> bad_identifier{payload.begin(), payload.end()};
    constexpr std::string_view legacy = "legacy_gate";
    constexpr std::string_view digits = "12345678901";
    const auto found = std::ranges::search(
        bad_identifier, legacy, [](byte value, char ch) { return value == static_cast<byte>(static_cast<u8>(ch)); });
    REQUIRE(found.begin() != bad_identifier.end());
    const auto offset = static_cast<usize>(found.begin() - bad_identifier.begin());
    for (usize i = 0; i < digits.size(); ++i) {
        bad_identifier[offset + i] = static_cast<byte>(static_cast<u8>(digits[i]));
    }
    expect(rebuild(bad_identifier), StorySaveError::InvalidIdentifier);

    StorySaveState unregistered = capture_story_state(scenario, flags, dialogue, cursor);
    unregistered.named_flags.push_back({"zz_unregistered", true});
    const auto unregistered_archive = encode_story_state(unregistered);
    REQUIRE(unregistered_archive.has_value());
    expect(*unregistered_archive, StorySaveError::UnknownIdentifier);

    StorySaveState bad_cursor = capture_story_state(scenario, flags, dialogue, cursor);
    bad_cursor.cursor.node = "missing_node";
    const auto bad_cursor_archive = encode_story_state(bad_cursor);
    REQUIRE(bad_cursor_archive.has_value());
    expect(*bad_cursor_archive, StorySaveError::InvalidCursor);

    StorySaveState bad_state = capture_story_state(scenario, flags, dialogue, cursor);
    bad_state.named_flags.clear();
    bad_state.named_flags.push_back({"123", false});
    const auto bad_encoded = encode_story_state(bad_state);
    REQUIRE_FALSE(bad_encoded.has_value());
    CHECK(bad_encoded.error() == StorySaveError::InvalidIdentifier);

    StorySaveState bad_enum = capture_story_state(scenario, flags, dialogue, cursor);
    bad_enum.cursor.status = static_cast<DialogueStatus>(200);
    const auto bad_enum_encoded = encode_story_state(bad_enum);
    REQUIRE_FALSE(bad_enum_encoded.has_value());
    CHECK(bad_enum_encoded.error() == StorySaveError::InvalidState);
}

} // namespace
