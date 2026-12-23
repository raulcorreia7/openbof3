#include "dialogue_pack.hpp"

#include <bof3/dialogue.hpp>
#include <bof3/types.hpp>
#include <engine/base/io/vfs.hpp>

#include "dialogue_data.hpp"

#include <algorithm>
#include <expected>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

constexpr u32 kMaxLocaleDepth = 32u;

bool ValidLocale(std::string_view locale) noexcept {
    if (locale.empty()) return false;
    return std::ranges::all_of(locale, [](char ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' ||
               ch == '_';
    });
}

std::string LocaleFile(std::string_view locale) {
    std::string path{kDialogueLocaleDirectory};
    path += '/';
    path.append(locale);
    path += ".toml";
    return path;
}

void CollectLocaleEntries(const toml::table& table, std::string_view prefix, u32 depth,
                          std::vector<DialogueTextEntry>& out, std::string& error) {
    if (depth > kMaxLocaleDepth) {
        error = "locale tables nest deeper than " + std::to_string(kMaxLocaleDepth);
        return;
    }
    for (const auto& [key_node, value] : table) {
        const std::string_view key = key_node.str();
        if (key.empty()) {
            error = "locale contains an empty key";
            return;
        }
        if (key.contains('\0')) {
            error = "locale key contains NUL";
            return;
        }
        std::string path;
        if (prefix.empty()) {
            path.assign(key);
        } else {
            path.assign(prefix);
            path += '.';
            path.append(key);
        }
        if (const auto* child = value.as_table()) {
            CollectLocaleEntries(*child, path, depth + 1u, out, error);
            if (!error.empty()) return;
            continue;
        }
        const auto text = value.value_exact<std::string_view>();
        if (!text) {
            error = "localized key '" + path + "' must be a string";
            return;
        }
        if (text->empty()) {
            error = "localized key '" + path + "' has empty text";
            return;
        }
        if (text->contains('\0')) {
            error = "localized key '" + path + "' contains NUL";
            return;
        }
        out.push_back({std::move(path), std::string(*text)});
    }
}

std::expected<std::vector<DialogueTextEntry>, std::string> ParseLocaleLayer(std::string_view source) {
    toml::table root;
    try {
        root = toml::parse(source);
    } catch (const toml::parse_error& error) {
        return std::unexpected("malformed locale TOML: " + std::string(error.description()));
    }
    std::vector<DialogueTextEntry> entries;
    std::string error;
    CollectLocaleEntries(root, {}, 0u, entries, error);
    if (!error.empty()) return std::unexpected(std::move(error));

    std::ranges::sort(entries, {}, &DialogueTextEntry::key);
    for (usize i = 1u; i < entries.size(); ++i) {
        if (entries[i - 1u].key == entries[i].key) {
            return std::unexpected("duplicate localized key '" + entries[i].key + "'");
        }
    }
    return entries;
}

void MergeTextEntries(std::vector<DialogueTextEntry>& merged, std::vector<DialogueTextEntry> layer) {
    std::vector<DialogueTextEntry> next;
    next.reserve(merged.size() + layer.size());
    usize existing = 0u;
    usize incoming = 0u;
    while (existing < merged.size() || incoming < layer.size()) {
        if (incoming == layer.size() || (existing < merged.size() && merged[existing].key < layer[incoming].key)) {
            next.push_back(std::move(merged[existing++]));
            continue;
        }
        if (existing == merged.size() || layer[incoming].key < merged[existing].key) {
            next.push_back(std::move(layer[incoming++]));
            continue;
        }
        // Later selected packs win for the same localized key.
        next.push_back(std::move(layer[incoming++]));
        ++existing;
    }
    merged = std::move(next);
}

std::expected<void, std::string> RequireText(const DialogueTextTable& texts, std::string_view key,
                                             std::string_view node, std::string_view locale) {
    if (!texts.find(key).empty()) return {};
    return std::unexpected("missing localized key '" + std::string(key) + "' for node '" + std::string(node) +
                           "' in locale '" + std::string(locale) + "'");
}

std::expected<void, std::string> ValidateTexts(const DialogueStory& story, const DialogueTextTable& texts,
                                               std::string_view locale) {
    for (const DialogueNode& node : story.nodes) {
        if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
            if (auto result = RequireText(texts, line->text_key, node.id, locale); !result) return result;
            if (!line->speaker_key.empty()) {
                if (auto result = RequireText(texts, line->speaker_key, node.id, locale); !result) return result;
            }
            continue;
        }
        if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
            if (auto result = RequireText(texts, choices->prompt_key, node.id, locale); !result) return result;
            for (const DialogueChoice& choice : choices->choices) {
                if (auto result = RequireText(texts, choice.text_key, node.id, locale); !result) return result;
            }
            continue;
        }
        if (const auto* ending = std::get_if<DialogueEnd>(&node.body)) {
            if (auto result = RequireText(texts, ending->ending_key, node.id, locale); !result) return result;
        }
    }
    return {};
}

