#pragma once

// Shared validation diagnostics for modding specifications and prototype schemas.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace openbof::modding {

using core::Str;
using core::u8;

enum class ValidationSeverity : u8 {
    Error = 0,
    Warning,
};

struct ValidationIssue {
    ValidationSeverity severity = ValidationSeverity::Error;
    Str category;
    Str id;
    Str field;
    Str message;
};

} // namespace openbof::modding
