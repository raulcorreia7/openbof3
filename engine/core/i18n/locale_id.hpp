#pragma once

// Canonical BCP-47 locale identifier parsing, parent fallback chains, and best-match resolution.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace core::i18n {

struct LocaleId {
    Str language{};
    Str script{};
    Str region{};

    [[nodiscard]] bool Empty() const noexcept { return language.empty(); }
    [[nodiscard]] Str Canonical() const;
    [[nodiscard]] Str LowerTag() const;

    // Returns the BCP-47 parent fallback chain from most-specific to base language,
    // mapping zh-HK and zh-MO through zh-TW before falling back to zh.
    [[nodiscard]] std::vector<LocaleId> ParentChain() const;

    // Returns ParentChain() followed by default_fallback's parent chain (deduplicated),
    // e.g. pt-BR -> pt -> en, zh-HK -> zh-TW -> zh -> en, en-GB -> en.
    [[nodiscard]] std::vector<LocaleId> FallbackChain() const;
    [[nodiscard]] std::vector<LocaleId> FallbackChain(const LocaleId& default_fallback) const;

    [[nodiscard]] bool Matches(const LocaleId& candidate) const noexcept;
    [[nodiscard]] Opt<usize> BestMatchIndex(Span<const LocaleId> available) const;

    [[nodiscard]] static Opt<LocaleId> Parse(StrView tag);

    [[nodiscard]] bool operator==(const LocaleId& other) const noexcept = default;
};

} // namespace core::i18n
