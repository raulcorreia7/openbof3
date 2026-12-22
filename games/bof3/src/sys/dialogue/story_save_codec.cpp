#include "story_save_codec.hpp"

#include <engine/base/bytes.hpp>

#include <bit>
#include <limits>
#include <string>
#include <utility>

namespace bof3::story_save_detail {
namespace {

using core::append_le;
using core::byte_reader;
using core::record_error;

constexpr usize scenario_variable_bytes = sizeof(u32);
constexpr usize flag_word_bytes = sizeof(u64);
constexpr usize named_flag_bytes = sizeof(u64) + 1u + sizeof(u8);
constexpr usize named_variable_bytes = sizeof(u64) + 1u + sizeof(i64);

template <class T> bool read_le(byte_reader& reader, T& value) noexcept {
    const auto bits = reader.le<T>();
    if (!bits) return false;
    value = *bits;
    return true;
}

template <class Signed, class Unsigned> bool read_signed(byte_reader& reader, Signed& value) noexcept {
    Unsigned bits = 0;
    if (!read_le(reader, bits)) return false;
    value = std::bit_cast<Signed>(bits);
    return true;
}

bool read_count(byte_reader& reader, usize minimum_bytes, usize& count) noexcept {
    u64 encoded = 0;
    if (!read_le(reader, encoded) || minimum_bytes == 0) return false;
    if (encoded > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    if (encoded > static_cast<u64>(reader.remaining() / minimum_bytes)) return false;
    count = static_cast<usize>(encoded);
    return true;
}

bool read_string(byte_reader& reader, std::string& out) {
    u64 length = 0;
    if (!read_le(reader, length)) return false;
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

bool read_scenario(byte_reader& reader, ScenarioState& scenario) noexcept {
    return read_signed<i32, u32>(reader, scenario.scenario_id) && read_le(reader, scenario.flags) &&
           read_le(reader, scenario.mode) && read_le(reader, scenario.staged_actor_slot) &&
           read_signed<i32, u32>(reader, scenario.step) && read_le(reader, scenario.sub_step) &&
           read_le(reader, scenario.timer) && read_le(reader, scenario.last_encounter_steps);
}

bool read_scenario_variables(byte_reader& reader, ScenarioState& scenario) {
    usize count = 0;
    if (!read_count(reader, scenario_variable_bytes, count)) return false;
    scenario.variables.reserve(count);
    for (usize i = 0; i < count; ++i) {
        i32 value = 0;
        if (!read_signed<i32, u32>(reader, value)) return false;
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
        if (!read_le(reader, word)) return false;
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
        if (!read_le(reader, value) || value > 1u) return false;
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
        if (!read_signed<i64, u64>(reader, value)) return false;
        variables.push_back({std::move(key), value});
    }
    return true;
}

bool read_cursor(byte_reader& reader, DialogueCursor& cursor) {
    if (!read_string(reader, cursor.story) || !read_string(reader, cursor.node)) return false;
    u8 status = 0;
    u8 blocked = 0;
    if (!read_le(reader, status) || !read_le(reader, blocked)) return false;
    cursor.status = static_cast<DialogueStatus>(status);
    cursor.blocked = static_cast<DialogueBlock>(blocked);
    return valid_status(cursor.status) && valid_block(cursor.blocked);
}

} // namespace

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

std::expected<StorySaveState, StorySaveError> decode_body(std::span<const byte> payload) {
    byte_reader reader{payload};
    StorySaveState state;
    if (!read_scenario(reader, state.scenario) || !read_scenario_variables(reader, state.scenario) ||
        !read_flag_words(reader, state.flag_words) || !read_named_flags(reader, state.named_flags) ||
        !read_named_variables(reader, state.named_variables) || !read_cursor(reader, state.cursor) ||
        reader.remaining() != 0) {
        return std::unexpected(StorySaveError::Malformed);
    }
    if (!valid_named_entries(state.named_flags) || !valid_named_entries(state.named_variables)) {
        return std::unexpected(StorySaveError::InvalidIdentifier);
    }
    if (!valid_cursor(state.cursor)) return std::unexpected(StorySaveError::InvalidCursor);
    return state;
}

StorySaveError archive_error(record_error error) noexcept {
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

} // namespace bof3::story_save_detail
