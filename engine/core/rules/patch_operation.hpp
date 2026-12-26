#pragma once

// Declarative non-destructive PatchOperation support for DataPipeline prototypes.
// Supports Add, Replace, Remove, and Append over dot-separated field paths with
// optional conditional gating on loaded mod IDs.

#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace core::rules {

enum class PatchOpKind : u8 {
    Add,
    Replace,
    Remove,
    Append,
};

struct PatchOperation {
    PatchOpKind op = PatchOpKind::Replace;
    Str field_path{};
    json::Value value{};
    Str when_mod_loaded{};
};

enum class PatchResult : u8 {
    Applied,
    SkippedCondition,
    Failed,
};

// Applies one PatchOperation to a mutable JSON prototype object.
// When out_error is non-null, writes a diagnostic message on PatchResult::Failed.
[[nodiscard]] PatchResult ApplyPatchOperation(json::Value& target, const PatchOperation& patch,
                                              const StringSet& loaded_mods, Str* out_error = nullptr);

} // namespace core::rules
