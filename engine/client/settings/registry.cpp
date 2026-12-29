#include <engine/core/strings.hpp>

#include "settings_internal.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

namespace client::settings {
namespace {

[[nodiscard]] bool BuildModSettingSpec(StrView owner_pack, u32 owner_pack_id, u64 generation,
                                       const ModSettingDescriptor& desc, SettingSpec& out) {
    if (desc.key.empty()) return false;
    if (desc.kind == SettingKind::IntRange && desc.min_int > desc.max_int) return false;
    if (desc.kind == SettingKind::FloatRange &&
        (!std::isfinite(desc.min_float) || !std::isfinite(desc.max_float) || desc.min_float > desc.max_float)) {
        return false;
    }
    if (desc.kind == SettingKind::Choice && desc.allowed_values.empty()) return false;

    SettingSpec spec{};
    if (!desc.section.empty()) {
        spec.section = desc.section;
        spec.key = desc.key;
        spec.id = desc.section + "." + desc.key;
    } else if (const usize dot = desc.key.find('.'); dot != StrView::npos) {
        spec.id = desc.key;
        spec.section = desc.key.substr(0u, dot);
        spec.key = desc.key.substr(dot + 1u);
    } else {
        spec.section = Str{owner_pack};
        spec.key = desc.key;
        spec.id = Str{owner_pack} + "." + desc.key;
    }
    if (spec.id.empty() || spec.key.empty()) return false;

    spec.kind = desc.kind;
    spec.label = desc.label;
    spec.help = desc.help;
    spec.int_min = desc.min_int;
    spec.int_max = desc.max_int;
    spec.int_step = std::max(1, desc.step_int);
    spec.float_min = desc.min_float;
    spec.float_max = desc.max_float;
    spec.float_step = (std::isfinite(desc.step_float) && desc.step_float > 0.0f) ? desc.step_float : kDefaultFloatStep;
    spec.choices = desc.allowed_values;
    spec.default_value = internal::NormalizeDefaultForSpec(spec, desc.default_value);
    spec.owner_pack_id = owner_pack_id;
    spec.generation = generation;
    out = std::move(spec);
    return true;
}

[[nodiscard]] bool BuildModSettingSpecs(StrView owner_pack, u32 owner_pack_id, u64 generation,
                                        Span<const ModSettingDescriptor> specs, const SettingsRegistry& registry,
                                        std::vector<SettingSpec>& out) {
    out.clear();
    out.reserve(specs.size());
    for (const ModSettingDescriptor& desc : specs) {
        SettingSpec spec{};
        if (!BuildModSettingSpec(owner_pack, owner_pack_id, generation, desc, spec)) return false;
        if (std::ranges::find(out, spec.id, &SettingSpec::id) != out.end()) return false;
        if (const SettingSpec* existing = registry.Find(spec.id);
            existing != nullptr && existing->owner_pack_id != owner_pack_id) {
            return false;
        }
        out.push_back(std::move(spec));
    }
    return true;
}

void ReconcileDynamicSettingValue(const SettingSpec& spec, ClientSettings& settings) {
    if (const auto dyn_it = std::ranges::find(settings.dynamic_values, spec.id, &DynamicSettingEntry::id);
        dyn_it != settings.dynamic_values.end()) {
        dyn_it->value = internal::NormalizeDefaultForSpec(spec, dyn_it->value);
        return;
    }
    const StrView section = SettingConfigSection(spec);
    const StrView key = SettingConfigKey(spec);
    const auto unk_it =
        std::ranges::find_if(settings.preserved_unknown_toml, [section, key](const UnknownTomlEntry& e) {
            return e.section == section && e.key == key;
        });
    if (unk_it == settings.preserved_unknown_toml.end()) return;
    internal::StoreDynamicValue(settings, spec.id, internal::CoerceUnknownToml(spec, unk_it->value));
    settings.preserved_unknown_toml.erase(unk_it);
}

} // namespace

SettingsRegistry::SettingsRegistry(Span<const SettingSpec> initial_schema) {
    RegisterSchema(initial_schema);
}

SettingsRegistry SettingsRegistry::WithBuiltins() {
    return SettingsRegistry{BuiltinSettingSpecs()};
}

SettingSpec* SettingsRegistry::FindMutable(StrView id) noexcept {
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr && spec->id == id) return spec.get();
    }
    return nullptr;
}

void SettingsRegistry::RebuildSpecIndex() {
    m_specs.clear();
    m_specs.reserve(m_owned_specs.size());
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr) m_specs.push_back(spec.get());
    }
}

const SettingSpec* SettingsRegistry::Find(StrView id) const noexcept {
    for (const SettingSpec* spec : m_specs) {
        if (spec != nullptr && spec->id == id) return spec;
    }
    return nullptr;
}

Span<const SettingSpec* const> SettingsRegistry::RegisteredSpecs() const noexcept {
    return m_specs;
}

bool SettingsRegistry::RegisterSpec(const SettingSpec& spec) {
    return RegisterOwnedSpec(spec, spec.owner_pack_id, spec.generation);
}

