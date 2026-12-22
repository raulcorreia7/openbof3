#pragma once

// Pure in-memory structural validator for BoF3 RML documents and RCSS stylesheets.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <vector>

namespace bof3::ui {

using namespace core;
using core::Str;
using core::StrView;

struct UIValidationReport {
    std::vector<Str> errors;

    [[nodiscard]] bool ok() const noexcept { return errors.empty(); }
};

class UIScreenValidator {
public:
    UIScreenValidator() = default;

    // Validates RML XML tag balance, <link href> targets, data-model, nav-* attributes, and cap hygiene.
    [[nodiscard]] static UIValidationReport validate_rml(StrView document_path, StrView rml_text,
                                                         Span<const Str> known_asset_paths, bool is_screen);

    // Validates RCSS brace balance, touch target token floor (>=48dp), token discipline, and :focus rule.
    [[nodiscard]] static UIValidationReport validate_rcss(StrView stylesheet_path, StrView rcss_text,
                                                          bool require_token_only);
};

} // namespace bof3::ui
