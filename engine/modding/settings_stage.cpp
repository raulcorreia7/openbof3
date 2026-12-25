#include "luau_vm_util.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <modding/settings_stage.hpp>

namespace modding {

namespace {

struct SettingsVmState {
    FrozenSettings* target = nullptr;
    detail::SandboxVm* vm = nullptr;
};

[[nodiscard]] Expected<SettingScope, Str> ParseScope(StrView raw) {
    if (raw == "startup") return SettingScope::Startup;
    if (raw == "runtime-global") return SettingScope::RuntimeGlobal;
    if (raw == "runtime-per-user") return SettingScope::RuntimePerUser;
    return std::unexpected(Str{"invalid setting_type: "} + Str(raw));
}

[[nodiscard]] Expected<SettingValueType, Str> ParseSettingKind(StrView raw) {
    if (raw == "bool-setting") return SettingValueType::Bool;
    if (raw == "int-setting") return SettingValueType::Int;
    if (raw == "double-setting") return SettingValueType::Double;
    if (raw == "string-setting") return SettingValueType::String;
    return std::unexpected(Str{"invalid setting prototype type: "} + Str(raw));
}

[[nodiscard]] Expected<void, Str> ValidateNumericBounds(const SettingDef& def, f64 num) {
    if (def.minimum_value && num < *def.minimum_value) {
        return std::unexpected(Str{"setting '"} + def.name + "' below minimum_value");
    }
    if (def.maximum_value && num > *def.maximum_value) {
        return std::unexpected(Str{"setting '"} + def.name + "' above maximum_value");
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ValidateOverrideValue(const SettingDef& def, const SettingValue& val) {
    switch (def.type) {
    case SettingValueType::Bool:
        if (!std::holds_alternative<bool>(val)) return std::unexpected(Str{"setting '"} + def.name + "' expects bool");
        return {};
    case SettingValueType::Int: {
        const auto* iv = std::get_if<i64>(&val);
        if (iv == nullptr) return std::unexpected(Str{"setting '"} + def.name + "' expects int");
        return ValidateNumericBounds(def, static_cast<f64>(*iv));
    }
    case SettingValueType::Double: {
        const auto* fv = std::get_if<f64>(&val);
        if (fv == nullptr || !std::isfinite(*fv)) {
            return std::unexpected(Str{"setting '"} + def.name + "' expects finite double");
        }
        return ValidateNumericBounds(def, *fv);
    }
    case SettingValueType::String: {
        const auto* sv = std::get_if<Str>(&val);
        if (sv == nullptr) return std::unexpected(Str{"setting '"} + def.name + "' expects string");
        if (!def.allowed_values.empty() && std::ranges::find(def.allowed_values, *sv) == def.allowed_values.end()) {
            return std::unexpected(Str{"setting '"} + def.name + "' value not in allowed_values");
        }
        return {};
    }
    }
    return {};
}

[[nodiscard]] Str ReadStringField(lua_State* l, int tbl_idx, const char* field) {
    lua_getfield(l, tbl_idx, field);
    Str out;
    if (lua_type(l, -1) == LUA_TSTRING) {
        usize len = 0;
        const char* s = lua_tolstring(l, -1, &len);
        out.assign(s, len);
    }
    lua_pop(l, 1);
    return out;
}

[[nodiscard]] Opt<f64> ReadOptNumberField(lua_State* l, int tbl_idx, const char* field) {
    lua_getfield(l, tbl_idx, field);
    Opt<f64> out;
    if (lua_type(l, -1) == LUA_TNUMBER) {
        out = lua_tonumber(l, -1);
    }
    lua_pop(l, 1);
    return out;
}

SettingDef ReadSettingDef(lua_State* l, int tbl_idx, StrView mod_id) {
    const Str type_str = ReadStringField(l, tbl_idx, "type");
    const Str scope_str = ReadStringField(l, tbl_idx, "setting_type");
    const Str name = ReadStringField(l, tbl_idx, "name");
    if (name.empty()) luaL_error(l, "setting prototype requires non-empty 'name'");

    auto kind = ParseSettingKind(type_str);
    if (!kind) luaL_error(l, "%s", kind.error().c_str());
    auto scope = ParseScope(scope_str);
    if (!scope) luaL_error(l, "%s", scope.error().c_str());

    SettingDef def{};
    def.name = name;
    def.scope = *scope;
    def.type = *kind;
    def.minimum_value = ReadOptNumberField(l, tbl_idx, "minimum_value");
    def.maximum_value = ReadOptNumberField(l, tbl_idx, "maximum_value");
    def.order = ReadStringField(l, tbl_idx, "order");
    def.source_mod = Str(mod_id);

    lua_getfield(l, tbl_idx, "allowed_values");
    if (lua_istable(l, -1)) {
        const int n = lua_objlen(l, -1);
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(l, -1, i);
            if (lua_type(l, -1) == LUA_TSTRING) {
                def.allowed_values.emplace_back(lua_tostring(l, -1));
            }
            lua_pop(l, 1);
        }
    }
    lua_pop(l, 1);

    lua_getfield(l, tbl_idx, "default_value");
    if (*kind == SettingValueType::Bool) {
        if (!lua_isboolean(l, -1)) luaL_error(l, "bool-setting requires boolean default_value");
        def.default_value = (lua_toboolean(l, -1) != 0);
    } else if (*kind == SettingValueType::Int) {
        if (lua_type(l, -1) != LUA_TNUMBER) luaL_error(l, "int-setting requires numeric default_value");
        def.default_value = static_cast<i64>(std::llround(lua_tonumber(l, -1)));
    } else if (*kind == SettingValueType::Double) {
        if (lua_type(l, -1) != LUA_TNUMBER) luaL_error(l, "double-setting requires numeric default_value");
        def.default_value = lua_tonumber(l, -1);
    } else {
        if (lua_type(l, -1) != LUA_TSTRING) luaL_error(l, "string-setting requires string default_value");
        usize len = 0;
        const char* s = lua_tolstring(l, -1, &len);
        def.default_value = Str{s, len};
    }
    lua_pop(l, 1);
    return def;
}

int SettingsDataExtend(lua_State* l) {
    auto* state = static_cast<SettingsVmState*>(lua_touserdata(l, lua_upvalueindex(1)));
    const int tbl_idx = lua_gettop(l);
    if (tbl_idx != 1 && tbl_idx != 2) luaL_error(l, "settings data:extend expects a list table");
    luaL_checktype(l, tbl_idx, LUA_TTABLE);
    const int count = lua_objlen(l, tbl_idx);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(l, tbl_idx, i);
        luaL_checktype(l, -1, LUA_TTABLE);
        SettingDef def = ReadSettingDef(l, lua_gettop(l), state->vm->current_mod_id);
        state->target->Define(std::move(def));
        lua_pop(l, 1);
    }
    return 0;
}

} // namespace

struct FrozenSettings::Impl {
    struct ScopeBucket {
        ankerl::unordered_dense::map<Str, SettingDef> defs;
        ankerl::unordered_dense::map<Str, SettingValue> values;
    };

