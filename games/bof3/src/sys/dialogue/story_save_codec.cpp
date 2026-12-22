#include "story_save_codec.hpp"

#include <engine/base/bytes.hpp>

#include <bit>
#include <limits>
#include <string>
#include <utility>

namespace bof3::story_save_detail {
namespace {

using core::AppendLe;
using core::ByteReader;
using core::RecordError;

constexpr usize kScenarioVariableBytes = sizeof(u32);
constexpr usize kFlagWordBytes = sizeof(u64);
constexpr usize kNamedFlagBytes = sizeof(u64) + 1u + sizeof(u8);
constexpr usize kNamedVariableBytes = sizeof(u64) + 1u + sizeof(i64);

template <class T> bool ReadLe(ByteReader& reader, T& value) noexcept {
    const auto bits = reader.Le<T>();
    if (!bits) return false;
    value = *bits;
    return true;
}

template <class Signed, class Unsigned> bool ReadSigned(ByteReader& reader, Signed& value) noexcept {
    Unsigned bits = 0;
    if (!ReadLe(reader, bits)) return false;
    value = std::bit_cast<Signed>(bits);
    return true;
}

bool ReadCount(ByteReader& reader, usize minimum_bytes, usize& count) noexcept {
    u64 encoded = 0;
    if (!ReadLe(reader, encoded) || minimum_bytes == 0) return false;
    if (encoded > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    if (encoded > static_cast<u64>(reader.Remaining() / minimum_bytes)) return false;
    count = static_cast<usize>(encoded);
    return true;
}

bool ReadString(ByteReader& reader, std::string& out) {
    u64 length = 0;
    if (!ReadLe(reader, length)) return false;
    if (length > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    if (length > static_cast<u64>(reader.Remaining())) return false;
    const auto bytes = reader.Take(static_cast<usize>(length));
    if (!bytes) return false;
    if (bytes->empty()) {
        out.clear();
    } else {
        out.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    }
    return true;
}

void AppendString(std::vector<byte>& out, std::string_view text) {
    AppendLe<u64>(out, static_cast<u64>(text.size()));
    for (const char ch : text) out.push_back(static_cast<byte>(static_cast<u8>(ch)));
}

bool ReadScenario(ByteReader& reader, ScenarioState& scenario) noexcept {
    return ReadSigned<i32, u32>(reader, scenario.scenario_id) && ReadLe(reader, scenario.flags) &&
           ReadLe(reader, scenario.mode) && ReadLe(reader, scenario.staged_actor_slot) &&
           ReadSigned<i32, u32>(reader, scenario.step) && ReadLe(reader, scenario.sub_step) &&
           ReadLe(reader, scenario.timer) && ReadLe(reader, scenario.last_encounter_steps);
}

bool ReadScenarioVariables(ByteReader& reader, ScenarioState& scenario) {
    usize count = 0;
    if (!ReadCount(reader, kScenarioVariableBytes, count)) return false;
    scenario.variables.reserve(count);
    for (usize i = 0; i < count; ++i) {
        i32 value = 0;
        if (!ReadSigned<i32, u32>(reader, value)) return false;
        scenario.variables.push_back(value);
    }
    return true;
}

bool ReadFlagWords(ByteReader& reader, std::vector<u64>& words) {
    usize count = 0;
    if (!ReadCount(reader, kFlagWordBytes, count)) return false;
    words.reserve(count);
    for (usize i = 0; i < count; ++i) {
        u64 word = 0;
        if (!ReadLe(reader, word)) return false;
        words.push_back(word);
    }
    return true;
}

bool ReadNamedFlags(ByteReader& reader, std::vector<DialogueState::NamedFlag>& flags) {
    usize count = 0;
    if (!ReadCount(reader, kNamedFlagBytes, count)) return false;
    flags.reserve(count);
    for (usize i = 0; i < count; ++i) {
        std::string key;
        if (!ReadString(reader, key)) return false;
        u8 value = 0;
        if (!ReadLe(reader, value) || value > 1u) return false;
        flags.push_back({std::move(key), value != 0u});
    }
    return true;
}

bool ReadNamedVariables(ByteReader& reader, std::vector<DialogueState::NamedVariable>& variables) {
    usize count = 0;
    if (!ReadCount(reader, kNamedVariableBytes, count)) return false;
    variables.reserve(count);
    for (usize i = 0; i < count; ++i) {
        std::string key;
        if (!ReadString(reader, key)) return false;
        i64 value = 0;
        if (!ReadSigned<i64, u64>(reader, value)) return false;
        variables.push_back({std::move(key), value});
    }
    return true;
}

bool ReadCursor(ByteReader& reader, DialogueCursor& cursor) {
    if (!ReadString(reader, cursor.story) || !ReadString(reader, cursor.node)) return false;
    u8 status = 0;
    u8 blocked = 0;
    if (!ReadLe(reader, status) || !ReadLe(reader, blocked)) return false;
    cursor.status = static_cast<DialogueStatus>(status);
    cursor.blocked = static_cast<DialogueBlock>(blocked);
    return ValidStatus(cursor.status) && ValidBlock(cursor.blocked);
}

} // namespace

std::vector<byte> BuildPayload(const StorySaveState& state) {
    std::vector<byte> payload;
    const ScenarioState& scenario = state.scenario;
    AppendLe<u32>(payload, std::bit_cast<u32>(scenario.scenario_id));
    AppendLe<u32>(payload, scenario.flags);
    AppendLe<u32>(payload, scenario.mode);
    AppendLe<u32>(payload, scenario.staged_actor_slot);
    AppendLe<u32>(payload, std::bit_cast<u32>(scenario.step));
    AppendLe<u32>(payload, scenario.sub_step);
    AppendLe<u32>(payload, scenario.timer);
    AppendLe<u32>(payload, scenario.last_encounter_steps);

    AppendLe<u64>(payload, static_cast<u64>(scenario.variables.size()));
    for (const i32 value : scenario.variables) AppendLe<u32>(payload, std::bit_cast<u32>(value));

    AppendLe<u64>(payload, static_cast<u64>(state.flag_words.size()));
    for (const u64 word : state.flag_words) AppendLe<u64>(payload, word);

    AppendLe<u64>(payload, static_cast<u64>(state.named_flags.size()));
    for (const auto& entry : state.named_flags) {
        AppendString(payload, entry.key);
        AppendLe<u8>(payload, entry.value ? 1u : 0u);
    }

    AppendLe<u64>(payload, static_cast<u64>(state.named_variables.size()));
    for (const auto& entry : state.named_variables) {
        AppendString(payload, entry.key);
        AppendLe<u64>(payload, std::bit_cast<u64>(entry.value));
    }

    AppendString(payload, state.cursor.story);
    AppendString(payload, state.cursor.node);
    AppendLe<u8>(payload, static_cast<u8>(state.cursor.status));
    AppendLe<u8>(payload, static_cast<u8>(state.cursor.blocked));
    return payload;
}

std::expected<StorySaveState, StorySaveError> DecodeBody(std::span<const byte> payload) {
    ByteReader reader{payload};
    StorySaveState state;
    if (!ReadScenario(reader, state.scenario) || !ReadScenarioVariables(reader, state.scenario) ||
        !ReadFlagWords(reader, state.flag_words) || !ReadNamedFlags(reader, state.named_flags) ||
        !ReadNamedVariables(reader, state.named_variables) || !ReadCursor(reader, state.cursor) ||
        reader.Remaining() != 0) {
        return std::unexpected(StorySaveError::Malformed);
    }
    if (!ValidNamedEntries(state.named_flags) || !ValidNamedEntries(state.named_variables)) {
        return std::unexpected(StorySaveError::InvalidIdentifier);
    }
    if (!ValidCursor(state.cursor)) return std::unexpected(StorySaveError::InvalidCursor);
    return state;
}

StorySaveError ArchiveError(RecordError error) noexcept {
    switch (error) {
    case RecordError::Truncated:
        return StorySaveError::Truncated;
    case RecordError::BadTag:
        return StorySaveError::BadMagic;
    case RecordError::UnsupportedVersion:
        return StorySaveError::UnsupportedVersion;
    case RecordError::SizeMismatch:
        return StorySaveError::SizeMismatch;
    case RecordError::ChecksumMismatch:
        return StorySaveError::ChecksumMismatch;
    }
    return StorySaveError::Malformed;
}

} // namespace bof3::story_save_detail
