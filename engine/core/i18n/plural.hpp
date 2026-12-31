#pragma once

// Pure CLDR cardinal integer plural category evaluator without external ICU dependencies.

#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace core::i18n {

enum class PluralCategory : u8 {
    Zero = 0,
    One = 1,
    Few = 2,
    Many = 3,
    Other = 4,
};

[[nodiscard]] StrView PluralCategoryName(PluralCategory category) noexcept;
[[nodiscard]] Opt<PluralCategory> ParsePluralCategory(StrView name) noexcept;

// Evaluates CLDR cardinal plural rules for integer counts across
// en, de, fr, pt, es, it, ru, pl, ja, zh, and ko; unsupported locales use one/other.
[[nodiscard]] PluralCategory SelectPluralCategory(const LocaleId& locale, i64 count) noexcept;
[[nodiscard]] PluralCategory SelectPluralCategory(StrView locale_tag, i64 count) noexcept;

} // namespace core::i18n
