#pragma once

// Schema registry, change subscriptions, assignment parser, and TOML I/O contract
// for domain-sliced client settings.

#include <engine/client/settings/settings.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <vector>

namespace client::settings {

using core::Opt;
using core::Span;

inline constexpr f32 kDefaultFloatStep = 0.05f;

enum class SettingKind : u8 {
    Bool = 0,
    Choice,
    IntRange,
    FloatRange,
    String,
    StringList,
};

struct SettingChoice {
    StrView config_name{};
    StrView label{};
    i32 value = 0;
};

struct SettingSpec {
    StrView id{};
    SettingKind kind = SettingKind::Bool;
    StrView section{};
    StrView key{};
    StrView label{};
    StrView help{};
    bool config_as_int = false;
    bool has_hard_int_bounds = false;
    i32 int_min = 0;
    i32 int_max = 0;
    i32 int_step = 1;
    i64 hard_int_min = 0;
    i64 hard_int_max = 0;
    f32 float_min = 0.0f;
    f32 float_max = 1.0f;
    f32 float_step = kDefaultFloatStep;
    Span<const SettingChoice> choices{};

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
    i32 (*normalize_int)(i64) = nullptr;
};

[[nodiscard]] constexpr i64 SettingHardIntMin(const SettingSpec& spec) noexcept {
    return spec.has_hard_int_bounds ? spec.hard_int_min : static_cast<i64>(spec.int_min);
}

[[nodiscard]] constexpr i64 SettingHardIntMax(const SettingSpec& spec) noexcept {
    return spec.has_hard_int_bounds ? spec.hard_int_max : static_cast<i64>(spec.int_max);
}

[[nodiscard]] constexpr StrView SettingConfigSection(const SettingSpec& spec) noexcept {
    if (!spec.section.empty()) return spec.section;
    const usize dot = spec.id.find('.');
    return dot == StrView::npos ? StrView{} : spec.id.substr(0u, dot);
}

[[nodiscard]] constexpr StrView SettingConfigKey(const SettingSpec& spec) noexcept {
    if (!spec.key.empty()) return spec.key;
    const usize dot = spec.id.find('.');
    return dot == StrView::npos ? spec.id : spec.id.substr(dot + 1u);
}

[[nodiscard]] i32 NormalizeSettingInt(const SettingSpec& spec, i64 raw) noexcept;
[[nodiscard]] Opt<i32> MatchChoiceToken(const SettingSpec& spec, StrView text) noexcept;
[[nodiscard]] Opt<i32> MatchChoiceValue(const SettingSpec& spec, i64 raw) noexcept;
[[nodiscard]] StrView ChoiceConfigName(const SettingSpec& spec, i32 value) noexcept;

using SettingChangedCallback = std::function<void(StrView setting_id)>;

class ISettingsRegistry {
public:
    virtual ~ISettingsRegistry() = default;

    [[nodiscard]] virtual const SettingSpec* Find(StrView id) const noexcept = 0;
    [[nodiscard]] virtual Span<const SettingSpec* const> RegisteredSpecs() const noexcept = 0;
    virtual bool RegisterSpec(const SettingSpec& spec) = 0;
    virtual void RegisterSchema(Span<const SettingSpec> specs) = 0;
    virtual u64 Subscribe(StrView prefix_or_id, SettingChangedCallback callback) = 0;
    virtual void Unsubscribe(u64 token) noexcept = 0;
    virtual void NotifyChanged(StrView setting_id) const = 0;
    virtual bool Apply(ClientSettings& settings, StrView assignment, Str* out_error = nullptr) const = 0;
};

class SettingsRegistry final : public ISettingsRegistry {
public:
    SettingsRegistry() = default;
    explicit SettingsRegistry(Span<const SettingSpec> initial_schema);

    [[nodiscard]] static SettingsRegistry WithBuiltins();

    [[nodiscard]] const SettingSpec* Find(StrView id) const noexcept override;
    [[nodiscard]] const SettingSpec* FindBySectionKey(StrView section, StrView key) const noexcept;
    [[nodiscard]] Span<const SettingSpec* const> RegisteredSpecs() const noexcept override;
    bool RegisterSpec(const SettingSpec& spec) override;
    void RegisterSchema(Span<const SettingSpec> specs) override;
    u64 Subscribe(StrView prefix_or_id, SettingChangedCallback callback) override;
    void Unsubscribe(u64 token) noexcept override;
    void NotifyChanged(StrView setting_id) const override;
    bool Apply(ClientSettings& settings, StrView assignment, Str* out_error = nullptr) const override;

private:
    struct Observer {
        u64 token = 0u;
        Str prefix_or_id;
        SettingChangedCallback callback;
    };

    std::vector<const SettingSpec*> m_specs;
    std::vector<Observer> m_observers;
    u64 m_next_token = 1u;
};

[[nodiscard]] Span<const SettingSpec> BuiltinSettingSpecs() noexcept;
[[nodiscard]] ISettingsRegistry& DefaultSettingsRegistry() noexcept;

[[nodiscard]] Span<const StrView> RetiredVideoKeys() noexcept;
[[nodiscard]] bool IsRetiredSettingKey(StrView key) noexcept;

[[nodiscard]] bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error = nullptr);
[[nodiscard]] bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out,
                                     Str* out_error = nullptr);
[[nodiscard]] Str SerializeSettingsToml(const ClientSettings& settings);
[[nodiscard]] Str SerializeSettingsToml(const ClientSettings& settings, const ISettingsRegistry& registry);

} // namespace client::settings
