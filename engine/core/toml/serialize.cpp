#include <engine/core/toml/toml.hpp>

#include <sstream>
#include <toml++/toml.hpp>

namespace core::toml {

namespace {

::toml::table ToTomlTable(const Table& table);
::toml::array ToTomlArray(const Array& arr);

void InsertValue(::toml::table& dst, StrView key, const Value& val) {
    if (const auto* b = std::get_if<bool>(&val.data)) {
        dst.insert_or_assign(key, *b);
    } else if (const auto* i = std::get_if<i64>(&val.data)) {
        dst.insert_or_assign(key, *i);
    } else if (const auto* f = std::get_if<f64>(&val.data)) {
        dst.insert_or_assign(key, *f);
    } else if (const auto* s = std::get_if<Str>(&val.data)) {
        dst.insert_or_assign(key, *s);
    } else if (const auto* arr = std::get_if<Array>(&val.data)) {
        dst.insert_or_assign(key, ToTomlArray(*arr));
    } else if (const auto* tbl = std::get_if<Table>(&val.data)) {
        dst.insert_or_assign(key, ToTomlTable(*tbl));
    }
}

::toml::array ToTomlArray(const Array& arr) {
    ::toml::array out;
    for (const Value& elem : arr) {
        if (const auto* b = std::get_if<bool>(&elem.data)) {
            out.push_back(*b);
        } else if (const auto* i = std::get_if<i64>(&elem.data)) {
            out.push_back(*i);
        } else if (const auto* f = std::get_if<f64>(&elem.data)) {
            out.push_back(*f);
        } else if (const auto* s = std::get_if<Str>(&elem.data)) {
            out.push_back(*s);
        } else if (const auto* sub_arr = std::get_if<Array>(&elem.data)) {
            out.push_back(ToTomlArray(*sub_arr));
        } else if (const auto* sub_tbl = std::get_if<Table>(&elem.data)) {
            out.push_back(ToTomlTable(*sub_tbl));
        }
    }
    return out;
}

::toml::table ToTomlTable(const Table& table) {
    ::toml::table out;
    for (const auto& [k, v] : table.entries) {
        InsertValue(out, k, v);
    }
    return out;
}

} // namespace

Str Serialize(const Table& table) {
    const ::toml::table root = ToTomlTable(table);
    std::ostringstream oss;
    oss << ::toml::toml_formatter{root};
    Str out = oss.str();
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    return out;
}

} // namespace core::toml
