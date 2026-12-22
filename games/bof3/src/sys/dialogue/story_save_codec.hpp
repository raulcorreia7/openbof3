#pragma once

#include <engine/base/record.hpp>

#include "story_save.hpp"

#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace bof3::story_save_detail {

bool valid_status(DialogueStatus status) noexcept;
bool valid_block(DialogueBlock block) noexcept;
bool valid_cursor(const DialogueCursor& cursor) noexcept;
bool valid_named_identifier(std::string_view key) noexcept;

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

std::vector<byte> build_payload(const StorySaveState& state);
std::expected<StorySaveState, StorySaveError> decode_body(std::span<const byte> payload);
[[nodiscard]] StorySaveError archive_error(core::record_error error) noexcept;

} // namespace bof3::story_save_detail
