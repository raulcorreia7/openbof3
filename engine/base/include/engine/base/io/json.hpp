#pragma once

// Shared RFC 8259 JSON writer and non-throwing DOM parser API.
// Third-party parser headers stay strictly inside json.cpp.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <concepts>
#include <utility>
#include <variant>
#include <vector>

namespace core::json {

inline constexpr usize kDefaultReserveBytes = 256u;
inline constexpr usize kMaxParseDepth = 128u;

[[nodiscard]] Str escape(StrView text);
void append_escaped(Str& out, StrView text);

class Writer {
public:
    explicit Writer(usize reserve_bytes = kDefaultReserveBytes);

    Writer& begin_object();
    Writer& end_object();
    Writer& begin_array();
    Writer& end_array();

    Writer& key(StrView name);
    Writer& null_value();
    Writer& value(bool v);
    Writer& value(i32 v);
    Writer& value(i64 v);
    Writer& value(u32 v);
    Writer& value(u64 v);
    Writer& value(f32 v);
    Writer& value(f64 v);
    Writer& value(StrView v);
    Writer& value(cstr v);
    Writer& raw_json(StrView fragment);

    template <std::same_as<usize> SizeT>
        requires(!std::same_as<SizeT, u64> && !std::same_as<SizeT, u32>)
    Writer& value(SizeT v) {
        return value(static_cast<u64>(v));
    }

    [[nodiscard]] StrView view() const noexcept { return buf_; }
    [[nodiscard]] Str take();
    void clear() noexcept;

private:
    enum class ScopeKind : u8 {
        Object,
        Array,
    };

    struct Scope {
        ScopeKind kind = ScopeKind::Object;
        usize count = 0u;
        bool expecting_value = false;
    };

    void begin_value();
    void append_signed(i64 v);
    void append_unsigned(u64 v);

    Str buf_;
    std::vector<Scope> scopes_;
};

struct Value {
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<Str, Value>>;
    using Storage = std::variant<std::monostate, bool, i64, u64, f64, Str, Array, Object>;

    Storage data{};

    [[nodiscard]] bool is_null() const noexcept { return std::holds_alternative<std::monostate>(data); }
    [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool is_int() const noexcept { return std::holds_alternative<i64>(data); }
    [[nodiscard]] bool is_uint() const noexcept { return std::holds_alternative<u64>(data); }
    [[nodiscard]] bool is_number() const noexcept;
    [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<Str>(data); }
    [[nodiscard]] bool is_array() const noexcept { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool is_object() const noexcept { return std::holds_alternative<Object>(data); }

    [[nodiscard]] Opt<bool> as_bool() const noexcept;
    [[nodiscard]] Opt<i64> as_i64() const noexcept;
    [[nodiscard]] Opt<u64> as_u64() const noexcept;
    [[nodiscard]] Opt<f64> as_f64() const noexcept;
    [[nodiscard]] Opt<StrView> as_string() const noexcept;
    [[nodiscard]] const Array* as_array() const noexcept;
    [[nodiscard]] const Object* as_object() const noexcept;
    [[nodiscard]] const Value* find(StrView key) const noexcept;
};

[[nodiscard]] Expected<Value, Str> parse_text(StrView text);

} // namespace core::json
