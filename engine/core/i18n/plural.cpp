#include <engine/core/i18n/plural.hpp>

namespace core::i18n {

namespace {

[[nodiscard]] u64 AbsCount(i64 count) noexcept {
    if (count < 0) {
        return u64{0u} - static_cast<u64>(count);
    }
    return static_cast<u64>(count);
}

} // namespace

StrView PluralCategoryName(PluralCategory category) noexcept {
    switch (category) {
    case PluralCategory::Zero:
        return "zero";
    case PluralCategory::One:
        return "one";
    case PluralCategory::Few:
        return "few";
    case PluralCategory::Many:
        return "many";
    case PluralCategory::Other:
        return "other";
    }
    return "other";
}

Opt<PluralCategory> ParsePluralCategory(StrView name) noexcept {
    if (name == "zero") return PluralCategory::Zero;
    if (name == "one") return PluralCategory::One;
    if (name == "few") return PluralCategory::Few;
    if (name == "many") return PluralCategory::Many;
    if (name == "other") return PluralCategory::Other;
    return std::nullopt;
}

PluralCategory SelectPluralCategory(const LocaleId& locale, i64 count) noexcept {
    const u64 n = AbsCount(count);
    const StrView lang = locale.language;

    if (lang == "ja" || lang == "zh" || lang == "ko") {
        return PluralCategory::Other;
    }

    if (lang == "fr" || lang == "pt") {
        return (n == 0u || n == 1u) ? PluralCategory::One : PluralCategory::Other;
    }

    if (lang == "ru") {
        const u64 mod10 = n % 10u;
        const u64 mod100 = n % 100u;
        if (mod10 == 1u && mod100 != 11u) return PluralCategory::One;
        if (mod10 >= 2u && mod10 <= 4u && (mod100 < 12u || mod100 > 14u)) return PluralCategory::Few;
        if (mod10 == 0u || (mod10 >= 5u && mod10 <= 9u) || (mod100 >= 11u && mod100 <= 14u)) {
            return PluralCategory::Many;
        }
        return PluralCategory::Other;
    }

    if (lang == "pl") {
        const u64 mod10 = n % 10u;
        const u64 mod100 = n % 100u;
        if (n == 1u) return PluralCategory::One;
        if (mod10 >= 2u && mod10 <= 4u && (mod100 < 12u || mod100 > 14u)) return PluralCategory::Few;
        if ((n != 1u && (mod10 == 0u || mod10 == 1u)) || (mod10 >= 5u && mod10 <= 9u) ||
            (mod100 >= 12u && mod100 <= 14u)) {
            return PluralCategory::Many;
        }
        return PluralCategory::Other;
    }

    // en, de, es, it, and unsupported fallback locales use one/other.
    return n == 1u ? PluralCategory::One : PluralCategory::Other;
}

PluralCategory SelectPluralCategory(StrView locale_tag, i64 count) noexcept {
    const auto parsed = LocaleId::Parse(locale_tag);
    return SelectPluralCategory(parsed.value_or(LocaleId{}), count);
}

} // namespace core::i18n
