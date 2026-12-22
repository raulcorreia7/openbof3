#pragma once

// Shared validation diagnostics for modding specifications and prototype schemas.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

namespace openbof::modding {

using namespace core;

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
