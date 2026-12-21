#pragma once

// Shared validation diagnostics for modding specifications and prototype schemas.

#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>

namespace openbof3::sdk::modding {

using namespace foundation::types;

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

} // namespace openbof3::sdk::modding