bool SettingsRegistry::RegisterOwnedSpec(SettingSpec spec, u32 owner_pack_id, u64 generation) {
    if (spec.id.empty()) return false;
    spec.owner_pack_id = owner_pack_id;
    spec.generation = generation;
    if (SettingSpec* existing = FindMutable(spec.id); existing != nullptr) {
        if (owner_pack_id != kBuiltinSettingOwnerPackId && existing->owner_pack_id == owner_pack_id &&
            generation > existing->generation) {
            *existing = std::move(spec);
            return true;
        }
        return false;
    }
    auto owned = std::make_unique<SettingSpec>(std::move(spec));
    const SettingSpec* raw_ptr = owned.get();
    m_owned_specs.push_back(std::move(owned));
    m_specs.push_back(raw_ptr);
    return true;
}

void SettingsRegistry::RegisterSchema(Span<const SettingSpec> specs) {
    for (const SettingSpec& spec : specs) (void)RegisterSpec(spec);
}

usize SettingsRegistry::RemoveByOwner(u32 owner_pack_id, u64 generation) {
    const usize removed = std::erase_if(m_owned_specs, [owner_pack_id, generation](const auto& spec) noexcept {
        return spec != nullptr && spec->owner_pack_id == owner_pack_id && spec->generation == generation;
    });
    if (removed > 0u) RebuildSpecIndex();
    (void)std::erase_if(m_observers, [owner_pack_id, generation](const Observer& obs) noexcept {
        return obs.owner_pack_id == owner_pack_id && obs.generation == generation;
    });
    return removed;
}

u64 SettingsRegistry::Subscribe(StrView prefix_or_id, SettingChangedCallback callback) {
    return SubscribeOwned(prefix_or_id, std::move(callback), kBuiltinSettingOwnerPackId, kBuiltinSettingGeneration);
}

u64 SettingsRegistry::SubscribeOwned(StrView prefix_or_id, SettingChangedCallback callback, u32 owner_pack_id,
                                     u64 generation) {
    if (!callback) return 0u;
    const u64 token = m_next_token++;
    m_observers.push_back(Observer{token, Str{prefix_or_id}, std::move(callback), owner_pack_id, generation});
    return token;
}

void SettingsRegistry::Unsubscribe(u64 token) noexcept {
    std::erase_if(m_observers, [token](const Observer& obs) { return obs.token == token; });
}

void SettingsRegistry::NotifyChanged(StrView setting_id) const {
    const std::vector<Observer> snapshot = m_observers;
    for (const Observer& obs : snapshot) {
        if (obs.prefix_or_id.empty() || setting_id.starts_with(obs.prefix_or_id)) obs.callback(setting_id);
    }
}

bool SettingsRegistry::Apply(ClientSettings& settings, StrView assignment, Str* out_error) const {
    const usize eq = assignment.find('=');
    if (eq == StrView::npos) {
        return internal::SetError(out_error, std::format(R"(expected KEY=VALUE (got "{}"))", assignment));
    }
    const StrView key = core::TrimAscii(assignment.substr(0u, eq));
    if (IsRetiredSettingKey(key)) {
        return internal::SetError(out_error, std::format(R"(retired video setting "{}" is no longer supported)", key));
    }
    const SettingSpec* spec = Find(key);
    if (spec == nullptr) return internal::SetError(out_error, std::format(R"(unknown setting "{}")", key));
    if (!internal::ApplyParsedAssignment(*spec, core::TrimAscii(assignment.substr(eq + 1u)), settings, out_error)) {
        return false;
    }
    NotifyChanged(spec->id);
    return true;
}

bool SettingsRegistry::SyncOwnedModSettings(StrView owner_pack, u64 generation, Span<const ModSettingDescriptor> specs,
                                            ClientSettings* settings) {
    if (owner_pack.empty()) return false;
    const u32 owner_pack_id = SettingOwnerPackId(owner_pack);

    std::vector<SettingSpec> built;
    if (!BuildModSettingSpecs(owner_pack, owner_pack_id, generation, specs, *this, built)) return false;

    std::vector<u64> existing_generations;
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr && spec->owner_pack_id == owner_pack_id &&
            std::ranges::find(existing_generations, spec->generation) == existing_generations.end()) {
            existing_generations.push_back(spec->generation);
        }
    }
    for (const u64 old_gen : existing_generations) (void)RemoveByOwner(owner_pack_id, old_gen);
    for (SettingSpec& spec : built) (void)RegisterOwnedSpec(std::move(spec), owner_pack_id, generation);

    if (settings != nullptr) {
        for (const SettingSpec* spec : m_specs) {
            if (spec != nullptr && spec->owner_pack_id == owner_pack_id && spec->generation == generation) {
                ReconcileDynamicSettingValue(*spec, *settings);
            }
        }
    }
    return true;
}

ISettingsRegistry& DefaultSettingsRegistry() noexcept {
    static SettingsRegistry s_registry = SettingsRegistry::WithBuiltins();
    return s_registry;
}

} // namespace client::settings
