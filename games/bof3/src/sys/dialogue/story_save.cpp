#include "story_save.hpp"

#include <foundation/base/bytes.hpp>
#include <foundation/base/record.hpp>

#include <algorithm>
#include <bit>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace bof3 {
namespace {

using foundation::base::append_le;
using foundation::base::append_record;
using foundation::base::byte_reader;
using foundation::base::read_record;
using foundation::base::record_contract;
using foundation::base::record_error;

static_assert(story_save_header_size == foundation::base::record_header_size);

constexpr usize scenario_variable_bytes = sizeof(u32);
constexpr usize flag_word_bytes = sizeof(u64);
constexpr usize named_flag_bytes = sizeof(u64) + 1u + sizeof(u8);
constexpr usize named_variable_bytes = sizeof(u64) + 1u + sizeof(i64);

bool all_ascii_digits(std::string_view key) noexcept {
    if (key.empty()) return false;
    return std::ranges::all_of(key, [](char ch) noexcept { return ch >= '0' && ch <= '9'; });
}

bool valid_named_identifier(std::string_view key) noexcept {
    return !key.empty() && !all_ascii_digits(key);
}

bool valid_status(DialogueStatus status) noexcept {
    switch (status) {
    case DialogueStatus::Empty:
    case DialogueStatus::Active:
    case DialogueStatus::Ended:
    case DialogueStatus::Blocked:
        return true;
    }
    return false;
}

bool valid_block(DialogueBlock block) noexcept {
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

bool valid_cursor(const DialogueCursor& cursor) noexcept {
    if (!valid_status(cursor.status) || !valid_block(cursor.blocked)) return false;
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

template <class Entry> bool valid_named_entries(const std::vector<Entry>& entries) noexcept {
    std::string_view previous;
    bool have_previous = false;
    for (const Entry& entry : entries) {
        const std::string_view key = entry.key;
        if (!valid_named_identifier(key)) return false;
        if (have_previous && !(previous < key)) return false;
        previous = key;
        have_previous = true;
    }
    return true;
}

bool read_u8(byte_reader& reader, u8& value) noexcept {
    const auto bits = reader.le<u8>();
    if (!bits) return false;
    value = *bits;
    return true;
}

bool read_u32(byte_reader& reader, u32& value) noexcept {
    const auto bits = reader.le<u32>();
    if (!bits) return false;
    value = *bits;
    return true;
}

bool read_u64(byte_reader& reader, u64& value) noexcept {
    const auto bits = reader.le<u64>();
    if (!bits) return false;
    value = *bits;
    return true;
}

bool read_i32(byte_reader& reader, i32& value) noexcept {
    u32 bits = 0;
    if (!read_u32(reader, bits)) return false;
    value = std::bit_cast<i32>(bits);
    return true;
}

bool read_i64(byte_reader& reader, i64& value) noexcept {
    u64 bits = 0;
    if (!read_u64(reader, bits)) return false;
    value = std::bit_cast<i64>(bits);
    return true;
}

bool read_count(byte_reader& reader, usize minimum_bytes, usize& count) noexcept {
    u64 encoded = 0;
    if (!read_u64(reader, encoded) || minimum_bytes == 0) return false;
    if (encoded > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    if (encoded > static_cast<u64>(reader.remaining() / minimum_bytes)) return false;
    count = static_cast<usize>(encoded);
    return true;
}

bool read_string(byte_reader& reader, std::string& out) {
    u64 length = 0;
    if (!read_u64(reader, length)) return false;
    if (length > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    if (length > static_cast<u64>(reader.remaining())) return false;
    const auto bytes = reader.take(static_cast<usize>(length));
    if (!bytes) return false;
    if (bytes->empty()) {
        out.clear();
    } else {
        out.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    }
    return true;
}

void append_string(std::vector<byte>& out, std::string_view text) {
    append_le<u64>(out, static_cast<u64>(text.size()));
    for (const char ch : text) out.push_back(static_cast<byte>(static_cast<u8>(ch)));
}

std::vector<byte> build_payload(const StorySaveState& state) {
    std::vector<byte> payload;
    const ScenarioState& scenario = state.scenario;
    append_le<u32>(payload, std::bit_cast<u32>(scenario.scenario_id));
    append_le<u32>(payload, scenario.flags);
    append_le<u32>(payload, scenario.mode);
    append_le<u32>(payload, scenario.staged_actor_slot);
    append_le<u32>(payload, std::bit_cast<u32>(scenario.step));
    append_le<u32>(payload, scenario.sub_step);
    append_le<u32>(payload, scenario.timer);
    append_le<u32>(payload, scenario.last_encounter_steps);

    append_le<u64>(payload, static_cast<u64>(scenario.variables.size()));
    for (const i32 value : scenario.variables) append_le<u32>(payload, std::bit_cast<u32>(value));

    append_le<u64>(payload, static_cast<u64>(state.flag_words.size()));
    for (const u64 word : state.flag_words) append_le<u64>(payload, word);

    append_le<u64>(payload, static_cast<u64>(state.named_flags.size()));
    for (const auto& entry : state.named_flags) {
        append_string(payload, entry.key);
        append_le<u8>(payload, entry.value ? 1u : 0u);
    }

    append_le<u64>(payload, static_cast<u64>(state.named_variables.size()));
    for (const auto& entry : state.named_variables) {
        append_string(payload, entry.key);
        append_le<u64>(payload, std::bit_cast<u64>(entry.value));
    }

    append_string(payload, state.cursor.story);
    append_string(payload, state.cursor.node);
    append_le<u8>(payload, static_cast<u8>(state.cursor.status));
    append_le<u8>(payload, static_cast<u8>(state.cursor.blocked));
    return payload;
}

bool read_scenario(byte_reader& reader, ScenarioState& scenario) noexcept {
    return read_i32(reader, scenario.scenario_id) && read_u32(reader, scenario.flags) &&
           read_u32(reader, scenario.mode) && read_u32(reader, scenario.staged_actor_slot) &&
           read_i32(reader, scenario.step) && read_u32(reader, scenario.sub_step) && read_u32(reader, scenario.timer) &&
           read_u32(reader, scenario.last_encounter_steps);
}

bool read_scenario_variables(byte_reader& reader, ScenarioState& scenario) {
    usize count = 0;
    if (!read_count(reader, scenario_variable_bytes, count)) return false;
    scenario.variables.reserve(count);
    for (usize i = 0; i < count; ++i) {
        i32 value = 0;
        if (!read_i32(reader, value)) return false;
        scenario.variables.push_back(value);
    }
    return true;
}

bool read_flag_words(byte_reader& reader, std::vector<u64>& words) {
    usize count = 0;
    if (!read_count(reader, flag_word_bytes, count)) return false;
    words.reserve(count);
    for (usize i = 0; i < count; ++i) {
        u64 word = 0;
        if (!read_u64(reader, word)) return false;
        words.push_back(word);
    }
    return true;
}

bool read_named_flags(byte_reader& reader, std::vector<DialogueState::NamedFlag>& flags) {
    usize count = 0;
    if (!read_count(reader, named_flag_bytes, count)) return false;
    flags.reserve(count);
    for (usize i = 0; i < count; ++i) {
        std::string key;
        if (!read_string(reader, key)) return false;
        u8 value = 0;
        if (!read_u8(reader, value) || value > 1u) return false;
        flags.push_back({std::move(key), value != 0u});
    }
    return true;
}

bool read_named_variables(byte_reader& reader, std::vector<DialogueState::NamedVariable>& variables) {
    usize count = 0;
    if (!read_count(reader, named_variable_bytes, count)) return false;
    variables.reserve(count);
    for (usize i = 0; i < count; ++i) {
        std::string key;
        if (!read_string(reader, key)) return false;
        i64 value = 0;
        if (!read_i64(reader, value)) return false;
        variables.push_back({std::move(key), value});
    }
    return true;
}

std::expected<StorySaveState, StorySaveError> decode_body(std::span<const byte> payload) {
    byte_reader reader{payload};
    StorySaveState state;
    if (!read_scenario(reader, state.scenario) || !read_scenario_variables(reader, state.scenario) ||
        !read_flag_words(reader, state.flag_words) || !read_named_flags(reader, state.named_flags) ||
        !read_named_variables(reader, state.named_variables)) {
        return std::unexpected(StorySaveError::Malformed);
    }
    if (!read_string(reader, state.cursor.story) || !read_string(reader, state.cursor.node)) {
        return std::unexpected(StorySaveError::Malformed);
    }
    u8 status = 0;
    u8 blocked = 0;
    if (!read_u8(reader, status) || !read_u8(reader, blocked)) return std::unexpected(StorySaveError::Malformed);
    state.cursor.status = static_cast<DialogueStatus>(status);
    state.cursor.blocked = static_cast<DialogueBlock>(blocked);
    if (!valid_status(state.cursor.status) || !valid_block(state.cursor.blocked)) {
        return std::unexpected(StorySaveError::Malformed);
    }
    if (reader.remaining() != 0) return std::unexpected(StorySaveError::Malformed);
    if (!valid_named_entries(state.named_flags) || !valid_named_entries(state.named_variables)) {
        return std::unexpected(StorySaveError::InvalidIdentifier);
    }
    if (!valid_cursor(state.cursor)) return std::unexpected(StorySaveError::InvalidCursor);
    return state;
}

[[nodiscard]] StorySaveError archive_error(record_error error) noexcept {
    switch (error) {
    case record_error::truncated:
        return StorySaveError::Truncated;
    case record_error::bad_tag:
        return StorySaveError::BadMagic;
    case record_error::unsupported_version:
        return StorySaveError::UnsupportedVersion;
    case record_error::size_mismatch:
        return StorySaveError::SizeMismatch;
    case record_error::checksum_mismatch:
        return StorySaveError::ChecksumMismatch;
    }
    return StorySaveError::Malformed;
}

template <class Registry, class Entry>
bool all_registered(const Registry& registry, const std::vector<Entry>& entries) noexcept {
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

StorySaveState capture_story_state(const ScenarioState& scenario, const FlagStore& flags, const DialogueState& dialogue,
                                   const DialogueCursor& cursor) {
    StorySaveState state;
    state.scenario = scenario;
    state.flag_words = flags.words;
    const auto named_flags = dialogue.named_flags();
    state.named_flags.assign(named_flags.begin(), named_flags.end());
    const auto named_variables = dialogue.named_variables();
    state.named_variables.assign(named_variables.begin(), named_variables.end());
    state.cursor = cursor;
    return state;
}

std::expected<StoryArchive, StorySaveError> encode_story_state(const StorySaveState& state) {
    if (!valid_named_entries(state.named_flags) || !valid_named_entries(state.named_variables)) {
        return std::unexpected(StorySaveError::InvalidIdentifier);
    }
    if (!valid_cursor(state.cursor)) {
        return std::unexpected(StorySaveError::InvalidState);
    }

    const auto payload = build_payload(state);
    StoryArchive archive;
    append_record(archive, record_contract{story_save_magic, story_save_version}, payload);
    return archive;
}

std::expected<StorySaveState, StorySaveError> decode_story_state(std::span<const byte> bytes) {
    const auto payload = read_record(bytes, record_contract{story_save_magic, story_save_version});
    if (!payload) return std::unexpected(archive_error(payload.error()));
    return decode_body(*payload);
}

StorySaveError apply_story_state(StorySaveState state, ScenarioState& scenario, FlagStore& flags,
                                 DialogueState& dialogue, const DialogueStory& story, const DialogueContext& context) {
    if (!all_registered(dialogue.named_flags(), state.named_flags) ||
        !all_registered(dialogue.named_variables(), state.named_variables)) {
        return StorySaveError::UnknownIdentifier;
    }
    DialogueRunner runner(story, context);
    if (!runner.resume(state.cursor)) return StorySaveError::InvalidCursor;

    std::vector<DialogueWrite> writes;
    writes.reserve(state.named_flags.size() + state.named_variables.size());
    for (const auto& entry : state.named_flags) {
        writes.push_back({.key = entry.key, .kind = DialogueValueKind::Flag, .flag = entry.value});
    }
    for (const auto& entry : state.named_variables) {
        writes.push_back({.value = entry.value, .key = entry.key, .kind = DialogueValueKind::Variable});
    }
    if (!dialogue.commit(writes)) return StorySaveError::InvalidState;

    std::swap(scenario, state.scenario);
    std::swap(flags.words, state.flag_words);
    return StorySaveError::None;
}

StorySaveError restore_story_state(std::span<const byte> bytes, ScenarioState& scenario, FlagStore& flags,
                                   DialogueState& dialogue, const DialogueStory& story,
                                   const DialogueContext& context) {
    auto decoded = decode_story_state(bytes);
    if (!decoded) return decoded.error();
    return apply_story_state(std::move(*decoded), scenario, flags, dialogue, story, context);
}

} // namespace bof3
