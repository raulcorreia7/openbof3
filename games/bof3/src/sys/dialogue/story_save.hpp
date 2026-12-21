#pragma once

// I/O-free versioned encoding for dialogue story progress: ScenarioState,
// stock FlagStore bits, registered named flags/variables and the runner
// cursor. FlagStore::script_vars stays out because ScenarioState.variables is
// authoritative. Callers own storage.

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "../flags.hpp"
#include "dialogue_state.hpp"

#include <expected>
#include <span>
#include <vector>

namespace bof3 {

enum class StorySaveError : u8 {
    None,
    Truncated,
    BadMagic,
    UnsupportedVersion,
    SizeMismatch,
    ChecksumMismatch,
    Malformed,
    InvalidIdentifier,
    UnknownIdentifier,
    InvalidState,
    InvalidCursor,
};

inline constexpr u32 story_save_magic = 0x54533342u; // "B3ST" bytes in little-endian order
inline constexpr u32 story_save_version = 1u;
inline constexpr usize story_save_header_size = 4u + 4u + 8u + 4u;

using StoryArchive = std::vector<byte>;

struct StorySaveState {
    ScenarioState scenario;
    std::vector<u64> flag_words;
    std::vector<DialogueState::NamedFlag> named_flags;
    std::vector<DialogueState::NamedVariable> named_variables;
    DialogueCursor cursor;
};

[[nodiscard]] StorySaveState capture_story_state(const ScenarioState& scenario, const FlagStore& flags,
                                                 const DialogueState& dialogue, const DialogueCursor& cursor);
[[nodiscard]] std::expected<StoryArchive, StorySaveError> encode_story_state(const StorySaveState& state);
[[nodiscard]] std::expected<StorySaveState, StorySaveError> decode_story_state(std::span<const byte> bytes);

// Validates named identifiers, registry presence and runner.resume against
// story/context before committing. Registered names absent from the archive
// keep their live values.
[[nodiscard]] StorySaveError apply_story_state(StorySaveState state, ScenarioState& scenario, FlagStore& flags,
                                               DialogueState& dialogue, const DialogueStory& story,
                                               const DialogueContext& context);
[[nodiscard]] StorySaveError restore_story_state(std::span<const byte> bytes, ScenarioState& scenario, FlagStore& flags,
                                                 DialogueState& dialogue, const DialogueStory& story,
                                                 const DialogueContext& context);

} // namespace bof3
