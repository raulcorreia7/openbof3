#pragma once

#include <engine/sim/luau_host.hpp>
#include <openbof/modding/custom_area.hpp>

#include <cmath>
#include <limits>
#include <vector>

namespace openbof::modding::detail {

using AreaIndexMap = ankerl::unordered_dense::map<Str, usize>;

[[nodiscard]] inline Opt<f64> get_num(const sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || !std::isfinite(it->second)) return std::nullopt;
    return it->second;
}

[[nodiscard]] inline Opt<u32> get_u32(const sim::PrototypeRecord& rec, StrView key) {
    const auto v = get_num(rec, key);
    if (!v || *v < 0.0 || *v > static_cast<f64>(std::numeric_limits<u32>::max())) return std::nullopt;
    return static_cast<u32>(*v);
}

[[nodiscard]] inline Opt<StrView> get_str(const sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.strings.find(Str(key));
    if (it == rec.strings.end()) return std::nullopt;
    return StrView{it->second};
}

[[nodiscard]] inline Opt<bool> get_bool(const sim::PrototypeRecord& rec, StrView key) {
    const auto it = rec.flags.find(Str(key));
    if (it == rec.flags.end()) return std::nullopt;
    return it->second;
}

[[nodiscard]] inline Opt<Str> resolve_area_ref(const sim::PrototypeRecord& rec, const AreaIndexMap& by_id,
                                               StrView category, const Str& id, StrView message,
                                               std::vector<ValidationIssue>& issues) {
    const auto area_id = get_str(rec, "area");
    if (!area_id || !by_id.contains(Str(*area_id))) {
        issues.push_back({ValidationSeverity::Error, Str(category), id, "area", Str(message)});
        return std::nullopt;
    }
    return Str(*area_id);
}

void extract_area_entities(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                           std::vector<ValidationIssue>& issues);

void extract_area_triggers(const sim::PrototypeDb& db, const AreaIndexMap& by_id, std::vector<CustomAreaSpec>& areas,
                           std::vector<ValidationIssue>& issues);

} // namespace openbof::modding::detail
