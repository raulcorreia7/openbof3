#include <engine/core/rules/patch_operation.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace core::rules {
namespace {

void SetError(Str* out_error, StrView msg) {
    if (out_error != nullptr) {
        *out_error = Str{msg};
    }
}

[[nodiscard]] std::vector<StrView> SplitFieldPath(StrView path) {
    std::vector<StrView> parts;
    usize pos = 0u;
    while (pos < path.size()) {
        const usize dot = path.find('.', pos);
        const usize end = dot == StrView::npos ? path.size() : dot;
        if (end > pos) {
            parts.push_back(path.substr(pos, end - pos));
        }
        if (dot == StrView::npos) break;
        pos = dot + 1u;
    }
    return parts;
}

[[nodiscard]] json::Value* FindObjectMemberMut(json::Value::Object& obj, StrView key) noexcept {
    for (auto& [k, v] : obj) {
        if (k == key) return &v;
    }
    return nullptr;
}

[[nodiscard]] json::Value* ResolveParent(json::Value& root, Span<const StrView> segments, bool create_missing,
                                         Str* out_error) {
    json::Value* cur = &root;
    for (usize i = 0u; i + 1u < segments.size(); ++i) {
        auto* obj = std::get_if<json::Value::Object>(&cur->data);
        if (obj == nullptr) {
            SetError(out_error, "intermediate patch path segment is not an object");
            return nullptr;
        }
        json::Value* next = FindObjectMemberMut(*obj, segments[i]);
        if (next == nullptr) {
            if (!create_missing) {
                SetError(out_error, "intermediate patch path segment not found");
                return nullptr;
            }
            obj->emplace_back(Str{segments[i]}, json::Value{json::Value::Object{}});
            next = &obj->back().second;
        }
        cur = next;
    }
    return cur;
}

[[nodiscard]] PatchResult ApplyLeafOp(json::Value::Object& obj, StrView key, const PatchOperation& patch,
                                      Str* out_error) {
    if (patch.op == PatchOpKind::Add) {
        if (FindObjectMemberMut(obj, key) != nullptr) {
            SetError(out_error, "add patch target field already exists");
            return PatchResult::Failed;
        }
        obj.emplace_back(Str{key}, patch.value);
        return PatchResult::Applied;
    }
    if (patch.op == PatchOpKind::Replace) {
        if (json::Value* existing = FindObjectMemberMut(obj, key); existing != nullptr) {
            *existing = patch.value;
            return PatchResult::Applied;
        }
        obj.emplace_back(Str{key}, patch.value);
        return PatchResult::Applied;
    }
    if (patch.op == PatchOpKind::Remove) {
        const usize erased =
            std::erase_if(obj, [key](const std::pair<Str, json::Value>& kv) noexcept { return kv.first == key; });
        if (erased == 0u) {
            SetError(out_error, "remove patch target field not found");
            return PatchResult::Failed;
        }
        return PatchResult::Applied;
    }
    json::Value* existing = FindObjectMemberMut(obj, key);
    if (existing == nullptr) {
        json::Value::Array arr;
        arr.push_back(patch.value);
        obj.emplace_back(Str{key}, json::Value{std::move(arr)});
        return PatchResult::Applied;
    }
    auto* arr = std::get_if<json::Value::Array>(&existing->data);
    if (arr == nullptr) {
        SetError(out_error, "append patch target field is not an array");
        return PatchResult::Failed;
    }
    arr->push_back(patch.value);
    return PatchResult::Applied;
}

} // namespace

PatchResult ApplyPatchOperation(json::Value& target, const PatchOperation& patch, const StringSet& loaded_mods,
                                Str* out_error) {
    if (!patch.when_mod_loaded.empty() && !loaded_mods.contains(StrView{patch.when_mod_loaded})) {
        return PatchResult::SkippedCondition;
    }
    const std::vector<StrView> segments = SplitFieldPath(patch.field_path);
    if (segments.empty()) {
        SetError(out_error, "empty patch field path");
        return PatchResult::Failed;
    }
    const bool create_missing = (patch.op == PatchOpKind::Add || patch.op == PatchOpKind::Replace);
    json::Value* parent = ResolveParent(target, segments, create_missing, out_error);
    if (parent == nullptr) return PatchResult::Failed;
    auto* obj = std::get_if<json::Value::Object>(&parent->data);
    if (obj == nullptr) {
        SetError(out_error, "patch parent is not an object");
        return PatchResult::Failed;
    }
    return ApplyLeafOp(*obj, segments.back(), patch, out_error);
}

} // namespace core::rules