std::expected<const DialoguePackLayer*, std::string> SelectDialogueLayer(std::span<const DialoguePackLayer> layers,
                                                                         std::string_view pack_id) {
    const DialoguePackLayer* chosen = nullptr;
    for (const DialoguePackLayer& layer : layers) {
        if (layer.pack_id != pack_id) continue;
        if (chosen != nullptr) return std::unexpected("duplicate dialogue pack id '" + std::string(pack_id) + "'");
        chosen = &layer;
    }
    if (chosen == nullptr) return std::unexpected("dialogue pack '" + std::string(pack_id) + "' is not selected");
    if (chosen->files == nullptr) return std::unexpected("dialogue pack '" + std::string(pack_id) + "' has no files");
    return chosen;
}

std::expected<DialogueTextTable, std::string> LoadMergedLocaleTexts(std::span<const DialoguePackLayer> layers,
                                                                    const DialoguePackSelection& selection,
                                                                    usize max_locale_bytes) {
    const std::string text_path = LocaleFile(selection.locale);
    DialogueTextTable texts;
    usize locale_layers = 0u;
    for (const DialoguePackLayer& layer : layers) {
        if (layer.files == nullptr) continue;
        auto source = io::ReadText(*layer.files, text_path, max_locale_bytes);
        if (!source) {
            const auto error = source.error();
            if (error == io::VfsError::NotFound) continue;
            return std::unexpected("cannot read '" + std::string(layer.pack_id) + "/" + text_path +
                                   "': " + std::string(io::VfsErrorName(error)));
        }
        auto entries = ParseLocaleLayer(*source);
        if (!entries) {
            return std::unexpected(std::string(layer.pack_id) + "/" + text_path + ": " + entries.error());
        }
        MergeTextEntries(texts.entries, std::move(*entries));
        ++locale_layers;
    }
    if (locale_layers == 0u) {
        return std::unexpected("dialogue pack '" + selection.pack_id + "' has no " + text_path + " layer");
    }
    return texts;
}

} // namespace

std::string_view DialogueTextTable::find(std::string_view key) const noexcept {
    const auto it = std::ranges::lower_bound(
        entries, key, std::ranges::less{}, [](const DialogueTextEntry& entry) { return std::string_view(entry.key); });
    if (it == entries.end() || std::string_view(it->key) != key) return {};
    return it->text;
}

std::expected<DialoguePack, std::string> LoadDialoguePack(std::span<const DialoguePackLayer> layers,
                                                          const DialoguePackSelection& selection,
                                                          DialoguePackLimits limits) {
    if (selection.pack_id.empty()) return std::unexpected(std::string("dialogue pack selection is empty"));
    if (!ValidLocale(selection.locale)) return std::unexpected("invalid dialogue locale '" + selection.locale + "'");
    if (limits.max_story_bytes == 0u || limits.max_locale_bytes == 0u)
        return std::unexpected(std::string("dialogue pack byte limits must be positive"));

    auto chosen = SelectDialogueLayer(layers, selection.pack_id);
    if (!chosen) return std::unexpected(chosen.error());

    const std::string story_label = selection.pack_id + "/" + std::string(kDialogueStoryPath);
    auto story_source = io::ReadText(*(*chosen)->files, kDialogueStoryPath, limits.max_story_bytes);
    if (!story_source) {
        const auto error = story_source.error();
        if (error == io::VfsError::NotFound) {
            return std::unexpected("dialogue pack '" + selection.pack_id + "' has no " +
                                   std::string(kDialogueStoryPath));
        }
        return std::unexpected("cannot read '" + story_label + "': " + std::string(io::VfsErrorName(error)));
    }
    auto story = ParseDialogue(*story_source);
    if (!story) return std::unexpected(story_label + ": " + story.error());

    auto texts = LoadMergedLocaleTexts(layers, selection, limits.max_locale_bytes);
    if (!texts) return std::unexpected(texts.error());
    if (auto valid = ValidateTexts(*story, *texts, selection.locale); !valid) return std::unexpected(valid.error());

    return DialoguePack{
        .pack_id = selection.pack_id,
        .story_path = std::string(kDialogueStoryPath),
        .locale = selection.locale,
        .story_source = std::move(*story_source),
        .story = std::move(*story),
        .texts = std::move(*texts),
    };
}

} // namespace bof3
