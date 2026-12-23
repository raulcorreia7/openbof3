#pragma once

// Opt-in dialogue pack loading for the OpenBOF campaign. A pack becomes a
// dialogue pack by shipping dialogue.toml at its root; localized keys come
// from the SDK locales/<locale>.toml layer convention. Loading validates
// everything without touching world or preview state.

#include <bof3/dialogue.hpp>
#include <bof3/types.hpp>
#include <engine/base/io/vfs.hpp>

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {

inline constexpr std::string_view kDialogueStoryPath = "dialogue.toml";
inline constexpr std::string_view kDialogueLocaleDirectory = "locales";

inline constexpr usize kDefaultMaxDialogueStoryBytes = 64u * 1024u;
inline constexpr usize kDefaultMaxDialogueLocaleBytes = 256u * 1024u;

struct DialoguePackLimits {
    usize max_story_bytes = kDefaultMaxDialogueStoryBytes;
    usize max_locale_bytes = kDefaultMaxDialogueLocaleBytes;
};

// One selected pack layer in dependency order. files is the pack root provider
// (directory, archive, or aliased mount). Later layers override locale keys.
struct DialoguePackLayer {
    std::string_view pack_id;
    const io::Mount* files{};
};

// Explicit pack choice. An empty pack_id disables the dialogue preview.
struct DialoguePackSelection {
    std::string pack_id;
    std::string locale{"en"};
};

struct DialogueTextEntry {
    std::string key;
    std::string text;

    bool operator==(const DialogueTextEntry&) const = default;
};

// Flattened localized text table sorted by key. Views borrow its values until
// a successful reload replaces the table.
struct DialogueTextTable {
    std::vector<DialogueTextEntry> entries;

    [[nodiscard]] std::string_view find(std::string_view key) const noexcept;
    [[nodiscard]] bool empty() const noexcept { return entries.empty(); }
};

struct DialoguePack {
    std::string pack_id;
    std::string story_path;
    std::string locale;
    std::string story_source;
    DialogueStory story;
    DialogueTextTable texts;
};

// Reads the selected pack's dialogue.toml and merges locales/<locale>.toml from
// the supplied layers in order. Validates story structure and every referenced
// localized key; no world or preview state is modified.
[[nodiscard]] std::expected<DialoguePack, std::string> LoadDialoguePack(std::span<const DialoguePackLayer> layers,
                                                                        const DialoguePackSelection& selection,
                                                                        DialoguePackLimits limits = {});

} // namespace bof3
