#pragma once

// Pure in-memory structural validator for BoF3 RML documents and RCSS stylesheets.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace bof3::ui {

using namespace core;
using core::Str;
using core::StrView;

struct UIValidationReport {
    std::vector<Str> errors;

    [[nodiscard]] bool Ok() const noexcept { return errors.empty(); }
};

class UIScreenValidator {
public:
    UIScreenValidator() = default;

    // Validates RML XML tag balance, <link href> targets, data-model, nav-* attributes, and cap hygiene.
    [[nodiscard]] static UIValidationReport ValidateRml(StrView document_path, StrView rml_text,
                                                        Span<const Str> known_asset_paths, bool is_screen);

    // Validates RCSS brace balance, touch target floor, required tokens, WCAG AA contrast, and :focus rule.
    [[nodiscard]] static UIValidationReport ValidateRcss(StrView stylesheet_path, StrView rcss_text,
                                                         bool require_token_only);

    // Computes WCAG 2.1 contrast ratio between #RRGGBB or #RRGGBBAA hex colors (returns 0.0 on invalid input).
    [[nodiscard]] static f64 ComputeContrastRatio(StrView fg_hex, StrView bg_hex, StrView backdrop_hex = "#000000ff");
};

} // namespace bof3::ui
