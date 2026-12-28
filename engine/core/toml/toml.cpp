#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <toml++/toml.hpp>

namespace core::toml {

namespace {

[[nodiscard]] Expected<Table, Str> ConvertTable(const ::toml::table& src);

[[nodiscard]] Expected<Value, Str> ConvertNode(const ::toml::node& node) {
    if (const auto* b = node.as_boolean()) return Value{b->get()};
    if (const auto* i = node.as_integer()) return Value{static_cast<i64>(i->get())};
    if (const auto* f = node.as_floating_point()) return Value{static_cast<f64>(f->get())};
    if (const auto* s = node.as_string()) return Value{Str{s->get()}};
    if (const auto* arr = node.as_array()) {
        Array out;
        out.reserve(arr->size());
        for (const ::toml::node& item : *arr) {
            auto converted = ConvertNode(item);
            if (!converted) return std::unexpected(std::move(converted.error()));
            out.push_back(std::move(*converted));
        }
        return Value{std::move(out)};
    }
    if (const auto* tbl = node.as_table()) {
        auto converted = ConvertTable(*tbl);
        if (!converted) return std::unexpected(std::move(converted.error()));
        return Value{std::move(*converted)};
    }
    return std::unexpected(Str{"unsupported toml value type"});
}

[[nodiscard]] Expected<Table, Str> ConvertTable(const ::toml::table& src) {
    Table out;
    out.entries.reserve(src.size());
    for (const auto& [k, v] : src) {
        auto converted = ConvertNode(v);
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

Value* Table::find(StrView key) noexcept {
    const auto it = std::ranges::find_if(entries, [key](const auto& entry) { return entry.first == key; });
    return it == entries.end() ? nullptr : &it->second;
}

Opt<bool> Table::GetBool(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsBool() : std::nullopt;
}

Opt<i64> Table::GetI64(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsI64() : std::nullopt;
}

Opt<f64> Table::GetF64(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsF64() : std::nullopt;
}

Opt<StrView> Table::GetString(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsString() : std::nullopt;
}

const Array* Table::GetArray(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsArray() : nullptr;
}

const Table* Table::GetTable(StrView key) const noexcept {
    const Value* v = find(key);
    return v != nullptr ? v->AsTable() : nullptr;
}

void Table::Set(StrView key, Value val) {
    const auto it = std::ranges::find_if(entries, [key](const auto& entry) { return entry.first == key; });
    if (it != entries.end()) {
        it->second = std::move(val);
    } else {
        entries.emplace_back(Str{key}, std::move(val));
    }
}

Table& Table::EnsureTable(StrView dotted_path) {
    Table* current = this;
    usize pos = 0u;
    while (pos <= dotted_path.size()) {
        const usize dot = dotted_path.find('.', pos);
        const StrView part = dotted_path.substr(pos, dot == StrView::npos ? StrView::npos : dot - pos);
        Value* existing = current->find(part);
        if (existing == nullptr || !existing->IsTable()) {
            current->Set(part, Value{Table{}});
            existing = current->find(part);
        }
        current = existing->AsTable();
        if (dot == StrView::npos) break;
        pos = dot + 1u;
    }
    return *current;
}

void Table::MergeFrom(const Table& src) {
    for (const auto& [k, v] : src.entries) {
        if (const Table* src_tbl = v.AsTable()) {
            if (Value* existing = find(k); existing != nullptr && existing->IsTable()) {
                existing->AsTable()->MergeFrom(*src_tbl);
                continue;
            }
        }
        Set(k, v);
    }
}

Opt<bool> Value::AsBool() const noexcept {
    if (const auto* b = std::get_if<bool>(&data)) return *b;
    return std::nullopt;
}

Opt<i64> Value::AsI64() const noexcept {
    if (const auto* i = std::get_if<i64>(&data)) return *i;
    return std::nullopt;
}

Opt<f64> Value::AsF64() const noexcept {
    if (const auto* f = std::get_if<f64>(&data)) return *f;
    if (const auto* i = std::get_if<i64>(&data)) return static_cast<f64>(*i);
    return std::nullopt;
}

Opt<StrView> Value::AsString() const noexcept {
    if (const auto* s = std::get_if<Str>(&data)) return StrView{*s};
    return std::nullopt;
}

const Array* Value::AsArray() const noexcept {
    return std::get_if<Array>(&data);
}

const Table* Value::AsTable() const noexcept {
    return std::get_if<Table>(&data);
}

Table* Value::AsTable() noexcept {
    return std::get_if<Table>(&data);
}

Expected<Table, Str> ParseText(StrView text) {
#if TOML_EXCEPTIONS
    try {
        const ::toml::table parsed = ::toml::parse(text);
        return ConvertTable(parsed);
    } catch (const ::toml::parse_error& err) {
        return std::unexpected(Str{err.description()});
    }
#else
    const ::toml::parse_result result = ::toml::parse(text);
    if (!result) {
        return std::unexpected(Str{result.error().description()});
    }
    return ConvertTable(result.table());
#endif
}

} // namespace core::toml
