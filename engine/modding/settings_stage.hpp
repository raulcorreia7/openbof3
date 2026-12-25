#pragma once

// Stage 1.0 Settings phase:
//   settings.luau -> settings-updates.luau -> settings-final-fixes.luau
//   with startup / runtime-global / runtime-per-user scopes frozen before Stage 1 Data.

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>

#include <modding/pack_planner.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace modding {

using core::Expected;
using core::f64;
using core::i64;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u8;
using core::usize;

enum class SettingScope : u8 {
    Startup = 0,
    RuntimeGlobal,
    RuntimePerUser,
};

enum class SettingValueType : u8 {
    Bool = 0,
    Int,
    Double,
    String,
};

using SettingValue = std::variant<bool, i64, f64, Str>;
using SettingEntry = std::pair<Str, SettingValue>;

struct SettingDef {
    Str name;
    SettingScope scope = SettingScope::Startup;
    SettingValueType type = SettingValueType::Bool;
    SettingValue default_value{false};
    Opt<f64> minimum_value;
    Opt<f64> maximum_value;
    std::vector<Str> allowed_values;
    Str order;
    Str source_mod;
};

class FrozenSettings {
public:
    FrozenSettings();
    ~FrozenSettings();
    FrozenSettings(const FrozenSettings&);
    FrozenSettings& operator=(const FrozenSettings&);
    FrozenSettings(FrozenSettings&&) noexcept;
    FrozenSettings& operator=(FrozenSettings&&) noexcept;

    void Define(SettingDef def);
    [[nodiscard]] Expected<void, Str> SetOverride(SettingScope scope, StrView name, SettingValue value);

    [[nodiscard]] const SettingDef* FindDef(SettingScope scope, StrView name) const noexcept;
    [[nodiscard]] const SettingValue* Find(SettingScope scope, StrView name) const noexcept;
    [[nodiscard]] std::vector<SettingEntry> Values(SettingScope scope) const;
    [[nodiscard]] usize TotalCount() const noexcept;

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

class SettingsStage {
public:
    // Runs settings.luau -> settings-updates.luau -> settings-final-fixes.luau in pack order
    // inside a sandboxed Luau 0.750 O2 VM, applies optional user overrides, and returns frozen settings.
    [[nodiscard]] static Expected<FrozenSettings, Str> Run(Span<const MountedPackInfo> ordered_packs,
                                                           Span<const SettingEntry> user_overrides = {},
                                                           sim::LuauQuotas quotas = {});
};

} // namespace modding
