#include "story_save.hpp"

#include <engine/base/record.hpp>

#include "story_save_codec.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace bof3 {
namespace {

using core::AppendRecord;
using core::ReadRecord;
using core::RecordContract;

static_assert(kStorySaveHeaderSize == core::kRecordHeaderSize);

bool AllAsciiDigits(std::string_view key) noexcept {
    if (key.empty()) return false;
    return std::ranges::all_of(key, [](char ch) noexcept { return ch >= '0' && ch <= '9'; });
}

template <class Registry, class Entry>
bool AllRegistered(const Registry& registry, const std::vector<Entry>& entries) noexcept {
    for (const Entry& entry : entries) {
        const std::string_view key = entry.key;
        const auto it = std::lower_bound(registry.begin(), registry.end(), key,
                                         [](const auto& candidate, std::string_view value) noexcept {
                                             return std::string_view(candidate.key) < value;
                                         });
        if (it == registry.end() || std::string_view(it->key) != key) return false;
    }
    return true;
}

} // namespace

namespace story_save_detail {

bool ValidNamedIdentifier(std::string_view key) noexcept {
    return !key.empty() && !AllAsciiDigits(key);
}

bool ValidStatus(DialogueStatus status) noexcept {
    switch (status) {
    case DialogueStatus::Empty:
    case DialogueStatus::Active:
    case DialogueStatus::Ended:
    case DialogueStatus::Blocked:
        return true;
    }
    return false;
}

bool ValidBlock(DialogueBlock block) noexcept {
    switch (block) {
    case DialogueBlock::None:
    case DialogueBlock::MalformedStory:
    case DialogueBlock::InvalidCondition:
    case DialogueBlock::InvalidEffect:
    case DialogueBlock::CommitFailed:
    case DialogueBlock::MissingNode:
    case DialogueBlock::NoBranch:
    case DialogueBlock::BranchStepLimit:
        return true;
    }
    return false;
}

bool ValidCursor(const DialogueCursor& cursor) noexcept {
    if (!ValidStatus(cursor.status) || !ValidBlock(cursor.blocked)) return false;
    if (cursor.story.empty() || cursor.node.empty()) return false;
    switch (cursor.status) {
    case DialogueStatus::Active:
    case DialogueStatus::Ended:
        return cursor.blocked == DialogueBlock::None;
    case DialogueStatus::Blocked:
        return cursor.blocked != DialogueBlock::None && cursor.blocked != DialogueBlock::MalformedStory;
    case DialogueStatus::Empty:
    default:
        return false;
    }
}

} // namespace story_save_detail

StorySaveState CaptureStoryState(const ScenarioState& scenario, const FlagStore& flags, const DialogueState& dialogue,
                                 const DialogueCursor& cursor) {
    StorySaveState state;
    state.scenario = scenario;
    state.flag_words = flags.words;
    const auto named_flags = dialogue.NamedFlags();
    state.named_flags.assign(named_flags.begin(), named_flags.end());
    const auto named_variables = dialogue.NamedVariables();
    state.named_variables.assign(named_variables.begin(), named_variables.end());
    state.cursor = cursor;
    return state;
}

std::expected<StoryArchive, StorySaveError> EncodeStoryState(const StorySaveState& state) {
    if (!story_save_detail::ValidNamedEntries(state.named_flags) ||
        !story_save_detail::ValidNamedEntries(state.named_variables)) {
        return std::unexpected(StorySaveError::InvalidIdentifier);
    }
    if (!story_save_detail::ValidCursor(state.cursor)) {
        return std::unexpected(StorySaveError::InvalidState);
    }

    const auto payload = story_save_detail::BuildPayload(state);
    StoryArchive archive;
    AppendRecord(archive, RecordContract{kStorySaveMagic, kStorySaveVersion}, payload);
    return archive;
}

std::expected<StorySaveState, StorySaveError> DecodeStoryState(std::span<const byte> bytes) {
    const auto payload = ReadRecord(bytes, RecordContract{kStorySaveMagic, kStorySaveVersion});
    if (!payload) return std::unexpected(story_save_detail::ArchiveError(payload.error()));
    return story_save_detail::DecodeBody(*payload);
}

StorySaveError ApplyStoryState(StorySaveState state, ScenarioState& scenario, FlagStore& flags, DialogueState& dialogue,
                               const DialogueStory& story, const DialogueContext& context) {
    if (!AllRegistered(dialogue.NamedFlags(), state.named_flags) ||
        !AllRegistered(dialogue.NamedVariables(), state.named_variables)) {
        return StorySaveError::UnknownIdentifier;
    }
    DialogueRunner runner(story, context);
    if (!runner.Resume(state.cursor)) return StorySaveError::InvalidCursor;

    std::vector<DialogueWrite> writes;
    writes.reserve(state.named_flags.size() + state.named_variables.size());
    for (const auto& entry : state.named_flags) {
        writes.push_back({.key = entry.key, .kind = DialogueValueKind::Flag, .flag = entry.value});
    }
    for (const auto& entry : state.named_variables) {
        writes.push_back({.value = entry.value, .key = entry.key, .kind = DialogueValueKind::Variable});
    }
    if (!dialogue.Commit(writes)) return StorySaveError::InvalidState;

    std::swap(scenario, state.scenario);
    std::swap(flags.words, state.flag_words);
    return StorySaveError::None;
}

StorySaveError RestoreStoryState(std::span<const byte> bytes, ScenarioState& scenario, FlagStore& flags,
                                 DialogueState& dialogue, const DialogueStory& story, const DialogueContext& context) {
    auto decoded = DecodeStoryState(bytes);
    if (!decoded) return decoded.error();
    return ApplyStoryState(std::move(*decoded), scenario, flags, dialogue, story, context);
}

} // namespace bof3
