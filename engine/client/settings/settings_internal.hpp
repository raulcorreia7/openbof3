#pragma once

// Internal helpers shared across the settings schema, value codec, registry, and TOML I/O TUs.

#include <engine/client/settings/registry.hpp>

#include <vector>

namespace client::settings::internal {

struct BuiltinAccessor {
    bool (*get_bool)(const ClientSettings&) = nullptr;
    void (*set_bool)(ClientSettings&, bool) = nullptr;
    i32 (*get_int)(const ClientSettings&) = nullptr;
    void (*set_int)(ClientSettings&, i32) = nullptr;
    f32 (*get_float)(const ClientSettings&) = nullptr;
    void (*set_float)(ClientSettings&, f32) = nullptr;
    Str (*get_string)(const ClientSettings&) = nullptr;
    void (*set_string)(ClientSettings&, StrView) = nullptr;
    std::vector<Str> (*get_string_list)(const ClientSettings&) = nullptr;
    void (*set_string_list)(ClientSettings&, std::vector<Str>) = nullptr;
};

[[nodiscard]] const BuiltinAccessor* FindBuiltinAccessor(u16 binding) noexcept;
[[nodiscard]] const DynamicSettingValue* FindDynamicValue(const ClientSettings& settings, StrView id) noexcept;
void StoreDynamicValue(ClientSettings& settings, StrView id, DynamicSettingValue value);

[[nodiscard]] bool SetError(Str* out_error, Str message);
[[nodiscard]] bool ApplyParsedAssignment(const SettingSpec& spec, StrView trimmed, ClientSettings& out, Str* out_error);
[[nodiscard]] DynamicSettingValue NormalizeDefaultForSpec(const SettingSpec& spec, const DynamicSettingValue& raw);
[[nodiscard]] DynamicSettingValue CoerceUnknownToml(const SettingSpec& spec, const UnknownTomlValue& raw);

} // namespace client::settings::internal
