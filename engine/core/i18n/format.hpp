#pragma once

// Safe ${name} and ${count, plural, ...} message formatter strictly disjoint from
// single-brace game control tokens such as {WAIT}, {NL}, or {COLOR:xx}.

#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace core::i18n {

struct FormatArg {
    enum class Kind : u8 {
        String = 0,
        Int = 1,
    };

    StrView name{};
    Kind kind = Kind::String;
    StrView string_value{};
    i64 int_value = 0;

    [[nodiscard]] static constexpr FormatArg String(StrView arg_name, StrView value) noexcept {
        return FormatArg{
            .name = arg_name,
            .kind = Kind::String,
            .string_value = value,
            .int_value = 0,
        };
    }

    [[nodiscard]] static constexpr FormatArg Int(StrView arg_name, i64 value) noexcept {
        return FormatArg{
            .name = arg_name,
            .kind = Kind::Int,
            .string_value = {},
            .int_value = value,
        };
    }
};

struct FormatResult {
    Str text{};
    bool ok = false;
};

// Formats `${name}` placeholders and `${count, plural, zero {...} one {...} other {...}}`
// blocks (with `#` count expansion and `\${` / `\#` / `\}` escapes), preserving single-brace
// `{...}` control tokens verbatim.
[[nodiscard]] FormatResult FormatMessage(StrView pattern, const LocaleId& locale, Span<const FormatArg> args);
[[nodiscard]] FormatResult FormatMessage(StrView pattern, StrView locale_tag, Span<const FormatArg> args);
[[nodiscard]] bool ValidateMessagePattern(StrView pattern) noexcept;

} // namespace core::i18n
