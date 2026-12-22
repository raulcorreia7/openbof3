#include <engine/base/io/toml.hpp>

#include <algorithm>
#include <toml++/toml.hpp>

namespace core::toml {

namespace {

[[nodiscard]] Expected<Table, Str> convert_table(const ::toml::table& src);

[[nodiscard]] Expected<Value, Str> convert_node(const ::toml::node& node) {
    if (const auto* b = node.as_boolean()) return Value{b->get()};
    if (const auto* i = node.as_integer()) return Value{static_cast<i64>(i->get())};
    if (const auto* f = node.as_floating_point()) return Value{static_cast<f64>(f->get())};
    if (const auto* s = node.as_string()) return Value{Str{s->get()}};
    if (const auto* arr = node.as_array()) {
        Array out;
        out.reserve(arr->size());
        for (const ::toml::node& item : *arr) {
            auto converted = convert_node(item);
            if (!converted) return std::unexpected(std::move(converted.error()));
            out.push_back(std::move(*converted));
        }
        return Value{std::move(out)};
    }
    if (const auto* tbl = node.as_table()) {
        auto converted = convert_table(*tbl);
        if (!converted) return std::unexpected(std::move(converted.error()));
        return Value{std::move(*converted)};
    }
    return std::unexpected(Str{"unsupported toml value type"});
}

[[nodiscard]] Expected<Table, Str> convert_table(const ::toml::table& src) {
    Table out;
    out.entries.reserve(src.size());
    for (const auto& [k, v] : src) {
        auto converted = convert_node(v);
        if (!converted) return std::unexpected(std::move(converted.error()));
        out.entries.emplace_back(Str{k.str()}, std::move(*converted));
    }
    return out;
}

} // namespace

const Value* Table::find(StrView key) const noexcept {
    const auto it = std::ranges::find_if(entries, [key](const auto& entry) { return entry.first == key; });
    return it == entries.end() ? nullptr : &it->second;
}

Opt<bool> Table::get_bool(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_bool() : std::nullopt;
}

Opt<i64> Table::get_i64(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_i64() : std::nullopt;
}

Opt<f64> Table::get_f64(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_f64() : std::nullopt;
}

Opt<StrView> Table::get_string(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_string() : std::nullopt;
}

const Array* Table::get_array(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_array() : nullptr;
}

const Table* Table::get_table(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->as_table() : nullptr;
}

void Table::set(StrView key, Value val) {
    const auto it = std::ranges::find_if(entries, [key](const auto& entry) { return entry.first == key; });
    if (it != entries.end()) {
        it->second = std::move(val);
    } else {
        entries.emplace_back(Str{key}, std::move(val));
    }
}

Opt<bool> Value::as_bool() const noexcept {
    if (const auto* b = std::get_if<bool>(&data)) return *b;
    return std::nullopt;
}

Opt<i64> Value::as_i64() const noexcept {
    if (const auto* i = std::get_if<i64>(&data)) return *i;
    return std::nullopt;
}

Opt<f64> Value::as_f64() const noexcept {
    if (const auto* f = std::get_if<f64>(&data)) return *f;
    if (const auto* i = std::get_if<i64>(&data)) return static_cast<f64>(*i);
    return std::nullopt;
}

Opt<StrView> Value::as_string() const noexcept {
    if (const auto* s = std::get_if<Str>(&data)) return StrView{*s};
    return std::nullopt;
}

const Array* Value::as_array() const noexcept {
    return std::get_if<Array>(&data);
}

const Table* Value::as_table() const noexcept {
    return std::get_if<Table>(&data);
}

Expected<Table, Str> parse_text(StrView text) {
#if TOML_EXCEPTIONS
    try {
        const ::toml::table parsed = ::toml::parse(text);
        return convert_table(parsed);
    } catch (const ::toml::parse_error& err) {
        return std::unexpected(Str{err.description()});
    }
#else
    const ::toml::parse_result result = ::toml::parse(text);
    if (!result) {
        return std::unexpected(Str{result.error().description()});
    }
    return convert_table(result.table());
#endif
}

} // namespace core::toml
