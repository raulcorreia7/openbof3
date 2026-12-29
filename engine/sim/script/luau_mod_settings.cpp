#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <cmath>
#include <utility>

namespace sim {

namespace {

void AppendCanonicalSettingValue(std::vector<core::byte>& out, const ModSettingValue& val) {
    constexpr core::u8 kTagBool = 1u;
    constexpr core::u8 kTagInt = 2u;
    constexpr core::u8 kTagFloat = 3u;
    constexpr core::u8 kTagString = 4u;
    if (const auto* b = std::get_if<bool>(&val)) {
        out.push_back(core::byte{kTagBool});
        out.push_back(core::byte{static_cast<core::u8>(*b ? 1u : 0u)});
    } else if (const auto* i = std::get_if<i64>(&val)) {
        out.push_back(core::byte{kTagInt});
        core::AppendLe(out, std::bit_cast<u64>(*i));
    } else if (const auto* d = std::get_if<f64>(&val)) {
        out.push_back(core::byte{kTagFloat});
        core::AppendLe(out, std::bit_cast<u64>((*d == 0.0) ? 0.0 : *d));
    } else if (const auto* s = std::get_if<Str>(&val)) {
        out.push_back(core::byte{kTagString});
        internal::AppendLengthPrefixed(out, *s);
    }
}

std::vector<core::byte> EncodeSettingMapCanonical(StrView tag, const ModSettingValues& values) {
    std::vector<StrView> keys;
    keys.reserve(values.size());
    for (const auto& [k, _] : values) keys.push_back(k);
    std::ranges::sort(keys);
    std::vector<core::byte> out;
    internal::AppendLengthPrefixed(out, tag);
    core::AppendLe(out, static_cast<u64>(keys.size()));
    for (const StrView key : keys) {
        internal::AppendLengthPrefixed(out, key);
        AppendCanonicalSettingValue(out, values.at(Str(key)));
    }
    return out;
}

Opt<ModSettingKind> ParseSettingKind(StrView cat) noexcept {
    if (cat == "bool-setting" || cat == "bool") return ModSettingKind::Bool;
    if (cat == "int-setting" || cat == "int") return ModSettingKind::Int;
    if (cat == "double-setting" || cat == "double") return ModSettingKind::Double;
    if (cat == "string-setting" || cat == "string") return ModSettingKind::String;
    return std::nullopt;
}

Opt<ModSettingScope> ParseSettingScope(StrView scope) noexcept {
    if (scope == "startup") return ModSettingScope::Startup;
    if (scope == "runtime-global") return ModSettingScope::RuntimeGlobal;
    if (scope == "runtime-per-user") return ModSettingScope::RuntimePerUser;
    return std::nullopt;
}

template <typename Map> Opt<typename Map::mapped_type> FindAnyKey(const Map& m, StrView a, StrView b) {
    if (const auto it = m.find(Str(a)); it != m.end()) return it->second;
    if (const auto it = m.find(Str(b)); it != m.end()) return it->second;
    return std::nullopt;
}

Expected<ModSettingValue, LuauError> ExtractDefaultSettingValue(const PrototypeRecord& rec, ModSettingKind kind) {
    if (kind == ModSettingKind::Bool) {
        if (auto v = FindAnyKey(rec.flags, "default_value", "default")) return ModSettingValue{*v};
        return std::unexpected(LuauError{"bool-setting '" + rec.id + "' requires boolean default_value"});
    }
    if (kind == ModSettingKind::Int) {
        const auto v = FindAnyKey(rec.numbers, "default_value", "default");
        if (!v || !std::isfinite(*v) || std::trunc(*v) != *v) {
            return std::unexpected(LuauError{"int-setting '" + rec.id + "' requires integer default_value"});
        }
        return ModSettingValue{static_cast<i64>(*v)};
    }
    if (kind == ModSettingKind::Double) {
        const auto v = FindAnyKey(rec.numbers, "default_value", "default");
        if (!v || !std::isfinite(*v)) {
            return std::unexpected(LuauError{"double-setting '" + rec.id + "' requires finite default_value"});
        }
        return ModSettingValue{*v};
    }
    if (auto v = FindAnyKey(rec.strings, "default_value", "default")) return ModSettingValue{std::move(*v)};
    return std::unexpected(LuauError{"string-setting '" + rec.id + "' requires string default_value"});
}

Expected<ModSettingSpec, LuauError> ParseSettingSpec(const PrototypeRecord& rec) {
    const Opt<ModSettingKind> kind = ParseSettingKind(rec.category);
    if (!kind) return std::unexpected(LuauError{"Unsupported Stage 0 setting type '" + rec.category + "'"});
    const auto scope_str = FindAnyKey(rec.strings, "scope", "setting_type");
    const Opt<ModSettingScope> scope = scope_str ? ParseSettingScope(*scope_str) : std::nullopt;
    if (!scope) {
        return std::unexpected(
            LuauError{"Setting '" + rec.id + "' requires scope startup|runtime-global|runtime-per-user"});
    }
    auto def_val = ExtractDefaultSettingValue(rec, *kind);
    if (!def_val) return std::unexpected(std::move(def_val.error()));

    ModSettingSpec spec{
        .id = rec.id,
        .owner_mod = Str(rec.Writer({})),
        .scope = *scope,
        .kind = *kind,
        .default_value = std::move(*def_val),
        .min_value = FindAnyKey(rec.numbers, "min_value", "minimum_value"),
        .max_value = FindAnyKey(rec.numbers, "max_value", "maximum_value"),
    };
    if (spec.min_value && spec.max_value && *spec.min_value > *spec.max_value) {
        return std::unexpected(LuauError{"Setting '" + rec.id + "' has min_value > max_value"});
    }
    if (const PrototypeNode* allowed = rec.FindNested("allowed_values")) {
        if (allowed->kind != PrototypeNodeKind::Array) {
            return std::unexpected(LuauError{"Setting '" + rec.id + "' allowed_values must be an array"});
        }
        for (const u32 item_idx : rec.tree.ArrayItems(*allowed)) {
            const PrototypeNode* item = rec.tree.NodeAt(item_idx);
            if (item == nullptr || item->kind != PrototypeNodeKind::String) {
                return std::unexpected(LuauError{"Setting '" + rec.id + "' allowed_values must contain strings"});
            }
            spec.allowed_values.emplace_back(rec.tree.NodeString(*item));
        }
    }
    if (const auto it = rec.strings.find("order"); it != rec.strings.end()) spec.order = it->second;
    if (auto valid = ValidateModSettingValue(spec, spec.default_value); !valid) return std::unexpected(valid.error());
    return spec;
}

} // namespace

const ModSettingSpec* ModSettingsStore::FindSpec(StrView id) const noexcept {
    for (const ModSettingSpec& spec : specs) {
        if (spec.id == id) return &spec;
    }
    return nullptr;
}

const ModSettingValue* ModSettingsStore::FindStartup(StrView id) const noexcept {
    const auto it = startup_values.find(Str(id));
    return it != startup_values.end() ? &it->second : nullptr;
}

const ModSettingValue* ModSettingsStore::FindRuntimeGlobal(StrView id) const noexcept {
    const auto it = runtime_global_values.find(Str(id));
    return it != runtime_global_values.end() ? &it->second : nullptr;
}

const ModSettingValue* ModSettingsStore::FindRuntimePerUser(StrView id) const noexcept {
    const auto it = runtime_per_user_values.find(Str(id));
    return it != runtime_per_user_values.end() ? &it->second : nullptr;
}

std::vector<core::byte> ModSettingsStore::CanonicalStartupBytes() const {
    return EncodeSettingMapCanonical("sim.settings.startup", startup_values);
}

std::vector<core::byte> ModSettingsStore::CanonicalRuntimeGlobalBytes() const {
    return EncodeSettingMapCanonical("sim.settings.runtime_global", runtime_global_values);
}

void ModSettingsStore::Clear() noexcept {
    specs.clear();
    startup_values.clear();
    runtime_global_values.clear();
    runtime_per_user_values.clear();
    startup_frozen = false;
}

Expected<void, LuauError> ValidateModSettingValue(const ModSettingSpec& spec, const ModSettingValue& value) {
    if (spec.kind == ModSettingKind::Bool) {
        return std::holds_alternative<bool>(value)
                   ? Expected<void, LuauError>{}
                   : std::unexpected(LuauError{"Setting '" + spec.id + "' expects a boolean value"});
    }
    if (spec.kind == ModSettingKind::Int || spec.kind == ModSettingKind::Double) {
        f64 num = 0.0;
        if (spec.kind == ModSettingKind::Int) {
            const auto* iv = std::get_if<i64>(&value);
            if (iv == nullptr) return std::unexpected(LuauError{"Setting '" + spec.id + "' expects an integer value"});
            num = static_cast<f64>(*iv);
        } else {
            const auto* dv = std::get_if<f64>(&value);
            if (dv == nullptr || !std::isfinite(*dv)) {
                return std::unexpected(LuauError{"Setting '" + spec.id + "' expects a finite number value"});
            }
            num = *dv;
        }
        if ((spec.min_value && num < *spec.min_value) || (spec.max_value && num > *spec.max_value)) {
            return std::unexpected(LuauError{"Setting '" + spec.id + "' value out of allowed range"});
        }
        return {};
    }
    const auto* sv = std::get_if<Str>(&value);
    if (sv == nullptr) return std::unexpected(LuauError{"Setting '" + spec.id + "' expects a string value"});
    if (!spec.allowed_values.empty() && !std::ranges::contains(spec.allowed_values, *sv)) {
        return std::unexpected(LuauError{"Setting '" + spec.id + "' value is not in allowed_values"});
    }
    return {};
}

Expected<ModSettingsStore, LuauError> BuildModSettingsFromPrototypes(const PrototypeDb& settings_db,
                                                                     const ModSettingValues& user_overrides) {
    ModSettingsStore store{};
    ankerl::unordered_dense::set<Str> seen_ids;
    for (const Str& cat : settings_db.Categories()) {
        for (const Str& id : settings_db.Ids(cat)) {
            const PrototypeRecord* rec = settings_db.find(cat, id);
            if (rec == nullptr) continue;
            if (!seen_ids.insert(id).second) return std::unexpected(LuauError{"Duplicate setting id '" + id + "'"});
            auto parsed = ParseSettingSpec(*rec);
            if (!parsed) return std::unexpected(std::move(parsed.error()));
            ModSettingValue resolved = parsed->default_value;
            if (const auto oit = user_overrides.find(id); oit != user_overrides.end()) {
                if (auto ok = ValidateModSettingValue(*parsed, oit->second); !ok) return std::unexpected(ok.error());
                resolved = oit->second;
            }
            auto* bucket = &store.runtime_per_user_values;
            if (parsed->scope == ModSettingScope::Startup) {
                bucket = &store.startup_values;
            } else if (parsed->scope == ModSettingScope::RuntimeGlobal) {
                bucket = &store.runtime_global_values;
            }
            bucket->insert_or_assign(parsed->id, std::move(resolved));
            store.specs.push_back(std::move(*parsed));
        }
    }
    std::ranges::sort(store.specs, [](const ModSettingSpec& a, const ModSettingSpec& b) {
        return std::tie(a.order, a.id) < std::tie(b.order, b.id);
    });
    store.startup_frozen = true;
    return store;
}

} // namespace sim
