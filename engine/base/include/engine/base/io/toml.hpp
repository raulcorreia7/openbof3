#pragma once

// Shared non-throwing TOML parser and serializer API.
// Third-party toml++ headers stay strictly inside toml.cpp.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <utility>
#include <variant>
#include <vector>

namespace core::toml {

struct Value;
using Array = std::vector<Value>;

struct Table {
    std::vector<std::pair<Str, Value>> entries;

    [[nodiscard]] const Value* find(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> get_bool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> get_i64(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> get_f64(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> get_string(StrView key) const noexcept;
    [[nodiscard]] const Array* get_array(StrView key) const noexcept;
    [[nodiscard]] const Table* get_table(StrView key) const noexcept;

    void set(StrView key, Value val);
};

struct Value {
    using Storage = std::variant<bool, i64, f64, Str, Array, Table>;

    Storage data{};

    [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool is_i64() const noexcept { return std::holds_alternative<i64>(data); }
    [[nodiscard]] bool is_f64() const noexcept { return std::holds_alternative<f64>(data); }
    [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<Str>(data); }
    [[nodiscard]] bool is_array() const noexcept { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool is_table() const noexcept { return std::holds_alternative<Table>(data); }

    [[nodiscard]] Opt<bool> as_bool() const noexcept;
    [[nodiscard]] Opt<i64> as_i64() const noexcept;
    [[nodiscard]] Opt<f64> as_f64() const noexcept;
    [[nodiscard]] Opt<StrView> as_string() const noexcept;
    [[nodiscard]] const Array* as_array() const noexcept;
    [[nodiscard]] const Table* as_table() const noexcept;
};

[[nodiscard]] Expected<Table, Str> parse_text(StrView text);
[[nodiscard]] Str serialize(const Table& table);

} // namespace core::toml
