#include <engine/core/json/json.hpp>

#include <algorithm>
#include <limits>
#include <simdjson.h>

namespace core::json {

namespace {

[[nodiscard]] Expected<Value, Str> ConvertElement(simdjson::dom::element elem, usize depth);

[[nodiscard]] Expected<Value, Str> ConvertArray(simdjson::dom::array arr, usize depth) {
    Value::Array out;
    out.reserve(arr.size());
    for (const simdjson::dom::element item : arr) {
        auto parsed = ConvertElement(item, depth + 1u);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        out.push_back(std::move(*parsed));
    }
    return Value{std::move(out)};
}

[[nodiscard]] Expected<Value, Str> ConvertObject(simdjson::dom::object obj, usize depth) {
    Value::Object out;
    out.reserve(obj.size());
    for (const auto entry : obj) {
        auto parsed = ConvertElement(entry.value, depth + 1u);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        out.emplace_back(Str{entry.key}, std::move(*parsed));
    }
    return Value{std::move(out)};
}

template <typename ElemType> [[nodiscard]] Str UnsupportedElementError(ElemType type) {
    if constexpr (requires { ElemType::BIGINT; }) {
        if (type == ElemType::BIGINT) {
            return Str{"bigint json values are not supported"};
        }
    }
    return Str{"unsupported json element type"};
}

[[nodiscard]] Expected<Value, Str> ConvertElement(simdjson::dom::element elem, usize depth) {
    if (depth > kMaxParseDepth) {
        return std::unexpected(Str{"json nesting depth exceeds limit"});
    }
    switch (elem.type()) {
    case simdjson::dom::element_type::NULL_VALUE:
        return Value{};
    case simdjson::dom::element_type::BOOL:
        return Value{bool{elem}};
    case simdjson::dom::element_type::INT64:
        return Value{i64{elem}};
    case simdjson::dom::element_type::UINT64:
        return Value{u64{elem}};
    case simdjson::dom::element_type::DOUBLE:
        return Value{f64{elem}};
    case simdjson::dom::element_type::STRING:
        return Value{Str{StrView{elem}}};
    case simdjson::dom::element_type::ARRAY:
        return ConvertArray(simdjson::dom::array{elem}, depth);
    case simdjson::dom::element_type::OBJECT:
        return ConvertObject(simdjson::dom::object{elem}, depth);
    default:
        return std::unexpected(UnsupportedElementError(elem.type()));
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
    const simdjson::padded_string padded{text};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    const simdjson::error_code ec = parser.parse(padded).get(root);
    if (ec != simdjson::SUCCESS) {
        return std::unexpected(Str{simdjson::error_message(ec)});
    }
    return ConvertElement(root, 0u);
}

} // namespace core::json