    [[nodiscard]] ScopeBucket& Bucket(SettingScope scope) noexcept {
        switch (scope) {
        case SettingScope::Startup:
            return startup;
        case SettingScope::RuntimeGlobal:
            return runtime_global;
        case SettingScope::RuntimePerUser:
            return runtime_per_user;
        }
        return startup;
    }

    [[nodiscard]] const ScopeBucket& Bucket(SettingScope scope) const noexcept {
        switch (scope) {
        case SettingScope::Startup:
            return startup;
        case SettingScope::RuntimeGlobal:
            return runtime_global;
        case SettingScope::RuntimePerUser:
            return runtime_per_user;
        }
        return startup;
    }

    ScopeBucket startup;
    ScopeBucket runtime_global;
    ScopeBucket runtime_per_user;
};

FrozenSettings::FrozenSettings() : m_impl(core::MakeHeapBox<Impl>()) {}
FrozenSettings::~FrozenSettings() = default;
FrozenSettings::FrozenSettings(const FrozenSettings& other) : m_impl(core::MakeHeapBox<Impl>(*other.m_impl)) {}

FrozenSettings& FrozenSettings::operator=(const FrozenSettings& other) {
    if (this != &other) {
        if (!m_impl) {
            m_impl = core::MakeHeapBox<Impl>(*other.m_impl);
        } else {
            *m_impl = *other.m_impl;
        }
    }
    return *this;
}

FrozenSettings::FrozenSettings(FrozenSettings&&) noexcept = default;
FrozenSettings& FrozenSettings::operator=(FrozenSettings&&) noexcept = default;

void FrozenSettings::Define(SettingDef def) {
    auto& bucket = m_impl->Bucket(def.scope);
    const Str key = def.name;
    const SettingValue val = def.default_value;
    bucket.defs.insert_or_assign(key, std::move(def));
    bucket.values.insert_or_assign(key, val);
}

Expected<void, Str> FrozenSettings::SetOverride(SettingScope scope, StrView name, SettingValue value) {
    auto& bucket = m_impl->Bucket(scope);
    const Str key(name);
    const auto it = bucket.defs.find(key);
    if (it == bucket.defs.end()) return std::unexpected(Str{"unknown setting '"} + key + "'");
    if (auto ok = ValidateOverrideValue(it->second, value); !ok) return ok;
    bucket.values.insert_or_assign(key, std::move(value));
    return {};
}

const SettingDef* FrozenSettings::FindDef(SettingScope scope, StrView name) const noexcept {
    const auto& bucket = m_impl->Bucket(scope);
    const auto it = bucket.defs.find(Str(name));
    return it != bucket.defs.end() ? &it->second : nullptr;
}

const SettingValue* FrozenSettings::Find(SettingScope scope, StrView name) const noexcept {
    const auto& bucket = m_impl->Bucket(scope);
    const auto it = bucket.values.find(Str(name));
    return it != bucket.values.end() ? &it->second : nullptr;
}

std::vector<SettingEntry> FrozenSettings::Values(SettingScope scope) const {
    const auto& bucket = m_impl->Bucket(scope);
    std::vector<SettingEntry> out;
    out.reserve(bucket.values.size());
    for (const auto& [name, val] : bucket.values) {
        out.emplace_back(name, val);
    }
    return out;
}

usize FrozenSettings::TotalCount() const noexcept {
    return m_impl->startup.values.size() + m_impl->runtime_global.values.size() +
           m_impl->runtime_per_user.values.size();
}

Expected<FrozenSettings, Str> SettingsStage::Run(Span<const MountedPackInfo> ordered_packs,
                                                 Span<const SettingEntry> user_overrides, sim::LuauQuotas quotas) {
    FrozenSettings result;
    detail::SandboxVm vm(quotas);
    if (vm.l == nullptr) return std::unexpected(Str{"failed to create settings Luau VM"});

    for (const auto& pack : ordered_packs) {
        if (pack.mount) vm.mod_mounts.insert_or_assign(pack.manifest.id, pack.mount);
    }

    SettingsVmState state{&result, &vm};
    lua_createtable(vm.l, 0, 1);
    lua_pushlightuserdata(vm.l, &state);
    lua_pushcclosure(vm.l, &SettingsDataExtend, "extend", 1);
    lua_setfield(vm.l, -2, "extend");
    lua_setglobal(vm.l, "data");
    luaL_sandbox(vm.l);

    constexpr StrView kPhases[] = {"settings", "settings-updates", "settings-final-fixes"};
    for (const StrView phase : kPhases) {
        for (const auto& pack : ordered_packs) {
            if (!pack.mount) continue;
            auto src = PackPlanner::FindPackScript(*pack.mount, phase, quotas.max_script_bytes);
            if (!src) continue;
            const Str chunk = pack.manifest.id + "/" + Str(phase) + ".luau";
            if (auto r = vm.RunChunk(pack.manifest.id, chunk, *src); !r) {
                return std::unexpected(Str{"Stage 1.0 settings error in '"} + pack.manifest.id + "': " + r.error());
            }
        }
    }

    for (const auto& [name, val] : user_overrides) {
        bool applied = false;
        for (SettingScope scope : {SettingScope::Startup, SettingScope::RuntimeGlobal, SettingScope::RuntimePerUser}) {
            if (result.FindDef(scope, name) != nullptr) {
                if (auto ok = result.SetOverride(scope, name, val); !ok) return std::unexpected(std::move(ok.error()));
                applied = true;
                break;
            }
        }
        if (!applied) {
            return std::unexpected(Str{"unknown setting override '"} + name + "'");
        }
    }
    return result;
}

} // namespace modding
