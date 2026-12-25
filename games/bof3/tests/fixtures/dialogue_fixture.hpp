#pragma once

#include <bof3/systems/field/dialogue.hpp>

#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::test_fixtures {

struct TextEntry {
    std::string locale;
    std::string key;
    std::string text;
};

struct DialogueTextStore {
    std::vector<TextEntry> entries;
    mutable usize calls = 0u;

    void Add(std::string_view locale, std::string_view key, std::string_view text) {
        entries.push_back({std::string(locale), std::string(key), std::string(text)});
    }

    [[nodiscard]] std::string_view Find(std::string_view key, std::string_view locale) const noexcept {
        ++calls;
        for (const auto& entry : entries) {
            if (entry.locale == locale && entry.key == key) return entry.text;
        }
        return {};
    }
};

inline std::string_view ResolveText(void* user, std::string_view key, std::string_view locale) noexcept {
    return static_cast<const DialogueTextStore*>(user)->Find(key, locale);
}

// Shared fake state store and callbacks for dialogue runtime and menu tests.
struct DialogueFixture {
    struct RecordedWrite {
        DialogueValueKind kind{};
        std::string key;
        bool flag{};
        i64 value{};
    };

    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    i64 chapter{};
    std::vector<TextEntry> texts;
    std::vector<RecordedWrite> writes;
    u64 commit_calls{};
    bool reject_commit{};

    void AddText(std::string key, std::string text, std::string locale = "en") {
        texts.push_back({std::move(locale), std::move(key), std::move(text)});
    }

    static bool ReadFlag(void* user, std::string_view key, bool& out) noexcept {
        const auto& fixture = *static_cast<const DialogueFixture*>(user);
        const auto it = fixture.flags.find(key);
        if (it == fixture.flags.end()) return false;
        out = it->second;
        return true;
    }

    static bool ReadVariable(void* user, std::string_view key, i64& out) noexcept {
        const auto& fixture = *static_cast<const DialogueFixture*>(user);
        const auto it = fixture.variables.find(key);
        if (it == fixture.variables.end()) return false;
        out = it->second;
        return true;
    }

    static bool ReadChapter(void* user, i64& out) noexcept {
        out = static_cast<const DialogueFixture*>(user)->chapter;
        return true;
    }

    static bool CommitBatch(void* user, std::span<const DialogueWrite> batch) noexcept {
        auto& fixture = *static_cast<DialogueFixture*>(user);
        ++fixture.commit_calls;
        fixture.writes.clear();
        for (const auto& write : batch) {
            fixture.writes.push_back({write.kind, std::string(write.key), write.flag, write.value});
        }
        if (fixture.reject_commit) return false;
        for (const auto& write : batch) {
            if (write.kind == DialogueValueKind::Flag || write.kind == DialogueValueKind::Variable) {
                if (write.key.empty()) return false;
            } else if (write.kind != DialogueValueKind::Chapter) {
                return false;
            }
        }
        for (const auto& write : batch) {
            switch (write.kind) {
            case DialogueValueKind::Flag:
                fixture.flags[std::string(write.key)] = write.flag;
                break;
            case DialogueValueKind::Variable:
                fixture.variables[std::string(write.key)] = write.value;
                break;
            case DialogueValueKind::Chapter:
                fixture.chapter = write.value;
                break;
            default:
                return false;
            }
        }
        return true;
    }

    static std::string_view ResolveFixtureText(void* user, std::string_view key, std::string_view locale) noexcept {
        for (const auto& entry : static_cast<const DialogueFixture*>(user)->texts) {
            if (std::string_view(entry.locale) == locale && std::string_view(entry.key) == key) return entry.text;
        }
        return {};
    }

    [[nodiscard]] DialogueContext MakeContext(std::string_view locale = "en") noexcept {
        DialogueContext context;
        context.user = this;
        context.read_flag = ReadFlag;
        context.read_variable = ReadVariable;
        context.read_chapter = ReadChapter;
        context.commit_batch = CommitBatch;
        context.resolve_text = ResolveFixtureText;
        context.locale = locale;
        return context;
    }
};

} // namespace bof3::test_fixtures
