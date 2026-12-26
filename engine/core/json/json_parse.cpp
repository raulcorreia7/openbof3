#include <engine/core/json/json.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include <algorithm>
#include <limits>
#include <yyjson.h>

namespace core::json {

namespace {

[[nodiscard]] Expected<Value, Str> ConvertValue(yyjson_val* val, usize depth);

[[nodiscard]] Expected<Value, Str> ConvertArray(yyjson_val* arr, usize depth) {
    Value::Array out;
    out.reserve(yyjson_arr_size(arr));
    usize idx = 0;
    usize max = 0;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(arr, idx, max, item) {
        auto parsed = ConvertValue(item, depth + 1u);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        out.push_back(std::move(*parsed));
    }
    return Value{std::move(out)};
}

[[nodiscard]] Expected<Value, Str> ConvertObject(yyjson_val* obj, usize depth) {
    Value::Object out;
    out.reserve(yyjson_obj_size(obj));
    usize idx = 0;
    usize max = 0;
    yyjson_val* key = nullptr;
    yyjson_val* item = nullptr;
    yyjson_obj_foreach(obj, idx, max, key, item) {
        auto parsed = ConvertValue(item, depth + 1u);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        out.emplace_back(Str{yyjson_get_str(key), yyjson_get_len(key)}, std::move(*parsed));
    }
    return Value{std::move(out)};
}

[[nodiscard]] Expected<Value, Str> ConvertNumber(yyjson_val* val) {
    if (yyjson_is_sint(val)) {
        return Value{static_cast<i64>(yyjson_get_sint(val))};
    }
    if (yyjson_is_uint(val)) {
        const u64 u = static_cast<u64>(yyjson_get_uint(val));
        if (u <= static_cast<u64>(std::numeric_limits<i64>::max())) {
            return Value{static_cast<i64>(u)};
        }
        return Value{u};
    }
    if (yyjson_is_real(val)) {
        return Value{static_cast<f64>(yyjson_get_real(val))};
    }
    return std::unexpected(Str{"unsupported json number subtype"});
}

[[nodiscard]] Expected<Value, Str> ConvertValue(yyjson_val* val, usize depth) {
    if (val == nullptr) {
        return std::unexpected(Str{"null json value pointer"});
    }
    if (depth > kMaxParseDepth) {
        return std::unexpected(Str{"json nesting depth exceeds limit"});
    }
    switch (yyjson_get_type(val)) {
    case YYJSON_TYPE_NULL:
        return Value{};
    case YYJSON_TYPE_BOOL:
        return Value{yyjson_get_bool(val)};
    case YYJSON_TYPE_NUM:
        return ConvertNumber(val);
    case YYJSON_TYPE_STR:
        return Value{Str{yyjson_get_str(val), yyjson_get_len(val)}};
    case YYJSON_TYPE_ARR:
        return ConvertArray(val, depth);
    case YYJSON_TYPE_OBJ:
        return ConvertObject(val, depth);
    default:
        return std::unexpected(Str{"unsupported json element type"});
    }
}

} // namespace

bool Value::IsNumber() const noexcept {
    return IsInt() || IsUint() || std::holds_alternative<f64>(data);
}

Opt<bool> Value::AsBool() const noexcept {
    if (const auto* v = std::get_if<bool>(&data)) return *v;
    return std::nullopt;
}

Opt<i64> Value::AsI64() const noexcept {
    if (const auto* v = std::get_if<i64>(&data)) return *v;
    if (const auto* u = std::get_if<u64>(&data)) {
        if (*u <= static_cast<u64>(std::numeric_limits<i64>::max())) {
            return static_cast<i64>(*u);
        }
    }
    return std::nullopt;
}

Opt<u64> Value::AsU64() const noexcept {
    if (const auto* u = std::get_if<u64>(&data)) return *u;
    if (const auto* v = std::get_if<i64>(&data)) {
        if (*v >= 0) return static_cast<u64>(*v);
    }
    return std::nullopt;
}

Opt<f64> Value::AsF64() const noexcept {
    if (const auto* f = std::get_if<f64>(&data)) return *f;
    if (const auto* v = std::get_if<i64>(&data)) return static_cast<f64>(*v);
    if (const auto* u = std::get_if<u64>(&data)) return static_cast<f64>(*u);
    return std::nullopt;
}

Opt<StrView> Value::AsString() const noexcept {
    if (const auto* s = std::get_if<Str>(&data)) return StrView{*s};
    return std::nullopt;
}

const Value::Array* Value::AsArray() const noexcept {
    return std::get_if<Array>(&data);
}

const Value::Object* Value::AsObject() const noexcept {
    return std::get_if<Object>(&data);
}

const Value* Value::find(StrView key) const noexcept {
    const auto* obj = AsObject();
    if (obj == nullptr) return nullptr;
    const auto it = std::ranges::find_if(*obj, [key](const auto& entry) { return entry.first == key; });
    return it == obj->end() ? nullptr : &it->second;
}

Expected<Value, Str> ParseText(StrView text) {
    if (text.empty()) {
        return std::unexpected(Str{"json input is empty"});
    }
    yyjson_read_err err{};
    auto doc = core::raii::MakeUniqueResource(
        yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_NOFLAG, nullptr, &err),
        [](yyjson_doc* d) noexcept { yyjson_doc_free(d); });
    if (!doc) {
        return std::unexpected(Str{err.msg != nullptr ? err.msg : "json parse failed"});
    }
    return ConvertValue(yyjson_doc_get_root(doc.Get()), 0u);
}

} // namespace core::json
