#pragma once

// Shared RFC 8259 JSON writer and non-throwing DOM parser API.
// Third-party parser headers stay strictly inside json.cpp.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <concepts>
#include <utility>
#include <variant>
#include <vector>

namespace core::json {

inline constexpr usize kDefaultReserveBytes = 256u;
inline constexpr usize kMaxParseDepth = 128u;

[[nodiscard]] Str Escape(StrView text);
void AppendEscaped(Str& out, StrView text);

class Writer {
public:
    explicit Writer(usize reserve_bytes = kDefaultReserveBytes);

    Writer& BeginObject();
    Writer& EndObject();
    Writer& BeginArray();
    Writer& EndArray();

    Writer& Key(StrView name);
    Writer& NullValue();
    Writer& value(bool v);
    Writer& value(i8 v) { return value(i32{v}); }
    Writer& value(i16 v) { return value(i32{v}); }
    Writer& value(i32 v);
    Writer& value(i64 v);
    Writer& value(u8 v) { return value(u32{v}); }
    Writer& value(u16 v) { return value(u32{v}); }
    Writer& value(u32 v);
    Writer& value(u64 v);
    Writer& value(f32 v);
    Writer& value(f64 v);
    Writer& value(StrView v);
    Writer& value(cstr v);
    Writer& RawJson(StrView fragment);

    template <std::same_as<usize> SizeT>
        requires(!std::same_as<SizeT, u64> && !std::same_as<SizeT, u32>)
    Writer& value(SizeT v) {
        return value(static_cast<u64>(v));
    }

    [[nodiscard]] StrView View() const noexcept { return m_buf; }
    [[nodiscard]] Str Take();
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

    void BeginValue();
    void AppendSigned(i64 v);
    void AppendUnsigned(u64 v);

    Str m_buf;
    std::vector<Scope> m_scopes;
};

struct Value {
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<Str, Value>>;
    using Storage = std::variant<std::monostate, bool, i64, u64, f64, Str, Array, Object>;

    Storage data{};

    [[nodiscard]] bool IsNull() const noexcept { return std::holds_alternative<std::monostate>(data); }
    [[nodiscard]] bool IsBool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool IsInt() const noexcept { return std::holds_alternative<i64>(data); }
    [[nodiscard]] bool IsUint() const noexcept { return std::holds_alternative<u64>(data); }
    [[nodiscard]] bool IsNumber() const noexcept;
    [[nodiscard]] bool IsString() const noexcept { return std::holds_alternative<Str>(data); }
    [[nodiscard]] bool IsArray() const noexcept { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool IsObject() const noexcept { return std::holds_alternative<Object>(data); }

    [[nodiscard]] Opt<bool> AsBool() const noexcept;
    [[nodiscard]] Opt<i64> AsI64() const noexcept;
    [[nodiscard]] Opt<u64> AsU64() const noexcept;
    [[nodiscard]] Opt<f64> AsF64() const noexcept;
    [[nodiscard]] Opt<StrView> AsString() const noexcept;
    [[nodiscard]] const Array* AsArray() const noexcept;
    [[nodiscard]] const Object* AsObject() const noexcept;
    [[nodiscard]] const Value* find(StrView key) const noexcept;
};

[[nodiscard]] Expected<Value, Str> ParseText(StrView text);

} // namespace core::json
