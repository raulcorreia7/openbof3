#pragma once

#include <engine/base/record.hpp>

#include "story_save.hpp"

#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace bof3::story_save_detail {

bool ValidStatus(DialogueStatus status) noexcept;
bool ValidBlock(DialogueBlock block) noexcept;
bool ValidCursor(const DialogueCursor& cursor) noexcept;
bool ValidNamedIdentifier(std::string_view key) noexcept;

template <class Entry> bool ValidNamedEntries(const std::vector<Entry>& entries) noexcept {
    std::string_view previous;
    bool have_previous = false;
    for (const Entry& entry : entries) {
        const std::string_view key = entry.key;
        if (!ValidNamedIdentifier(key)) return false;
        if (have_previous && !(previous < key)) return false;
        previous = key;
        have_previous = true;
    }
    return true;
}

std::vector<byte> BuildPayload(const StorySaveState& state);
std::expected<StorySaveState, StorySaveError> DecodeBody(std::span<const byte> payload);
[[nodiscard]] StorySaveError ArchiveError(core::RecordError error) noexcept;

} // namespace bof3::story_save_detail
