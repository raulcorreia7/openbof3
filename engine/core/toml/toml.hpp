#pragma once

// Shared non-throwing TOML parser and serializer API.
// Third-party toml++ headers stay strictly inside toml.cpp.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <utility>
#include <variant>
#include <vector>

namespace core::toml {

struct Value;
using Array = std::vector<Value>;

struct Table {
    std::vector<std::pair<Str, Value>> entries;

    [[nodiscard]] const Value* find(StrView key) const noexcept;
    [[nodiscard]] Value* find(StrView key) noexcept;
    [[nodiscard]] Opt<bool> GetBool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> GetI64(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> GetF64(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> GetString(StrView key) const noexcept;
    [[nodiscard]] const Array* GetArray(StrView key) const noexcept;
    [[nodiscard]] const Table* GetTable(StrView key) const noexcept;

    void Set(StrView key, Value val);
    [[nodiscard]] Table& EnsureTable(StrView dotted_path);
    void MergeFrom(const Table& src);
};

struct Value {
    using Storage = std::variant<bool, i64, f64, Str, Array, Table>;

    Storage data{};

    [[nodiscard]] bool IsBool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool IsI64() const noexcept { return std::holds_alternative<i64>(data); }
    [[nodiscard]] bool IsF64() const noexcept { return std::holds_alternative<f64>(data); }
    [[nodiscard]] bool IsString() const noexcept { return std::holds_alternative<Str>(data); }
    [[nodiscard]] bool IsArray() const noexcept { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool IsTable() const noexcept { return std::holds_alternative<Table>(data); }

    [[nodiscard]] Opt<bool> AsBool() const noexcept;
    [[nodiscard]] Opt<i64> AsI64() const noexcept;
    [[nodiscard]] Opt<f64> AsF64() const noexcept;
    [[nodiscard]] Opt<StrView> AsString() const noexcept;
    [[nodiscard]] const Array* AsArray() const noexcept;
    [[nodiscard]] const Table* AsTable() const noexcept;
    [[nodiscard]] Table* AsTable() noexcept;
};

[[nodiscard]] Expected<Table, Str> ParseText(StrView text);
[[nodiscard]] Str Serialize(const Table& table);

} // namespace core::toml
